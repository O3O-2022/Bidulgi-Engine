#include "Tasks/GameTasks.h"
#include "Graph/GraphRunner.h"
#include "Assets/AssetDatabase.h"
#include "Core/Log.h"
#include "Core/Reflection.h"
#include "Core/Utf8Path.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphTrace.h"
#include "Scene/GraphLibrary.h"
#include "Scene/Scene.h"
#include "Scripting/ScriptApi.h"
#include "Spline/SplineCurve.h"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <limits>
#include <optional>
#include <yyjson.h>

namespace bdg {

// The values an event gives a run: Update / FixedUpdate / a resumed wait have fixed ones; a sent event (collision, a
// UI button) and a held line have a map, looked up once per run for the names the graph reads.
struct GraphVals {
  double dt = 0, time = 0, frame = 0;
  bool hasDt = false, hasTime = false, hasFrame = false;
  const std::map<std::string, GValue>* map = nullptr;
  std::map<std::string, GValue> AsMap() const {
    if (map) return *map;
    std::map<std::string, GValue> m;
    if (hasDt) m["dt"] = GValue::Num(dt);
    if (hasTime) m["time"] = GValue::Num(time);
    if (hasFrame) m["frame"] = GValue::Num(frame);
    return m;
  }
};

namespace {
enum class XKind { Branch, For, Set, Log, Then, Wait, Api, Lib, Unknown };    // what executing the node does
enum class VKind { None, Expr, Api, Op, Lib };                               // what reading its value does
enum class Wait { None, Time, Event, Until, Other };
enum Pin { kThen, kTrue, kFalse, kBody, kPins };
const char* const kPinName[kPins] = {"then", "true", "false", "body"};

struct PIn {
  const std::string* pin = nullptr; // its name
  std::string full;                 // "id.pin" (the trace's name for the value)
  int root = -2;                    // in Prog::code; -2 = the node has no such input, -1 = it did not compile
};
struct PNode {
  const GraphNode* src = nullptr;
  XKind x = XKind::Unknown;
  VKind v = VKind::None;
  Wait wait = Wait::None;
  const GraphApiInfo* api = nullptr;
  const GraphOpInfo* op = nullptr;
  const GraphNodeDesc* lib = nullptr;
  std::vector<PIn> in;    // the inputs the node reads, in the order the old runner read them
  int setVar = -1;        // Set: the variable, by number (-1: no "var" input)
  bool hasFrom = false;   // For: a "from" input
  std::vector<int> next[kPins];
  int outBase = 0;
  std::vector<std::string> outName; // [0] = "id", then "id.pin" (For: index; Api / Op: out; library: result; Expr: its pins)
  std::vector<int> traceOrder;      // the outputs in name order (how the old runner's map listed them)
  // a library node's reflected parts (found once; a component of another type falls back to a lookup)
  const TypeInfo* type = nullptr;
  const FunctionInfo* fn = nullptr;
  const FieldInfo* field = nullptr;
  bool world = false; // the call needs the object's world matrix (a Spline)
  bool typed = false; // fn->call works with the parameter and result types (numbers, bools, texts)
};
struct Slot {
  std::string name;
  int fixed = 0;   // 1 dt, 2 time, 3 frame
  int var = -1;
  bool self = false;
  int node = -1, key = -1; // key -1: "id.pin" names no output of that node
};

bool NumType(FieldType t) { return t == FieldType::Int32 || t == FieldType::Float || t == FieldType::Double; }

// what JSON text, read back, makes of a returned number (the old runner went through ToJson + FromJson)
GValue FromFloat(float f) {
  if (!std::isfinite(f)) return GValue::Num(0);
  char buf[64];
  const auto r = std::to_chars(buf, buf + sizeof buf, f); // the shortest text that reads back as f (Registry's NumF)
  double d = 0;
  std::from_chars(buf, r.ptr, d);
  return GValue::Num(d);
}
} // namespace

struct GraphRunner::Prog {
  std::shared_ptr<Graph> graph;
  std::vector<PNode> nodes;
  GraphCode code;
  std::vector<Slot> slots;
  std::vector<std::string> varNames; // sorted (VarsJson lists them in this order)
  std::vector<int> evStart, evUpdate, evFixed;
  std::map<std::string, std::vector<int>> events; // "Event.X" -> its nodes, in file order
  int outs = 0;
};

namespace {
std::shared_ptr<const GraphRunner::Prog> Translate(const std::shared_ptr<Graph>& g, const std::vector<GraphNodeDesc>& lib);
}

// One run of one event: the state a run needs, and the slot lookup the expressions use.
struct GraphExec : GraphSlotEnv {
  using Prog = GraphRunner::Prog;
  GraphRunner& r;
  Scene& scene;
  CommandBus& bus;
  GraphRunner::Inst& in;
  const Prog& p;
  const GraphVals& values;
  std::vector<const GValue*> mapped;   // a map of event values: per slot (filled once per run)
  std::vector<GraphRunner::Out> own;   // a run inside a run of the same object: its own outputs
  GraphRunner::Out* outs = nullptr;
  uint64_t resEpoch = 0, pureEpoch = 0;
  std::string error;
  int steps = 0, depth = 0;
  bool stop = false, owner = false;
  GraphTrace* tr = nullptr;  // GX-1: set only for the watched object
  int skip = -1;             // a held line goes on from here (its breakpoint is not hit again)
  bool step = false;         // F10: stop at every node after the first

  GraphExec(GraphRunner& rr, Scene& s, CommandBus& b, GraphRunner::Inst& i, const GraphVals& v)
      : r(rr), scene(s), bus(b), in(i), p(*i.prog), values(v) {
    if (GraphTrace* t = r.Watching(); t && t->object == in.object) tr = t;
    if (in.busy) {
      own.resize((size_t)p.outs);
      outs = own.data();
    } else {
      in.busy = owner = true;
      if (in.outs.size() != (size_t)p.outs) in.outs.assign((size_t)p.outs, {});
      outs = in.outs.data();
    }
    resEpoch = ++r.epoch_;
    pureEpoch = ++r.epoch_;
    if (values.map) {
      mapped.assign(p.slots.size(), nullptr);
      for (size_t k = 0; k < p.slots.size(); ++k)
        if (auto it = values.map->find(p.slots[k].name); it != values.map->end()) mapped[k] = &it->second;
    }
  }
  ~GraphExec() {
    if (owner) in.busy = false;
  }
  GraphExec(const GraphExec&) = delete;
  GraphExec& operator=(const GraphExec&) = delete;

  void ClearResults() { resEpoch = ++r.epoch_; }
  void SetResult(const PNode& n, int key, const GValue& v) {
    GraphRunner::Out& o = outs[n.outBase + key];
    o.v = v;
    o.res = resEpoch;
  }
  void SetPure(const PNode& n, int key, const GValue& v) {
    GraphRunner::Out& o = outs[n.outBase + key];
    o.v = v;
    o.pure = pureEpoch;
  }

  std::string Resolve(const std::string& nameOrId) {
    if (scene.Find(nameOrId)) return nameOrId;
    std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
    while (!stack.empty()) {
      const SceneObject* o = scene.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      if (o->name == nameOrId) return o->id;
      stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
    }
    return nameOrId;
  }

  bool EvalInput(const PNode& n, size_t k, GValue& out) {
    const PIn& i = n.in[k];
    if (i.root == -2) { error = "missing input \"" + *i.pin + "\""; return false; }
    if (i.root == -1) { error = std::format("input {}: not compiled", *i.pin); return false; }
    std::string err;
    if (!p.code.Eval(i.root, *this, out, err)) { error = std::format("input {}: {}", *i.pin, err); return false; }
    if (tr) tr->Value(i.full, out.ToJson());
    return true;
  }

  // ---- library nodes: the reflected function / field, called directly (the editor's edits keep the command bus) ----
  SceneObject* Self() {
    if (scene.IsValid(in.handle))
      if (SceneObject* o = scene.Resolve(in.handle)) return o;
    return scene.Find(in.object);
  }
  // a value read back the way JSON text would come back (the old runner's route): numbers and bools exactly
  static bool TypedResult(const ValueType* vt, const void* ret, GValue& out) {
    if (!vt) { out = GValue::Num(0); return true; } // "null"
    switch (vt->type) {
      case FieldType::Bool: out = GValue::Num(*static_cast<const bool*>(ret) ? 1 : 0); return true;
      case FieldType::Int32: out = GValue::Num((double)*static_cast<const int32_t*>(ret)); return true;
      case FieldType::Float: out = FromFloat(*static_cast<const float*>(ret)); return true;
      case FieldType::Double: {
        const double d = *static_cast<const double*>(ret);
        out = GValue::Num(std::isfinite(d) ? d : 0);
        return true;
      }
      default: return false;
    }
  }
  bool RunLibrary(const PNode& n, GValue* result) {
    const GraphNodeDesc& d = *n.lib;
    struct Arg {
      double d = 0;
      float f = 0;
      int32_t i = 0;
      std::string s;
    };
    Arg typed[8];
    GValue vals[8];
    void* ptrs[8];
    std::vector<std::string> json; // the JSON route (other types, more than 8 inputs, the editor's bus)
    std::string target;            // empty: this object
    size_t argc = 0;
    size_t k = 0;
    for (const GraphPin& pin : d.inputs) {
      if (pin.type == "exec") continue;
      const size_t idx = k++;
      GValue v;
      if (pin.type == "object") {
        if (n.in[idx].root != -2) {
          if (!EvalInput(n, idx, v)) return false;
          target = Resolve(v.ToText());
        }
        continue;
      }
      if (!EvalInput(n, idx, v)) return false;
      if (argc < 8) vals[argc] = std::move(v);
      else {
        if (json.empty())
          for (size_t a = 0; a < argc; ++a) json.push_back(vals[a].ToJson());
        json.push_back(v.ToJson());
      }
      ++argc;
    }
    const bool play = bus.Layers() > 0;
    if (d.kind == GraphNodeDesc::Kind::Set || (d.kind == GraphNodeDesc::Kind::Call && !play)) { // through the command bus
      if (json.empty())
        for (size_t a = 0; a < argc; ++a) json.push_back(vals[a].ToJson());
      std::string out, err;
      if (!RunGraphNode(bus, scene, d, target.empty() ? in.object : target, json, &out, &err)) { error = err; return false; }
      if (result) *result = out.empty() ? GValue::Num(0) : GValue::FromJson(out);
      return true;
    }
    // RunGraphNode's checks, then the call itself
    SceneObject* o = target.empty() ? Self() : scene.Find(target);
    if (!o) { error = std::format("no object \"{}\"", target.empty() ? in.object : target); return false; }
    Component* c = o->Find(d.component);
    if (!c) { error = std::format("\"{}\" has no component \"{}\"", o->name, d.component); return false; }
    if (d.kind == GraphNodeDesc::Kind::Get) {
      if (c->type == n.type && n.field && (NumType(n.field->value.type) || n.field->value.type == FieldType::Bool)) {
        if (result && !TypedResult(&n.field->value, static_cast<const char*>(c->data) + n.field->offset, *result)) return false;
        return true;
      }
      std::string v;
      if (!Registry::Get(c->data, *c->type, d.member, v, &error)) return false;
      if (result) *result = v.empty() ? GValue::Num(0) : GValue::FromJson(v);
      return true;
    }
    if (d.kind == GraphNodeDesc::Kind::Call && !CheckGameThread("CommandBus.Execute (scene edits: set, add, del ...)")) {
      error = "game-thread-only: the scene is edited on the game thread (not from a worker)";
      return false;
    }
    const FunctionInfo* fn = c->type == n.type ? n.fn : c->type->FindFunction(d.member);
    if (!fn) { error = std::format("{} has no function \"{}\"", c->type->name, d.member); return false; }
    std::optional<CallWorldScope> world; // splines answer in world space (6-5c); only Spline's functions read it
    if (c->type != n.type || n.world) world.emplace(scene.WorldMatrix(o->id));
    bool direct = c->type == n.type && n.typed && json.empty() && argc == fn->params.size();
    for (size_t a = 0; direct && a < argc; ++a) { // only what the JSON route would take as it is
      const GValue& v = vals[a];
      Arg& t = typed[a];
      const double num = std::isfinite(v.n) ? v.n : 0; // NumText writes NaN and inf as 0
      switch (fn->params[a]->type) {
        case FieldType::Float: direct = v.kind == GValue::Kind::Num; t.f = (float)num; ptrs[a] = &t.f; break;
        case FieldType::Double: direct = v.kind == GValue::Kind::Num; t.d = num; ptrs[a] = &t.d; break;
        case FieldType::Int32:
          direct = v.kind == GValue::Kind::Num && num == std::floor(num) && num >= std::numeric_limits<int32_t>::min() && num <= std::numeric_limits<int32_t>::max();
          t.i = direct ? (int32_t)num : 0;
          ptrs[a] = &t.i;
          break;
        case FieldType::String: direct = v.kind == GValue::Kind::Str; if (direct) t.s = v.s; ptrs[a] = &t.s; break;
        default: direct = false; break;
      }
    }
    if (direct) {
      alignas(8) unsigned char ret[16] = {};
      fn->call(c->data, ptrs, fn->ret ? ret : nullptr);
      if (result) TypedResult(fn->ret, ret, *result);
    } else {
      if (json.empty())
        for (size_t a = 0; a < argc; ++a) json.push_back(vals[a].ToJson());
      std::string out;
      if (!fn->invoke(c->data, json, &out, &error)) return false;
      if (result) *result = out.empty() ? GValue::Num(0) : GValue::FromJson(out);
    }
    if (d.kind == GraphNodeDesc::Kind::Call && bus.onChanged) bus.onChanged(r.changed_); // what the bus tells the editor
    return true;
  }

  // an easy-API node: the inputs become the request's keys; the answer becomes the output
  bool RunApi(const PNode& n, GValue& out) {
    const GraphApiInfo& a = *n.api;
    std::string req = "{\"op\":\"" + a.request + "\"";
    for (size_t k = 0; k < a.in.size(); ++k) {
      GValue v;
      if (!EvalInput(n, k, v)) return false;
      req += ",\"" + a.in[k].first + "\":" + v.ToJson();
    }
    if (a.request == "raycast") req += ",\"triggers\":false";
    req += "}";
    const std::string answer = HandleScriptRequest(scene, bus, req);
    yyjson_doc* d = yyjson_read(answer.data(), answer.size(), 0);
    yyjson_val* root = d ? yyjson_doc_get_root(d) : nullptr;
    const bool ok = root && yyjson_get_bool(yyjson_obj_get(root, "ok"));
    if (!ok) {
      const char* e = root ? yyjson_get_str(yyjson_obj_get(root, "error")) : nullptr;
      error = std::format("{}: {}", a.name, e ? e : "request failed");
      if (d) yyjson_doc_free(d);
      return false;
    }
    yyjson_val* v = yyjson_obj_get(root, "value");
    char* w = v ? yyjson_val_write(v, 0, nullptr) : nullptr;
    const std::string json = w ? w : "null";
    if (w) std::free(w);
    if (a.result == "distance") out = GValue::Num(v && yyjson_is_obj(v) ? yyjson_get_num(yyjson_obj_get(v, "distance")) : -1);
    else if (a.result == "count") out = GValue::Num(v && yyjson_is_arr(v) ? (double)yyjson_arr_size(v) : 0);
    else if (a.result == "pressed" || a.result == "released" || a.result == "down") out = GValue::Num(v && yyjson_get_bool(yyjson_obj_get(v, a.result.c_str())) ? 1 : 0);
    else out = json == "null" ? GValue::Str("") : GValue::FromJson(json);
    yyjson_doc_free(d);
    return true;
  }

  // value of a node's output; false = not a node with that output
  bool NodeValue(int node, int key, GValue& out) {
    const PNode& n = p.nodes[(size_t)node];
    if (key >= 0) {
      const GraphRunner::Out& o = outs[n.outBase + key];
      if (o.res == resEpoch || o.pure == pureEpoch) { out = o.v; return true; }
    }
    const std::string& id = n.src->id;
    auto circle = [&] {
      if (++depth > 64) { error = "values that read each other in a circle (" + id + ")"; --depth; return true; }
      return false;
    };
    switch (n.v) {
      case VKind::Expr: {
        if (n.in.empty()) return false;
        if (circle()) return false;
        bool ok = true;
        for (size_t k = 0; k < n.in.size(); ++k) {
          GValue v;
          std::string err;
          if (n.in[k].root < 0) err = "not compiled";
          if (n.in[k].root < 0 || !p.code.Eval(n.in[k].root, *this, v, err)) { error = std::format("{}.{}: {}", id, *n.in[k].pin, err); ok = false; break; }
          SetPure(n, (int)k + 1, v);
          if (k == 0) SetPure(n, 0, v);
        }
        --depth;
        if (!ok) return false;
        break;
      }
      case VKind::Api: {
        GValue v;
        if (circle()) return false;
        const bool ok = RunApi(n, v);
        --depth;
        if (!ok) return false;
        SetPure(n, 0, v);
        SetPure(n, 1, v);
        break;
      }
      case VKind::Op: {
        if (circle()) return false;
        GValue args[3];
        bool ok = true;
        const size_t count = std::min<size_t>(n.in.size(), 3);
        for (size_t k = 0; k < count; ++k)
          if (!EvalInput(n, k, args[k])) { ok = false; break; }
        GValue v;
        std::string err;
        if (ok && !ApplyGraphOpInfo(*n.op, std::span<const GValue>(args, count), v, &err)) { error = std::format("{}: {}", id, err); ok = false; }
        --depth;
        if (!ok) return false;
        SetPure(n, 0, v);
        SetPure(n, 1, v);
        break;
      }
      case VKind::Lib: {
        if (circle()) return false;
        GValue v;
        const bool ok = RunLibrary(n, &v);
        --depth;
        if (!ok) return false;
        SetPure(n, 0, v);
        SetPure(n, 1, v);
        break;
      }
      case VKind::None: return false;
    }
    if (tr)
      for (int k : n.traceOrder)
        if (outs[n.outBase + k].pure == pureEpoch) tr->Value(n.outName[(size_t)k], outs[n.outBase + k].v.ToJson());
    if (key < 0 || outs[n.outBase + key].pure != pureEpoch) return false;
    out = outs[n.outBase + key].v;
    return true;
  }

  bool Load(int slot, GValue& out) override { // event values, then variables, then self, then nodes
    const Slot& s = p.slots[(size_t)slot];
    if (values.map) {
      if (const GValue* v = mapped[(size_t)slot]) { out = *v; return true; }
    } else if (s.fixed == 1 ? values.hasDt : s.fixed == 2 ? values.hasTime : s.fixed == 3 && values.hasFrame) {
      out = GValue::Num(s.fixed == 1 ? values.dt : s.fixed == 2 ? values.time : values.frame);
      return true;
    }
    if (s.var >= 0 && in.hasVar[(size_t)s.var]) { out = in.vars[(size_t)s.var]; return true; }
    if (s.self) { out = GValue::Str(in.object); return true; }
    return s.node >= 0 && NodeValue(s.node, s.key, out);
  }

  // ---- execution ----
  static const std::string& Shown(const PNode& n) { return n.src->traceAs.empty() ? n.src->id : n.src->traceAs; } // the file's node
  bool Chain(int from, Pin pin) {
    const PNode& f = p.nodes[(size_t)from];
    for (int n : f.next[pin]) {
      if (tr && !p.nodes[(size_t)n].src->hidden) tr->Edge(Shown(f), kPinName[pin], Shown(p.nodes[(size_t)n]));
      if (!Exec(n)) return false;
    }
    return true;
  }
  void Fail(const PNode& n) {
    if (std::find(in.reported.begin(), in.reported.end(), n.src->id) == in.reported.end()) {
      in.reported.push_back(n.src->id);
      LogWarn("graph {} on {}: node {} ({}){}: {}", in.path, in.object, Shown(n), n.src->op, n.src->calls.empty() ? std::string() : " [호출 " + n.src->calls + "]", error);
    }
    stop = true;
  }
  void Hold(int node) {
    GraphRunner::HeldLine h;
    h.object = in.object;
    h.node = node;
    h.values = values.AsMap();
    for (int k = 0; k < p.outs; ++k)
      if (outs[k].res == resEpoch) h.results.emplace_back(k, outs[k].v);
    r.held_.push_back(std::move(h));
  }
  bool Exec(int index) {
    if (stop) return false;
    const PNode& n = p.nodes[(size_t)index];
    if (!n.src->error.empty()) return true; // shown red in the editor, skipped here
    if (tr && !n.src->hidden) { // GX-1: a breakpoint (or the next node after an F10 step) holds this line; the run's other lines go on
      if (index == skip) skip = -1;
      else if (step || tr->breakpoints.count(Shown(n))) {
        Hold(index);
        tr->stoppedCall = n.src->calls;
        tr->Stop(Shown(n));
        return true;
      }
      tr->Node(Shown(n), n.src->calls);
    }
    if (++steps > r.maxSteps) {
      error = std::format("more than {} nodes in one run (a loop that does not end?)", r.maxSteps);
      Fail(n);
      return false;
    }
    ++r.steps_;
    pureEpoch = ++r.epoch_;
    GValue v;
    switch (n.x) {
      case XKind::Branch:
        if (!EvalInput(n, 0, v)) { Fail(n); return false; }
        return Chain(index, v.Truthy() ? kTrue : kFalse);
      case XKind::For: {
        GValue a = GValue::Num(0), b;
        if ((n.hasFrom && !EvalInput(n, 0, a)) || !EvalInput(n, 1, b)) { Fail(n); return false; }
        const long long from = (long long)a.n, to = (long long)b.n;
        for (long long i = from; i < to; ++i) {
          const GValue iv = GValue::Num((double)i);
          SetResult(n, 0, iv);
          SetResult(n, 1, iv);
          if (tr) tr->Value(n.src->traceAs.empty() ? n.outName[1] : Shown(n) + ".index", iv.ToJson());
          if (!Chain(index, kBody)) return false;
        }
        return Chain(index, kThen);
      }
      case XKind::Set:
        if (n.setVar < 0) { error = "missing input \"var\""; Fail(n); return false; }
        if (!EvalInput(n, 1, v)) { Fail(n); return false; }
        in.vars[(size_t)n.setVar] = v; // the variable is named, not evaluated
        in.hasVar[(size_t)n.setVar] = 1;
        return Chain(index, kThen);
      case XKind::Log:
        if (!EvalInput(n, 0, v)) { Fail(n); return false; }
        LogInfo("graph {}: {}", in.object, v.ToText());
        return Chain(index, kThen);
      case XKind::Then: return Chain(index, kThen);
      case XKind::Wait: { // 4-6b: a latent node
        for (const GraphRunner::Pending& w : in.pending)
          if (w.node == index) return true; // already waiting there: like Unreal's Delay, a second start is ignored
        GraphRunner::Pending w;
        w.node = index;
        w.frame = r.frame_;
        if (n.wait == Wait::Time) {
          if (!EvalInput(n, 0, v)) { Fail(n); return false; }
          w.until = r.time_ + std::max(0.0, v.n);
        } else if (n.wait == Wait::Event) {
          if (!EvalInput(n, 0, v)) { Fail(n); return false; }
          w.event = v.ToText();
          w.seen = GameTasks::Get().EventCount(w.event);
        } else if (n.wait == Wait::Until) w.condition = true;
        in.pending.push_back(std::move(w));
        return true; // this line stops here; the run's other lines go on
      }
      case XKind::Api: { // Game.Spawn, Audio.Play ...: exec nodes
        GValue res;
        if (!RunApi(n, res)) { Fail(n); return false; }
        SetResult(n, 0, res);
        SetResult(n, 1, res);
        if (tr) tr->Value(n.src->id, res.ToJson());
        return Chain(index, kThen);
      }
      case XKind::Lib: {
        GValue res;
        if (!RunLibrary(n, &res)) { Fail(n); return false; }
        SetResult(n, 0, res);
        SetResult(n, 1, res);
        if (tr) tr->Value(n.src->id, res.ToJson());
        return Chain(index, kThen);
      }
      case XKind::Unknown: error = "unknown op"; Fail(n); return false;
    }
    return false;
  }
};

namespace {
// GX-P: the graph as the runner reads it (once per file): what each node does, its inputs lowered, where its exec pins
// lead, and a number for every name an expression reads.
std::shared_ptr<const GraphRunner::Prog> Translate(const std::shared_ptr<Graph>& g, const std::vector<GraphNodeDesc>& lib) {
  auto prog = std::make_shared<GraphRunner::Prog>();
  GraphRunner::Prog& p = *prog;
  p.graph = g->functions.empty() ? g : g->Expanded(); // calls run as copies of their function
  const Graph& gr = *p.graph;
  std::map<std::string, int> index;
  for (size_t i = 0; i < gr.nodes.size(); ++i) index.emplace(gr.nodes[i].id, (int)i); // the first of a duplicate id (Graph::Find)
  // variables: declared ones and the ones a Set names
  std::vector<std::string> vars;
  for (const GraphVarDecl& v : gr.vars) vars.push_back(v.name);
  for (const GraphNode& n : gr.nodes)
    if (n.op == "Set")
      if (const GraphNodeIn* i = n.Input("var")) vars.push_back(i->text);
  std::sort(vars.begin(), vars.end());
  vars.erase(std::unique(vars.begin(), vars.end()), vars.end());
  p.varNames = vars;
  auto varOf = [&](const std::string& name) {
    auto it = std::lower_bound(vars.begin(), vars.end(), name);
    return it != vars.end() && *it == name ? (int)(it - vars.begin()) : -1;
  };
  p.nodes.resize(gr.nodes.size());
  // what each node is, and its outputs
  for (size_t i = 0; i < gr.nodes.size(); ++i) {
    const GraphNode& n = gr.nodes[i];
    PNode& pn = p.nodes[i];
    pn.src = &n;
    const GraphApiInfo* api = FindGraphApi(n.op);
    pn.api = api;
    pn.op = FindGraphOp(n.op);
    pn.lib = FindGraphNode(lib, n.op);
    // executing (the old runner's order of tests)
    if (n.op == "Branch") pn.x = XKind::Branch;
    else if (n.op == "For") pn.x = XKind::For;
    else if (n.op == "Set") pn.x = XKind::Set;
    else if (n.op == "Log") pn.x = XKind::Log;
    else if (IsGraphValueOp(n.op) || IsGraphEventOp(n.op) || n.op == "Fn.Pass") pn.x = XKind::Then;
    else if (api && api->request.rfind("wait.", 0) == 0) {
      pn.x = XKind::Wait;
      pn.wait = api->request == "wait.time" ? Wait::Time : api->request == "wait.event" ? Wait::Event : api->request == "wait.until" ? Wait::Until : Wait::Other;
    } else if (api) pn.x = XKind::Api;
    else pn.x = pn.lib ? XKind::Lib : XKind::Unknown;
    // reading its value
    if (n.op == "Expr") pn.v = VKind::Expr;
    else if (api && api->pure) pn.v = VKind::Api;
    else if (pn.op) pn.v = VKind::Op;
    else if (!IsBuiltinGraphOp(n.op) && pn.lib && (pn.lib->kind == GraphNodeDesc::Kind::Pure || pn.lib->kind == GraphNodeDesc::Kind::Get)) pn.v = VKind::Lib;
    // the inputs it reads, in order
    auto add = [&](const std::string& pin) {
      PIn in;
      in.pin = &pin;
      in.full = (n.traceAs.empty() ? n.id : n.traceAs) + "." + pin;
      if (const GraphNodeIn* x = n.Input(pin)) in.root = -1, in.root = x->expr.Ok() ? 0 : -1; // lowered below
      pn.in.push_back(std::move(in));
    };
    static const std::string kCond = "cond", kFrom = "from", kTo = "to", kVar = "var", kValue = "value", kText = "text", kSeconds = "seconds",
                             kName = "name", kCondition = "condition";
    if (pn.v == VKind::Expr)
      for (const GraphNodeIn& x : n.in) add(x.pin);
    else if (pn.v == VKind::Op)
      for (const std::string& pin : pn.op->in) add(pin);
    else if (pn.x == XKind::Api || pn.v == VKind::Api)
      for (const auto& [pin, def] : api->in) add(pin);
    else if (pn.x == XKind::Lib || pn.v == VKind::Lib) {
      for (const GraphPin& pin : pn.lib->inputs)
        if (pin.type != "exec") add(pin.name);
    } else if (pn.x == XKind::Branch) add(kCond);
    else if (pn.x == XKind::For) { add(kFrom); add(kTo); pn.hasFrom = n.Input("from") != nullptr; }
    else if (pn.x == XKind::Set) {
      add(kVar);
      add(kValue);
      if (const GraphNodeIn* x = n.Input("var")) pn.setVar = varOf(x->text);
    } else if (pn.x == XKind::Log) add(kText);
    else if (pn.x == XKind::Wait) {
      if (pn.wait == Wait::Time) add(kSeconds);
      else if (pn.wait == Wait::Event) add(kName);
      else if (pn.wait == Wait::Until) add(kCondition);
    }
    // outputs
    pn.outName.push_back(n.id);
    if (pn.v == VKind::Expr)
      for (const GraphNodeIn& x : n.in) pn.outName.push_back(n.id + "." + x.pin);
    else if (pn.x == XKind::For) pn.outName.push_back(n.id + ".index");
    else if (pn.x == XKind::Api || pn.v == VKind::Api || pn.v == VKind::Op) pn.outName.push_back(n.id + ".out");
    else if (pn.x == XKind::Lib || pn.v == VKind::Lib) pn.outName.push_back(n.id + ".result");
    pn.outBase = p.outs;
    p.outs += (int)pn.outName.size();
    for (size_t k = 0; k < pn.outName.size(); ++k) pn.traceOrder.push_back((int)k);
    std::sort(pn.traceOrder.begin(), pn.traceOrder.end(), [&](int a, int b) { return pn.outName[(size_t)a] < pn.outName[(size_t)b]; });
    // a library node's reflected parts
    if (pn.lib) {
      pn.type = Registry::Instance().Find(pn.lib->component);
      pn.world = !pn.type || pn.type->name == "Spline";
      if (pn.type && (pn.lib->kind == GraphNodeDesc::Kind::Call || pn.lib->kind == GraphNodeDesc::Kind::Pure)) {
        pn.fn = pn.type->FindFunction(pn.lib->member);
        if (pn.fn && pn.fn->call) {
          pn.typed = !pn.fn->ret || NumType(pn.fn->ret->type) || pn.fn->ret->type == FieldType::Bool;
          for (const ValueType* t : pn.fn->params) pn.typed = pn.typed && (NumType(t->type) || t->type == FieldType::String);
        }
      }
      if (pn.type && pn.lib->kind == GraphNodeDesc::Kind::Get && pn.lib->member.find_first_of(".[") == std::string::npos) pn.field = pn.type->FindField(pn.lib->member);
    }
    if (pn.x == XKind::Then && IsGraphEventOp(n.op) && n.error.empty()) p.events[n.op].push_back((int)i);
  }
  // exec pins: where each leads (Graph::Next, once)
  for (size_t i = 0; i < gr.nodes.size(); ++i)
    for (int pin = 0; pin < kPins; ++pin)
      for (const GraphNode* to : gr.Next(gr.nodes[i], kPinName[pin])) p.nodes[i].next[pin].push_back((int)(to - gr.nodes.data()));
  // names: a number each, with what it can be (looked up in the old runner's order when it runs)
  std::map<std::string, int> slotIndex;
  auto slotOf = [&](const std::string& name) -> int {
    if (auto it = slotIndex.find(name); it != slotIndex.end()) return it->second;
    Slot s;
    s.name = name;
    s.fixed = name == "dt" ? 1 : name == "time" ? 2 : name == "frame" ? 3 : 0;
    s.var = varOf(name);
    s.self = name == "self";
    const size_t dot = name.find('.');
    const std::string id = dot == std::string::npos ? name : name.substr(0, dot);
    if (auto it = index.find(id); it != index.end() && gr.nodes[(size_t)it->second].error.empty()) {
      s.node = it->second;
      const PNode& pn = p.nodes[(size_t)it->second];
      for (size_t k = 0; k < pn.outName.size(); ++k)
        if (pn.outName[k] == name) s.key = (int)k;
    }
    p.slots.push_back(std::move(s));
    return slotIndex[name] = (int)p.slots.size() - 1;
  };
  for (size_t i = 0; i < gr.nodes.size(); ++i) {
    const GraphNode& n = gr.nodes[i];
    for (PIn& in : p.nodes[i].in)
      if (in.root == 0)
        if (const GraphNodeIn* x = n.Input(*in.pin)) in.root = x->expr.Lower(p.code, slotOf);
  }
  auto ev = [&](const char* op) {
    auto it = p.events.find(op);
    return it == p.events.end() ? std::vector<int>{} : it->second;
  };
  p.evStart = ev("Event.Start");
  p.evUpdate = ev("Event.Update");
  p.evFixed = ev("Event.FixedUpdate");
  return prog;
}
} // namespace

const GraphRunner::Cached& GraphRunner::LoadGraph(const std::string& path) {
  if (auto it = cache_.find(path); it != cache_.end()) return it->second;
  std::string text;
  if (load) text = load(path);
  else if (assets_) {
    const AssetRecord* rec = assets_->ByPath(path);
    if (!rec)
      for (const AssetRecord* a : assets_->All()) {
        const size_t slash = a->path.find_last_of('/');
        if ((slash == std::string::npos ? a->path : a->path.substr(slash + 1)) == path) { rec = a; break; }
      }
    if (rec) ReadTextU8(assets_->Root() + "/" + rec->path, text);
    else ReadTextU8(assets_->Root() + "/" + path, text); // saved a moment ago, not scanned yet
  }
  Cached c;
  if (text.empty()) LogWarn("graph \"{}\" not found", path);
  else {
    c.graph = Graph::Parse(text);
    for (const std::string& p : c.graph->problems) LogWarn("graph {}: {}", path, p);
    static const std::vector<GraphNodeDesc> lib = BuildGraphNodeLibrary(); // reflection is registered before play
    c.prog = Translate(c.graph, lib);
  }
  return cache_[path] = std::move(c);
}

void GraphRunner::Begin(Scene& scene, CommandBus&, const AssetDatabase* assets) {
  const auto keepLoad = load;
  End();
  load = keepLoad;
  assets_ = assets;
  active_ = true;
  time_ = 0;
  frame_ = 0;
  changed_ = {};
  changed_.name = "call";
  changed_.source = "script";
  if (trace) trace->Clear();
  Sync(scene);
}

void GraphRunner::Sync(Scene& scene) {
  for (Inst& i : insts_) i.seen = false;
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
    const Component* c = o->Find("GraphBehaviour");
    if (!c) continue;
    const GraphBehaviour& gb = *static_cast<const GraphBehaviour*>(c->data);
    auto it = std::find_if(insts_.begin(), insts_.end(), [&](const Inst& i) { return i.object == o->id; });
    if (it == insts_.end() || it->path != gb.graph) {
      Inst n;
      n.object = o->id;
      n.handle = scene.HandleOf(o->id);
      n.path = gb.graph;
      if (!gb.graph.empty()) {
        const Cached& g = LoadGraph(gb.graph);
        n.graph = g.graph;
        n.prog = g.prog;
      }
      if (n.prog) {
        n.vars.assign(n.prog->varNames.size(), GValue());
        n.hasVar.assign(n.prog->varNames.size(), 0);
        for (const GraphVarDecl& v : n.graph->vars) {
          auto vi = std::lower_bound(n.prog->varNames.begin(), n.prog->varNames.end(), v.name) - n.prog->varNames.begin();
          n.vars[(size_t)vi] = GValue::FromJson(v.defaultJson);
          n.hasVar[(size_t)vi] = 1;
        }
      }
      if (it == insts_.end()) {
        insts_.push_back(std::move(n));
        it = insts_.end() - 1;
      } else *it = std::move(n);
    }
    it->seen = true;
    it->enabled = gb.enabled;
    if (!gb.enabled) it->pending.clear(); // 4-6b: a disabled graph's waits end
  }
  std::erase_if(insts_, [](const Inst& i) { return !i.seen; });
}

void GraphRunner::Run(Scene& scene, CommandBus& bus, Inst& in, const std::vector<int>& events, const GraphVals& values) {
  if (!in.graph || !in.enabled || events.empty()) return;
  GraphExec ex(*this, scene, bus, in, values);
  for (int n : events) {
    ++runs_;
    ex.steps = 0;
    ex.stop = false;
    ex.ClearResults();
    if (ex.tr) ex.tr->Node(in.prog->nodes[(size_t)n].src->id); // GX-1: the event starts the path
    ex.Chain(n, kThen);
  }
}

void GraphRunner::Frame(Scene& scene, CommandBus& bus, double dt) {
  if (!active_) return;
  Sync(scene);
  ++frame_;
  time_ += dt;
  GraphTrace* watch = Watching();
  if (watch) watch->BeginFrame(frame_, time_);
  GraphVals vals;
  vals.dt = dt;
  vals.time = time_;
  vals.frame = frame_;
  vals.hasDt = vals.hasTime = vals.hasFrame = true;
  for (size_t i = 0; i < insts_.size(); ++i) { // an event may destroy objects: index, not iterator
    Inst& in = insts_[i];
    if (!in.enabled || !in.graph) continue;
    if (!in.started) {
      in.started = true;
      const std::shared_ptr<const Prog> keep = in.prog; // a run may replace the instance
      Run(scene, bus, in, keep->evStart, vals);
    }
    if (i < insts_.size()) {
      const std::shared_ptr<const Prog> keep = insts_[i].prog;
      if (keep) Run(scene, bus, insts_[i], keep->evUpdate, vals);
    }
  }
  for (size_t i = 0; i < insts_.size(); ++i) Resume(scene, bus, i); // 4-6b: after Update, like C# and Lua
  if (watch) watch->EndFrame(VarsJson(watch->object));
}

GraphTrace* GraphRunner::Watching() const { return trace && !trace->object.empty() ? trace : nullptr; }

void GraphRunner::RunHeld(Scene& scene, CommandBus& bus, const HeldLine& line, bool step) {
  auto it = std::find_if(insts_.begin(), insts_.end(), [&](const Inst& i) { return i.object == line.object; });
  if (it == insts_.end() || !it->graph || !it->enabled) return; // the object went, or its graph was switched off
  if (line.node < 0 || line.node >= (int)it->prog->nodes.size()) return;
  ++runs_;
  GraphVals vals;
  vals.map = &line.values;
  GraphExec ex(*this, scene, bus, *it, vals);
  for (const auto& [k, v] : line.results)
    if (k < it->prog->outs) {
      ex.outs[k].v = v;
      ex.outs[k].res = ex.resEpoch;
    }
  ex.skip = line.node;
  ex.step = step;
  ex.Exec(line.node);
}

bool GraphRunner::StepNode(Scene& scene, CommandBus& bus) {
  if (held_.empty()) return false;
  const HeldLine line = held_.front();
  held_.erase(held_.begin());
  RunHeld(scene, bus, line, true);
  return true;
}

void GraphRunner::Continue(Scene& scene, CommandBus& bus) {
  std::vector<HeldLine> lines;
  lines.swap(held_);
  for (const HeldLine& l : lines) RunHeld(scene, bus, l, false);
}

void GraphRunner::Resume(Scene& scene, CommandBus& bus, size_t index) {
  Inst& in = insts_[index];
  if (in.pending.empty() || !in.enabled || !in.graph) return;
  GraphVals vals;
  vals.time = time_;
  vals.frame = frame_;
  vals.hasTime = vals.hasFrame = true;
  std::vector<Pending> due;
  const std::shared_ptr<const Prog> prog = in.prog;
  for (size_t k = 0; k < in.pending.size();) {
    const Pending& p = in.pending[k];
    bool ready = false;
    if (p.frame < frame_) {
      if (p.until >= 0) ready = time_ >= p.until;
      else if (!p.event.empty()) ready = GameTasks::Get().EventCount(p.event) > p.seen;
      else if (p.condition) {
        GraphExec ex(*this, scene, bus, in, vals);
        GValue v;
        const PNode& n = prog->nodes[(size_t)p.node];
        if (!ex.EvalInput(n, 0, v)) {
          ex.Fail(n);
          in.pending.erase(in.pending.begin() + (ptrdiff_t)k);
          continue;
        }
        ready = v.Truthy();
      } else ready = true;
    }
    if (ready) {
      due.push_back(p);
      in.pending.erase(in.pending.begin() + (ptrdiff_t)k);
    } else ++k;
  }
  for (const Pending& p : due) {
    if (index >= insts_.size() || insts_[index].object != in.object) return; // a run destroyed objects
    Inst& cur = insts_[index];
    if (cur.prog != prog) continue;
    ++runs_;
    GraphExec ex(*this, scene, bus, cur, vals);
    ex.Chain(p.node, kThen);
  }
}

size_t GraphRunner::Waiting() const {
  size_t n = 0;
  for (const Inst& i : insts_) n += i.pending.size();
  return n;
}

void GraphRunner::FixedStep(Scene& scene, CommandBus& bus, double step) {
  if (!active_) return;
  GraphVals vals;
  vals.dt = step;
  vals.time = time_;
  vals.frame = frame_;
  vals.hasDt = vals.hasTime = vals.hasFrame = true;
  for (size_t i = 0; i < insts_.size(); ++i)
    if (insts_[i].started && insts_[i].prog) {
      const std::shared_ptr<const Prog> keep = insts_[i].prog;
      Run(scene, bus, insts_[i], keep->evFixed, vals);
    }
}

void GraphRunner::SendEvent(Scene& scene, CommandBus& bus, const std::string& object, const std::string& method, const std::string& json) {
  if (!active_) return;
  std::map<std::string, GValue> map;
  if (yyjson_doc* d = yyjson_read(json.data(), json.size(), 0)) {
    yyjson_val* r = yyjson_doc_get_root(d);
    size_t i, n;
    yyjson_val *k, *v;
    if (yyjson_is_obj(r))
      yyjson_obj_foreach(r, i, n, k, v) {
        char* w = yyjson_val_write(v, 0, nullptr);
        if (w) {
          map[yyjson_get_str(k)] = GValue::FromJson(w);
          std::free(w);
        }
      }
    yyjson_doc_free(d);
  }
  map["time"] = GValue::Num(time_);
  GraphVals vals;
  vals.map = &map;
  const std::string op = "Event." + method;
  for (size_t i = 0; i < insts_.size(); ++i)
    if (insts_[i].object == object && insts_[i].started && insts_[i].prog) {
      const std::shared_ptr<const Prog> keep = insts_[i].prog;
      auto it = keep->events.find(op);
      if (it != keep->events.end()) Run(scene, bus, insts_[i], it->second, vals);
    }
}

void GraphRunner::End() {
  insts_.clear();
  held_.clear();
  cache_.clear();
  active_ = false;
}

std::string GraphRunner::VarsJson(const std::string& object) const {
  for (const Inst& i : insts_) {
    if (i.object != object) continue;
    std::string o = "{";
    if (i.prog)
      for (size_t k = 0; k < i.prog->varNames.size(); ++k)
        if (i.hasVar[k] && i.prog->varNames[k].find("__") == std::string::npos) o += std::format("{}\"{}\":{}", o.size() > 1 ? "," : "", i.prog->varNames[k], i.vars[k].ToJson());
    return o + "}";
  }
  return "{}";
}

} // namespace bdg

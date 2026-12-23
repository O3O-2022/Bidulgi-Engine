// GX-P: the graph runner as it was before GX-P (a tree walk over names), kept only as the reference the new runner is
// compared with (GraphPerfTests.cpp). Not built into the engine.
#include "Tasks/GameTasks.h"
#include "GraphRunnerOld.h"
#include "Assets/AssetDatabase.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphTrace.h"
#include "Scene/GraphLibrary.h"
#include "Scene/Scene.h"
#include "Scripting/ScriptApi.h"
#include <algorithm>
#include <cstdlib>
#include <format>
#include <yyjson.h>

namespace bdg {

// One run of one event: the state a run needs, and the name lookup the expressions use.
struct GraphExecOld : GraphEnv {
  GraphRunnerOld& r;
  Scene& scene;
  CommandBus& bus;
  GraphRunnerOld::Inst& in;
  const std::map<std::string, GValue>& values; // event values: dt, time, other, ...
  std::vector<GraphNodeDesc> lib;
  std::map<std::string, GValue> results; // outputs of executed nodes ("id", "id.result", "loop.index")
  std::map<std::string, GValue> pure;    // value nodes computed for the executing node (cleared per node)
  std::string error;
  int steps = 0, depth = 0;
  bool stop = false;
  GraphTrace* tr = nullptr;        // GX-1: set only for the watched object
  const GraphNode* skip = nullptr; // a held line goes on from here (its breakpoint is not hit again)
  bool step = false;               // F10: stop at every node after the first

  GraphExecOld(GraphRunnerOld& rr, Scene& s, CommandBus& b, GraphRunnerOld::Inst& i, const std::map<std::string, GValue>& v)
      : r(rr), scene(s), bus(b), in(i), values(v), lib(BuildGraphNodeLibrary()) {
    if (GraphTrace* t = r.Watching(); t && t->object == in.object) tr = t;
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

  bool EvalInput(const GraphNode& n, const std::string& pin, GValue& out) {
    const GraphNodeIn* i = n.Input(pin);
    if (!i) { error = "missing input \"" + pin + "\""; return false; }
    std::string err;
    if (!i->expr.Eval(*this, out, &err)) { error = std::format("input {}: {}", pin, err); return false; }
    if (tr) tr->Value(n.id + "." + pin, out.ToJson());
    return true;
  }

  // a library node: arguments in the order of its pins, then RunGraphNode (a Call / Set goes through the command bus)
  bool RunLibrary(const GraphNode& n, const GraphNodeDesc& d, GValue* result) {
    std::string target = in.object;
    std::vector<std::string> args;
    for (const GraphPin& p : d.inputs) {
      if (p.type == "exec") continue;
      GValue v;
      if (p.type == "object") {
        if (n.Input(p.name)) {
          if (!EvalInput(n, p.name, v)) return false;
          target = Resolve(v.ToText());
        }
        continue;
      }
      if (!EvalInput(n, p.name, v)) return false;
      args.push_back(v.ToJson());
    }
    std::string json, err;
    if (!RunGraphNode(bus, scene, d, target, args, &json, &err)) { error = err; return false; }
    if (result) *result = json.empty() ? GValue::Num(0) : GValue::FromJson(json);
    return true;
  }

  // an easy-API node: the inputs become the request's keys; the answer becomes the output
  bool RunApi(const GraphNode& n, const GraphApiInfo& a, GValue& out) {
    std::string req = "{\"op\":\"" + a.request + "\"";
    for (const auto& [pin, def] : a.in) {
      (void)def;
      GValue v;
      if (!EvalInput(n, pin, v)) return false;
      req += ",\"" + pin + "\":" + v.ToJson();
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

  // value of a node by name ("id" or "id.pin"); false = not a node
  bool NodeValue(const std::string& name, GValue& out) {
    if (auto it = results.find(name); it != results.end()) { out = it->second; return true; }
    if (auto it = pure.find(name); it != pure.end()) { out = it->second; return true; }
    const size_t dot = name.find('.');
    const std::string id = dot == std::string::npos ? name : name.substr(0, dot);
    const GraphNode* n = in.graph->Find(id);
    if (!n || !n->error.empty()) return false;
    if (n->op == "Expr") {
      if (n->in.empty()) return false;
      if (++depth > 64) { error = "values that read each other in a circle (" + id + ")"; --depth; return false; }
      bool ok = true;
      for (const GraphNodeIn& i : n->in) {
        GValue v;
        std::string err;
        if (!i.expr.Eval(*this, v, &err)) { error = std::format("{}.{}: {}", id, i.pin, err); ok = false; break; }
        pure[id + "." + i.pin] = v;
        if (&i == &n->in.front()) pure[id] = v;
      }
      --depth;
      if (!ok) return false;
    } else if (const GraphApiInfo* api = FindGraphApi(n->op); api && api->pure) { // Input.Pressed, Physics.Raycast ...
      GValue v;
      if (++depth > 64) { error = "values that read each other in a circle (" + id + ")"; --depth; return false; }
      const bool ok = RunApi(*n, *api, v);
      --depth;
      if (!ok) return false;
      pure[id] = pure[id + ".out"] = v;
    } else if (const GraphOpInfo* op = FindGraphOp(n->op)) { // an operator node: its inputs, then the operation
      if (++depth > 64) { error = "values that read each other in a circle (" + id + ")"; --depth; return false; }
      std::vector<GValue> args;
      bool ok = true;
      for (const std::string& pin : op->in) {
        GValue v;
        if (!EvalInput(*n, pin, v)) { ok = false; break; }
        args.push_back(std::move(v));
      }
      GValue v;
      std::string err;
      if (ok && !ApplyGraphOp(op->op, args, v, &err)) { error = std::format("{}: {}", id, err); ok = false; }
      --depth;
      if (!ok) return false;
      pure[id] = pure[id + ".out"] = v;
    } else if (!IsBuiltinGraphOp(n->op)) {
      const GraphNodeDesc* d = FindGraphNode(lib, n->op);
      if (!d || (d->kind != GraphNodeDesc::Kind::Pure && d->kind != GraphNodeDesc::Kind::Get)) return false; // an exec node: its result exists after it ran
      if (++depth > 64) { error = "values that read each other in a circle (" + id + ")"; --depth; return false; }
      GValue v;
      const bool ok = RunLibrary(*n, *d, &v);
      --depth;
      if (!ok) return false;
      pure[id] = v;
      pure[id + ".result"] = v;
    } else return false;
    if (tr)
      for (const auto& [k, v] : pure)
        if (k == id || k.rfind(id + ".", 0) == 0) tr->Value(k, v.ToJson());
    auto it = pure.find(name);
    if (it == pure.end()) return false;
    out = it->second;
    return true;
  }

  bool Lookup(const std::string& name, GValue& out) override {
    if (auto it = values.find(name); it != values.end()) { out = it->second; return true; }
    if (auto it = in.vars.find(name); it != in.vars.end()) { out = it->second; return true; }
    if (name == "self") { out = GValue::Str(in.object); return true; }
    return NodeValue(name, out);
  }

  // ---- execution ----
  bool Chain(const GraphNode& from, const std::string& pin) {
    for (const GraphNode* n : in.graph->Next(from, pin)) {
      if (tr) tr->Edge(from.id, pin, n->id);
      if (!Exec(*n)) return false;
    }
    return true;
  }
  void Fail(const GraphNode& n) {
    if (std::find(in.reported.begin(), in.reported.end(), n.id) == in.reported.end()) {
      in.reported.push_back(n.id);
      LogWarn("graph {} on {}: node {} ({}): {}", in.path, in.object, n.id, n.op, error);
    }
    stop = true;
  }
  bool Exec(const GraphNode& n) {
    if (stop) return false;
    if (!n.error.empty()) return true; // shown red in the editor, skipped here
    if (tr) { // GX-1: a breakpoint (or the next node after an F10 step) holds this line; the run's other lines go on
      if (&n == skip) skip = nullptr;
      else if (step || tr->breakpoints.count(n.id)) {
        r.held_.push_back({in.object, n.id, values, results});
        tr->Stop(n.id);
        return true;
      }
      tr->Node(n.id);
    }
    if (++steps > r.maxSteps) {
      error = std::format("more than {} nodes in one run (a loop that does not end?)", r.maxSteps);
      Fail(n);
      return false;
    }
    ++r.steps_;
    pure.clear();
    GValue v;
    if (n.op == "Branch") {
      if (!EvalInput(n, "cond", v)) { Fail(n); return false; }
      return Chain(n, v.Truthy() ? "true" : "false");
    }
    if (n.op == "For") {
      GValue a = GValue::Num(0), b;
      if ((n.Input("from") && !EvalInput(n, "from", a)) || !EvalInput(n, "to", b)) { Fail(n); return false; }
      const long long from = (long long)a.n, to = (long long)b.n;
      for (long long i = from; i < to; ++i) {
        results[n.id] = results[n.id + ".index"] = GValue::Num((double)i);
        if (tr) tr->Value(n.id + ".index", results[n.id].ToJson());
        if (!Chain(n, "body")) return false;
      }
      return Chain(n, "then");
    }
    if (n.op == "Set") {
      const GraphNodeIn* name = n.Input("var");
      if (!name) { error = "missing input \"var\""; Fail(n); return false; }
      if (!EvalInput(n, "value", v)) { Fail(n); return false; }
      in.vars[name->text] = v; // the variable is named, not evaluated
      return Chain(n, "then");
    }
    if (n.op == "Log") {
      if (!EvalInput(n, "text", v)) { Fail(n); return false; }
      LogInfo("graph {}: {}", in.object, v.ToText());
      return Chain(n, "then");
    }
    if (IsGraphValueOp(n.op) || IsGraphEventOp(n.op)) return Chain(n, "then");
    if (const GraphApiInfo* api = FindGraphApi(n.op); api && api->request.rfind("wait.", 0) == 0) { // 4-6b: a latent node
      for (const GraphRunnerOld::Pending& p : in.pending)
        if (p.node == n.id) return true; // already waiting there: like Unreal's Delay, a second start is ignored
      GraphRunnerOld::Pending p;
      p.node = n.id;
      p.frame = r.frame_;
      if (api->request == "wait.time") {
        if (!EvalInput(n, "seconds", v)) { Fail(n); return false; }
        p.until = r.time_ + std::max(0.0, v.n);
      } else if (api->request == "wait.event") {
        if (!EvalInput(n, "name", v)) { Fail(n); return false; }
        p.event = v.ToText();
        p.seen = GameTasks::Get().EventCount(p.event);
      } else if (api->request == "wait.until") p.condition = true;
      in.pending.push_back(std::move(p));
      return true; // this line stops here; the run's other lines go on
    }
    if (const GraphApiInfo* api = FindGraphApi(n.op)) { // Game.Spawn, Audio.Play ...: exec nodes
      GValue res;
      if (!RunApi(n, *api, res)) { Fail(n); return false; }
      results[n.id] = results[n.id + ".out"] = res;
      if (tr) tr->Value(n.id, res.ToJson());
      return Chain(n, "then");
    } // a value node on the exec line: nothing to run
    const GraphNodeDesc* d = FindGraphNode(lib, n.op);
    if (!d) { error = "unknown op"; Fail(n); return false; }
    GValue res;
    if (!RunLibrary(n, *d, &res)) { Fail(n); return false; }
    results[n.id] = res;
    results[n.id + ".result"] = res;
    if (tr) tr->Value(n.id, res.ToJson());
    return Chain(n, "then");
  }
};

std::shared_ptr<Graph> GraphRunnerOld::LoadGraph(const std::string& path) {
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
  std::shared_ptr<Graph> g;
  if (text.empty()) LogWarn("graph \"{}\" not found", path);
  else {
    g = Graph::Parse(text);
    for (const std::string& p : g->problems) LogWarn("graph {}: {}", path, p);
  }
  cache_[path] = g;
  return g;
}

void GraphRunnerOld::Begin(Scene& scene, CommandBus&, const AssetDatabase* assets) {
  const auto keepLoad = load;
  End();
  load = keepLoad;
  assets_ = assets;
  active_ = true;
  time_ = 0;
  frame_ = 0;
  if (trace) trace->Clear();
  Sync(scene);
}

void GraphRunnerOld::Sync(Scene& scene) {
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
      n.path = gb.graph;
      if (!gb.graph.empty()) n.graph = LoadGraph(gb.graph);
      if (n.graph)
        for (const GraphVarDecl& v : n.graph->vars) n.vars[v.name] = GValue::FromJson(v.defaultJson);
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

void GraphRunnerOld::Run(Scene& scene, CommandBus& bus, Inst& in, const std::string& eventOp, const std::map<std::string, GValue>& values) {
  if (!in.graph || !in.enabled) return;
  GraphExecOld ex(*this, scene, bus, in, values);
  for (const GraphNode& n : in.graph->nodes) {
    if (n.op != eventOp || !n.error.empty()) continue;
    ++runs_;
    ex.steps = 0;
    ex.stop = false;
    ex.results.clear();
    if (ex.tr) ex.tr->Node(n.id); // GX-1: the event starts the path
    ex.Chain(n, "then");
  }
}

void GraphRunnerOld::Frame(Scene& scene, CommandBus& bus, double dt) {
  if (!active_) return;
  Sync(scene);
  ++frame_;
  time_ += dt;
  GraphTrace* watch = Watching();
  if (watch) watch->BeginFrame(frame_, time_);
  const std::map<std::string, GValue> vals = {{"dt", GValue::Num(dt)}, {"time", GValue::Num(time_)}, {"frame", GValue::Num(frame_)}};
  for (size_t i = 0; i < insts_.size(); ++i) { // an event may destroy objects: index, not iterator
    Inst& in = insts_[i];
    if (!in.enabled || !in.graph) continue;
    if (!in.started) {
      in.started = true;
      Run(scene, bus, in, "Event.Start", vals);
    }
    if (i < insts_.size()) Run(scene, bus, insts_[i], "Event.Update", vals);
  }
  for (size_t i = 0; i < insts_.size(); ++i) Resume(scene, bus, i); // 4-6b: after Update, like C# and Lua
  if (watch) watch->EndFrame(VarsJson(watch->object));
}

GraphTrace* GraphRunnerOld::Watching() const { return trace && !trace->object.empty() ? trace : nullptr; }

void GraphRunnerOld::RunHeld(Scene& scene, CommandBus& bus, const HeldLine& line, bool step) {
  auto it = std::find_if(insts_.begin(), insts_.end(), [&](const Inst& i) { return i.object == line.object; });
  if (it == insts_.end() || !it->graph || !it->enabled) return; // the object went, or its graph was switched off
  const GraphNode* n = it->graph->Find(line.node);
  if (!n) return;
  ++runs_;
  GraphExecOld ex(*this, scene, bus, *it, line.values);
  ex.results = line.results;
  ex.skip = n;
  ex.step = step;
  ex.Exec(*n);
}

bool GraphRunnerOld::StepNode(Scene& scene, CommandBus& bus) {
  if (held_.empty()) return false;
  const HeldLine line = held_.front();
  held_.erase(held_.begin());
  RunHeld(scene, bus, line, true);
  return true;
}

void GraphRunnerOld::Continue(Scene& scene, CommandBus& bus) {
  std::vector<HeldLine> lines;
  lines.swap(held_);
  for (const HeldLine& l : lines) RunHeld(scene, bus, l, false);
}

void GraphRunnerOld::Resume(Scene& scene, CommandBus& bus, size_t index) {
  Inst& in = insts_[index];
  if (in.pending.empty() || !in.enabled || !in.graph) return;
  const std::map<std::string, GValue> vals = {{"time", GValue::Num(time_)}, {"frame", GValue::Num(frame_)}};
  std::vector<Pending> due;
  for (size_t k = 0; k < in.pending.size();) {
    const Pending& p = in.pending[k];
    bool ready = false;
    if (p.frame < frame_) {
      if (p.until >= 0) ready = time_ >= p.until;
      else if (!p.event.empty()) ready = GameTasks::Get().EventCount(p.event) > p.seen;
      else if (p.condition) {
        const GraphNode* n = in.graph->Find(p.node);
        GraphExecOld ex(*this, scene, bus, in, vals);
        GValue v;
        if (!n || !ex.EvalInput(*n, "condition", v)) {
          if (n) ex.Fail(*n);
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
    const GraphNode* n = cur.graph->Find(p.node);
    if (!n) continue;
    ++runs_;
    GraphExecOld ex(*this, scene, bus, cur, vals);
    ex.Chain(*n, "then");
  }
}

size_t GraphRunnerOld::Waiting() const {
  size_t n = 0;
  for (const Inst& i : insts_) n += i.pending.size();
  return n;
}

void GraphRunnerOld::FixedStep(Scene& scene, CommandBus& bus, double step) {
  if (!active_) return;
  const std::map<std::string, GValue> vals = {{"dt", GValue::Num(step)}, {"time", GValue::Num(time_)}, {"frame", GValue::Num(frame_)}};
  for (size_t i = 0; i < insts_.size(); ++i)
    if (insts_[i].started) Run(scene, bus, insts_[i], "Event.FixedUpdate", vals);
}

void GraphRunnerOld::SendEvent(Scene& scene, CommandBus& bus, const std::string& object, const std::string& method, const std::string& json) {
  if (!active_) return;
  std::map<std::string, GValue> vals;
  if (yyjson_doc* d = yyjson_read(json.data(), json.size(), 0)) {
    yyjson_val* r = yyjson_doc_get_root(d);
    size_t i, n;
    yyjson_val *k, *v;
    if (yyjson_is_obj(r))
      yyjson_obj_foreach(r, i, n, k, v) {
        char* w = yyjson_val_write(v, 0, nullptr);
        if (w) {
          vals[yyjson_get_str(k)] = GValue::FromJson(w);
          std::free(w);
        }
      }
    yyjson_doc_free(d);
  }
  vals["time"] = GValue::Num(time_);
  for (size_t i = 0; i < insts_.size(); ++i)
    if (insts_[i].object == object && insts_[i].started) Run(scene, bus, insts_[i], "Event." + method, vals);
}

void GraphRunnerOld::End() {
  insts_.clear();
  held_.clear();
  cache_.clear();
  active_ = false;
}

std::string GraphRunnerOld::VarsJson(const std::string& object) const {
  for (const Inst& i : insts_) {
    if (i.object != object) continue;
    std::string o = "{";
    for (const auto& [k, v] : i.vars) o += std::format("{}\"{}\":{}", o.size() > 1 ? "," : "", k, v.ToJson());
    return o + "}";
  }
  return "{}";
}

} // namespace bdg

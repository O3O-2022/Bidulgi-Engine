// Graph functions in the editor: the view of one function (only its nodes), creating and calling them, their inputs,
// outputs and locals, and making a function out of the picked nodes. The file format and how calls run are in
// Graph/Graph.h.
#include "Runtime/GraphEditor.h"
#include "Core/Log.h"
#include "Graph/Graph.h"
#include "Runtime/EditorModel.h"
#include "UI/UI.h"
#include <algorithm>
#include <cctype>
#include <format>

namespace bdg {
namespace {
using Edits = std::vector<std::pair<std::string, std::string>>;

bool NameOk(const std::string& s) {
  if (s.empty() || std::isdigit((unsigned char)s[0]) || s.find("__") != std::string::npos) return false;
  for (const char c : s)
    if (!std::isalnum((unsigned char)c) && c != '_' && (unsigned char)c < 0x80) return false;
  return true;
}
std::string FunctionsWith(const std::vector<GraphFunctionDecl>& list) {
  Graph tmp;
  tmp.functions = list;
  return tmp.FunctionsJson();
}
GraphNodeIn Value(const std::string& pin, const std::string& text) {
  GraphNodeIn in;
  in.pin = pin;
  in.text = text;
  std::string err;
  in.expr.Compile(text, &err);
  return in;
}
std::vector<GraphVarDecl>& Side(GraphFunctionDecl& f, int side) { return side == 0 ? f.in : side == 1 ? f.out : f.locals; }
} // namespace

void GraphEditor::EnterFunction(const std::string& name) {
  if (fn_ == name) return;
  views_[fn_] = {zoom, panX, panY};
  fn_ = name;
  selected_.clear();
  selectedVar_.clear();
  edit_ = {};
  if (const auto it = views_.find(name); it != views_.end()) zoom = it->second[0], panX = it->second[1], panY = it->second[2];
  else fitted_ = false;
  routesDirty_ = true;
}

std::string GraphEditor::CreateFunction(EditorModel& model, const std::string& wanted) {
  GraphDoc* d = Doc();
  if (!d || d->material || d->behavior) return {};
  std::string name = wanted.empty() ? "Func" : wanted;
  for (int i = 2; d->graph->FindFunction(name) || d->graph->Find(name); ++i) name = std::format("{}{}", wanted.empty() ? "Func" : wanted, i);
  if (!NameOk(name)) return {};
  std::vector<GraphFunctionDecl> list = d->graph->functions;
  list.push_back({name, {}, {}, {}});
  model.bus.BeginGroup("Graph: function " + name, "ui");
  ApplyEdits(model, "function " + name, {}, -1, {}, FunctionsWith(list));
  const std::string entry = NewId("entry");
  GraphNode e;
  e.id = entry;
  e.op = "Fn.Entry";
  e.fn = name;
  e.hasPos = true;
  ApplyEdits(model, "entry", {{e.id, Graph::NodeLine(e)}});
  GraphNode r;
  r.id = NewId("return");
  r.op = "Fn.Return";
  r.fn = name;
  r.after = entry;
  r.x = 420;
  r.hasPos = true;
  ApplyEdits(model, "return", {{r.id, Graph::NodeLine(r)}});
  model.bus.EndGroup();
  EnterFunction(name);
  return name;
}

size_t GraphEditor::CallsOf(const std::string& name) const {
  const GraphDoc* d = Doc();
  if (!d) return 0;
  return (size_t)std::count_if(d->graph->nodes.begin(), d->graph->nodes.end(), [&](const GraphNode& n) { return n.op == "Call." + name; });
}

bool GraphEditor::DeleteFunction(EditorModel& model, const std::string& name) {
  GraphDoc* d = Doc();
  if (!d || !d->graph->FindFunction(name) || CallsOf(name)) return false; // the calls would lose what they run
  std::vector<GraphFunctionDecl> list = d->graph->functions;
  std::erase_if(list, [&](const GraphFunctionDecl& f) { return f.name == name; });
  Edits edits;
  for (const GraphNode& n : d->graph->nodes)
    if (n.fn == name) edits.emplace_back(n.id, "");
  if (fn_ == name) EnterFunction({});
  model.bus.BeginGroup("Graph: delete function " + name, "ui");
  ApplyEdits(model, "delete function " + name, edits);
  ApplyEdits(model, "delete function " + name, {}, -1, {}, FunctionsWith(list));
  model.bus.EndGroup();
  return true;
}

bool GraphEditor::RenameFunction(EditorModel& model, const std::string& from, const std::string& to) {
  GraphDoc* d = Doc();
  if (!d || from == to || !NameOk(to) || d->graph->FindFunction(to) || !d->graph->FindFunction(from)) return false;
  std::vector<GraphFunctionDecl> list = d->graph->functions;
  for (GraphFunctionDecl& f : list)
    if (f.name == from) f.name = to;
  Edits edits;
  for (const GraphNode& n : d->graph->nodes) {
    if (!n.raw.empty() || (n.fn != from && n.op != "Call." + from)) continue;
    GraphNode c = n;
    if (c.fn == from) c.fn = to;
    if (c.op == "Call." + from) c.op = "Call." + to;
    edits.emplace_back(c.id, Graph::NodeLine(c));
  }
  model.bus.BeginGroup("Graph: rename function " + from, "ui");
  ApplyEdits(model, "rename function", {}, -1, {}, FunctionsWith(list));
  ApplyEdits(model, "rename function", edits);
  model.bus.EndGroup();
  if (fn_ == from) fn_ = to;
  return true;
}

// side: 0 inputs, 1 outputs, 2 locals
std::string GraphEditor::AddParam(EditorModel& model, const std::string& fn, int side) {
  GraphDoc* d = Doc();
  if (!d || !d->graph->FindFunction(fn)) return {};
  std::vector<GraphFunctionDecl> list = d->graph->functions;
  std::string name;
  for (GraphFunctionDecl& f : list) {
    if (f.name != fn) continue;
    auto taken = [&](const std::string& s) {
      for (const std::vector<GraphVarDecl>* v : {&f.in, &f.out, &f.locals})
        for (const GraphVarDecl& p : *v)
          if (p.name == s) return true;
      return d->graph->Find(s) != nullptr;
    };
    const std::string base = side == 0 ? "a" : side == 1 ? "result" : "temp";
    name = base;
    for (int i = 2; taken(name); ++i) name = std::format("{}{}", base, i);
    Side(f, side).push_back({name, "float", "0"});
  }
  ApplyEdits(model, "add " + name, {}, -1, {}, FunctionsWith(list));
  return name;
}

bool GraphEditor::SetParam(EditorModel& model, const std::string& fn, int side, const std::string& name, const std::string& newName, const std::string& type) {
  GraphDoc* d = Doc();
  const GraphFunctionDecl* old = d ? d->graph->FindFunction(fn) : nullptr;
  if (!old || (!newName.empty() && newName != name && !NameOk(newName))) return false;
  std::vector<GraphFunctionDecl> list = d->graph->functions;
  bool found = false;
  for (GraphFunctionDecl& f : list) {
    if (f.name != fn) continue;
    for (GraphVarDecl& p : Side(f, side)) {
      if (p.name != name) continue;
      found = true;
      if (!newName.empty()) p.name = newName;
      if (!type.empty() && type != p.type) p.type = type, p.defaultJson = type == "bool" ? "false" : type == "string" ? "\"\"" : type == "vec3" ? "[0,0,0]" : "0";
    }
  }
  if (!found) return false;
  Edits edits;
  if (!newName.empty() && newName != name) // everything that reads it follows
    for (const GraphNode& n : d->graph->nodes) {
      if (!n.raw.empty()) continue;
      GraphNode c = n;
      bool changed = false;
      for (GraphNodeIn& in : c.in) {
        std::string pin = in.pin, text = in.text;
        if (side != 1 && n.fn == fn) // inside: the name, or the entry's pin
          text = c.op == "Set" && pin == "var" ? (text == name ? newName : text) : RenameIdentifiers(text, {{name, newName}});
        for (const GraphNode& other : d->graph->nodes) {
          const bool entry = side == 0 && other.fn == fn && other.op == "Fn.Entry", call = side == 1 && other.op == "Call." + fn;
          if ((entry || call) && text == other.id + "." + name) text = other.id + "." + newName;
        }
        if (side == 0 && n.op == "Call." + fn && pin == name) pin = newName;
        if (side == 1 && n.fn == fn && n.op == "Fn.Return" && pin == name) pin = newName;
        if (pin != in.pin || text != in.text) in = Value(pin, text), changed = true;
      }
      if (changed) edits.emplace_back(c.id, Graph::NodeLine(c));
    }
  model.bus.BeginGroup("Graph: " + fn + " " + name, "ui");
  ApplyEdits(model, "parameter", {}, -1, {}, FunctionsWith(list));
  ApplyEdits(model, "parameter", edits);
  model.bus.EndGroup();
  return true;
}

bool GraphEditor::RemoveParam(EditorModel& model, const std::string& fn, int side, const std::string& name) {
  GraphDoc* d = Doc();
  if (!d || !d->graph->FindFunction(fn)) return false;
  std::vector<GraphFunctionDecl> list = d->graph->functions;
  for (GraphFunctionDecl& f : list)
    if (f.name == fn) std::erase_if(Side(f, side), [&](const GraphVarDecl& p) { return p.name == name; });
  Edits edits;
  for (const GraphNode& n : d->graph->nodes) { // a call's argument and a return's value of that name go with it
    if (!n.raw.empty() || !((side == 0 && n.op == "Call." + fn) || (side == 1 && n.fn == fn && n.op == "Fn.Return")) || !n.Input(name)) continue;
    GraphNode c = n;
    std::erase_if(c.in, [&](const GraphNodeIn& i) { return i.pin == name; });
    edits.emplace_back(c.id, Graph::NodeLine(c));
  }
  model.bus.BeginGroup("Graph: remove " + name, "ui");
  ApplyEdits(model, "parameter", edits);
  ApplyEdits(model, "parameter", {}, -1, {}, FunctionsWith(list));
  model.bus.EndGroup();
  return true;
}

bool GraphEditor::ConnectToReturn(EditorModel& model, const std::string& node, const std::string& pin) {
  GraphDoc* d = Doc();
  const GraphNode* n = d ? d->graph->Find(node) : nullptr;
  const GraphNode* r = n ? d->graph->ReturnOf(n->fn) : nullptr;
  if (!r || pin.empty()) return false;
  GraphNode c = *n;
  c.next.emplace_back(pin, r->id); // a Return may be reached from several ends: the lines are listed on each of them
  ApplyEdits(model, "return from " + node, {{node, Graph::NodeLine(c)}});
  return true;
}

// The picked nodes move into a new function and a call stands where they were. Values they read from outside become
// inputs, values read from outside become outputs. One exec line may come in and one may go out; otherwise it says why.
std::string GraphEditor::Collapse(EditorModel& model, std::string* why) {
  auto no = [&](const char* text) {
    if (why) *why = text;
    error_ = text;
    return std::string();
  };
  GraphDoc* d = Doc();
  if (!d || d->material || d->behavior) return no("이 문서에는 함수를 만들 수 없습니다");
  const Graph& g = *d->graph;
  std::set<std::string> in;
  for (const std::string& id : selected_)
    if (const GraphNode* n = g.Find(id); n && n->raw.empty() && n->fn == fn_ && n->op != "Note" && !IsGraphEventOp(n->op) && n->op != "Fn.Entry" && n->op != "Fn.Return") in.insert(id);
  if (in.empty()) return no("함수로 묶을 노드를 고르세요 (이벤트·시작·반환은 뺍니다)");
  auto base = [](const std::string& ref) { return ref.substr(0, ref.find('.')); };
  // exec lines across the border: (from node, pin) -> to
  struct Line { std::string from, pin, to; };
  std::vector<Line> into, outOf;
  std::set<std::string> fedInside;
  for (const GraphNode& n : g.nodes) {
    if (!n.raw.empty() || n.fn != fn_) continue;
    std::vector<Line> lines;
    if (!n.after.empty()) lines.push_back({base(n.after), n.after.find('.') == std::string::npos ? "then" : n.after.substr(n.after.find('.') + 1), n.id});
    for (const auto& [pin, to] : n.next) lines.push_back({n.id, pin, to});
    for (const Line& l : lines) {
      const bool a = in.count(l.from) > 0, b = in.count(l.to) > 0;
      if (!a && b) into.push_back(l);
      if (a && !b) outOf.push_back(l);
      if (a && b) fedInside.insert(l.to);
    }
  }
  std::set<std::string> starts, ends;
  for (const Line& l : into) starts.insert(l.to);
  for (const std::string& id : in)
    if (const GraphNode* n = g.Find(id); !IsGraphValueOp(n->op) && !fedInside.count(id)) starts.insert(id);
  if (starts.size() > 1) return no("실행 선이 두 곳 이상에서 시작합니다. 한 흐름만 고르세요");
  std::set<std::string> exits;
  for (const Line& l : outOf) exits.insert(l.from + "." + l.pin);
  if (exits.size() > 1) return no("밖으로 나가는 실행 선이 두 개 이상입니다. 한 흐름만 고르세요");
  std::string name = "Func";
  for (int i = 2; g.FindFunction(name) || g.Find(name); ++i) name = std::format("Func{}", i);
  const std::string entryId = NewId("entry"), returnId = NewId("return"), callId = NewId(name);
  GraphFunctionDecl decl;
  decl.name = name;
  std::map<std::string, std::string> inputs, outputs; // outside reference -> parameter; inside reference -> output
  auto pick = [&](std::vector<GraphVarDecl>& list, const std::string& ref, const std::string& type) {
    std::string s = ref;
    for (char& c : s)
      if (!std::isalnum((unsigned char)c) && (unsigned char)c < 0x80) c = '_';
    for (size_t p; (p = s.find("__")) != std::string::npos;) s.erase(p, 1);
    s = "p_" + s;
    list.push_back({s, type, type == "bool" ? "false" : type == "string" ? "\"\"" : type == "vec3" ? "[0,0,0]" : "0"});
    return s;
  };
  auto typeOf = [&](const std::string& ref) {
    const GraphNode* n = g.Find(base(ref));
    const std::string t = n ? PinType(*n, ref.find('.') == std::string::npos ? "out" : ref.substr(ref.find('.') + 1), false) : std::string("number");
    return std::string(t == "bool" ? "bool" : t == "text" ? "string" : t == "vector" ? "vec3" : "float");
  };
  Edits edits;
  GraphNode call;
  call.id = callId;
  call.op = "Call." + name;
  call.fn = fn_;
  float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f;
  for (const std::string& id : in) {
    const GraphNode* n = g.Find(id);
    x0 = std::min(x0, n->x), y0 = std::min(y0, n->y), x1 = std::max(x1, n->x);
    GraphNode c = *n;
    c.fn = name;
    for (GraphNodeIn& value : c.in) {
      if (c.op == "Set" && value.pin == "var") continue;
      std::vector<std::string> names;
      value.expr.Names(names);
      std::string text = value.text;
      for (const std::string& ref : names) {
        const GraphNode* src = g.Find(base(ref));
        if (!src || in.count(src->id)) continue; // a variable, dt, or a node that moves along
        if (!inputs.count(ref)) {
          inputs[ref] = pick(decl.in, ref, typeOf(ref));
          call.in.push_back(Value(inputs[ref], ref));
        }
        for (size_t p = text.find(ref); p != std::string::npos; p = text.find(ref, p + inputs[ref].size())) text.replace(p, ref.size(), inputs[ref]);
      }
      if (text != value.text) value = Value(value.pin, text);
    }
    if (starts.count(id)) c.after = entryId;
    else if (!c.after.empty() && !in.count(base(c.after))) c.after.clear();
    std::erase_if(c.next, [&](const auto& pn) { return !in.count(pn.second); });
    edits.emplace_back(c.id, Graph::NodeLine(c));
  }
  call.x = x0, call.y = y0, call.hasPos = true;
  if (!into.empty()) call.after = into.front().from + (into.front().pin == "then" ? "" : "." + into.front().pin);
  std::vector<std::pair<std::string, std::string>> returns; // Fn.Return's inputs
  for (const GraphNode& n : g.nodes) { // readers outside: their reference becomes the call's output
    if (!n.raw.empty() || in.count(n.id) || n.fn != fn_) continue;
    GraphNode c = n;
    bool changed = false;
    for (GraphNodeIn& value : c.in) {
      if (c.op == "Set" && value.pin == "var") continue;
      std::vector<std::string> names;
      value.expr.Names(names);
      std::string text = value.text;
      for (const std::string& ref : names) {
        if (!in.count(base(ref))) continue;
        if (!outputs.count(ref)) {
          outputs[ref] = pick(decl.out, ref, typeOf(ref));
          returns.emplace_back(outputs[ref], ref);
        }
        const std::string to = callId + "." + outputs[ref];
        for (size_t p = text.find(ref); p != std::string::npos; p = text.find(ref, p + to.size())) text.replace(p, ref.size(), to);
      }
      if (text != value.text) value = Value(value.pin, text), changed = true;
    }
    // exec: what came out of the group now comes out of the call
    if (!c.after.empty() && in.count(base(c.after))) c.after = callId, changed = true;
    for (auto& [pin, to] : c.next)
      if (in.count(to)) to = callId, changed = true;
    if (changed) edits.emplace_back(c.id, Graph::NodeLine(c));
  }
  for (const Line& l : outOf)
    if (const GraphNode* from = g.Find(l.from)) // a "next" of a moved node that led out: the target now follows the call
      for (const auto& [pin, to] : from->next)
        if (to == l.to) {
          auto done = std::find_if(edits.begin(), edits.end(), [&](const auto& e) { return e.first == to; });
          GraphNode target = done != edits.end() ? Graph::ParseNode(done->second) : *g.Find(to);
          target.after = callId;
          if (done != edits.end()) done->second = Graph::NodeLine(target);
          else edits.emplace_back(to, Graph::NodeLine(target));
        }
  GraphNode entry;
  entry.id = entryId;
  entry.op = "Fn.Entry";
  entry.fn = name;
  entry.x = x0 - 260, entry.y = y0, entry.hasPos = true;
  GraphNode ret;
  ret.id = returnId;
  ret.op = "Fn.Return";
  ret.fn = name;
  ret.x = x1 + 300, ret.y = y0, ret.hasPos = true;
  if (!exits.empty()) {
    const Line& l = outOf.front();
    ret.after = l.from + (l.pin == "then" ? "" : "." + l.pin);
  } else
    for (const std::string& id : in) // the end of the line inside
      if (const GraphNode* n = g.Find(id); !IsGraphValueOp(n->op) && n->next.empty() &&
                                           std::none_of(g.nodes.begin(), g.nodes.end(), [&](const GraphNode& m) { return in.count(m.id) && base(m.after) == id; }))
        ret.after = id;
  if (ret.after.empty() && into.empty()) ret.after = entryId;
  for (const auto& [pin, ref] : returns) ret.in.push_back(Value(pin, ref));
  std::vector<GraphFunctionDecl> list = g.functions;
  list.push_back(decl);
  edits.emplace_back(entry.id, Graph::NodeLine(entry));
  edits.emplace_back(ret.id, Graph::NodeLine(ret));
  edits.emplace_back(call.id, Graph::NodeLine(call));
  model.bus.BeginGroup("Graph: function " + name, "ui");
  ApplyEdits(model, "function " + name, {}, -1, {}, FunctionsWith(list));
  ApplyEdits(model, "function " + name, edits);
  model.bus.EndGroup();
  selected_ = {callId};
  return name;
}

} // namespace bdg

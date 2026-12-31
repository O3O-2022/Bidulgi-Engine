// The Graph workspace around the canvas: its own dock layout (canvas | Details over the bottom tabs), the Details
// panel of the picked node or variable, the variables of "내 그래프", and the toolbar's find / more menus.
#include "Runtime/GraphEditor.h"
#include "Graph/Graph.h"
#include "Graph/GraphTrace.h"
#include "Runtime/EditorModel.h"
#include "UI/Dock.h"
#include "UI/UI.h"
#include <algorithm>
#include <format>

namespace bdg {
namespace {
const char* const kVarTypes[] = {"float", "int", "bool", "string", "vec3"};
std::string VarDefault(const std::string& type) { return type == "bool" ? "false" : type == "string" ? "\"\"" : type == "vec3" ? "[0,0,0]" : "0"; }
} // namespace

namespace {
// Labels do not wrap by themselves: cut at spaces (inside a long word: at any character) to fit `width`.
std::string Wrapped(const UIContext& ui, const std::string& text, float size, float width) {
  std::string out, line;
  auto put = [&](const std::string& word, bool space) {
    const std::string next = line.empty() ? word : line + (space ? " " : "") + word;
    if (ui.Measure(size, next) <= width) { line = next; return; }
    if (!line.empty()) out += line + "\n";
    line.clear();
    for (size_t a = 0; a < word.size();) { // a word wider than the line: character by character
      size_t b = a + 1;
      while (b < word.size() && ((unsigned char)word[b] & 0xC0) == 0x80) ++b;
      const std::string one = word.substr(a, b - a);
      if (!line.empty() && ui.Measure(size, line + one) > width) out += line + "\n", line.clear();
      line += one;
      a = b;
    }
  };
  size_t a = 0;
  while (a <= text.size()) {
    size_t b = text.find(' ', a);
    if (b == std::string::npos) b = text.size();
    put(text.substr(a, b - a), true);
    a = b + 1;
  }
  return out + line;
}
} // namespace

int GraphEditor::DetailsClashes(const UIContext& ui) const {
  if (!details_ || details_->w <= 0) return 0;
  int count = 0;
  for (const auto& c : details_->children) {
    if (c->kind != WidgetKind::Label) continue;
    const float size = c->fontSize > 0 ? c->fontSize : 13;
    for (size_t a = 0; a <= c->text.size();) {
      size_t b = c->text.find('\n', a);
      if (b == std::string::npos) b = c->text.size();
      if (c->x + ui.Measure(size, c->text.substr(a, b - a)) > details_->x + details_->w + 0.5f) ++count;
      a = b + 1;
    }
  }
  return count;
}

std::shared_ptr<DockState> GraphEditor::MakeLayout(const DockState& level) {
  auto d = std::make_shared<DockState>();
  d->titles = level.titles;
  d->titles["graph.details"] = "Details";
  d->titles["inspector"] = "오브젝트";
  d->minWidth = level.minWidth;
  d->minWidth["graph.details"] = 220.f;
  d->onHelp = level.onHelp;
  const int view = d->AddLeaf({"scene", "game"});
  const int bottom = d->AddLeaf({"problems", "graphhistory", "graphsentence", "console", "project"});
  d->spill = "problems"; // Hierarchy, Build Log, Profiler ...: from the Window menu, they join these
  for (const char* id : {"hierarchy", "buildlog", "history", "profiler", "runtimestate", "ai", "sequencer"})
    if (!d->titles.count(id)) d->titles[id] = id;
  const int det = d->AddLeaf({"graph.details", "inspector", "settings"});
  const int centre = d->AddSplit(Axis::Column, 0.68f, view, bottom);
  d->AddSplit(Axis::Row, 0.78f, centre, det);
  return d; // layoutPath stays empty: the per-user layout file keeps the level layout
}

void GraphEditor::InstallPanel(Widget& dock) {
  auto& det = dock.Add(MakeBox(Axis::Column, 6));
  det.id = "graph.details";
  det.padL = 10, det.padR = 10, det.padT = 8, det.padB = 8;
  details_ = &det;
}

bool GraphEditor::SetVariable(EditorModel& model, const std::string& name, const std::string& type, const std::string& defaultJson) {
  GraphDoc* d = Doc();
  if (!d || name.empty()) return false;
  Graph g;
  g.vars = d->graph->vars;
  auto it = std::find_if(g.vars.begin(), g.vars.end(), [&](const GraphVarDecl& v) { return v.name == name; });
  if (it == g.vars.end()) g.vars.push_back({name, type, defaultJson});
  else it->type = type, it->defaultJson = defaultJson;
  ApplyEdits(model, "variable " + name, {}, -1, GraphDocs::VarsJson(g));
  return true;
}

std::string GraphEditor::AddVariable(EditorModel& model) {
  GraphDoc* d = Doc();
  if (!d) return {};
  auto taken = [&](const std::string& n) {
    for (const GraphVarDecl& v : d->graph->vars)
      if (v.name == n) return true;
    return d->graph->Find(n) != nullptr;
  };
  std::string name = "var";
  for (int i = 2; taken(name); ++i) name = std::format("var{}", i);
  SetVariable(model, name, "float", "0");
  selected_.clear();
  selectedVar_ = name;
  return name;
}

std::vector<std::string> GraphEditor::VariableUsers(const std::string& name) const {
  std::vector<std::string> out;
  const GraphDoc* d = Doc();
  if (!d) return out;
  for (const GraphNode& n : d->graph->nodes)
    for (const GraphNodeIn& in : n.in) {
      std::vector<std::string> names;
      in.expr.Names(names);
      if (std::find(names.begin(), names.end(), name) != names.end() || (n.op == "Set" && in.pin == "var" && in.text == name)) {
        out.push_back(n.id);
        break;
      }
    }
  return out;
}

bool GraphEditor::DeleteVariable(EditorModel& model, const std::string& name) {
  GraphDoc* d = Doc();
  if (!d || !VariableUsers(name).empty()) return false; // nodes would lose what they read
  Graph g;
  g.vars = d->graph->vars;
  std::erase_if(g.vars, [&](const GraphVarDecl& v) { return v.name == name; });
  ApplyEdits(model, "delete variable " + name, {}, -1, GraphDocs::VarsJson(g));
  if (selectedVar_ == name) selectedVar_.clear();
  return true;
}

// Get = a value node that reads the variable, Set = a node that stores into it; at a place in graph units.
std::string GraphEditor::AddVariableNode(EditorModel& model, const std::string& name, bool set, float gx, float gy) {
  GraphDoc* d = Doc();
  if (!d) return {};
  GraphNode n = FreshNode(set ? "Set" : "Expr");
  n.x = std::round(gx);
  n.y = std::round(gy);
  n.hasPos = true;
  if (set) {
    for (GraphNodeIn& in : n.in) {
      if (in.pin == "var") in.text = name;
      if (in.pin == "value") in.text = name;
    }
  } else {
    n.in.clear();
    GraphNodeIn in;
    in.pin = name;
    in.text = name;
    n.in.push_back(std::move(in));
  }
  ApplyEdits(model, (set ? "set " : "get ") + name, {{n.id, Graph::NodeLine(n)}});
  selected_ = {n.id};
  return n.id;
}

void GraphEditor::OpenVariableMenu(UIContext& ui, EditorModel& model, const std::string& name, float x, float y) {
  const float gx = (x - viewX_ - panX) / zoom, gy = (y - viewY_ - panY) / zoom;
  using Item = UIContext::MenuItem;
  std::vector<Item> items;
  items.push_back({name, {}, true, false, "", true});
  items.push_back({"Get (값 읽기)", [this, &model, name, gx, gy] { AddVariableNode(model, name, false, gx, gy); }});
  items.push_back({"Set (값 넣기)", [this, &model, name, gx, gy] { AddVariableNode(model, name, true, gx, gy); }});
  ui.OpenMenu(x, y, std::move(items), false, 220, 6);
}

void GraphEditor::OpenFindMenu(UIContext& ui, EditorModel& model, float x, float y) {
  GraphDoc* d = Doc();
  if (!d) return;
  using Item = UIContext::MenuItem;
  std::vector<Item> items;
  for (const GraphNode& n : d->graph->nodes) {
    if (!n.raw.empty()) continue;
    const Spec& s = SpecOf(n);
    std::string label = s.title + "  (" + n.id + ")", words = n.op;
    for (const GraphNodeIn& in : n.in) words += " " + in.text;
    const std::string id = n.id;
    items.push_back({label, [this, &model, id] { FocusNode(model, doc_, id); }, true, false, "", false, n.op, words});
  }
  ui.OpenMenu(x, y, std::move(items), true, 320, 14);
  ui.SetMenuHint("노드 이름, 값, 종류로 찾기");
}

void GraphEditor::OpenMoreMenu(UIContext& ui, EditorModel& model, float x, float y) {
  using Item = UIContext::MenuItem;
  std::vector<Item> items;
  const bool open = Doc() != nullptr;
  items.push_back({"노드 정렬", [this, &model] { Arrange(model); }, open});
  items.push_back({"함수 만들기", [this, &model] { CreateFunction(model); }, open});
  items.push_back({"고른 노드를 함수로 묶기", [this, &model] { Collapse(model); }, open && !selected_.empty()});
  items.push_back({"주석 상자 (C)", [this, &model] {
                     if (selected_.empty()) AddNote(model, "메모", (viewW_ * 0.3f - panX) / zoom, (viewH_ * 0.3f - panY) / zoom);
                     else AddNote(model);
                   }, open});
  items.push_back({listOpen ? "왼쪽 목록 닫기" : "왼쪽 목록 열기", [this] { SetListOpen(!listOpen); fitted_ = false; }});
  ui.OpenMenu(x, y, std::move(items), false, 220, 8);
}

void GraphEditor::Tick(EditorModel& model, UIContext& ui, DockState& dock, bool active) {
  if (!details_ || !active) {
    detailsKey_.clear();
    return;
  }
  const GraphDoc* d = Doc();
  if (selected_.size() == 1) selectedVar_.clear();
  const std::string picked = selected_.size() == 1 ? *selected_.begin() : std::string();
  if (picked != shownNode_) { // a newly picked node brings its Details forward (a material graph keeps the material's)
    shownNode_ = picked;
    if (!picked.empty() && !(d && d->material)) dock.SelectPanel("graph.details");
    else if (d && d->material) dock.SelectPanel("inspector");
  }
  if (Widget* f = ui.Focused(); f && f->id.rfind("graph.d.", 0) == 0) return; // typing: rebuild after the edit
  ui_ = &ui;
  detailsW_ = details_->w > 40 ? details_->w : 220;
  const std::string key = std::format("{}|{}|{}|{}|{}|{}|{}|{}", fn_, doc_, d ? d->rev : 0, picked, selected_.size(), selectedVar_, trace ? (int)trace->breakpoints.size() : 0, (int)detailsW_);
  if (key == detailsKey_) return;
  detailsKey_ = key;
  BuildDetails(model);
}

void GraphEditor::BuildDetails(EditorModel& model) {
  details_->children.clear();
  EditorModel* m = &model;
  const float room = std::max(120.f, detailsW_ - 22);
  auto title = [&](const std::string& text) { details_->Add(MakeLabel(Wrapped(*ui_, text, 15, room))).fontSize = 15; };
  auto note = [&](const std::string& text) {
    auto& l = details_->Add(MakeLabel(Wrapped(*ui_, text, 12, room)));
    l.fontSize = 12;
    l.variant = 1;
  };
  int next = 0;
  auto button = [&](const std::string& text, std::function<void()> run) {
    auto& b = details_->Add(MakeButton(std::format("graph.d.b{}", next++), text));
    b.onClick = [run](Widget&) { run(); };
  };
  GraphDoc* d = Doc();
  if (!d) {
    title("Details");
    note("그래프를 열면 고른 노드와 변수가 여기 나옵니다");
    return;
  }
  const GraphNode* n = selected_.size() == 1 ? d->graph->Find(*selected_.begin()) : nullptr;
  if (n && n->op != "Note") {
    const Spec& s = SpecOf(*n);
    title(s.title);
    note(n->op + "  ·  " + n->id);
    for (const Entry& e : Catalog())
      if (e.op == n->op && !e.desc.empty()) {
        note(e.desc);
        break;
      }
    if (!n->error.empty()) note("오류: " + n->error);
    if (!n->warning.empty()) {
      note("주의: " + n->warning);
      if (!n->deadPin.empty() && d->graph->ReturnOf(n->fn)) {
        const std::string id = n->id, pin = n->deadPin;
        button("반환에 잇기", [this, m, id, pin] { ConnectToReturn(*m, id, pin); });
      }
    }
    for (const std::string& pin : s.in) {
      const GraphNodeIn* in = n->Input(pin);
      const std::string text = in ? in->text : std::string();
      if (in && d->graph->Find(text.substr(0, text.find('.')))) {
        note(pin + "  ←  " + text + " (선으로 받음)");
        continue;
      }
      auto& f = details_->Add(MakeField("graph.d.in." + n->id + "." + pin, pin, text));
      const std::string id = n->id;
      f.onCommit = [this, m, id, pin](Widget& w) { SetInput(*m, id, pin, w.text2); };
    }
    if (n->op.rfind("Call.", 0) == 0) {
      const std::string callee = n->op.substr(5);
      button("함수 열기 (두 번 클릭)", [this, callee] { EnterFunction(callee); });
    }
    if (trace && !IsGraphValueOp(n->op)) {
      const std::string id = n->id;
      const bool on = trace->breakpoints.count(id) > 0;
      button(on ? "중단점 지우기 (F9)" : "중단점 (F9)", [this, id] { ToggleBreakpoint(id); });
    }
    return;
  }
  if (!selectedVar_.empty())
    for (const GraphVarDecl& v : d->graph->vars)
      if (v.name == selectedVar_) {
        title(v.name);
        note("그래프 변수");
        const std::string name = v.name, type = v.type, def = v.defaultJson;
        auto& r = details_->Add(MakeField("graph.d.var.name", "이름", name));
        r.onCommit = [this, m, name](Widget& w) { RenameVariable(*m, name, w.text2); };
        auto& c = details_->Add(MakeCombo("graph.d.var.type", "형식", std::vector<std::string>(std::begin(kVarTypes), std::end(kVarTypes)), type));
        c.onChange = [this, m, name](Widget& w) { SetVariable(*m, name, w.text2, VarDefault(w.text2)); };
        auto& f = details_->Add(MakeField("graph.d.var.default", "처음 값", def));
        f.onCommit = [this, m, name, type](Widget& w) { SetVariable(*m, name, type, w.text2.empty() ? VarDefault(type) : w.text2); };
        const size_t users = VariableUsers(name).size();
        button("Get 노드 넣기", [this, m, name] { AddVariableNode(*m, name, false, (viewW_ * 0.4f - panX) / zoom, (viewH_ * 0.4f - panY) / zoom); });
        button("Set 노드 넣기", [this, m, name] { AddVariableNode(*m, name, true, (viewW_ * 0.4f - panX) / zoom, (viewH_ * 0.4f - panY) / zoom); });
        if (users == 0) button("변수 지우기", [this, m, name] { DeleteVariable(*m, name); });
        else note(std::format("노드 {}개가 쓰고 있어 지울 수 없습니다", users));
        return;
      }
  if (const GraphFunctionDecl* f = fn_.empty() ? nullptr : d->graph->FindFunction(fn_)) {
    title("함수 " + f->name);
    const std::string fn = f->name;
    auto& r = details_->Add(MakeField("graph.d.fn.name", "이름", fn));
    r.onCommit = [this, m, fn](Widget& w) { RenameFunction(*m, fn, w.text2); };
    const char* const sides[] = {"입력", "출력", "지역 변수"};
    for (int side = 0; side < 3; ++side) {
      details_->Add(MakeLabel(sides[side])).fontSize = 13;
      for (const GraphVarDecl& p : side == 0 ? f->in : side == 1 ? f->out : f->locals) {
        const std::string name = p.name, id = std::format("graph.d.fn.{}.{}", side, name);
        auto& nf = details_->Add(MakeField(id, "이름", name));
        nf.onCommit = [this, m, fn, side, name](Widget& w) { SetParam(*m, fn, side, name, w.text2, {}); };
        auto& tc = details_->Add(MakeCombo(id + ".type", "형식", std::vector<std::string>(std::begin(kVarTypes), std::end(kVarTypes)), p.type));
        tc.onChange = [this, m, fn, side, name](Widget& w) { SetParam(*m, fn, side, name, {}, w.text2); };
        button(name + " 지우기", [this, m, fn, side, name] { RemoveParam(*m, fn, side, name); });
      }
      button(std::string("+ ") + sides[side], [this, m, fn, side] { AddParam(*m, fn, side); });
    }
    const size_t calls = CallsOf(fn);
    if (calls) note(std::format("{}곳에서 부릅니다", calls));
    else button("함수 지우기", [this, m, fn] { DeleteFunction(*m, fn); });
    return;
  }
  title(doc_.substr(doc_.find_last_of('/') + 1));
  note(std::format("노드 {}개{}", d->graph->nodes.size(), ErrorNodes() ? std::format("  ·  오류 {}", ErrorNodes()) : ""));
  if (selected_.size() > 1) note(std::format("{}개를 골랐습니다", selected_.size()));
  else note("노드를 고르면 값이, 왼쪽에서 변수를 고르면 그 형식과 처음 값이 여기 나옵니다");
}

} // namespace bdg

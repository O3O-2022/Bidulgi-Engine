#include "Runtime/AnimGraphEditor.h"
#include "Runtime/AnimEditor.h"
#include "Anim/AnimAssets.h"
#include "Anim/AnimationSystem.h"
#include "Assets/AssetDatabase.h"
#include "Core/Command.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Runtime/NodeStyle.h"
#include "Scene/Components.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <map>

namespace bdg {
namespace {
using Op = AnimGraphDef::PoseNode::Op;
namespace ns = nodestyle; // the shared node look (lane E): header band, pins inside the box, smooth wires
constexpr float kStateW = 150, kStateH = 46, kNodeW = 200;
float HeadOf(const AnimGraphDef::PoseNode& n) { return n.op == Op::Output ? ns::kHeader : ns::kHeaderSub; } // graph units
float HeightOf(const AnimGraphDef::PoseNode& n);
// The node `at` was just placed: whatever its box covers moves right of it (and what that covers moves on), so nothing hides behind it.
void PushApart(AnimGraphDef& d, int at) {
  std::vector<int> queue{at};
  std::vector<char> done(d.pose.size(), 0);
  done[at] = 1;
  const float gap = 48;
  for (size_t q = 0; q < queue.size(); ++q) {
    const AnimGraphDef::PoseNode a = d.pose[queue[q]];
    for (size_t j = 0; j < d.pose.size(); ++j) {
      if (done[j]) continue;
      AnimGraphDef::PoseNode& b = d.pose[j];
      const bool over = a.x < b.x + kNodeW + 8 && b.x < a.x + kNodeW + 8 && a.y < b.y + HeightOf(b) + 8 && b.y < a.y + HeightOf(a) + 8;
      if (!over) continue;
      b.x = std::round(a.x + kNodeW + gap);
      done[j] = 1;
      queue.push_back((int)j);
    }
  }
}
float HeightOf(const AnimGraphDef::PoseNode& n) { return HeadOf(n) + ns::kRow * (float)std::max<size_t>(n.InputPins().size(), 1) + 6; }
Color Alpha(Color c, float a) { return {c.r, c.g, c.b, a}; }
std::string Stem(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  std::string s = slash == std::string::npos ? path : path.substr(slash + 1);
  const size_t dot = s.find_last_of('.');
  return dot == std::string::npos ? s : s.substr(0, dot);
}
void TriDown(Batch2D& b, float x, float y, float w, float h, Color c) {
  const float q[4][2] = {{x, y}, {x + w, y}, {x + w * 0.5f, y + h}, {x + w * 0.5f, y + h}};
  b.Quad(q, c);
}
// A button that reads as one in a Details panel (the UI's own buttons are flat until the mouse is over them)
std::unique_ptr<Widget> RaisedButton(UIContext& ui, std::string id, const std::string& label) {
  auto b = MakeCustom(std::move(id), [label](Widget& w, UIContext& u) {
    const Theme& t = u.Tokens();
    const float fs = t.FontSize("label", 12);
    const Color fill = w.pressed ? t.C("raise-press") : w.hovered ? t.C("raise-hover") : t.C("raise");
    u.Batch().Rect(w.x, w.y, w.w, w.h, fill, 4, 1, t.C("line-strong"));
    u.Text(w.x + (w.w - u.Measure(fs, label)) * 0.5f, w.y + (w.h - fs) * 0.5f - 1, fs, t.C("fg"), label);
  });
  b->width = Length::Px(ui.Measure(12, label) + 28);
  b->height = Length::Px(24);
  b->focusable = true;
  return b;
}
float Num(const std::string& s, float def) {
  char* end = nullptr;
  const float v = std::strtof(s.c_str(), &end);
  return end && end != s.c_str() ? v : def;
}
const char* OpTitle(Op op) { // engine terms (English, Unreal's names)
  switch (op) {
    case Op::Machine: return "State Machine";
    case Op::BlendBool: return "Blend Poses by Bool";
    case Op::BlendInt: return "Blend Poses by Int";
    case Op::Layered: return "Layered Blend per Bone";
    case Op::Slot: return "Slot";
    case Op::TwoBoneIK: return "Two Bone IK";
    case Op::LookAt: return "Look At";
    case Op::Fabrik: return "FABRIK";
    case Op::FootPlacement: return "Foot Placement";
    default: return "Output Pose";
  }
}
const char* OpKorean(Op op) { // menu text (Korean)
  switch (op) {
    case Op::Machine: return "상태 머신";
    case Op::BlendBool: return "참거짓으로 섞기";
    case Op::BlendInt: return "정수로 섞기";
    case Op::Layered: return "뼈 기준 레이어 섞기 (상체)";
    case Op::Slot: return "몽타주 슬롯";
    case Op::TwoBoneIK: return "두 뼈 IK";
    case Op::LookAt: return "바라보기";
    case Op::Fabrik: return "FABRIK 체인";
    case Op::FootPlacement: return "발 디딤 (경사·계단)";
    default: return "출력 포즈";
  }
}
std::string PinLabel(const std::string& pin) {
  if (pin == "base") return "Base";
  if (pin == "blend") return "Blend";
  if (pin == "true") return "True";
  if (pin == "false") return "False";
  if (pin == "in") return "In";
  if (pin.rfind("pose", 0) == 0) return "Pose " + pin.substr(4);
  return pin;
}
const char* TypeValue(AnimGraphDef::VarType t) {
  switch (t) {
    case AnimGraphDef::VarType::Int: return "정수";
    case AnimGraphDef::VarType::Bool: return "참거짓";
    case AnimGraphDef::VarType::Trigger: return "트리거";
    default: return "실수";
  }
}
// where the segment from the centre of a box towards (tx, ty) leaves the box
void Clip(float cx, float cy, float hw, float hh, float tx, float ty, float& x, float& y) {
  const float dx = tx - cx, dy = ty - cy;
  const float sx = std::fabs(dx) > 1e-4f ? hw / std::fabs(dx) : 1e9f, sy = std::fabs(dy) > 1e-4f ? hh / std::fabs(dy) : 1e9f;
  const float s = std::min({sx, sy, 1.f});
  x = cx + dx * s, y = cy + dy * s;
}
std::vector<std::string> SceneObjects(const Scene& scene) {
  std::vector<std::string> out{""};
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    const std::string id = stack.back();
    stack.pop_back();
    out.push_back(id);
    if (const SceneObject* o = const_cast<Scene&>(scene).Find(id))
      for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack.push_back(*c);
  }
  return out;
}
} // namespace

// ---- document ----
std::shared_ptr<const AnimGraphDef> AnimGraphEditor::Doc() const {
  if (path.empty()) return nullptr;
  AnimAssets& store = AnimAssets::Instance();
  if (cache_ && cacheRev_ == store.Revision() && cachePath_ == path) return cache_;
  cacheRev_ = store.Revision();
  cachePath_ = path;
  std::string text, err;
  cache_ = nullptr;
  if (!store.Read(path, text)) return nullptr;
  auto d = std::make_shared<AnimGraphDef>();
  if (ParseAnimGraph(text, *d, &err)) cache_ = d;
  return cache_;
}

bool AnimGraphEditor::Write(EditorModel& model, const AnimGraphDef& d, const std::string& label) {
  const std::string text = WriteAnimGraph(d);
  AnimGraphDef check;
  std::string err;
  if (!ParseAnimGraph(text, check, &err)) { // never write a graph the engine cannot read
    status = "그래프를 저장할 수 없습니다: " + err;
    statusTime_ = 4;
    return false;
  }
  Command c;
  c.name = "animasset";
  c.args = AnimAssetCommandArgs(path, &text, label);
  if (!model.bus.Execute(c, &err)) {
    status = "실패: " + err;
    statusTime_ = 4;
    return false;
  }
  RememberAnimGraph(path, std::make_shared<AnimGraphDef>(std::move(check))); // the next Play uses the edited graph
  return true;
}

const AnimGraphDef::Machine* AnimGraphEditor::Shown(const AnimGraphDef& d) const {
  return machine >= 0 && (size_t)machine < d.machines.size() ? &d.machines[machine] : nullptr;
}

std::string AnimGraphEditor::NewGraph(EditorModel& model, const std::string& object) {
  RegisterAnimAssetCommand();
  AnimAssets& store = AnimAssets::Instance();
  if (model.assets && store.Root() != model.assets->Root()) store.SetRoot(model.assets->Root());
  SceneObject* o = model.scene.Find(object);
  Component* mr = o ? o->Find("MeshRenderer") : nullptr;
  const std::string mesh = mr ? static_cast<const MeshRenderer*>(mr->data)->mesh : std::string();
  std::string p;
  for (int n = 1; p.empty() || store.Exists(p); ++n) p = std::format("Anim/{}{}.animgraph", Stem(mesh.empty() ? "Character" : mesh), n == 1 ? "" : std::to_string(n));
  AnimGraphDef d;
  d.skeleton = mesh;
  d.vars.push_back({"Speed", AnimGraphDef::VarType::Float});
  AnimGraphDef::Machine m;
  m.name = "Locomotion";
  AnimGraphDef::State idle;
  idle.name = "Idle";
  idle.clip = "Idle";
  m.states.push_back(idle);
  d.machines.push_back(m);
  AnimGraphDef::PoseNode sm, out;
  sm.id = "loco", sm.op = Op::Machine, sm.machine = "Locomotion", sm.machineIndex = 0, sm.x = 0, sm.y = 0;
  out.id = "out", out.op = Op::Output, out.inputs = {"loco"}, out.x = 260, out.y = 0;
  d.pose = {sm, out};
  path = p;
  model.bus.BeginGroup("New anim graph", "ui");
  bool ok = Write(model, d, "New anim graph");
  if (ok && o && o->Find("Animator")) {
    Command c;
    c.name = "set";
    c.target = object;
    c.args = std::format(R"({{"path":"Animator.graph","value":"{}"}})", p);
    std::string err;
    ok = model.bus.Execute(c, &err);
  }
  model.bus.EndGroup();
  if (!ok) {
    path.clear();
    return {};
  }
  machine = -1;
  sel = Sel::None;
  panX = 80, panY = 80, zoom = 1;
  status = "새 애님 그래프를 만들었습니다: " + Stem(p);
  statusTime_ = 3;
  return p;
}

bool AnimGraphEditor::Open(const std::string& p) {
  path = p;
  machine = -1;
  sel = Sel::None;
  index = -1;
  panX = 80, panY = 80;
  return Doc() != nullptr;
}

void AnimGraphEditor::OpenMachine(int m) {
  machine = m;
  sel = Sel::None;
  index = -1;
  panX = 120, panY = 100;
}

int AnimGraphEditor::AddState(EditorModel& model, const std::string& name, float gx, float gy, bool conduit, const std::string& subMachine) {
  auto d0 = Doc();
  if (!d0 || !Shown(*d0)) return -1;
  AnimGraphDef d = *d0;
  AnimGraphDef::Machine& m = d.machines[machine];
  std::string n = name;
  for (int k = 2; m.FindState(n) >= 0; ++k) n = name + std::to_string(k);
  AnimGraphDef::State s;
  s.name = n;
  s.x = gx, s.y = gy;
  s.conduit = conduit;
  s.machine = subMachine;
  if (!conduit && subMachine.empty()) s.clip = "Idle";
  m.states.push_back(s);
  if (!Write(model, d, conduit ? "Add conduit" : "Add state")) return -1;
  sel = Sel::State;
  index = (int)m.states.size() - 1;
  return index;
}

int AnimGraphEditor::AddTransition(EditorModel& model, int from, int to) {
  auto d0 = Doc();
  if (!d0 || !Shown(*d0) || from == to) return -1;
  AnimGraphDef d = *d0;
  AnimGraphDef::Machine& m = d.machines[machine];
  if (to < 0 || (size_t)to >= m.states.size() || from >= (int)m.states.size()) return -1;
  AnimGraphDef::Transition t;
  t.from = from, t.to = to, t.blend = 0.2f;
  m.transitions.push_back(t);
  if (!Write(model, d, "Add transition")) return -1;
  sel = Sel::Transition;
  index = (int)m.transitions.size() - 1;
  return index;
}

bool AnimGraphEditor::SetEntry(EditorModel& model, int st) {
  auto d0 = Doc();
  if (!d0 || !Shown(*d0)) return false;
  AnimGraphDef d = *d0;
  d.machines[machine].entry = st;
  return Write(model, d, "Entry state");
}

bool AnimGraphEditor::EditState(EditorModel& model, int st, const AnimGraphDef::State& s) {
  auto d0 = Doc();
  if (!d0 || !Shown(*d0) || st < 0 || (size_t)st >= d0->machines[machine].states.size()) return false;
  AnimGraphDef d = *d0;
  if (s.name.empty() || (s.name != d.machines[machine].states[st].name && d.machines[machine].FindState(s.name) >= 0)) return false;
  d.machines[machine].states[st] = s;
  return Write(model, d, "Edit state");
}

bool AnimGraphEditor::EditTransition(EditorModel& model, int ti, const AnimGraphDef::Transition& tr) {
  auto d0 = Doc();
  if (!d0 || !Shown(*d0) || ti < 0 || (size_t)ti >= d0->machines[machine].transitions.size()) return false;
  AnimGraphDef d = *d0;
  AnimGraphDef::Transition t = tr;
  std::string err;
  if (!ParseAnimCondition(t.when, t.anyOf, &err)) {
    status = "규칙을 읽을 수 없습니다: " + err;
    statusTime_ = 4;
    return false;
  }
  d.machines[machine].transitions[ti] = t;
  return Write(model, d, "Edit transition");
}

int AnimGraphEditor::AddNode(EditorModel& model, Op op, float gx, float gy, const std::string& machineName) {
  auto d0 = Doc();
  if (!d0) return -1;
  AnimGraphDef d = *d0;
  if (op == Op::Machine && d.FindMachine(machineName) < 0) { // a new machine with one state
    AnimGraphDef::Machine m;
    m.name = machineName.empty() ? "Machine" : machineName;
    for (int k = 2; d.FindMachine(m.name) >= 0; ++k) m.name = (machineName.empty() ? "Machine" : machineName) + std::to_string(k);
    AnimGraphDef::State s;
    s.name = "Idle";
    s.clip = "Idle";
    m.states.push_back(s);
    d.machines.push_back(m);
  }
  AnimGraphDef::PoseNode n;
  n.op = op;
  std::string base = op == Op::Machine ? "sm" : op == Op::Output ? "out" : op == Op::Slot ? "slot" : op == Op::Layered ? "layer" : "node";
  n.id = base;
  for (int k = 2; d.FindPose(n.id) >= 0; ++k) n.id = base + std::to_string(k);
  n.x = gx, n.y = gy;
  if (op == Op::Machine) n.machine = d.FindMachine(machineName) >= 0 ? machineName : d.machines.back().name;
  if (op == Op::Slot) n.slot = "DefaultSlot";
  if (op == Op::LookAt) n.bone = "Head";
  if (op == Op::FootPlacement) n.bones = {"LeftFoot", "RightFoot"}, n.maxAngle = 35.f;
  if (op == Op::BlendInt) n.inputs = {"", ""};
  else n.inputs.assign(n.InputPins().size(), "");
  d.pose.push_back(n);
  PushApart(d, (int)d.pose.size() - 1); // one undo step with the node itself
  if (!Write(model, d, "Add node")) return -1;
  sel = Sel::Node;
  index = (int)d.pose.size() - 1;
  return index;
}

bool AnimGraphEditor::Arrange(EditorModel& model) {
  auto d0 = Doc();
  if (!d0 || d0->pose.empty()) return false;
  AnimGraphDef d = *d0;
  const size_t n = d.pose.size();
  std::vector<int> depth(n, -1);
  std::vector<char> busy(n, 0);
  std::function<int(int)> depthOf = [&](int i) {
    if (depth[i] >= 0) return depth[i];
    if (busy[i]) return 0; // a loop: cut it here
    busy[i] = 1;
    int best = 0;
    for (const std::string& in : d.pose[i].inputs)
      if (const int s = d.FindPose(in); s >= 0 && s != i) best = std::max(best, depthOf(s) + 1);
    busy[i] = 0;
    return depth[i] = best;
  };
  int columns = 0;
  for (size_t i = 0; i < n; ++i) columns = std::max(columns, depthOf((int)i) + 1);
  for (int c = 0; c < columns; ++c) {
    std::vector<int> col;
    for (size_t i = 0; i < n; ++i)
      if (depth[i] == c) col.push_back((int)i);
    std::stable_sort(col.begin(), col.end(), [&](int a, int b) { return d.pose[a].y < d.pose[b].y; });
    float y = 40;
    for (int i : col) {
      d.pose[i].x = 40.f + (float)c * (kNodeW + 80.f);
      d.pose[i].y = y;
      y += HeightOf(d.pose[i]) + 30.f;
    }
  }
  const bool ok = Write(model, d, "Arrange nodes");
  if (ok) FitView(); // all of it in view
  return ok;
}

bool AnimGraphEditor::Connect(EditorModel& model, int from, int to, int pin) {
  auto d0 = Doc();
  if (!d0 || from < 0 || to < 0 || from == to || (size_t)from >= d0->pose.size() || (size_t)to >= d0->pose.size()) return false;
  AnimGraphDef d = *d0;
  AnimGraphDef::PoseNode& n = d.pose[to];
  if (pin < 0) return false;
  if ((size_t)pin >= n.inputs.size()) n.inputs.resize(pin + 1);
  n.inputs[pin] = d.pose[from].id;
  return Write(model, d, "Connect");
}

bool AnimGraphEditor::EditNode(EditorModel& model, int i, const AnimGraphDef::PoseNode& n) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->pose.size()) return false;
  AnimGraphDef d = *d0;
  d.pose[i] = n;
  return Write(model, d, "Edit node");
}

bool AnimGraphEditor::AddParam(EditorModel& model, const std::string& name, AnimGraphDef::VarType type) {
  auto d0 = Doc();
  if (!d0 || name.empty() || d0->FindVar(name)) return false;
  AnimGraphDef d = *d0;
  d.vars.push_back({name, type});
  return Write(model, d, "Add parameter");
}

bool AnimGraphEditor::RemoveParam(EditorModel& model, const std::string& name) {
  auto d0 = Doc();
  if (!d0) return false;
  AnimGraphDef d = *d0;
  std::erase_if(d.vars, [&](const AnimGraphDef::Var& v) { return v.name == name; });
  return Write(model, d, "Remove parameter"); // refused (and said why) while a rule or a node still uses it
}

std::map<std::string, float> AnimGraphEditor::PreviewVars() const {
  std::map<std::string, float> out;
  if (auto d = Doc())
    for (const AnimGraphDef::Var& v : d->vars) {
      auto it = preview.find(v.name);
      out[v.name] = it == preview.end() ? 0.f : it->second;
    }
  return out;
}

std::string AnimGraphEditor::AddParamNamed(EditorModel& model, AnimGraphDef::VarType type) {
  auto d0 = Doc();
  if (!d0) return {};
  const std::string base = type == AnimGraphDef::VarType::Bool ? "Bool" : type == AnimGraphDef::VarType::Int ? "Int" : type == AnimGraphDef::VarType::Trigger ? "Trigger" : "Float";
  std::string name = base;
  for (int k = 2; d0->FindVar(name); ++k) name = base + std::to_string(k);
  if (!AddParam(model, name, type)) return {};
  sel = Sel::Var;
  varName = name;
  index = -1;
  return name;
}

namespace {
// `from` as a whole word inside `text` (identifier characters only), replaced by `to`
bool ReplaceWord(std::string& text, const std::string& from, const std::string& to) {
  auto word = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
  bool any = false;
  for (size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size())) {
    const bool left = at == 0 || !word(text[at - 1]), right = at + from.size() >= text.size() || !word(text[at + from.size()]);
    if (!left || !right) continue;
    text.replace(at, from.size(), to);
    any = true;
  }
  return any;
}
} // namespace

bool AnimGraphEditor::RenameParam(EditorModel& model, const std::string& from, const std::string& to) {
  auto d0 = Doc();
  if (!d0 || from == to || to.empty() || !d0->FindVar(from) || d0->FindVar(to)) return false;
  for (char c : to)
    if (!std::isalnum((unsigned char)c) && c != '_') {
      status = "이름에는 글자, 숫자, _ 만 쓸 수 있습니다";
      statusTime_ = 3;
      return false;
    }
  AnimGraphDef d = *d0;
  for (AnimGraphDef::Var& v : d.vars)
    if (v.name == from) v.name = to;
  for (AnimGraphDef::Machine& m : d.machines) {
    for (AnimGraphDef::Transition& t : m.transitions) ReplaceWord(t.when, from, to);
    for (AnimGraphDef::State& st : m.states) {
      if (st.blendX == from) st.blendX = to;
      if (st.blendY == from) st.blendY = to;
    }
  }
  for (AnimGraphDef::PoseNode& n : d.pose) {
    if (n.var == from) n.var = to;
    if (n.weightVar == from) n.weightVar = to;
  }
  for (AnimGraphDef::Layer& l : d.layers)
    if (l.weightVar == from) l.weightVar = to;
  if (!Write(model, d, "Rename parameter")) return false;
  if (auto it = preview.find(from); it != preview.end()) {
    preview[to] = it->second;
    preview.erase(from);
  }
  if (varName == from) varName = to;
  return true;
}

int AnimGraphEditor::AddMachine(EditorModel& model) {
  auto d0 = Doc();
  if (!d0) return -1;
  const int at = AddNode(model, Op::Machine, 40.f + 30.f * (float)d0->pose.size(), 40.f + 60.f * (float)d0->pose.size(), "Machine");
  if (at < 0) return -1;
  auto d = Doc();
  if (d && !d->machines.empty()) OpenMachine((int)d->machines.size() - 1);
  return at;
}

bool AnimGraphEditor::RemoveSelected(EditorModel& model) {
  auto d0 = Doc();
  if (d0 && sel == Sel::Var && d0->FindVar(varName)) {
    const std::string gone = varName;
    sel = Sel::None;
    varName.clear();
    return RemoveParam(model, gone);
  }
  if (!d0 || index < 0) return false;
  AnimGraphDef d = *d0;
  if (sel == Sel::Node && (size_t)index < d.pose.size() && d.pose[index].op != Op::Output) {
    const std::string id = d.pose[index].id;
    d.pose.erase(d.pose.begin() + index);
    for (AnimGraphDef::PoseNode& n : d.pose)
      for (std::string& in : n.inputs)
        if (in == id) in.clear();
  } else if (const AnimGraphDef::Machine* m = Shown(d); m && sel == Sel::Transition && (size_t)index < m->transitions.size()) {
    d.machines[machine].transitions.erase(d.machines[machine].transitions.begin() + index);
  } else if (m && sel == Sel::State && (size_t)index < m->states.size() && m->states.size() > 1) {
    AnimGraphDef::Machine& mm = d.machines[machine];
    std::erase_if(mm.transitions, [&](const AnimGraphDef::Transition& t) { return t.from == index || t.to == index; });
    for (AnimGraphDef::Transition& t : mm.transitions) {
      if (t.from > index) --t.from;
      if (t.to > index) --t.to;
    }
    mm.states.erase(mm.states.begin() + index);
    if (mm.entry >= index) mm.entry = std::max(mm.entry - 1, 0);
  } else return false;
  sel = Sel::None;
  index = -1;
  return Write(model, d, "Delete");
}

// ---- debug ----
std::string AnimGraphEditor::DebugState() const {
  const AnimationSystem* sys = AnimationSystem::Active();
  if (!sys && host) sys = host->PreviewSystem(); // the Graph mode's preview
  auto d = Doc();
  if (!sys || !d || machine < 0 || !debugObject_) return {};
  const int layer = d->OutputNode() >= 0 ? machine : machine == 0 ? 0 : -1;
  const AnimatorRuntime* rt = layer >= 0 ? sys->RuntimeOf(debugObject_(), (size_t)layer) : nullptr;
  return rt && rt->Graph() ? rt->StateName() : std::string();
}

// ---- panel ----
void AnimGraphEditor::InstallPanel(Widget& dock, std::function<EditorModel*()> model, std::function<std::string()> debugObject) {
  modelOf_ = std::move(model);
  debugObject_ = std::move(debugObject);
  auto& w = dock.Add(MakeCustom("anim.graph", [this](Widget& wd, UIContext& ui) { Draw(wd, ui); }));
  panel_ = &w;
}
bool AnimGraphEditor::Shown() const { return panel_ && !panel_->hidden && panel_->w > 10; }

// ---- "내 그래프": AnimGraph, state machines, variables ----
void AnimGraphEditor::InstallMyGraph(Widget& dock) {
  auto& p = dock.Add(MakeBox(Axis::Column, 6));
  p.id = "anim.mygraph";
  p.padL = 6, p.padR = 6, p.padT = 6;
  auto& list = p.Add(MakeCustom("anim.mine.list", [this](Widget& w, UIContext& ui) { DrawMine(w, ui); }));
  list.height = Length::Fill();
}

void AnimGraphEditor::DrawMine(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  mgX_ = w.x, mgY_ = w.y, mgW_ = w.w, mgH_ = w.h;
  const float fs = t.FontSize("caption", 12), rowH = 22;
  mineRows_.clear();
  minePlus_.clear();
  auto d = Doc();
  if (!d) {
    ui.Text(w.x + 4, w.y + 6, fs, t.C("fg-faint"), ui.FitText(fs, "열린 애님 그래프가 없습니다", w.w - 8));
    return;
  }
  const AnimationSystem* sys = live_ ? AnimationSystem::Active() : nullptr;
  std::map<std::string, float> shown = PreviewVars();
  if (sys && debugObject_)
    if (const AnimatorRuntime* r = sys->RuntimeOf(debugObject_(), 0))
      for (const auto& [n, v] : r->ParamsMap()) shown[n] = v;
  float y = w.y - mgScroll_, total = 0;
  auto row = [&](int kind, const std::string& text, int index, bool header) {
    mineRows_.push_back({kind, text, index, y, header});
    y += rowH, total += rowH;
  };
  row(0, "AnimGraph", -1, true);
  for (size_t i = 0; i < d->pose.size(); ++i) {
    const AnimGraphDef::PoseNode& n = d->pose[i];
    row(0, n.op == Op::Machine ? std::format("{} · {}", OpTitle(n.op), n.machine) : n.op == Op::Slot ? std::format("{} · {}", OpTitle(n.op), n.slot) : OpTitle(n.op), (int)i, false);
  }
  y += 4, total += 4;
  row(1, std::format("상태 머신 ({})", d->machines.size()), -1, true);
  for (size_t i = 0; i < d->machines.size(); ++i) row(1, d->machines[i].name, (int)i, false);
  y += 4, total += 4;
  row(2, std::format("변수 ({})", d->vars.size()), -1, true);
  for (size_t i = 0; i < d->vars.size(); ++i) row(2, d->vars[i].name, (int)i, false);
  mgScroll_ = std::clamp(mgScroll_, 0.f, std::max(0.f, total - w.h));
  b.PushClip(w.x, w.y, w.w, w.h);
  for (const MineRow& r : mineRows_) {
    const bool seen = r.y + rowH >= w.y && r.y <= w.y + w.h;
    if (!seen && !r.header) continue;
    if (r.header) {
      const float px = w.x + w.w - 26, py = r.y + 1;
      minePlus_.push_back({r.kind, px, py, 20, rowH - 3}); // (kept when scrolled out: tests and clicks check the panel's bounds)
      if (!seen) continue;
      const bool on = r.kind == 0 && machine < 0 && sel != Sel::Var;
      if (on) b.Rect(w.x, r.y, w.w, rowH, t.C("selection"), 3);
      b.Rect(w.x, r.y + rowH - 1, w.w, 1, Alpha(t.C("line"), 0.7f));
      ui.Text(w.x + 6, r.y + (rowH - fs) * 0.5f - 1, fs, t.C(on ? "fg" : "fg-dim"), r.text);
      const bool can = !live_;
      const float bx = w.x + w.w - 26, by = r.y + 1;
      b.Rect(bx, by, 20, rowH - 3, t.C("raise"), 4);
      ui.Text(bx + 6, by + (rowH - 3 - fs) * 0.5f - 1, fs, can ? t.C("fg") : t.C("fg-faint"), "+");
      continue;
    }
    bool on = false;
    if (r.kind == 0) on = machine < 0 && sel == Sel::Node && index == r.index;
    else if (r.kind == 1) on = machine == r.index && sel != Sel::Var;
    else on = sel == Sel::Var && varName == r.text;
    if (on) b.Rect(w.x, r.y, w.w, rowH, t.C("selection"), 3);
    if (r.kind == 2) {
      const AnimGraphDef::Var& v = d->vars[r.index];
      const float value = shown.count(v.name) ? shown[v.name] : 0.f;
      const std::string val = v.type == AnimGraphDef::VarType::Float ? std::format("{:.2f}", value) : v.type == AnimGraphDef::VarType::Int ? std::format("{}", (int)value)
                                                                    : v.type == AnimGraphDef::VarType::Bool ? (value != 0 ? "켜짐" : "꺼짐") : (value != 0 ? "켜짐" : "");
      const float vw = ui.Measure(fs, val) + 4, tw = ui.Measure(fs, TypeValue(v.type));
      ui.Text(w.x + 12, r.y + (rowH - fs) * 0.5f - 1, fs, t.C("fg"), ui.FitText(fs, r.text, std::max(w.w - 24 - vw - tw - 16, 30.f)));
      ui.Text(w.x + w.w - 8 - vw, r.y + (rowH - fs) * 0.5f - 1, fs, t.C("fg-dim"), val);
      ui.Text(w.x + w.w - 8 - vw - tw - 10, r.y + (rowH - fs) * 0.5f - 1, fs, t.C("fg-faint"), TypeValue(v.type));
    } else {
      ui.Text(w.x + 12, r.y + (rowH - fs) * 0.5f - 1, fs, t.C("fg"), ui.FitText(fs, r.text, w.w - 20));
    }
  }
  b.PopClip();
}

bool AnimGraphEditor::MineCenter(const std::string& what, float& x, float& y, bool visibleOnly) const {
  auto seen = [&](float ry) { return !visibleOnly || (ry >= mgY_ && ry + 22 <= mgY_ + mgH_); }; // scrolled out of the panel: not there to click
  for (const MinePlus& p : minePlus_)
    if (((what == "+node" && p.kind == 0) || (what == "+machine" && p.kind == 1) || (what == "+var" && p.kind == 2)) && seen(p.y)) {
      x = p.x + p.w * 0.5f, y = p.y + p.h * 0.5f;
      return true;
    }
  for (const MineRow& r : mineRows_)
    if (r.text == what && !r.header && seen(r.y)) {
      x = mgX_ + mgW_ * 0.5f, y = r.y + 11;
      return true;
    }
  return false;
}

bool AnimGraphEditor::HandleMine(const InputEvent& ev, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  if (mgW_ <= 0 || model.playing) return false;
  const bool inside = ev.x >= mgX_ && ev.y >= mgY_ && ev.x < mgX_ + mgW_ && ev.y < mgY_ + mgH_;
  if (!inside) return false;
  if (ev.type == T::Wheel) {
    mgScroll_ = std::max(0.f, mgScroll_ - ev.wheel * 22.f * 3);
    return true;
  }
  if (ev.type == T::MouseUp) return true;
  if (ev.type != T::MouseDown) return false;
  auto d = Doc();
  if (!d) return true;
  EditorModel* m = &model;
  if (ev.button == 1)
    for (const MinePlus& p : minePlus_)
      if (ev.x >= p.x && ev.y >= p.y && ev.x < p.x + p.w && ev.y < p.y + p.h) {
        if (p.kind == 0) { // the node menu on the AnimGraph (the canvas's centre, like "+ 노드")
          OpenMachine(-1);
          OpenCanvasMenu(model, ui, vx_ + vw_ * 0.5f, vy_ + vh_ * 0.4f);
        } else if (p.kind == 1) AddMachine(model);
        else {
          std::vector<UIContext::MenuItem> items;
          for (auto [label, type] : {std::pair{"참거짓 (Bool)", AnimGraphDef::VarType::Bool}, {"정수 (Int)", AnimGraphDef::VarType::Int},
                                     {"실수 (Float)", AnimGraphDef::VarType::Float}, {"트리거 (Trigger)", AnimGraphDef::VarType::Trigger}}) {
            const AnimGraphDef::VarType ty = type;
            items.push_back({label, [this, m, ty] { AddParamNamed(*m, ty); }});
          }
          ui.OpenMenu(p.x, p.y + p.h, std::move(items));
        }
        return true;
      }
  for (const MineRow& r : mineRows_) {
    if (ev.y < r.y || ev.y >= r.y + 22) continue;
    if (ev.button == 3 && !r.header && r.kind == 2) {
      const std::string nm = r.text;
      sel = Sel::Var, varName = nm, index = -1;
      ui.OpenGroupedMenu(ev.x, ev.y, {{"삭제", [this, m, nm] { RemoveParam(*m, nm); }}}, {"삭제"});
      return true;
    }
    if (ev.button != 1) return true;
    if (r.kind == 0) {
      OpenMachine(-1);
      if (!r.header) sel = Sel::Node, index = r.index;
    } else if (r.kind == 1) {
      if (!r.header) OpenMachine(r.index);
    } else if (!r.header) sel = Sel::Var, varName = r.text, index = -1;
    return true;
  }
  return true;
}

void AnimGraphEditor::Tick(EditorModel& model, UIContext& ui, double dt) {
  clock_ += dt;
  statusTime_ = std::max(statusTime_ - (float)dt, 0.f);
  live_ = model.playing && Shown();
  if (!Shown()) mgW_ = 0; // the "내 그래프" panel is only in the Graph layout
  if (Shown()) BuildDetails(model, ui);
  else detailsKey_.clear();
}

bool AnimGraphEditor::ControlCenter(const std::string& name, float& x, float& y) const {
  for (const Control& c : controls_)
    if (c.name == name) {
      x = c.x + c.w * 0.5f, y = c.y + c.h * 0.5f;
      return true;
    }
  return false;
}
bool AnimGraphEditor::CanvasPoint(float gx, float gy, float& x, float& y) const {
  x = ToScreenX(gx), y = ToScreenY(gy);
  return x > vx_ && x < vx_ + vw_ && y > vy_ + barH_ && y < vy_ + vh_;
}
bool AnimGraphEditor::StateCenter(int i, float& x, float& y) const {
  for (const Box& b : boxes_)
    if (b.index == i) {
      x = b.x + b.w * 0.5f, y = b.y + b.h * 0.5f;
      return true;
    }
  return false;
}
bool AnimGraphEditor::StateRim(int i, float& x, float& y) const {
  for (const Box& b : boxes_)
    if (b.index == i) {
      x = b.x + b.w - 3, y = b.y + b.h * 0.5f;
      return true;
    }
  return false;
}
bool AnimGraphEditor::NodeCenter(int i, float& x, float& y) const { return StateCenter(i, x, y); }
bool AnimGraphEditor::PinPoint(int i, int pin, float& x, float& y) const { // where a wire ends: the node's side, at the pin's height
  auto d = Doc();
  const float head = d && i >= 0 && (size_t)i < d->pose.size() ? HeadOf(d->pose[i]) : ns::kHeader;
  for (const Box& b : boxes_)
    if (b.index == i) {
      if (pin < 0) x = b.x + b.w, y = b.y + head * 0.5f * zoom;
      else x = b.x, y = b.y + (head + ns::kRow * pin + ns::kRow * 0.5f) * zoom;
      return true;
    }
  return false;
}
bool AnimGraphEditor::Fits(std::string* why) const {
  for (const Control& c : controls_)
    if (c.x < vx_ - 0.5f || c.x + c.w > vx_ + vw_ + 0.5f) {
      if (why) *why = c.name + " clipped";
      return false;
    }
  if (!overflow_.empty() && std::none_of(controls_.begin(), controls_.end(), [](const Control& c) { return c.name == "more"; })) {
    if (why) *why = "no » for " + overflow_[0];
    return false;
  }
  if (nodeOverlap_ > 0) {
    if (why) *why = std::format("{} node pair(s) over each other", nodeOverlap_);
    return false;
  }
  if (textCut_ > 0) {
    if (why) *why = std::format("{} node text(s) cut with an ellipsis", textCut_);
    return false;
  }
  return true;
}

int AnimGraphEditor::HitBox(float x, float y) const {
  for (auto it = boxes_.rbegin(); it != boxes_.rend(); ++it)
    if (x >= it->x && y >= it->y && x < it->x + it->w && y < it->y + it->h) return it->index;
  return -1;
}
int AnimGraphEditor::HitArrow(float x, float y) const {
  for (const Arrow& a : arrows_)
    if (std::hypot(x - a.mx, y - a.my) <= 9) return a.index;
  return -1;
}
int AnimGraphEditor::HitPin(float x, float y, bool output) const {
  auto d = Doc();
  if (!d) return -1;
  const float inset = ns::kPinInset * zoom;
  for (const Box& b : boxes_) {
    if ((size_t)b.index >= d->pose.size()) continue;
    const float head = HeadOf(d->pose[b.index]);
    if (output) { // the pin sits inside the node's right side
      if (d->pose[b.index].op != Op::Output && std::hypot(x - (b.x + b.w - inset), y - (b.y + head * 0.5f * zoom)) <= 11) return b.index * 16 + 15;
    } else {
      const size_t pins = d->pose[b.index].InputPins().size();
      for (size_t k = 0; k < pins && k < 15; ++k)
        if (std::fabs(x - (b.x + inset)) <= 12 && std::fabs(y - (b.y + (head + ns::kRow * k + ns::kRow * 0.5f) * zoom)) <= ns::kRow * 0.5f * zoom) return b.index * 16 + (int)k;
    }
  }
  return -1;
}

// ---- menus and controls ----
void AnimGraphEditor::OpenCanvasMenu(EditorModel& model, UIContext& ui, float x, float y) {
  auto d = Doc();
  if (!d) return;
  EditorModel* m = &model;
  const float gx = ToGraphX(x), gy = ToGraphY(y);
  std::vector<UIContext::MenuItem> items;
  if (Shown(*d)) {
    items.push_back({"상태 추가", [this, m, gx, gy] { AddState(*m, "State", gx, gy); }});
    items.push_back({"컨듀잇 추가", [this, m, gx, gy] { AddState(*m, "Conduit", gx, gy, true); }});
    for (const AnimGraphDef::Machine& mm : d->machines)
      if (&mm != Shown(*d)) {
        const std::string nm = mm.name;
        items.push_back({"상태 머신 상태: " + nm, [this, m, gx, gy, nm] { AddState(*m, nm, gx, gy, false, nm); }});
      }
    items.push_back({"화면에 맞추기", [this] { FitView(); }, true, false, "F"});
    ui.OpenGroupedMenu(x, y, std::move(items), {}, {"화면에 맞추기"});
    return;
  }
  for (Op op : {Op::BlendBool, Op::BlendInt, Op::Layered, Op::Slot, Op::TwoBoneIK, Op::LookAt, Op::Fabrik, Op::FootPlacement})
    items.push_back({OpKorean(op), [this, m, op, gx, gy] { AddNode(*m, op, gx, gy); }});
  for (const AnimGraphDef::Machine& mm : d->machines) {
    const std::string nm = mm.name;
    items.push_back({"상태 머신: " + nm, [this, m, gx, gy, nm] { AddNode(*m, Op::Machine, gx, gy, nm); }});
  }
  items.push_back({"새 상태 머신", [this, m, gx, gy] { AddNode(*m, Op::Machine, gx, gy, "Machine"); }});
  items.push_back({"화면에 맞추기", [this] { FitView(); }, true, false, "F"});
  ui.OpenGroupedMenu(x, y, std::move(items), {}, {"화면에 맞추기"}); // with a search box (Unreal's node search)
}

void AnimGraphEditor::FitView() {
    auto d = Doc();
    if (!d) return;
    float lo[2] = {1e9f, 1e9f}, hi[2] = {-1e9f, -1e9f};
    auto add = [&](float x, float y, float w, float h) { lo[0] = std::min(lo[0], x), lo[1] = std::min(lo[1], y), hi[0] = std::max(hi[0], x + w), hi[1] = std::max(hi[1], y + h); };
    if (const AnimGraphDef::Machine* m = Shown(*d))
      for (const AnimGraphDef::State& s : m->states) add(s.x - 180, s.y, kStateW + 180, kStateH);
    else
      for (const AnimGraphDef::PoseNode& n : d->pose) add(n.x, n.y, kNodeW, HeightOf(n));
    if (lo[0] > hi[0]) return;
    zoom = std::clamp(std::min((vw_ - 60) / (hi[0] - lo[0]), (vh_ - barH_ - 60) / (hi[1] - lo[1])), 0.3f, 1.5f);
    panX = (vw_ / zoom - (hi[0] - lo[0])) * 0.5f - lo[0];
    panY = ((vh_ - barH_) / zoom - (hi[1] - lo[1])) * 0.5f - lo[1];
}

void AnimGraphEditor::Press(const std::string& name, EditorModel& model, UIContext& ui) {
  float cx = vx_, cy = vy_ + barH_;
  for (const Control& c : controls_)
    if (c.name == name) cx = c.x, cy = c.y + c.h;
  if (name == "graph.new") NewGraph(model, debugObject_ ? debugObject_() : std::string());
  else if (name == "graph") {
    std::vector<UIContext::MenuItem> items{{"애님 그래프", {}, true, false, {}, true}};
    for (const std::string& p : AnimAssets::Instance().List(".animgraph")) items.push_back({Stem(p), [this, p] { Open(p); }, true, p == path});
    EditorModel* m = &model;
    items.push_back({"새 애님 그래프 만들기", [this, m] { NewGraph(*m, debugObject_ ? debugObject_() : std::string()); }});
    ui.OpenMenu(cx, cy, std::move(items));
  } else if (name == "crumb.root") OpenMachine(-1);
  else if (name == "add") OpenCanvasMenu(model, ui, vx_ + vw_ * 0.5f, vy_ + vh_ * 0.4f);
  else if (name == "fit") FitView();
  else if (name == "arrange") Arrange(model);
  else if (name == "more") {
    std::vector<UIContext::MenuItem> items;
    EditorModel* m = &model;
    UIContext* u = &ui;
    for (const std::string& o : overflow_) {
      const std::string label = o == "graph" ? "애님 그래프 고르기" : o == "add" ? (machine >= 0 ? "상태 추가" : "노드 추가") : o == "fit" ? "화면에 맞추기" : o == "arrange" ? "노드 정렬" : "AnimGraph로";
      items.push_back({label, [this, m, u, o] { Press(o, *m, *u); }});
    }
    ui.OpenMenu(cx - 150, cy, std::move(items));
  }
}

// ---- input ----
bool AnimGraphEditor::HandleMouse(const InputEvent& ev, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  const bool inside = ev.x >= vx_ && ev.y >= vy_ && ev.x < vx_ + vw_ && ev.y < vy_ + vh_;
  auto d = Doc();
  if (ev.type == T::MouseMove) {
    if (std::hypot(ev.x - downX_, ev.y - downY_) > 4) moved_ = true;
    if (drag_ == Drag::Pan) {
      panX += (ev.x - mouseX_) / zoom;
      panY += (ev.y - mouseY_) / zoom;
    }
    mouseX_ = ev.x, mouseY_ = ev.y;
    std::string over;
    for (const Control& c : controls_)
      if (ev.x >= c.x && ev.y >= c.y && ev.x < c.x + c.w && ev.y < c.y + c.h) over = c.name;
    hover_ = over;
    return drag_ != Drag::None;
  }
  if (ev.type == T::MouseUp && drag_ != Drag::None) {
    const Drag was = drag_;
    drag_ = Drag::None;
    if (!d) return true;
    if (was == Drag::Pan) {
      if (!moved_ && ev.button == 3) { // a right click (no drag): the menu for what is under the pointer
        const int box = HitBox(ev.x, ev.y), arrow = HitArrow(ev.x, ev.y);
        EditorModel* m = &model;
        if (arrow >= 0 && Shown(*d)) {
          sel = Sel::Transition, index = arrow;
          ui.OpenGroupedMenu(ev.x, ev.y, {{"전환 삭제", [this, m] { RemoveSelected(*m); }}}, {"전환 삭제"});
        } else if (box >= 0) {
          sel = Shown(*d) ? Sel::State : Sel::Node, index = box;
          std::vector<UIContext::MenuItem> items;
          if (Shown(*d)) items.push_back({"진입 상태로", [this, m, box] { SetEntry(*m, box); }});
          items.push_back({"삭제", [this, m] { RemoveSelected(*m); }, true, false, "Delete"});
          ui.OpenGroupedMenu(ev.x, ev.y, std::move(items), {"진입 상태로", "삭제"});
        } else OpenCanvasMenu(model, ui, ev.x, ev.y);
      }
      return true;
    }
    if (was == Drag::Move && moved_) {
      AnimGraphDef nd = *d;
      if (machine >= 0 && (size_t)machine < nd.machines.size() && (size_t)dragIndex_ < nd.machines[machine].states.size()) {
        nd.machines[machine].states[dragIndex_].x = std::round(ToGraphX(ev.x) - dragDX_);
        nd.machines[machine].states[dragIndex_].y = std::round(ToGraphY(ev.y) - dragDY_);
        Write(model, nd, "Move state");
      } else if (machine < 0 && (size_t)dragIndex_ < nd.pose.size()) {
        nd.pose[dragIndex_].x = std::round(ToGraphX(ev.x) - dragDX_);
        nd.pose[dragIndex_].y = std::round(ToGraphY(ev.y) - dragDY_);
        Write(model, nd, "Move node");
      }
    } else if (was == Drag::Link) {
      const int to = HitBox(ev.x, ev.y);
      if (to >= 0 && to != dragIndex_) AddTransition(model, dragIndex_, to);
    } else if (was == Drag::Wire) {
      const int hit = HitPin(ev.x, ev.y, false);
      if (hit >= 0) Connect(model, dragIndex_, hit / 16, hit % 16);
    }
    return true;
  }
  if (!inside) return false;
  if (ev.type == T::Wheel) {
    const float gx = ToGraphX(ev.x), gy = ToGraphY(ev.y);
    zoom = std::clamp(zoom * std::pow(1.15f, ev.wheel), 0.3f, 2.f);
    panX = (ev.x - vx_) / zoom - gx;
    panY = (ev.y - vy_ - barH_) / zoom - gy;
    return true;
  }
  if (ev.type == T::MouseUp) return true;
  if (ev.type != T::MouseDown) return false;
  downX_ = ev.x, downY_ = ev.y, mouseX_ = ev.x, mouseY_ = ev.y, moved_ = false;
  if (ev.button == 1 && host && host->PressModeBar(ev.x, ev.y, model, ui)) return true;
  for (const Control& c : controls_)
    if (ev.x >= c.x && ev.y >= c.y && ev.x < c.x + c.w && ev.y < c.y + c.h) {
      if (ev.button == 1) Press(c.name, model, ui);
      return true;
    }
  if (ev.y < vy_ + barH_ || !d) return true;
  if (ev.button == 3 || ev.button == 2) {
    drag_ = Drag::Pan;
    return true;
  }
  if (ev.button != 1) return true;
  if (machine < 0) {
    const int out = HitPin(ev.x, ev.y, true);
    if (out >= 0) {
      drag_ = Drag::Wire, dragIndex_ = out / 16;
      return true;
    }
  }
  if (Shown(*d)) {
    const int a = HitArrow(ev.x, ev.y);
    if (a >= 0) {
      sel = Sel::Transition, index = a;
      return true;
    }
  }
  const int box = HitBox(ev.x, ev.y);
  if (box < 0) {
    sel = Sel::None, index = -1;
    drag_ = Drag::Pan; // a left drag on the empty canvas pans too
    return true;
  }
  const bool dbl = box == lastClickIndex_ && clock_ - lastClick_ < 0.35;
  lastClick_ = clock_, lastClickIndex_ = box;
  if (const AnimGraphDef::Machine* m = Shown(*d)) {
    sel = Sel::State, index = box;
    if (dbl && m->states[box].IsMachine()) {
      OpenMachine(d->FindMachine(m->states[box].machine));
      return true;
    }
    const Box* b = nullptr;
    for (const Box& x : boxes_)
      if (x.index == box) b = &x;
    const bool rim = b && (ev.x - b->x < 7 || b->x + b->w - ev.x < 7 || ev.y - b->y < 6 || b->y + b->h - ev.y < 6);
    drag_ = rim ? Drag::Link : Drag::Move;
    dragIndex_ = box;
    dragDX_ = ToGraphX(ev.x) - m->states[box].x, dragDY_ = ToGraphY(ev.y) - m->states[box].y;
  } else {
    sel = Sel::Node, index = box;
    if (dbl && d->pose[box].op == Op::Machine) {
      OpenMachine(d->pose[box].machineIndex >= 0 ? d->pose[box].machineIndex : d->FindMachine(d->pose[box].machine));
      return true;
    }
    drag_ = Drag::Move, dragIndex_ = box;
    dragDX_ = ToGraphX(ev.x) - d->pose[box].x, dragDY_ = ToGraphY(ev.y) - d->pose[box].y;
  }
  return true;
}

void AnimGraphEditor::HandleEvents(std::vector<InputEvent>& events, EditorModel& model, UIContext& ui, bool textFocused) {
  using T = InputEvent::Type;
  if (!Shown() || ui.ModalOpen()) return;
  std::erase_if(events, [&](const InputEvent& ev) {
    const bool over = mouseX_ >= vx_ && mouseY_ >= vy_ && mouseX_ < vx_ + vw_ && mouseY_ < vy_ + vh_;
    if (ev.type == T::KeyDown) {
      if (textFocused || !over || ev.ctrl || ev.alt) return false;
      if (ev.key == Key::Delete && model.playing == false) return RemoveSelected(model) || true;
      if (ev.key == Key::F) {
        Press("fit", model, ui);
        return true;
      }
      return false;
    }
    if (ev.type == T::KeyUp || ev.type == T::Text || ev.type == T::TextEditing) return false;
    if (model.playing && ev.type == T::MouseDown && ev.button == 1) { // while playing: look, pan and zoom only
      const bool inCanvas = ev.x >= vx_ && ev.y >= vy_ + barH_ && ev.x < vx_ + vw_ && ev.y < vy_ + vh_;
      if (inCanvas) {
        downX_ = ev.x, downY_ = ev.y, mouseX_ = ev.x, mouseY_ = ev.y, moved_ = false;
        drag_ = Drag::Pan;
        return true;
      }
    }
    if (drag_ == Drag::None && HandleMine(ev, model, ui)) return true;
    return HandleMouse(ev, model, ui);
  });
}

// ---- drawing ----
void AnimGraphEditor::Draw(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  vx_ = w.x, vy_ = w.y, vw_ = w.w, vh_ = w.h;
  const float fs = t.FontSize("caption", 12);
  controls_.clear();
  textCut_ = 0;
  nodeOverlap_ = 0;
  b.Rect(w.x, w.y, w.w, w.h, t.C("canvas"));
  b.PushClip(w.x, w.y, w.w, w.h);
  // canvas grid
  const float step = 32 * zoom;
  if (step > 8) // faint dots (design A)
    for (float gy = std::fmod(panY * zoom, step); gy < w.h - barH_; gy += step)
      for (float gx = std::fmod(panX * zoom, step); gx < w.w; gx += step) b.Rect(w.x + gx - 1, w.y + barH_ + gy - 1, 2, 2, Alpha(t.C("line-strong"), 0.55f), 1);
  auto d = Doc();
  if (d) {
    if (Shown(*d)) DrawMachine(ui, *d);
    else DrawPose(ui, *d);
  } else {
    boxes_.clear(), arrows_.clear();
    ui.Text(w.x + 14, w.y + barH_ + 14, fs, t.C("fg-dim"), ui.FitText(fs, "열린 애님 그래프가 없습니다 · 캐릭터의 상태 전환(걷기 → 점프)은 여기서 만듭니다", w.w - 28));
    { // the next step as a button (UI polish: empty states say what to do)
      const char* label = "새 애님 그래프 만들기";
      const float bw = ui.Measure(fs, label) + 28, bh = 26, bx = w.x + 14, by = w.y + barH_ + 40;
      const bool hot = hover_ == "graph.new";
      b.Rect(bx, by, bw, bh, t.C("focus"), 4, hot ? 1.5f : 1.f, hot ? t.C("fg") : t.C("focus"));
      ui.Text(bx + 14, by + (bh - fs) * 0.5f - 1, fs, t.C("on-accent"), label);
      controls_.push_back({"graph.new", "", bx, by, bw, bh});
    }
  }
  // toolbar: graph dropdown, breadcrumb, add, fit; "»" for what does not fit
  b.Rect(w.x, w.y, w.w, barH_, t.C("win"));
  b.Rect(w.x, w.y + barH_ - 1, w.w, 1, t.C("line"));
  struct Item { std::string name, label, tip; float w; int kind; }; // 1 dropdown, 3 text button
  const std::string gl = d ? Stem(path) : std::string("애님 그래프 없음");
  std::vector<Item> items{{"graph", gl, "애님 그래프 고르기·새로 만들기", ui.Measure(fs, gl) + 30, 1}};
  if (d) {
    items.push_back({"crumb.root", "AnimGraph", "애님 그래프 (포즈 그래프)", ui.Measure(fs, "AnimGraph") + 16, 3});
    if (const AnimGraphDef::Machine* m = Shown(*d)) items.push_back({"crumb.machine", "> " + m->name, "상태 머신", ui.Measure(fs, "> " + m->name) + 16, 3});
    const std::string add = machine >= 0 ? "+ 상태" : "+ 노드";
    items.push_back({"add", add, machine >= 0 ? "상태 추가 (오른쪽 클릭도 됨)" : "노드 추가 (오른쪽 클릭도 됨)", ui.Measure(fs, add) + 30, 1});
    items.push_back({"fit", "맞춤", "화면에 맞추기 (F)", ui.Measure(fs, "맞춤") + 16, 3});
    if (machine < 0) items.push_back({"arrange", "정렬", "노드를 왼쪽에서 오른쪽으로 펴기 (서로 겹치지 않게)", ui.Measure(fs, "정렬") + 16, 3});
  }
  float x = w.x + 6;
  const float y = w.y + 4, h = barH_ - 8;
  if (host) x += host->DrawModeBar(ui, x, y, h, std::max(w.w - 12 - 36, 60.f)) + 8; // the mode switch comes first
  float total = x - w.x;
  for (const Item& it : items) total += it.w + 4;
  const float limit = w.x + w.w - 6 - (total > w.w - 6 ? 32 : 0);
  overflow_.clear();
  for (const Item& it : items) {
    if (!overflow_.empty() || x + it.w > limit) {
      overflow_.push_back(it.name);
      continue;
    }
    const bool on = (it.name == "crumb.root" && machine < 0) || it.name == "crumb.machine";
    b.Rect(x, y, it.w, h, on ? Alpha(t.C("focus"), 0.25f) : hover_ == it.name ? t.C("raise-hover") : t.C("raise"), 4);
    ui.Text(x + 8, y + (h - fs) * 0.5f - 1, fs, t.C("fg"), ui.FitText(fs, it.label, it.w - (it.kind == 1 ? 30 : 14)));
    if (it.kind == 1) TriDown(b, x + it.w - 16, y + h * 0.5f - 2, 8, 5, t.C("fg"));
    controls_.push_back({it.name, it.tip, x, y, it.w, h});
    x += it.w + 4;
  }
  if (!overflow_.empty()) {
    const float mx = w.x + w.w - 34;
    b.Rect(mx, y, 28, h, t.C("raise"), 4);
    ui.Text(mx + 9, y + (h - fs) * 0.5f - 1, fs, t.C("fg"), "»");
    controls_.push_back({"more", "더 보기", mx, y, 28, h});
  }
  if (statusTime_ > 0 && !status.empty()) {
    const float sw = ui.Measure(fs, status) + 16;
    b.Rect(w.x + 8, w.y + w.h - 30, sw, 22, Alpha(t.C("raise"), 0.95f), 4);
    ui.Text(w.x + 16, w.y + w.h - 30 + (22 - fs) * 0.5f - 1, fs, t.C("fg"), status);
  }
  if (live_) {
    const std::string lbl = "플레이 중 · 실시간";
    const float lw = ui.Measure(fs, lbl) + 16;
    b.Rect(w.x + w.w - lw - 8, w.y + barH_ + 8, lw, 22, t.C("focus"), 4);
    ui.Text(w.x + w.w - lw, w.y + barH_ + 8 + (22 - fs) * 0.5f - 1, fs, t.C("on-accent"), lbl);
  }
  if (!hover_.empty())
    for (const Control& c : controls_)
      if (c.name == hover_ && !c.tip.empty()) {
        const float tw = ui.Measure(fs, c.tip) + 16, tx = std::min(c.x, w.x + w.w - tw - 2);
        b.Rect(tx, c.y + c.h + 4, tw, fs + 12, t.C("raise"), 4, 1, t.C("line-strong"));
        ui.Text(tx + 8, c.y + c.h + 9, fs, t.C("fg"), c.tip);
      }
  b.PopClip();
}

void AnimGraphEditor::DrawMachine(UIContext& ui, const AnimGraphDef& d) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("caption", 12); // text stays readable at any zoom; boxes keep a minimum size
  const AnimGraphDef::Machine& m = *Shown(d);
  boxes_.clear();
  arrows_.clear();
  // live state from the running animator
  const AnimationSystem* sys = live_ ? AnimationSystem::Active() : host ? host->PreviewSystem() : nullptr; // Play, else the preview
  const int layer = d.OutputNode() >= 0 ? machine : machine == 0 ? 0 : -1;
  const AnimatorRuntime* rt = sys && debugObject_ && layer >= 0 ? sys->RuntimeOf(debugObject_(), (size_t)layer) : nullptr;
  if (rt && !rt->Graph()) rt = nullptr;
  const int active = rt ? rt->Current().state : -1, next = rt && rt->Fading() ? rt->Next().state : -1;
  float W = std::max(kStateW * zoom, 110.f), H = std::max(kStateH * zoom, fs * 2 + 14);
  for (size_t i = 0; i < m.states.size(); ++i) // zoomed far out: the readable minimum gives way where it would cover a neighbour
    for (size_t j = i + 1; j < m.states.size(); ++j) {
      const float dx = std::abs(m.states[i].x - m.states[j].x) * zoom, dy = std::abs(m.states[i].y - m.states[j].y) * zoom;
      if (dx >= W || dy >= H) continue;
      if (dy > kStateH * zoom) H = std::max(kStateH * zoom, dy - 4);
      else if (dx > kStateW * zoom) W = std::max(kStateW * zoom, dx - 4);
    }
  for (size_t i = 0; i < m.states.size(); ++i) {
    float sx = ToScreenX(m.states[i].x), sy = ToScreenY(m.states[i].y);
    if (drag_ == Drag::Move && dragIndex_ == (int)i && moved_) sx = mouseX_ - dragDX_ * zoom, sy = mouseY_ - dragDY_ * zoom;
    boxes_.push_back({(int)i, sx, sy, W, m.states[i].conduit ? H * 0.7f : H});
  }
  for (size_t i = 0; i < boxes_.size(); ++i)
    for (size_t j = i + 1; j < boxes_.size(); ++j) {
      const Box &p = boxes_[i], &q = boxes_[j];
      if (p.x < q.x + q.w - 1 && q.x < p.x + p.w - 1 && p.y < q.y + q.h - 1 && q.y < p.y + p.h - 1) ++nodeOverlap_;
    }
  auto boxOf = [&](int i) -> const Box* { return i >= 0 && (size_t)i < boxes_.size() ? &boxes_[i] : nullptr; };
  // entry and any-state pills
  float minX = 1e9f, minY = 1e9f;
  for (const Box& bx : boxes_) minX = std::min(minX, bx.x), minY = std::min(minY, bx.y);
  if (const Box* e = boxOf(m.entry)) {
    const float ex = e->x - 110 * zoom, ey = e->y + e->h * 0.5f - 12;
    b.Rect(ex, ey, 70 * zoom, 24, t.C("ok"), 12);
    ui.Text(ex + 10, ey + (24 - fs) * 0.5f - 1, fs, t.C("on-accent"), "Entry");
    b.Line(ex + 70 * zoom, ey + 12, e->x, ey + 12, 2, t.C("ok"));
  }
  const bool anyState = std::any_of(m.transitions.begin(), m.transitions.end(), [](const AnimGraphDef::Transition& tr) { return tr.from < 0; });
  const float anyX = minX - 110 * zoom, anyY = minY - 60 * zoom;
  if (anyState) {
    b.Rect(anyX, anyY, 92 * zoom, 24, t.C("raise"), 12, 1, t.C("line-strong"));
    ui.Text(anyX + 8, anyY + (24 - fs) * 0.5f - 1, fs, t.C("fg"), "Any State");
  }
  // transitions: arrows between the boxes' edges, a round icon in the middle to select
  for (size_t i = 0; i < m.transitions.size(); ++i) {
    const AnimGraphDef::Transition& tr = m.transitions[i];
    const Box* to = boxOf(tr.to);
    if (!to) continue;
    float ax, ay, aw, ah;
    if (const Box* fr = boxOf(tr.from)) ax = fr->x, ay = fr->y, aw = fr->w, ah = fr->h;
    else if (tr.from < 0) ax = anyX, ay = anyY, aw = 92 * zoom, ah = 24;
    else continue;
    float cx0 = ax + aw * 0.5f, cy0 = ay + ah * 0.5f, cx1 = to->x + to->w * 0.5f, cy1 = to->y + to->h * 0.5f;
    const bool back = std::any_of(m.transitions.begin(), m.transitions.end(), [&](const AnimGraphDef::Transition& o) { return o.from == tr.to && o.to == tr.from; });
    if (back) { // two-way: each its own side
      const float dx = cx1 - cx0, dy = cy1 - cy0, l = std::max(std::hypot(dx, dy), 1.f);
      cx0 += -dy / l * 7, cy0 += dx / l * 7, cx1 += -dy / l * 7, cy1 += dx / l * 7;
    }
    float x0, y0, x1, y1;
    Clip(cx0, cy0, aw * 0.5f, ah * 0.5f, cx1, cy1, x0, y0);
    Clip(cx1, cy1, to->w * 0.5f, to->h * 0.5f, cx0, cy0, x1, y1);
    const bool taking = rt && rt->Fading() && rt->LastTransition() == (int)i;
    const bool selected = sel == Sel::Transition && index == (int)i;
    const Color col = taking ? t.C("focus") : selected ? t.C("fg") : t.C("fg-dim");
    b.Line(x0, y0, x1, y1, taking ? 3.f : 1.8f, col);
    const float dx = x1 - x0, dy = y1 - y0, l = std::max(std::hypot(dx, dy), 1.f), ux = dx / l, uy = dy / l;
    const float head[4][2] = {{x1, y1}, {x1 - ux * 11 - uy * 6, y1 - uy * 11 + ux * 6}, {x1 - ux * 11 + uy * 6, y1 - uy * 11 - ux * 6}, {x1, y1}};
    b.Quad(head, col);
    const float mx = (x0 + x1) * 0.5f, my = (y0 + y1) * 0.5f;
    b.Rect(mx - 7, my - 7, 14, 14, selected || taking ? t.C("focus") : t.C("raise"), 7, 1.2f, col);
    if (tr.automatic) ui.Text(mx - 3, my - fs * 0.5f - 1, fs - 2, t.C("fg"), "A");
    if (taking) { // the blend's progress along the arrow
      const float f = rt->FadeWeight();
      b.Rect(mx - 18, my + 10, 36, 4, t.C("line"), 2);
      b.Rect(mx - 18, my + 10, 36 * f, 4, t.C("focus"), 2);
    }
    arrows_.push_back({(int)i, x0, y0, x1, y1, mx, my});
  }
  if (drag_ == Drag::Link)
    if (const Box* fr = boxOf(dragIndex_)) b.Line(fr->x + fr->w * 0.5f, fr->y + fr->h * 0.5f, mouseX_, mouseY_, 2, t.C("focus"));
  // states
  for (const Box& bx : boxes_) {
    const AnimGraphDef::State& s = m.states[bx.index];
    const bool selected = sel == Sel::State && index == bx.index;
    const bool on = bx.index == active, entering = bx.index == next;
    ns::Marks marks;
    marks.selected = selected, marks.running = on, marks.hovered = entering;
    std::string sub = s.conduit ? std::string() : s.IsMachine() ? "State Machine · " + s.machine : s.IsBlend() ? "Blend Space · " + s.blendX : s.clip.empty() ? s.name : s.clip;
    if (!s.conduit && !s.slot.empty()) sub += " · Slot " + s.slot;
    ns::Node(b, ui, bx.x, bx.y, bx.w, bx.h, bx.h, zoom, ns::Kind::State, s.name, bx.h >= ns::kHeaderSub * zoom * 0.95f ? sub : std::string(), marks);
    if (ns::ShowTitle(zoom) && zoom >= 0.75f) {
      const float pad = std::max(3.f, 10 * zoom);
      if (ui.Measure(ns::TitleSize(ui, zoom), s.name) > bx.w - 2 * pad + 0.5f) ++textCut_;
      if (!sub.empty() && ui.Measure(ns::LabelSize(ui, zoom) - 1, sub) > bx.w - 2 * pad + 0.5f) ++textCut_;
    }
    if (on && rt) { // where it is in its clip
      const float f = rt->Current().duration > 0 ? std::clamp(rt->Current().time / rt->Current().duration, 0.f, 1.f) : 0.f;
      b.Rect(bx.x + 8, bx.y + bx.h - 6, (bx.w - 16) * f, 3, t.C("on-accent"), 1.5f);
    }
  }
}

void AnimGraphEditor::DrawPose(UIContext& ui, const AnimGraphDef& d) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("caption", 12); // text stays readable at any zoom; boxes keep a minimum size
  boxes_.clear();
  arrows_.clear();
  const AnimationSystem* sys = live_ ? AnimationSystem::Active() : host ? host->PreviewSystem() : nullptr;
  const std::string obj = debugObject_ ? debugObject_() : std::string();
  if (d.pose.empty()) {
    ui.Text(vx_ + 14, vy_ + barH_ + 14, fs, t.C("fg-dim"), ui.FitText(fs, "이 그래프는 첫 상태 머신 + 레이어로 섞입니다 · 오른쪽 클릭으로 노드를 추가하면 포즈 그래프가 됩니다", vw_ - 28));
    for (size_t m = 0; m < d.machines.size(); ++m) { // still lets the machines be opened
      const float sx = ToScreenX(0), sy = ToScreenY(60.f * m + 40);
      boxes_.push_back({(int)m, sx, sy, kNodeW * zoom, ns::kHeader * zoom});
    }
  }
  for (size_t i = 0; i < d.pose.size(); ++i) {
    const AnimGraphDef::PoseNode& n = d.pose[i];
    float sx = ToScreenX(n.x), sy = ToScreenY(n.y);
    if (drag_ == Drag::Move && dragIndex_ == (int)i && moved_) sx = mouseX_ - dragDX_ * zoom, sy = mouseY_ - dragDY_ * zoom;
    boxes_.push_back({(int)i, sx, sy, kNodeW * zoom, HeightOf(n) * zoom});
  }
  // wires first (smooth curves from a node's right side to the next one's left side), the nodes over them
  std::vector<char> used(d.pose.size(), 0); // outputs that feed something
  for (size_t i = 0; i < d.pose.size(); ++i)
    for (size_t k = 0; k < d.pose[i].inputs.size(); ++k) {
      const int src = d.FindPose(d.pose[i].inputs[k]);
      float x0, y0, x1, y1;
      if (src < 0 || !PinPoint(src, -1, x0, y0) || !PinPoint((int)i, (int)k, x1, y1)) continue;
      used[src] = 1;
      const bool hot = sel == Sel::Node && (index == src || index == (int)i);
      const float th = (hot ? 2.6f : 1.8f) * std::max(zoom, 0.7f);
      const Color col = hot ? t.C("focus") : ns::TypeColor("pose");
      if (x1 < x0 + 40 * zoom) { // the target is not to the right of its source: go round, under both nodes (never through them)
        float bottom = std::max(y0, y1);
        for (const Box& bx : boxes_)
          if (bx.index == src || bx.index == (int)i) bottom = std::max(bottom, bx.y + bx.h);
        const float lane = 16 * zoom, yb = bottom + lane;
        ns::Wire(b, {{x0, y0}, {x0 + lane, y0}, {x0 + lane, yb}, {x1 - lane, yb}, {x1 - lane, y1}, {x1, y1}}, 10 * zoom, th, col);
      } else ns::Curve(b, x0, y0, x1, y1, th, col);
    }
  if (drag_ == Drag::Wire) {
    float x0, y0;
    if (PinPoint(dragIndex_, -1, x0, y0)) ns::Curve(b, x0, y0, mouseX_, mouseY_, 2, t.C("focus"));
  }
  for (size_t i = 0; i < boxes_.size() && !d.pose.empty(); ++i)
    for (size_t j = i + 1; j < boxes_.size(); ++j) {
      const Box &p = boxes_[i], &q = boxes_[j];
      if (p.x < q.x + q.w - 1 && q.x < p.x + p.w - 1 && p.y < q.y + q.h - 1 && q.y < p.y + p.h - 1) ++nodeOverlap_;
    }
  const float ts = ns::TitleSize(ui, zoom), ss = ns::LabelSize(ui, zoom) - 1, pad = std::max(3.f, 10 * zoom);
  auto cut = [&](float size, const std::string& text, float room) { // a text the node would have to shorten
    if (zoom >= 0.75f && ui.Measure(size, text) > room + 0.5f) ++textCut_; // zoomed far out, a long name is shortened on purpose
  };
  for (const Box& bx : boxes_) {
    if (d.pose.empty()) {
      ns::Node(b, ui, bx.x, bx.y, bx.w, bx.h, bx.h, zoom, ns::Kind::State, "State Machine · " + d.machines[bx.index].name);
      continue;
    }
    const AnimGraphDef::PoseNode& n = d.pose[bx.index];
    std::string info; // what the node does (and, playing, its live value)
    if (n.op == Op::Machine) {
      info = n.machine;
      if (sys && n.machineIndex >= 0)
        if (const AnimatorRuntime* r = sys->RuntimeOf(obj, (size_t)n.machineIndex); r && r->Graph()) info += " · " + r->StateName();
    } else if (n.op == Op::BlendBool || n.op == Op::BlendInt) {
      info = n.var;
      if (sys && n.op == Op::BlendBool) {
        const float w = sys->PoseNodeWeight(obj, bx.index);
        if (w >= 0) info += std::format(" · True {:.0f}%", w * 100.f);
      }
    } else if (n.op == Op::Layered) info = (n.fromBone.empty() ? std::string("뼈 없음") : n.fromBone) + (n.additive ? " · Additive" : "");
    else if (n.op == Op::Slot) info = n.slot;
    else if (n.op == Op::TwoBoneIK || n.op == Op::LookAt || n.op == Op::Fabrik) info = n.bone + (n.target.empty() ? "" : " → " + n.target);
    else if (n.op == Op::FootPlacement) info = n.bones.size() == 2 ? n.bones[0] + " · " + n.bones[1] : std::string("LeftFoot · RightFoot");
    const ns::Kind kind = n.op == Op::Output ? ns::Kind::Output : n.op == Op::Machine ? ns::Kind::State : ns::Kind::Pose;
    const float head = HeadOf(n) * zoom;
    ns::Marks marks;
    marks.selected = sel == Sel::Node && index == bx.index;
    marks.running = n.op == Op::Machine && sys && n.machineIndex >= 0 && sys->RuntimeOf(obj, (size_t)n.machineIndex) != nullptr;
    ns::Node(b, ui, bx.x, bx.y, bx.w, bx.h, head, zoom, kind, OpTitle(n.op), info, marks);
    if (ns::ShowTitle(zoom)) {
      cut(ts, OpTitle(n.op), bx.w - 2 * pad);
      if (!info.empty() && ns::ShowLabels(zoom)) cut(ss, info, bx.w - 2 * pad);
    }
    const float inset = ns::kPinInset * zoom;
    if (n.op != Op::Output) ns::Pin(b, ui, bx.x + bx.w - inset, bx.y + head * 0.5f, bx.x + bx.w, zoom, ns::PinShape::Pose, ns::TypeColor("pose"), used[bx.index] != 0);
    const std::vector<std::string> pins = n.InputPins();
    for (size_t k = 0; k < pins.size(); ++k) {
      const float py = bx.y + head + (ns::kRow * k + ns::kRow * 0.5f) * zoom;
      const bool wired = k < n.inputs.size() && !n.inputs[k].empty();
      ns::Pin(b, ui, bx.x + inset, py, bx.x, zoom, ns::PinShape::Pose, ns::TypeColor("pose"), wired);
      if (ns::ShowLabels(zoom)) {
        const float ls = std::max(6.f, ns::LabelSize(ui, zoom)), lx = bx.x + ns::kLabelGap * zoom;
        cut(ls, PinLabel(pins[k]), bx.x + bx.w - pad - lx);
        ui.Text(lx, py - ls * 0.5f - 1, ls, t.C("fg-dim"), ns::Fit(ui, PinLabel(pins[k]), ls, bx.x + bx.w - pad - lx));
      }
    }
  }
}

// ---- Details ----
void AnimGraphEditor::BuildDetails(EditorModel& model, UIContext& ui) {
  if (!details_) return;
  if (Widget* f = ui.Focused(); f && f->id.rfind("ag.d.", 0) == 0) return;
  const AnimationSystem* sys = live_ ? AnimationSystem::Active() : nullptr;
  std::string liveKey;
  if (sys && debugObject_)
    if (const AnimatorRuntime* r = sys->RuntimeOf(debugObject_(), 0))
      for (const auto& [n, v] : r->ParamsMap()) liveKey += std::format("{}={:.2f};", n, v);
  const std::string key = std::format("{}|{}|{}|{}|{}|{}|{}", path, machine, (int)sel, index, AnimAssets::Instance().Revision(), liveKey, varName);
  if (key == detailsKey_) return;
  detailsKey_ = key;
  details_->children.clear();
  EditorModel* m = &model;
  auto title = [&](const std::string& text, const std::string& tip) {
    auto& l = details_->Add(MakeLabel(text));
    l.fontSize = 15;
    l.tooltip = tip;
  };
  auto note = [&](const std::string& text) {
    auto& l = details_->Add(MakeLabel(text));
    l.fontSize = 12;
    l.variant = 1;
  };
  auto field = [&](const std::string& id, const std::string& label, const std::string& value, const std::string& tip, std::function<void(const std::string&)> commit) {
    auto& f = details_->Add(MakeField("ag.d." + id, label, value));
    f.tooltip = tip;
    f.onCommit = [commit](Widget& w) { commit(w.text2); };
  };
  auto choice = [&](const std::string& id, const std::string& label, std::vector<std::string> options, const std::string& value, const std::string& tip,
                    std::function<void(const std::string&)> commit) {
    if (std::find(options.begin(), options.end(), value) == options.end()) options.push_back(value);
    auto& c = details_->Add(MakeCombo("ag.d." + id, label, std::move(options), value));
    c.tooltip = tip;
    c.onChange = [commit](Widget& w) { commit(w.text2); };
  };
  auto toggle = [&](const std::string& id, const std::string& label, bool on, const std::string& tip, std::function<void(bool)> commit) {
    auto& c = details_->Add(MakeToggle("ag.d." + id, label, on));
    c.tooltip = tip;
    c.onChange = [commit](Widget& w) { commit(w.text2 == "true"); };
  };
  auto button = [&](const std::string& label, std::function<void()> run) {
    auto& bt = details_->Add(RaisedButton(ui, "ag.d.b" + std::to_string(details_->children.size()), label));
    bt.onClick = [run](Widget&) { run(); };
  };
  auto secs = [](float v) { return std::format("{:.3g}", v); };
  auto d = Doc();
  if (!d) {
    title("Details", "세부 정보");
    note("열린 애님 그래프가 없습니다");
    return;
  }
  std::vector<std::string> varNames;
  for (const AnimGraphDef::Var& v : d->vars) varNames.push_back(v.name);
  std::vector<std::string> clips;
  if (auto data = SkinnedModel(model.assets, d->skeleton))
    for (const AnimClip& c : data->clips) clips.push_back(c.name);
  const AnimGraphDef::Machine* mach = Shown(*d);
  if (mach && sel == Sel::State && index >= 0 && (size_t)index < mach->states.size()) {
    const AnimGraphDef::State s = mach->states[index];
    const int i = index;
    title(s.conduit ? "Conduit" : "State", s.conduit ? "컨듀잇: 들어오자마자 자기 전환 규칙으로 갈 곳을 정함" : "상태");
    auto set = [this, m, i, s](std::function<void(AnimGraphDef::State&, const std::string&)> f) {
      return [this, m, i, s, f](const std::string& v) {
        AnimGraphDef::State x = s;
        f(x, v);
        EditState(*m, i, x);
      };
    };
    field("name", "Name", s.name, "이름", set([](AnimGraphDef::State& x, const std::string& v) { x.name = v; }));
    if (!s.conduit && !s.IsBlend() && !s.IsMachine())
      choice("clip", "Clip", clips, s.clip.empty() ? s.name : s.clip, "클립", set([](AnimGraphDef::State& x, const std::string& v) { x.clip = v; }));
    if (s.IsBlend()) note(std::format("Blend Space · {}{} · 샘플 {}개 (파일에서 편집)", s.blendX, s.blendY.empty() ? "" : ", " + s.blendY, s.samples.size()));
    if (s.IsMachine()) {
      std::vector<std::string> ms;
      for (const AnimGraphDef::Machine& mm : d->machines)
        if (mm.name != mach->name) ms.push_back(mm.name);
      choice("machine", "Machine", ms, s.machine, "이 상태가 돌리는 상태 머신 (두 번 클릭하면 열림)", set([](AnimGraphDef::State& x, const std::string& v) { x.machine = v; }));
    }
    if (!s.conduit) {
      toggle("loop", "Loop", s.loop, "반복", [this, m, i, s](bool on) { AnimGraphDef::State x = s; x.loop = on; EditState(*m, i, x); });
      field("speed", "Speed", secs(s.speed), "재생 속도", set([](AnimGraphDef::State& x, const std::string& v) { x.speed = Num(v, x.speed); }));
      field("slot", "Slot", s.slot, "슬롯: 이 슬롯의 몽타주가 이 상태의 포즈 위에서 재생", set([](AnimGraphDef::State& x, const std::string& v) { x.slot = v; }));
    }
    if (mach->entry != i) button("진입 상태로", [this, m, i] { SetEntry(*m, i); });
    button("삭제", [this, m] { RemoveSelected(*m); });
    return;
  }
  if (mach && sel == Sel::Transition && index >= 0 && (size_t)index < mach->transitions.size()) {
    const AnimGraphDef::Transition tr = mach->transitions[index];
    const int i = index;
    title("Transition", "전환");
    note((tr.from < 0 ? std::string("Any State") : mach->states[tr.from].name) + " → " + mach->states[tr.to].name);
    auto set = [this, m, i, tr](std::function<void(AnimGraphDef::Transition&, const std::string&)> f) {
      return [this, m, i, tr, f](const std::string& v) {
        AnimGraphDef::Transition x = tr;
        f(x, v);
        EditTransition(*m, i, x);
      };
    };
    field("when", "Rule", tr.when, "규칙: Speed > 1, Grounded, !Aim && Speed < 0.1, 트리거 이름 (비우면 항상)",
          set([](AnimGraphDef::Transition& x, const std::string& v) { x.when = v; }));
    field("blend", "Blend", secs(tr.blend), "섞는 시간 (초)", set([](AnimGraphDef::Transition& x, const std::string& v) { x.blend = std::max(Num(v, x.blend), 0.f); }));
    choice("curve", "Curve", {"선형", "이즈 인아웃"}, tr.ease ? "이즈 인아웃" : "선형", "섞는 곡선", set([](AnimGraphDef::Transition& x, const std::string& v) { x.ease = v != "선형"; }));
    field("remain", "Time Remaining", tr.timeRemaining >= 0 ? secs(tr.timeRemaining) : "", "남은 시간 (초): 이 이하일 때만 (비우면 안 씀)",
          set([](AnimGraphDef::Transition& x, const std::string& v) { x.timeRemaining = v.empty() ? -1.f : Num(v, -1.f); }));
    field("exit", "Exit Time", tr.exitTime >= 0 ? secs(tr.exitTime) : "", "나가는 시간 (0..1 비율, 비우면 안 씀)",
          set([](AnimGraphDef::Transition& x, const std::string& v) { x.exitTime = v.empty() ? -1.f : Num(v, -1.f); }));
    toggle("auto", "Automatic", tr.automatic, "자동: 상태의 클립이 끝나갈 때 (남은 시간 ≤ 섞는 시간)",
           [this, m, i, tr](bool on) { AnimGraphDef::Transition x = tr; x.automatic = on; EditTransition(*m, i, x); });
    button("삭제", [this, m] { RemoveSelected(*m); });
    return;
  }
  if (!mach && sel == Sel::Node && index >= 0 && (size_t)index < d->pose.size()) {
    const AnimGraphDef::PoseNode n = d->pose[index];
    const int i = index;
    title(OpTitle(n.op), OpKorean(n.op));
    auto set = [this, m, i, n](std::function<void(AnimGraphDef::PoseNode&, const std::string&)> f) {
      return [this, m, i, n, f](const std::string& v) {
        AnimGraphDef::PoseNode x = n;
        f(x, v);
        EditNode(*m, i, x);
      };
    };
    std::vector<std::string> bones{""};
    if (auto data = SkinnedModel(model.assets, d->skeleton))
      for (const Joint& j : data->skeleton.joints) bones.push_back(j.name);
    switch (n.op) {
      case Op::Machine: {
        std::vector<std::string> ms;
        for (const AnimGraphDef::Machine& mm : d->machines) ms.push_back(mm.name);
        choice("machine", "Machine", ms, n.machine, "상태 머신 (두 번 클릭하면 열림)", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.machine = v; }));
        break;
      }
      case Op::BlendBool:
      case Op::BlendInt:
        choice("var", "Parameter", varNames, n.var, "파라미터", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.var = v; }));
        field("blend", "Blend", secs(n.blend), "바뀔 때 섞는 시간 (초)", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.blend = std::max(Num(v, x.blend), 0.f); }));
        if (n.op == Op::BlendInt)
          field("count", "Poses", std::to_string(n.inputs.size()), "입력 포즈 수", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.inputs.resize(std::clamp((int)Num(v, 2), 2, 8)); }));
        break;
      case Op::Layered: {
        choice("bone", "From Bone", bones, n.fromBone, "이 뼈와 그 아래를 Blend 포즈로 (상체: Spine)", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.fromBone = v; }));
        field("weight", "Weight", n.weightVar.empty() ? secs(n.weight) : n.weightVar, "가중치: 숫자 또는 파라미터 이름", set([](AnimGraphDef::PoseNode& x, const std::string& v) {
          char* e = nullptr;
          const float f = std::strtof(v.c_str(), &e);
          if (e && e != v.c_str()) x.weight = std::clamp(f, 0.f, 1.f), x.weightVar.clear();
          else x.weightVar = v;
        }));
        choice("mode", "Mode", {"덮어쓰기", "더하기"}, n.additive ? "더하기" : "덮어쓰기", "섞는 방식", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.additive = v == "더하기"; }));
        break;
      }
      case Op::Slot:
        field("slot", "Slot", n.slot, "슬롯 이름: 이 슬롯의 몽타주가 여기서 재생 (UpperBody ...)", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.slot = v; }));
        break;
      case Op::TwoBoneIK:
      case Op::LookAt:
      case Op::Fabrik:
      case Op::FootPlacement: {
        if (n.op == Op::FootPlacement) {
          const std::string l = n.bones.size() > 0 ? n.bones[0] : "LeftFoot", r = n.bones.size() > 1 ? n.bones[1] : "RightFoot";
          choice("left", "Left Foot", bones, l, "왼발 뼈", set([r](AnimGraphDef::PoseNode& x, const std::string& v) { x.bones = {v, x.bones.size() > 1 ? x.bones[1] : r}; }));
          choice("right", "Right Foot", bones, r, "오른발 뼈", set([l](AnimGraphDef::PoseNode& x, const std::string& v) { x.bones = {x.bones.size() > 0 ? x.bones[0] : l, v}; }));
          field("maxStep", "Max Step", secs(n.maxStep), "발이 위아래로 닿는 최대 거리 (m)", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.maxStep = std::clamp(Num(v, x.maxStep), 0.f, 2.f); }));
          field("maxAngle", "Max Tilt", secs(n.maxAngle), "경사에 맞춰 발을 기울이는 최대 각도 (도)", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.maxAngle = std::clamp(Num(v, x.maxAngle), 0.f, 60.f); }));
        } else {
          choice("bone", "Bone", bones, n.bone, n.op == Op::TwoBoneIK ? "끝 뼈 (손·발)" : n.op == Op::Fabrik ? "체인 끝 뼈" : "바라보는 뼈 (머리)", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.bone = v; }));
          choice("target", "Target", SceneObjects(model.scene), n.target, "목표 오브젝트", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.target = v; }));
          if (n.op == Op::Fabrik)
            field("length", "Length", std::to_string(n.chainLength), "체인의 뼈 수 (끝 포함)", set([](AnimGraphDef::PoseNode& x, const std::string& v) { x.chainLength = std::clamp((int)Num(v, 3), 2, 32); }));
        }
        field("alpha", "Alpha", n.weightVar.empty() ? secs(n.weight) : n.weightVar, "세기: 숫자, 파라미터 이름, 또는 curve:이름 (클립 커브)", set([](AnimGraphDef::PoseNode& x, const std::string& v) {
          char* e = nullptr;
          const float f = std::strtof(v.c_str(), &e);
          if (e && e != v.c_str()) x.weight = std::clamp(f, 0.f, 1.f), x.weightVar.clear();
          else x.weightVar = v;
        }));
        break;
      }
      default: note("최종 포즈: 여기로 이어진 포즈가 캐릭터에 쓰입니다"); break;
    }
    if (n.op != Op::Output) button("삭제", [this, m] { RemoveSelected(*m); });
    return;
  }
  if (sel == Sel::Var && d->FindVar(varName)) { // a variable (picked in "내 그래프"): its name, and the value the preview runs with
    const AnimGraphDef::Var v = *d->FindVar(varName);
    const std::string nm = v.name;
    title("Variable", "변수: C# SetFloat / SetBool / SetInteger / SetTrigger, Lua, 전환 규칙에서 읽습니다");
    field("vname", "Name", v.name, "이름 (규칙과 노드의 이름도 함께 바뀝니다)", [this, m, nm](const std::string& val) { RenameParam(*m, nm, val); });
    note(std::format("종류: {}", TypeValue(v.type)));
    const float cur = preview.count(nm) ? preview[nm] : 0.f;
    if (v.type == AnimGraphDef::VarType::Trigger) {
      button("미리보기에서 발동", [this, nm] { fire.push_back(nm); });
    } else if (v.type == AnimGraphDef::VarType::Bool) {
      toggle("pv", "Preview", cur != 0, "미리보기 캐릭터에 줄 값", [this, nm](bool on) { preview[nm] = on ? 1.f : 0.f; });
    } else {
      auto& f = details_->Add(MakeField("ag.d.pv", "Preview", v.type == AnimGraphDef::VarType::Int ? std::to_string((int)cur) : secs(cur)));
      f.tooltip = "미리보기 캐릭터에 줄 값 (왼쪽 위 화면에서 바로 보입니다)";
      f.slider = true;
      f.sliderMin = 0, f.sliderMax = v.type == AnimGraphDef::VarType::Int ? 8.f : 6.f;
      const bool isInt = v.type == AnimGraphDef::VarType::Int;
      f.onCommit = [this, nm, isInt](Widget& w) {
        const float val = Num(w.text2, 0.f);
        preview[nm] = isInt ? std::round(val) : val;
      };
    }
    note("이 값은 미리보기에만 쓰이고 저장되지 않습니다");
    button("삭제", [this, m] { RemoveSelected(*m); });
    return;
  }
  // nothing selected: what the graph is (the variables live in "내 그래프")
  title(Stem(path), "애님 그래프");
  note(std::format("상태 머신 {}개 · {} · 변수 {}개", d->machines.size(), d->pose.empty() ? "포즈 그래프 없음 (첫 머신 + 레이어)" : std::format("포즈 노드 {}개", d->pose.size()), d->vars.size()));
  note("그래프에서 노드·상태·전환을 고르면 그 설정이 여기 나옵니다");
  note("변수는 왼쪽 아래 \"내 그래프\"에서 고르거나 + 로 만듭니다");
}
}

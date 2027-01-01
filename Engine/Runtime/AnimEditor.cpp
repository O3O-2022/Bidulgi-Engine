#include "Runtime/AnimEditor.h"
#include "Anim/IK.h"
#include "Anim/RagdollSetup.h"
#include "Assets/AssetDatabase.h"
#include "Core/Command.h"
#include "Core/Log.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Runtime/SceneView.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include "UI/Dock.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>
#include <functional>

namespace bdg {
namespace {
constexpr float kRowH = 20, kHeadH = 28, kStripH = 24, kSubH = 20, kRulerH = 22, kGroupH = 22;
Color Alpha(Color c, float a) { return {c.r, c.g, c.b, a}; }
std::string Stem(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  std::string s = slash == std::string::npos ? path : path.substr(slash + 1);
  const size_t dot = s.find_last_of('.');
  return dot == std::string::npos ? s : s.substr(0, dot);
}
std::string Lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
bool HasExt(const std::string& p, std::initializer_list<const char*> exts) {
  const std::string low = Lower(p);
  for (const char* e : exts)
    if (low.size() > std::strlen(e) && low.compare(low.size() - std::strlen(e), std::string::npos, e) == 0) return true;
  return false;
}
void Diamond(Batch2D& b, float x, float y, float r, Color c) {
  const float q[4][2] = {{x, y - r}, {x + r, y}, {x, y + r}, {x - r, y}};
  b.Quad(q, c);
}
void TriLeft(Batch2D& b, float x, float y, float w, float h, Color c) { // pointing left, in the box
  const float q[4][2] = {{x + w, y}, {x + w, y + h}, {x, y + h * 0.5f}, {x, y + h * 0.5f}};
  b.Quad(q, c);
}
void TriDown(Batch2D& b, float x, float y, float w, float h, Color c) {
  const float q[4][2] = {{x, y}, {x + w, y}, {x + w * 0.5f, y + h}, {x + w * 0.5f, y + h}};
  b.Quad(q, c);
}
const char* KindValue(AnimNotify::Kind k) { // Details value display (Korean, U12)
  switch (k) {
    case AnimNotify::Kind::Sound: return "소리";
    case AnimNotify::Kind::Effect: return "이펙트";
    case AnimNotify::Kind::Window: return "판정 창";
    default: return "이벤트";
  }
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
} // namespace

// ---- model, clip, documents ----
const AnimClip* AnimEditor::Clip() const {
  if (!data_) return nullptr;
  std::string name = clip;
  if (!montage.empty())
    if (auto m = MontageDoc()) name = m->clip;
  if (const AnimClip* c = data_->Clip(name)) return c;
  for (const AnimClip& x : extra_)
    if (x.name == name) return &x;
  return nullptr;
}

std::vector<std::string> AnimEditor::Clips() const {
  std::vector<std::string> out;
  if (data_)
    for (const AnimClip& c : data_->clips) out.push_back(c.name);
  for (const AnimClip& c : extra_) out.push_back(c.name);
  return out;
}

std::vector<std::string> AnimEditor::Montages() const {
  std::vector<std::string> out;
  for (const std::string& p : AnimAssets::Instance().List(".montage"))
    if (auto m = AnimAssets::Instance().Montage(p); m && (m->model.empty() || m->model == mesh_)) out.push_back(p);
  return out;
}

std::shared_ptr<const MontageDef> AnimEditor::MontageDoc() const { return montage.empty() ? nullptr : AnimAssets::Instance().Montage(montage); }

float AnimEditor::Length() const {
  const AnimClip* c = Clip();
  if (!c) return 0.f;
  if (auto m = MontageDoc()) {
    const float end = m->end < 0 ? c->duration : std::min(m->end, c->duration);
    return std::max(end - m->start, 0.f);
  }
  return c->duration;
}

std::shared_ptr<const AnimClipEdit> AnimEditor::Edit() const {
  const AnimClip* c = Clip();
  return c ? AnimAssets::Instance().Edit(mesh_, c->name) : nullptr;
}

AnimClipEdit AnimEditor::EditCopy() const {
  if (auto e = Edit()) return *e;
  AnimClipEdit e;
  e.model = mesh_;
  if (const AnimClip* c = Clip()) e.clip = c->name;
  return e;
}

const std::vector<AnimNotify>& AnimEditor::Notifies() const {
  static const std::vector<AnimNotify> none;
  static std::shared_ptr<const AnimClipEdit> keepEdit;
  static std::shared_ptr<const MontageDef> keepMontage;
  if (!montage.empty()) {
    keepMontage = MontageDoc();
    return keepMontage ? keepMontage->notifies : none;
  }
  keepEdit = Edit();
  return keepEdit ? keepEdit->notifies : none;
}

std::vector<std::string> AnimEditor::TrackNames() const {
  std::vector<std::string> names;
  if (auto m = MontageDoc()) names = m->trackNames;
  else if (auto e = Edit()) names = e->trackNames;
  int need = 1;
  for (const AnimNotify& n : Notifies()) need = std::max(need, n.track + 1);
  for (int i = (int)names.size(); i < need; ++i) names.push_back(std::format("Notify {}", i + 1));
  for (size_t i = 0; i < names.size(); ++i)
    if (names[i].empty()) names[i] = std::format("Notify {}", i + 1);
  return names;
}

bool AnimEditor::WriteEdit(EditorModel& model, const AnimClipEdit& e, const std::string& label) {
  const std::string text = WriteAnimEdit(e);
  Command c;
  c.name = "animasset";
  c.args = AnimAssetCommandArgs(AnimAssets::Instance().EditPath(e.model, e.clip), &text, label);
  std::string err;
  if (!model.bus.Execute(c, &err)) {
    status = "실패: " + err;
    statusTime_ = 3;
    return false;
  }
  return true;
}

bool AnimEditor::WriteMontageDoc(EditorModel& model, const MontageDef& m, const std::string& label) {
  const std::string text = WriteMontage(m);
  Command c;
  c.name = "animasset";
  c.args = AnimAssetCommandArgs(montage, &text, label);
  std::string err;
  if (!model.bus.Execute(c, &err)) {
    status = "실패: " + err;
    statusTime_ = 3;
    return false;
  }
  return true;
}

// ---- tick: the object, play, the preview pose ----
void AnimEditor::Pick(EditorModel& model) {
  auto usable = [&](const std::string& id, std::string* mesh) {
    SceneObject* o = id.empty() ? nullptr : model.scene.Find(id);
    Component* a = o ? o->Find("Animator") : nullptr;
    Component* mr = o ? o->Find("MeshRenderer") : nullptr;
    if (!a || !mr) return false;
    if (mesh) *mesh = static_cast<const MeshRenderer*>(mr->data)->mesh;
    return true;
  };
  std::string id = usable(model.Selected(), nullptr) ? model.Selected() : usable(object, nullptr) ? object : std::string();
  if (id.empty()) {
    std::vector<std::string> stack(model.scene.Roots().rbegin(), model.scene.Roots().rend());
    while (!stack.empty() && id.empty()) {
      std::string cur = stack.back();
      stack.pop_back();
      if (usable(cur, nullptr)) id = cur;
      else if (SceneObject* o = model.scene.Find(cur))
        for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack.push_back(*c);
    }
  }
  if (id != object) {
    object = id;
    bone = notify = section = track = -1;
    sel = Sel::None;
    hasOverride_ = false;
    time = 0;
    montage.clear();
  }
  std::string mesh;
  if (object.empty() || !usable(object, &mesh)) {
    data_ = nullptr;
    mesh_.clear();
    return;
  }
  AnimAssets& store = AnimAssets::Instance();
  if (mesh != mesh_ || !data_) {
    mesh_ = mesh;
    data_ = SkinnedModel(model.assets, mesh_);
    clip.clear();
    extraRev_ = 0;
    bone = -1;
  }
  if (data_ && extraRev_ != store.Revision()) {
    extra_ = store.ClipsFor(mesh_, data_->skeleton);
    extraRev_ = store.Revision();
  }
  if (data_ && !data_->Clip(clip)) {
    bool found = false;
    for (const AnimClip& x : extra_) found = found || x.name == clip;
    if (!found) clip = data_->clips.empty() ? std::string() : data_->clips[0].name;
  }
  if (!montage.empty() && !store.Exists(montage)) montage.clear();
  if (notify >= (int)Notifies().size()) notify = -1, sel = sel == Sel::Notify ? Sel::None : sel;
}

bool AnimEditor::CurrentPose(LocalPose& pose) const {
  if (data_ && workMode == Mode::Skeleton) { // the bones' own pose, no clip
    RestPose(data_->skeleton, pose);
    return true;
  }
  const AnimClip* c = Clip();
  if (!data_ || !c) return false;
  float t = time;
  if (auto m = MontageDoc()) t += m->start;
  auto e = AnimAssets::Instance().Edit(mesh_, c->name);
  SampleEdited(data_->skeleton, *c, e.get(), t, pose);
  if (hasOverride_ && bone >= 0 && (size_t)bone < pose.Size()) {
    pose.t[bone] = overT_;
    pose.r[bone] = overR_;
  }
  return true;
}

// Graph mode: the open graph runs on a private scene holding one copy of the character (the same id, mesh and graph), so the
// preview shows what the Animator would do: the state machine moves between its states as the variable values say.
void AnimEditor::TickGraphPreview(EditorModel& model, double dt) {
  const std::string path = currentGraph ? currentGraph() : std::string();
  SceneObject* src = object.empty() ? nullptr : model.scene.Find(object);
  Component* mr = src ? src->Find("MeshRenderer") : nullptr;
  if (path.empty() && openGraph && src && graphTried_ != object) { // the character's own graph opens with the mode
    graphTried_ = object;
    if (Component* ac = src->Find("Animator"))
      if (const std::string& g = static_cast<const Animator*>(ac->data)->graph; !g.empty()) openGraph(g);
    return;
  }
  if (path.empty() || !mr || !data_) {
    graphKey_.clear();
    return;
  }
  std::string graphText; // the preview restarts when the graph itself changed (not for every store revision)
  AnimAssets::Instance().Read(path, graphText);
  const std::string key = std::format("{}|{}|{}|{}", object, mesh_, path, std::hash<std::string>{}(graphText));
  auto quote = [](const std::string& v) {
    std::string out = "\"";
    for (char c : v) {
      if (c == '"' || c == '\\') out += '\\';
      out += c;
    }
    return out + "\"";
  };
  if (key != graphKey_ || !graphScene_) {
    graphKey_ = key;
    graphScene_ = std::make_shared<Scene>();
    graphScene_->Create(object, "Preview");
    graphScene_->AddComponent(object, Transform::StaticType());
    graphScene_->AddComponent(object, MeshRenderer::StaticType(), "{\"mesh\":" + quote(mesh_) + "}");
    graphScene_->AddComponent(object, Animator::StaticType(), "{\"graph\":" + quote(path) + "}");
    graphSys_.BeginPreview(model.assets);
    graphPushed_.clear();
  }
  SceneObject* po = graphScene_->Find(object);
  Component* pa = po ? po->Find("Animator") : nullptr;
  if (!pa) return;
  Animator& an = *static_cast<Animator*>(pa->data);
  if (graphVars)
    for (const auto& [name, v] : graphVars()) {
      auto it = graphPushed_.find(name);
      if (it == graphPushed_.end() || it->second != v) {
        an.SetFloat(name, v);
        graphPushed_[name] = v;
      }
    }
  if (graphTriggers)
    for (const std::string& n : graphTriggers()) an.SetTrigger(n);
  std::vector<AnimationSystem::Event> events;
  graphSys_.Tick(*graphScene_, (float)std::min(dt, 0.1), events, nullptr);
  const AnimationSystem::Pose* p = graphSys_.PoseOf(object);
  if (!p) return;
  AnimationSystem::Pose copy = *p;
  poseModel_ = copy.model;
  SetPreviewPose(object, std::move(copy));
  graphLive_ = true;
}

void AnimEditor::Publish() {
  LocalPose pose;
  if (object.empty() || !CurrentPose(pose)) {
    poseModel_.clear();
    return;
  }
  AnimationSystem::Pose p;
  p.mesh = mesh_;
  PoseToModel(data_->skeleton, pose, p.model);
  ModelToSkin(data_->skeleton, p.model, p.skin);
  poseModel_ = p.model;
  SetPreviewPose(object, std::move(p));
}

void AnimEditor::Tick(EditorModel& model, UIContext& ui, double dt) {
  if (!hoverName_.empty()) hoverTime_ += (float)dt;
  statusTime_ = std::max(statusTime_ - (float)dt, 0.f);
  if (workMode == Mode::Skeleton || workMode == Mode::Graph) { // no timeline here: its rows stop taking the mouse
    tlW_ = tlH_ = 0;
    trackRows_.clear();
    notifyBoxes_.clear();
    layerRows_.clear();
    std::erase_if(controls_, [](const Control& c) { return c.tl; });
    tlOverflow_.clear();
  }
  if (workMode != Mode::Animation && workMode != Mode::Montage) asW_ = asH_ = 0;
  if (workMode == Mode::Graph) skW_ = skH_ = 0;
  if (model.playing) return; // play mode animates; the editor waits
  RegisterAnimAssetCommand();
  AnimAssets& store = AnimAssets::Instance();
  if (model.assets && store.Root() != model.assets->Root()) store.SetRoot(model.assets->Root());
  Pick(model);
  if (playing) {
    const float len = Length();
    time += (float)dt;
    hasOverride_ = false;
    if (time > len) {
      if (loop && len > 0) time = std::fmod(time, len);
      else {
        time = len;
        playing = false;
      }
    }
  }
  if (!object.empty()) world_ = model.scene.WorldMatrix(object);
  graphLive_ = false;
  if (workMode == Mode::Graph) TickGraphPreview(model, dt);
  if (!graphLive_) Publish();
  BuildDetails(model, ui);
}

void AnimEditor::Deactivate() {
  ClearPreviewPoses();
  playing = false;
  drag_ = Drag::None;
  hasOverride_ = false;
}

// ---- actions ----
bool AnimEditor::SelectBone(const std::string& name) {
  const int j = data_ ? data_->skeleton.Find(name) : -1;
  if (j < 0) return false;
  bone = j;
  sel = Sel::Bone;
  hasOverride_ = false;
  return true;
}

void AnimEditor::SetTime(float t) {
  time = std::clamp(t, 0.f, std::max(Length(), 0.f));
  hasOverride_ = false;
}

bool AnimEditor::PoseBone(const glm::vec3& t, const glm::quat& r) {
  if (bone < 0 || !data_) return false;
  hasOverride_ = true;
  overT_ = t;
  overR_ = glm::normalize(r);
  Publish();
  return true;
}

bool AnimEditor::AddKey(EditorModel& model) {
  const AnimClip* c = Clip();
  if (!c || bone < 0) {
    status = "키를 넣을 뼈를 먼저 고르세요";
    statusTime_ = 3;
    return false;
  }
  LocalPose pose;
  CurrentPose(pose);
  AnimClipEdit e = EditCopy();
  if (e.layers.empty()) e.layers.push_back({});
  layer = std::clamp(layer, 0, (int)e.layers.size() - 1);
  float t = time;
  if (auto m = MontageDoc()) t += m->start;
  const AnimKey k = SolveLayerKey(data_->skeleton, *c, e.layers, layer, bone, t, pose.t[bone], pose.r[bone]);
  const std::string& name = data_->skeleton.joints[bone].name;
  e.layers[layer].Track(name, true)->Set(k);
  if (!WriteEdit(model, e, "Add key")) return false;
  hasOverride_ = false;
  status = std::format("키 추가: {} {:.2f}초", name, t);
  statusTime_ = 3;
  Publish();
  return true;
}

bool AnimEditor::DeleteKey(EditorModel& model) {
  if (bone < 0 || !Clip()) return false;
  AnimClipEdit e = EditCopy();
  if ((size_t)layer >= e.layers.size()) return false;
  float t = time;
  if (auto m = MontageDoc()) t += m->start;
  AnimKeyTrack* tr = e.layers[layer].Track(data_->skeleton.joints[bone].name, false);
  if (!tr || !tr->Remove(t, 0.5f / 60.f)) {
    status = "이 시간에 키가 없습니다";
    statusTime_ = 3;
    return false;
  }
  if (tr->keys.empty()) std::erase_if(e.layers[layer].tracks, [](const AnimKeyTrack& x) { return x.keys.empty(); });
  return WriteEdit(model, e, "Delete key");
}

bool AnimEditor::AddLayer(EditorModel& model) {
  if (!Clip()) return false;
  AnimClipEdit e = EditCopy();
  AnimKeyLayer L;
  L.name = std::format("Layer {}", e.layers.size() + 1);
  e.layers.push_back(L);
  layer = (int)e.layers.size() - 1;
  return WriteEdit(model, e, "Add layer");
}

bool AnimEditor::SetLayerWeight(EditorModel& model, float w) {
  AnimClipEdit e = EditCopy();
  if ((size_t)layer >= e.layers.size()) return false;
  e.layers[layer].weight = std::clamp(std::round(w * 100.f) / 100.f, 0.f, 1.f);
  return WriteEdit(model, e, "Layer weight");
}

bool AnimEditor::ToggleMute(EditorModel& model) {
  AnimClipEdit e = EditCopy();
  if ((size_t)layer >= e.layers.size()) return false;
  e.layers[layer].mute = !e.layers[layer].mute;
  return WriteEdit(model, e, e.layers[layer].mute ? "Mute layer" : "Unmute layer");
}

std::string AnimEditor::Bake(EditorModel& model) {
  const AnimClip* c = Clip();
  auto e = Edit();
  if (!c || !e || e->layers.empty()) {
    status = "구울 키 레이어가 없습니다";
    statusTime_ = 3;
    return {};
  }
  const std::string name = c->name + "_Edited";
  const AnimClip baked = BakeKeyLayers(data_->skeleton, *c, e->layers, 30.f, name);
  const std::string path = "Anim/" + Stem(mesh_) + "_" + name + ".anim";
  const std::string text = WriteAnimClipFile(baked, data_->skeleton, mesh_);
  Command cmd;
  cmd.name = "animasset";
  cmd.args = AnimAssetCommandArgs(path, &text, "Bake " + name);
  std::string err;
  if (!model.bus.Execute(cmd, &err)) {
    status = "굽기 실패: " + err;
    statusTime_ = 3;
    return {};
  }
  status = "새 클립을 만들었습니다: " + name;
  statusTime_ = 3;
  return path;
}

bool AnimEditor::EditNotify(EditorModel& model, int index, const AnimNotify& n, const std::string& label) {
  if (auto m = MontageDoc()) {
    MontageDef d = *m;
    if (index < 0 || (size_t)index >= d.notifies.size()) return false;
    d.notifies[index] = n;
    return WriteMontageDoc(model, d, label);
  }
  AnimClipEdit e = EditCopy();
  if (index < 0 || (size_t)index >= e.notifies.size()) return false;
  e.notifies[index] = n;
  return WriteEdit(model, e, label);
}

bool AnimEditor::AddNotify(EditorModel& model, AnimNotify n) {
  if (!Clip()) return false;
  n.time = std::clamp(n.time, 0.f, Length());
  if (n.duration > 0) n.duration = std::min(n.duration, std::max(Length() - n.time, 0.05f));
  if (auto m = MontageDoc()) {
    MontageDef d = *m;
    d.notifies.push_back(n);
    notify = (int)d.notifies.size() - 1;
    sel = Sel::Notify;
    return WriteMontageDoc(model, d, "Add notify");
  }
  AnimClipEdit e = EditCopy();
  e.notifies.push_back(n);
  notify = (int)e.notifies.size() - 1;
  sel = Sel::Notify;
  return WriteEdit(model, e, "Add notify");
}

bool AnimEditor::RemoveNotify(EditorModel& model, int index) {
  if (auto m = MontageDoc()) {
    MontageDef d = *m;
    if (index < 0 || (size_t)index >= d.notifies.size()) return false;
    d.notifies.erase(d.notifies.begin() + index);
    notify = -1;
    sel = Sel::None;
    return WriteMontageDoc(model, d, "Remove notify");
  }
  AnimClipEdit e = EditCopy();
  if (index < 0 || (size_t)index >= e.notifies.size()) return false;
  e.notifies.erase(e.notifies.begin() + index);
  notify = -1;
  sel = Sel::None;
  return WriteEdit(model, e, "Remove notify");
}

bool AnimEditor::MoveNotify(EditorModel& model, int index, float t, float duration) {
  const float len = Length();
  const std::vector<AnimNotify>& list = Notifies();
  if (index < 0 || (size_t)index >= list.size()) return false;
  AnimNotify n = list[index];
  n.duration = n.duration > 0 ? std::clamp(duration, 0.02f, std::max(len, 0.02f)) : 0.f;
  n.time = std::clamp(t, 0.f, std::max(len - n.duration, 0.f));
  return EditNotify(model, index, n, "Move notify");
}

bool AnimEditor::AddTrack(EditorModel& model) {
  std::vector<std::string> names = TrackNames();
  names.push_back(std::format("Notify {}", names.size() + 1));
  track = (int)names.size() - 1;
  sel = Sel::Track;
  if (auto m = MontageDoc()) {
    MontageDef d = *m;
    d.trackNames = names;
    return WriteMontageDoc(model, d, "Add notify track");
  }
  if (!Clip()) return false;
  AnimClipEdit e = EditCopy();
  e.trackNames = names;
  return WriteEdit(model, e, "Add notify track");
}

bool AnimEditor::RenameTrack(EditorModel& model, int index, const std::string& name) {
  std::vector<std::string> names = TrackNames();
  if (index < 0 || (size_t)index >= names.size() || name.empty()) return false;
  names[index] = name;
  if (auto m = MontageDoc()) {
    MontageDef d = *m;
    d.trackNames = names;
    return WriteMontageDoc(model, d, "Rename notify track");
  }
  AnimClipEdit e = EditCopy();
  e.trackNames = names;
  return WriteEdit(model, e, "Rename notify track");
}

std::string AnimEditor::NewMontage(EditorModel& model) {
  const AnimClip* c = Clip();
  if (!c) return {};
  AnimAssets& store = AnimAssets::Instance();
  std::string path = "Anim/" + c->name + ".montage";
  for (int n = 2; store.Exists(path); ++n) path = std::format("Anim/{}{}.montage", c->name, n);
  MontageDef m;
  m.model = mesh_;
  m.clip = c->name;
  m.Normalize();
  montage = path;
  if (!WriteMontageDoc(model, m, "New montage")) {
    montage.clear();
    return {};
  }
  time = 0;
  notify = section = -1;
  sel = Sel::None;
  viewLen_ = 0;
  workMode = Mode::Montage; // the montage is edited in its own mode
  status = "새 몽타주를 만들었습니다: " + Stem(path);
  statusTime_ = 3;
  return path;
}

bool AnimEditor::EditMontage(EditorModel& model, const MontageDef& m, const std::string& label) { return MontageDoc() && WriteMontageDoc(model, m, label); }

bool AnimEditor::AddSection(EditorModel& model) {
  auto m = MontageDoc();
  if (!m) {
    status = "먼저 몽타주를 여세요";
    statusTime_ = 3;
    return false;
  }
  MontageDef d = *m;
  const int at = d.SectionAt(time);
  if (std::fabs(d.sections[at].time - time) < 1e-3f) return false;
  std::string name;
  for (int n = (int)d.sections.size() + 1; name.empty() || d.FindSection(name) >= 0; ++n) name = std::format("Section{}", n);
  MontageDef::Section s{name, time, d.sections[at].next == d.sections[at].name ? name : d.sections[at].next};
  if (d.sections[at].next != d.sections[at].name) d.sections[at].next = name; // a loop stays on the first part
  d.sections.insert(d.sections.begin() + at + 1, s);
  section = at + 1;
  sel = Sel::Section;
  return WriteMontageDoc(model, d, "Add section");
}

bool AnimEditor::RemoveSection(EditorModel& model, int index) {
  auto m = MontageDoc();
  if (!m || index <= 0 || (size_t)index >= m->sections.size()) return false; // the first section stays
  MontageDef d = *m;
  const std::string gone = d.sections[index].name, after = d.sections[index].next == gone ? std::string() : d.sections[index].next;
  for (MontageDef::Section& s : d.sections)
    if (s.next == gone) s.next = after;
  d.sections.erase(d.sections.begin() + index);
  section = -1;
  sel = Sel::None;
  return WriteMontageDoc(model, d, "Remove section");
}

bool AnimEditor::ToggleSectionLoop(EditorModel& model) {
  auto m = MontageDoc();
  if (!m) return false;
  MontageDef d = *m;
  const int at = section >= 0 && (size_t)section < d.sections.size() && sel == Sel::Section ? section : d.SectionAt(time);
  MontageDef::Section& s = d.sections[at];
  if (s.next == s.name) s.next = (size_t)at + 1 < d.sections.size() ? d.sections[at + 1].name : std::string();
  else s.next = s.name;
  return WriteMontageDoc(model, d, "Section loop");
}

void AnimEditor::OpenClip(const std::string& name) {
  clip = name;
  montage.clear();
  workMode = Mode::Animation;
  SetTime(0);
  notify = section = track = -1;
  sel = bone >= 0 ? Sel::Bone : Sel::None;
  viewLen_ = 0;
}

void AnimEditor::OpenMontage(const std::string& path) {
  montage = path;
  workMode = path.empty() ? Mode::Animation : Mode::Montage;
  SetTime(0);
  notify = section = track = -1;
  sel = Sel::None;
  viewLen_ = 0;
}

void AnimEditor::CycleClip(int step) {
  const std::vector<std::string> list = Clips();
  if (list.empty()) return;
  auto it = std::find(list.begin(), list.end(), clip);
  int i = it == list.end() ? 0 : (int)(it - list.begin());
  i = ((i + step) % (int)list.size() + (int)list.size()) % (int)list.size();
  OpenClip(list[i]);
}

void AnimEditor::CycleMontage(int step) {
  std::vector<std::string> list{""};
  for (const std::string& p : Montages()) list.push_back(p);
  auto it = std::find(list.begin(), list.end(), montage);
  int i = it == list.end() ? 0 : (int)(it - list.begin());
  i = ((i + step) % (int)list.size() + (int)list.size()) % (int)list.size();
  OpenMontage(list[i]);
}

// ---- modes ----
const char* AnimEditor::ModeName(Mode m) {
  switch (m) {
    case Mode::Skeleton: return "스켈레톤";
    case Mode::Montage: return "몽타주";
    case Mode::Graph: return "애님 그래프";
    default: return "애니메이션";
  }
}

bool AnimEditor::IsLayout(const DockState& d) { return d.FindLeaf("anim.details") >= 0; }

void AnimEditor::SetMode(Mode m) {
  if (m == Mode::Animation && !montage.empty()) { // back to the clip the montage plays
    montage.clear();
    SetTime(0);
    notify = section = track = -1;
    sel = bone >= 0 ? Sel::Bone : Sel::None;
    viewLen_ = 0;
  } else if (m == Mode::Montage && montage.empty()) {
    const std::vector<std::string> list = Montages();
    if (!list.empty()) OpenMontage(list[0]);
  }
  if (m != workMode) {
    drag_ = Drag::None;
    hasOverride_ = false;
  }
  workMode = m;
}

float AnimEditor::DrawModeBar(UIContext& ui, float x, float y, float h, float avail) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("caption", 12);
  modeHits_.clear();
  modeBox_[0] = x, modeBox_[1] = x + avail;
  static const Mode modes[4] = {Mode::Skeleton, Mode::Animation, Mode::Montage, Mode::Graph};
  static const char* ids[4] = {"mode.skeleton", "mode.animation", "mode.montage", "mode.graph"};
  float w[4], total = 0, widest = 0;
  for (int i = 0; i < 4; ++i) {
    w[i] = ui.Measure(fs, ModeName(modes[i])) + 18;
    total += w[i];
    widest = std::max(widest, w[i]);
  }
  if (total <= avail) { // the four chips as one segmented bar
    b.Rect(x, y, total, h, t.C("sunk"), 4);
    float cx = x;
    for (int i = 0; i < 4; ++i) {
      const bool on = modes[i] == workMode, hot = hoverName_ == ids[i];
      if (on) b.Rect(cx + 1, y + 1, w[i] - 2, h - 2, t.C("focus"), 3);
      else if (hot) b.Rect(cx + 1, y + 1, w[i] - 2, h - 2, t.C("raise-hover"), 3);
      ui.Text(cx + 9, y + (h - fs) * 0.5f - 1, fs, on ? t.C("on-accent") : t.C("fg"), ModeName(modes[i]));
      modeHits_.push_back({ids[i], cx, y, w[i], h});
      cx += w[i];
    }
    return total;
  }
  const float dw = std::min(widest + 16, std::max(avail, 40.f)); // too narrow: one dropdown with the current mode
  const bool hot = hoverName_ == "modes";
  b.Rect(x, y, dw, h, hot ? t.C("raise-hover") : t.C("raise"), 4);
  ui.Text(x + 9, y + (h - fs) * 0.5f - 1, fs, t.C("fg"), ui.FitText(fs, ModeName(workMode), dw - 28));
  TriDown(b, x + dw - 16, y + h * 0.5f - 2, 8, 5, t.C("fg"));
  modeHits_.push_back({"modes", x, y, dw, h});
  return dw;
}

void AnimEditor::OpenModeMenu(UIContext& ui, float x, float y) {
  std::vector<UIContext::MenuItem> items;
  for (Mode m : {Mode::Skeleton, Mode::Animation, Mode::Montage, Mode::Graph}) items.push_back({ModeName(m), [this, m] { SetMode(m); }, true, m == workMode});
  ui.OpenMenu(x, y, std::move(items));
}

bool AnimEditor::PressModeBar(float x, float y, EditorModel& model, UIContext& ui) {
  if (model.playing) return false;
  for (const ModeHit& c : modeHits_)
    if (x >= c.x && y >= c.y && x < c.x + c.w && y < c.y + c.h) {
      if (c.name == "modes") OpenModeMenu(ui, c.x, c.y + c.h);
      else if (c.name == "mode.skeleton") SetMode(Mode::Skeleton);
      else if (c.name == "mode.animation") SetMode(Mode::Animation);
      else if (c.name == "mode.montage") SetMode(Mode::Montage);
      else SetMode(Mode::Graph);
      return true;
    }
  return false;
}

void AnimEditor::OpenDisplayMenu(UIContext& ui, float x, float y) {
  std::vector<UIContext::MenuItem> items;
  items.push_back({"뼈 전체", [this] { showBones = !showBones; }, workMode != Mode::Skeleton, showBones || workMode == Mode::Skeleton});
  items.push_back({"충돌 몸체 (래그돌)", [this] { showBodies = !showBodies; }, true, showBodies});
  items.push_back({"IK 체인과 목표", [this] { showIK = !showIK; }, true, showIK});
  items.push_back({"각도 글자 (팔꿈치·무릎)", [this] { showAngles = !showAngles; }, true, showAngles});
  items.push_back({"통계 (Draw · Tris · ms)", [this] { showStats = !showStats; }, true, showStats});
  ui.OpenMenu(x, y, std::move(items));
}

// ---- menus ----
void AnimEditor::OpenAssetMenu(EditorModel& model, UIContext& ui, float x, float y) {
  std::vector<UIContext::MenuItem> items;
  items.push_back({"클립", {}, true, false, {}, true});
  for (const std::string& c : Clips()) items.push_back({c, [this, c] { OpenClip(c); }, true, montage.empty() && c == clip});
  items.push_back({"몽타주", {}, true, false, {}, true});
  for (const std::string& p : Montages()) items.push_back({Stem(p), [this, p] { OpenMontage(p); }, true, p == montage});
  EditorModel* m = &model;
  items.push_back({"새 몽타주 만들기", [this, m] { NewMontage(*m); }, Clip() != nullptr});
  if (openGraph) { // 7-1
    items.push_back({"애님 그래프", {}, true, false, {}, true});
    for (const std::string& p : AnimAssets::Instance().List(".animgraph")) items.push_back({Stem(p), [this, p] { openGraph(p); }});
    if (newGraph) items.push_back({"새 애님 그래프 만들기", [this] { newGraph(); }, !object.empty()});
  }
  ui.OpenMenu(x, y, std::move(items), items.size() > 14);
}

void AnimEditor::OpenLayerMenu(EditorModel& model, UIContext& ui, float x, float y) {
  EditorModel* m = &model;
  const AnimClipEdit e = EditCopy();
  std::vector<UIContext::MenuItem> items;
  items.push_back({"레이어", {}, true, false, {}, true});
  for (size_t i = 0; i < e.layers.size(); ++i) items.push_back({e.layers[i].name, [this, i] { layer = (int)i; }, true, (int)i == layer});
  if (e.layers.empty()) items.push_back({"첫 키를 넣으면 생깁니다", {}, false});
  items.push_back({"레이어 추가", [this, m] { AddLayer(*m); }, Clip() != nullptr});
  const bool has = (size_t)layer < e.layers.size();
  items.push_back({"가중치", {}, true, false, {}, true});
  for (int p : {0, 25, 50, 75, 100})
    items.push_back({std::format("{}%", p), [this, m, p] { SetLayerWeight(*m, p / 100.f); }, has, has && std::lround(e.layers[layer].weight * 100) == p});
  items.push_back({"뮤트", [this, m] { ToggleMute(*m); }, has, has && e.layers[layer].mute});
  items.push_back({"새 클립으로 굽기", [this, m] { Bake(*m); }, has});
  ui.OpenMenu(x, y, std::move(items));
}

void AnimEditor::OpenTrackMenu(EditorModel& model, UIContext& ui, float x, float y, int trackIndex, float t, int onNotify) {
  EditorModel* m = &model;
  UIContext* u = &ui;
  auto firstAsset = [m](std::initializer_list<const char*> exts) {
    if (m->assets)
      for (const AssetRecord* r : m->assets->All())
        if (HasExt(r->path, exts)) return r->path;
    return std::string();
  };
  const std::string boneName = data_ && bone >= 0 ? data_->skeleton.joints[bone].name : std::string();
  const std::string audio = firstAsset({".wav", ".ogg", ".mp3", ".flac"}), fx = firstAsset({".vfx"});
  const int n = (int)Notifies().size() + 1;
  using K = AnimNotify::Kind;
  auto add = [this, m](AnimNotify a) { return [this, m, a] { AddNotify(*m, a); }; };
  std::vector<UIContext::MenuItem> items;
  if (onNotify >= 0) {
    items.push_back({"삭제", [this, m, onNotify] { RemoveNotify(*m, onNotify); }, true, false, "Delete"});
    items.push_back({"점 / 구간 바꾸기", [this, m, onNotify] {
                       AnimNotify a = Notifies()[onNotify];
                       a.duration = a.duration > 0 ? 0.f : std::min(0.3f, std::max(Length() - a.time, 0.05f));
                       EditNotify(*m, onNotify, a, "Notify span");
                     }});
  }
  std::vector<UIContext::MenuItem> point{
      {"소리", add({K::Sound, "", audio, boneName, t, 0, 1, trackIndex})},
      {"이펙트", add({K::Effect, "", fx, boneName, t, 0, 1, trackIndex})},
      {"이벤트 (C# 메서드)", add({K::Event, std::format("Notify{}", n), "", "", t, 0, 1, trackIndex})}};
  std::vector<UIContext::MenuItem> state{
      {"궤적 이펙트 (뼈에 붙음)", add({K::Effect, "Trail", fx, boneName.empty() ? std::string() : boneName, t, 0.3f, 1, trackIndex})},
      {"반복 소리", add({K::Sound, "", audio, boneName, t, 0.3f, 1, trackIndex})},
      {"판정 창", add({K::Window, std::format("Window{}", n), "", "", t, 0.3f, 1, trackIndex})},
      {"사용자 C# 클래스", add({K::Event, "MyNotifyState", "", "", t, 0.3f, 1, trackIndex})}};
  items.push_back({"노티파이 추가…", [u, x, y, point] { u->OpenMenu(x, y, point); }});
  items.push_back({"노티파이 스테이트 추가…", [u, x, y, state] { u->OpenMenu(x, y, state); }});
  ui.OpenGroupedMenu(x, y, std::move(items), {"삭제", "점 / 구간 바꾸기"});
}

void AnimEditor::Press(const std::string& name, EditorModel& model, UIContext& ui) {
  float cx = 0, cy = 0;
  for (const Control& c : controls_)
    if (c.name == name) cx = c.x, cy = c.y + c.h;
  if (name == "asset") OpenAssetMenu(model, ui, cx, cy);
  else if (name == "layer") OpenLayerMenu(model, ui, cx, cy);
  else if (name == "play") {
    if (!playing && time >= Length()) time = 0;
    playing = !playing;
  } else if (name == "step.back") SetTime(time - 1.f / 30.f);
  else if (name == "step.fwd") SetTime(time + 1.f / 30.f);
  else if (name == "key") AddKey(model);
  else if (name == "unkey") DeleteKey(model);
  else if (name == "mode.rotate") mode = GizmoMode::Rotate;
  else if (name == "mode.move") mode = GizmoMode::Move;
  else if (name == "display") OpenDisplayMenu(ui, cx, cy);
  else if (name == "track.add") AddTrack(model);
  else if (name == "more" || name == "tl.more") {
    const std::vector<std::string>& list = name == "more" ? overflow_ : tlOverflow_;
    static const std::map<std::string, std::string> labels = {
        {"asset", "클립·몽타주 고르기"}, {"step.back", "이전 프레임"}, {"play", "재생 / 정지"}, {"step.fwd", "다음 프레임"},
        {"key", "키 추가"}, {"unkey", "키 삭제"}, {"mode.rotate", "회전"}, {"mode.move", "이동"}, {"layer", "키 레이어"}};
    std::vector<UIContext::MenuItem> items;
    EditorModel* m = &model;
    UIContext* u = &ui;
    for (const std::string& o : list)
      if (auto it = labels.find(o); it != labels.end()) items.push_back({it->second, [this, m, u, o] { Press(o, *m, *u); }});
    ui.OpenMenu(cx - 160, cy, std::move(items));
  }
}

// ---- geometry ----
bool AnimEditor::BoneWorld(int j, glm::mat4& m) const {
  if (j < 0 || (size_t)j >= poseModel_.size()) return false;
  m = world_ * poseModel_[j];
  return true;
}

bool AnimEditor::MakeFrame(GizmoFrame& f) const {
  glm::mat4 m;
  if (!haveView_ || (workMode != Mode::Animation && workMode != Mode::Montage) || !BoneWorld(bone, m)) return false; // keys: only in those modes
  glm::mat3 axes(m);
  for (int i = 0; i < 3; ++i) axes[i] = glm::length(axes[i]) > 1e-6f ? glm::normalize(axes[i]) : glm::vec3(i == 0, i == 1, i == 2);
  f = MakeGizmoFrame(view_, glm::vec3(m[3]), axes);
  return true;
}

bool AnimEditor::JointScreen(int j, float& x, float& y) const {
  glm::mat4 m;
  glm::vec2 p;
  if (!haveView_ || !BoneWorld(j, m) || !view_.Project(glm::vec3(m[3]), p)) return false;
  x = p.x;
  y = p.y;
  return true;
}

bool AnimEditor::GizmoPoint(GizmoHandle h, float& x, float& y) const {
  GizmoFrame f;
  glm::vec2 p;
  if (!MakeFrame(f) || !GizmoHandlePoint(mode, h, f, view_, p)) return false;
  x = p.x;
  y = p.y;
  return true;
}

bool AnimEditor::ControlCenter(const std::string& name, float& x, float& y) const {
  for (const ModeHit& c : modeHits_)
    if (c.name == name) {
      x = c.x + c.w * 0.5f;
      y = c.y + c.h * 0.5f;
      return true;
    }
  for (const Control& c : controls_)
    if (c.name == name) {
      x = c.x + c.w * 0.5f;
      y = c.y + c.h * 0.5f;
      return true;
    }
  return false;
}

bool AnimEditor::AssetCenter(const std::string& text, int kind, float& x, float& y) const {
  for (const AssetRow& r : assetRows_)
    if (!r.header && r.kind == kind && r.text == text && r.y >= asY_ && r.y + kRowH <= asY_ + asH_) {
      x = asX_ + asW_ * 0.5f;
      y = r.y + kRowH * 0.5f;
      return true;
    }
  return false;
}

float AnimEditor::XAt(float t) const {
  const float len = viewLen_ > 0 ? viewLen_ : Length();
  return trX_ + (len > 0 ? (t - viewStart_) / len : 0.f) * trW_;
}
float AnimEditor::TimeAt(float x) const {
  const float len = viewLen_ > 0 ? viewLen_ : Length();
  return std::clamp(viewStart_ + (trW_ > 1 ? (x - trX_) / trW_ : 0.f) * len, 0.f, Length());
}

bool AnimEditor::TrackPoint(int ti, float t, float& x, float& y) const {
  for (const TrackRow& r : trackRows_)
    if (r.track == ti) {
      x = XAt(t);
      y = r.y + r.h - 5; // below the stacked items' middle: an empty spot of the row when it has one sub-row
      return x >= trX_ && x <= trX_ + trW_ && y > bodyTop_ && y < tlY_ + tlH_ - 2; // visible (not scrolled away)
    }
  return false;
}

bool AnimEditor::NotifyCenter(int index, float& x, float& y) const {
  for (const NotifyBox& b : notifyBoxes_)
    if (b.index == index) {
      x = b.state ? (b.x0 + b.x1) * 0.5f : b.x0;
      y = b.y + b.h * 0.5f;
      return true;
    }
  return false;
}

int AnimEditor::SubRowOf(int index) const { return index >= 0 && (size_t)index < subRow_.size() ? subRow_[index] : -1; }

bool AnimEditor::Fits(std::string* why) const {
  const bool graph = workMode == Mode::Graph;
  const bool tl = workMode == Mode::Animation || workMode == Mode::Montage;
  for (const Control& c : controls_) {
    const float right = c.tl ? tlX_ + tlW_ : vx_ + vw_, left = c.tl ? tlX_ : vx_;
    if (c.x < left - 0.5f || c.x + c.w > right + 0.5f) {
      if (why) *why = c.name + " clipped";
      return false;
    }
  }
  for (const ModeHit& c : modeHits_)
    if (!graph && (c.x < modeBox_[0] - 0.5f || c.x + c.w > modeBox_[1] + 0.5f)) {
      if (why) *why = c.name + " clipped";
      return false;
    }
  if (!overflow_.empty() && std::none_of(controls_.begin(), controls_.end(), [](const Control& c) { return !c.tl && c.name == "more"; })) {
    if (why) *why = "no » for " + overflow_[0];
    return false;
  }
  if (!tlOverflow_.empty() && std::none_of(controls_.begin(), controls_.end(), [](const Control& c) { return c.tl && c.name == "tl.more"; })) {
    if (why) *why = "no » for " + tlOverflow_[0];
    return false;
  }
  if (!graph && (skW_ < 100 || vw_ < 200 || (tl && tlW_ < 200))) {
    if (why) *why = std::format("panel too small (skeleton {:.0f}, timeline {:.0f}, view {:.0f})", skW_, tlW_, vw_);
    return false;
  }
  return true;
}

// ---- dock ----
void AnimEditor::InstallPanels(Widget& dock, std::function<EditorModel*()> model) {
  modelOf_ = std::move(model);
  auto& sk = dock.Add(MakeBox(Axis::Column, 6));
  sk.id = "anim.skeleton";
  sk.padL = 6, sk.padR = 6, sk.padT = 6;
  auto& search = sk.Add(MakeField("anim.skel.search", "", ""));
  search.placeholder = "뼈 검색…";
  search.tooltip = "이름으로 뼈 찾기";
  auto& list = sk.Add(MakeCustom("anim.skel.list", [this](Widget& w, UIContext& ui) { DrawSkeleton(w, ui); }));
  list.height = Length::Fill();
  dock.Add(MakeCustom("anim.timeline", [this](Widget& w, UIContext& ui) { DrawTimeline(w, ui); }));
  auto& det = dock.Add(MakeBox(Axis::Column, 6));
  det.id = "anim.details";
  det.padL = 10, det.padR = 10, det.padT = 8;
  details_ = &det;
  auto& as = dock.Add(MakeBox(Axis::Column, 6)); // Assets: the model's clips, the montages, the anim graphs
  as.id = "anim.assets";
  as.padL = 6, as.padR = 6, as.padT = 6;
  auto& asSearch = as.Add(MakeField("anim.asset.search", "", ""));
  asSearch.placeholder = "에셋 검색…";
  asSearch.tooltip = "클립, 몽타주, 애님 그래프를 이름으로 찾기 (누르면 열림)";
  auto& asList = as.Add(MakeCustom("anim.asset.list", [this](Widget& w, UIContext& ui) { DrawAssets(w, ui); }));
  asList.height = Length::Fill();
}

std::shared_ptr<DockState> AnimEditor::MakeLayout(const DockState& level, Mode mode) {
  auto d = std::make_shared<DockState>();
  d->titles = level.titles;
  d->titles["anim.skeleton"] = "Skeleton";
  d->titles["anim.timeline"] = "Timeline";
  d->titles["anim.details"] = "Details";
  d->titles["anim.assets"] = "Assets";
  d->titles["anim.mygraph"] = "내 그래프";
  d->titles["scene"] = mode == Mode::Graph ? "미리보기" : "Scene";
  d->titles["anim.graph"] = "Anim Graph";
  d->minWidth = level.minWidth;
  d->minWidth["anim.skeleton"] = 150.f;
  d->minWidth["anim.details"] = 220.f;
  d->minWidth["anim.assets"] = 220.f;
  d->minWidth["anim.timeline"] = 320.f;
  d->minWidth["anim.mygraph"] = 200.f;
  d->minWidth["anim.graph"] = 260.f;
  d->spill = mode == Mode::Animation || mode == Mode::Montage ? "anim.timeline" : "anim.details"; // Hierarchy, Project ...: from the Window menu, they join these tabs
  const int det = d->AddLeaf({"anim.details"});
  if (mode == Mode::Graph) { // preview over "내 그래프" | the graph | Details
    const int pre = d->AddLeaf({"scene"});
    const int mine = d->AddLeaf({"anim.mygraph"});
    const int left = d->AddSplit(Axis::Column, 0.56f, pre, mine);
    const int canvas = d->AddLeaf({"anim.graph"});
    const int right = d->AddSplit(Axis::Row, 0.74f, canvas, det);
    d->AddSplit(Axis::Row, 0.26f, left, right);
    return d;
  }
  const int skel = d->AddLeaf({"anim.skeleton"});
  const int view = d->AddLeaf({"scene"});
  if (mode == Mode::Skeleton) { // bones | view | Details
    const int right = d->AddSplit(Axis::Row, 0.74f, view, det);
    d->AddSplit(Axis::Row, 0.18f, skel, right);
    return d;
  }
  const int bottom = d->AddLeaf({"anim.timeline"});
  const int assets = d->AddLeaf({"anim.assets"});
  const int centre = d->AddSplit(Axis::Column, 0.66f, view, bottom);
  const int side = d->AddSplit(Axis::Column, 0.58f, det, assets);
  const int right = d->AddSplit(Axis::Row, 0.74f, centre, side);
  d->AddSplit(Axis::Row, 0.15f, skel, right);
  return d; // layoutPath stays empty: the per-user layout file keeps the level layout
}

// ---- Details ----
void AnimEditor::BuildDetails(EditorModel& model, UIContext& ui) {
  if (!details_) return;
  if (graphDetails) { // the Anim Graph editor fills it
    detailsKey_.clear();
    return;
  }
  if (Widget* f = ui.Focused(); f && f->id.rfind("anim.d.", 0) == 0) return; // typing: rebuild after the edit
  std::string ikKey; // Skeleton mode shows the IK settings: they change with the component
  if (workMode == Mode::Skeleton && !object.empty())
    if (SceneObject* io = model.scene.Find(object))
      if (Component* ic = io->Find("AnimatorIK")) {
        const AnimatorIK& ik = *static_cast<const AnimatorIK*>(ic->data);
        ikKey = std::format("{}{}{}{}{}{}{}{}", ik.footIK, ik.handIK, ik.leftFoot, ik.rightFoot, ik.leftHand, ik.rightHand, ik.head, ik.lookAt);
      } else ikKey = "-";
  const std::string key = std::format("{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}|{}", (int)sel, notify, section, track, bone, layer, montage, clip,
                                      AnimAssets::Instance().Revision(), (const void*)data_.get(), (int)workMode, ikKey);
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
    auto& f = details_->Add(MakeField("anim.d." + id, label, value));
    f.tooltip = tip;
    f.onCommit = [commit](Widget& w) { commit(w.text2); };
  };
  auto choice = [&](const std::string& id, const std::string& label, std::vector<std::string> options, const std::string& value, const std::string& tip,
                    std::function<void(const std::string&)> commit) {
    auto& c = details_->Add(MakeCombo("anim.d." + id, label, std::move(options), value));
    c.tooltip = tip;
    c.onChange = [commit](Widget& w) { commit(w.text2); };
  };
  auto buttons = [&](std::vector<std::pair<std::string, std::function<void()>>> list) {
    auto& row = details_->Add(MakeBox(Axis::Row, 6));
    row.padT = 4;
    for (auto& [label, run] : list) {
      auto& b = row.Add(RaisedButton(ui, "anim.d.b" + std::to_string(row.children.size()), label));
      b.onClick = [run](Widget&) { run(); };
    }
  };
  auto secs = [](float v) { return std::format("{:.3g}", v); };
  if (!data_) {
    title("Details", "세부 정보");
    note("Animator와 스킨 모델이 있는 오브젝트를 고르세요");
    return;
  }
  std::vector<std::string> bones{"(오브젝트)"};
  for (const Joint& j : data_->skeleton.joints) bones.push_back(j.name);
  const std::vector<AnimNotify>& list = Notifies();
  const bool skel = workMode == Mode::Skeleton;
  if (!skel && sel == Sel::Notify && notify >= 0 && (size_t)notify < list.size()) {
    const AnimNotify n = list[notify];
    const int i = notify;
    title(n.IsState() ? "Notify State" : "Notify", n.IsState() ? "노티파이 스테이트: 시작과 끝이 있는 노티파이" : "노티파이: 한 시점에 한 번");
    auto set = [this, m, i](std::function<void(AnimNotify&)> f, std::string label) {
      return [this, m, i, f, label](const std::string& v) {
        if ((size_t)i >= Notifies().size()) return;
        AnimNotify a = Notifies()[i];
        (void)v;
        f(a);
        EditNotify(*m, i, a, label);
      };
    };
    choice("kind", "Kind", {"이벤트", "소리", "이펙트", "판정 창"}, KindValue(n.kind), "종류", [this, m, i](const std::string& v) {
      AnimNotify a = Notifies()[i];
      for (AnimNotify::Kind k : {AnimNotify::Kind::Event, AnimNotify::Kind::Sound, AnimNotify::Kind::Effect, AnimNotify::Kind::Window})
        if (v == KindValue(k)) a.kind = k;
      EditNotify(*m, i, a, "Notify kind");
    });
    field("name", "Name", n.name, n.kind == AnimNotify::Kind::Event ? "이름: 부를 C# 메서드, 스테이트면 C# 클래스 이름" : "이름", [this, m, i](const std::string& v) {
      AnimNotify a = Notifies()[i];
      a.name = v;
      EditNotify(*m, i, a, "Notify name");
    });
    if (n.kind == AnimNotify::Kind::Sound || n.kind == AnimNotify::Kind::Effect) {
      std::vector<std::string> assets;
      if (model.assets)
        for (const AssetRecord* r : model.assets->All())
          if (n.kind == AnimNotify::Kind::Sound ? HasExt(r->path, {".wav", ".ogg", ".mp3", ".flac"}) : HasExt(r->path, {".vfx"})) assets.push_back(r->path);
      if (!n.asset.empty() && std::find(assets.begin(), assets.end(), n.asset) == assets.end()) assets.push_back(n.asset);
      if (assets.empty()) assets.push_back("");
      choice("asset", "Asset", assets, n.asset, n.kind == AnimNotify::Kind::Sound ? "에셋: 소리 파일" : "에셋: 이펙트 (.vfx)", [this, m, i](const std::string& v) {
        AnimNotify a = Notifies()[i];
        a.asset = v;
        EditNotify(*m, i, a, "Notify asset");
      });
      choice("bone", "Bone", bones, n.bone.empty() ? bones[0] : n.bone, "뼈: 이 위치에서 재생, 스테이트는 따라감", [this, m, i](const std::string& v) {
        AnimNotify a = Notifies()[i];
        a.bone = v == "(오브젝트)" ? std::string() : v;
        EditNotify(*m, i, a, "Notify bone");
      });
    }
    field("start", "Start", secs(n.time), "시작 (초)", [this, m, i, n](const std::string& v) { MoveNotify(*m, i, Num(v, n.time), n.duration); });
    field("dur", "Duration", secs(n.duration), "길이 (초): 0이면 한 시점", [this, m, i](const std::string& v) {
      AnimNotify a = Notifies()[i];
      a.duration = std::max(Num(v, a.duration), 0.f);
      EditNotify(*m, i, a, "Notify duration");
    });
    if (n.kind == AnimNotify::Kind::Sound)
      field("vol", "Volume", secs(n.volume), "음량 (0..1)", [this, m, i](const std::string& v) {
        AnimNotify a = Notifies()[i];
        a.volume = std::clamp(Num(v, a.volume), 0.f, 4.f);
        EditNotify(*m, i, a, "Notify volume");
      });
    const std::vector<std::string> tracks = TrackNames();
    choice("track", "Track", tracks, tracks[std::clamp(n.track, 0, (int)tracks.size() - 1)], "트랙", [this, m, i, tracks](const std::string& v) {
      AnimNotify a = Notifies()[i];
      for (size_t k = 0; k < tracks.size(); ++k)
        if (tracks[k] == v) a.track = (int)k;
      EditNotify(*m, i, a, "Notify track");
    });
    (void)set;
    buttons({{"삭제", [this, m, i] { RemoveNotify(*m, i); }}});
    return;
  }
  auto md = MontageDoc();
  if (!skel && sel == Sel::Section && md && section >= 0 && (size_t)section < md->sections.size()) {
    const MontageDef::Section s = md->sections[section];
    const int i = section;
    title("Section", "섹션: 몽타주의 이름 붙은 구간");
    field("name", "Name", s.name, "이름", [this, m, i](const std::string& v) {
      auto d0 = MontageDoc();
      if (!d0 || v.empty() || d0->FindSection(v) >= 0) return;
      MontageDef d = *d0;
      const std::string old = d.sections[i].name;
      for (MontageDef::Section& x : d.sections)
        if (x.next == old) x.next = v;
      d.sections[i].name = v;
      WriteMontageDoc(*m, d, "Rename section");
    });
    if (i > 0)
      field("start", "Start", secs(s.time), "시작 (초)", [this, m, i](const std::string& v) {
        MontageDef d = *MontageDoc();
        d.sections[i].time = std::clamp(Num(v, d.sections[i].time), 0.f, Length());
        d.Normalize();
        WriteMontageDoc(*m, d, "Move section");
      });
    std::vector<std::string> next{"(끝)"};
    for (const MontageDef::Section& x : md->sections) next.push_back(x.name);
    choice("next", "Next", next, s.next.empty() ? next[0] : s.next, "다음: 이 섹션 뒤에 갈 섹션 (자기 자신 = 반복)", [this, m, i](const std::string& v) {
      MontageDef d = *MontageDoc();
      d.sections[i].next = v == "(끝)" ? std::string() : v;
      WriteMontageDoc(*m, d, "Section next");
    });
    std::vector<std::pair<std::string, std::function<void()>>> b{{s.next == s.name ? "반복 끄기" : "반복 켜기", [this, m] { ToggleSectionLoop(*m); }}};
    if (i > 0) b.push_back({"삭제", [this, m, i] { RemoveSection(*m, i); }});
    buttons(b);
    return;
  }
  if (!skel && sel == Sel::Track && track >= 0) {
    const std::vector<std::string> tracks = TrackNames();
    if ((size_t)track < tracks.size()) {
      const int i = track;
      title("Notify Track", "노티파이 트랙");
      field("name", "Name", tracks[i], "이름", [this, m, i](const std::string& v) { RenameTrack(*m, i, v); });
      int count = 0;
      for (const AnimNotify& n : list) count += n.track == i;
      note(std::format("노티파이 {}개 · 오른쪽 클릭으로 추가", count));
      return;
    }
  }
  if (skel && bone < 0) { // nothing picked: the skeleton as a whole
    title("Skeleton", "뼈대");
    int skinned = 0;
    for (const Joint& j : data_->skeleton.joints) skinned += j.skinned;
    note(std::format("뼈 {}개 · 스킨에 쓰이는 뼈 {}개", data_->skeleton.joints.size(), skinned));
    note("왼쪽 목록이나 화면에서 뼈를 고르면 래그돌·IK·뼈 설정이 여기 나옵니다");
    return;
  }
  if ((sel == Sel::Bone || skel) && bone >= 0) {
    const AnimClipEdit e = EditCopy();
    title(data_->skeleton.joints[bone].name, "뼈");
    if (skel) { // the bone itself: where it sits, what it belongs to
      const Joint& jt = data_->skeleton.joints[bone];
      int kids = 0;
      for (const Joint& j : data_->skeleton.joints) kids += j.parent == bone;
      note(std::format("부모 {} · 자식 {}개 · {}", jt.parent >= 0 ? data_->skeleton.joints[jt.parent].name : std::string("(없음)"), kids, jt.skinned ? "스킨에 쓰임" : "스킨에 안 쓰임"));
      note(std::format("기본 위치 {:.3f}, {:.3f}, {:.3f}", jt.t.x, jt.t.y, jt.t.z));
    }
    std::vector<std::string> layers;
    for (const AnimKeyLayer& L : e.layers) layers.push_back(L.name);
    if (skel) {
    } else if (!layers.empty()) {
      layer = std::clamp(layer, 0, (int)layers.size() - 1);
      const AnimKeyLayer& L = e.layers[layer];
      choice("layer", "Layer", layers, L.name, "키 레이어: 원본 클립 위에 더해지는 키", [this, layers](const std::string& v) {
        for (size_t k = 0; k < layers.size(); ++k)
          if (layers[k] == v) layer = (int)k;
      });
      auto& w = details_->Add(MakeField("anim.d.weight", "Weight", std::format("{:.2f}", L.weight)));
      w.slider = true;
      w.sliderMin = 0, w.sliderMax = 1;
      w.tooltip = "가중치";
      w.onCommit = [this, m](Widget& x) { SetLayerWeight(*m, Num(x.text2, 1)); };
      auto& mu = details_->Add(MakeToggle("anim.d.mute", "Mute", L.mute));
      mu.tooltip = "뮤트: 이 레이어를 잠시 끔";
      mu.onChange = [this, m](Widget&) { ToggleMute(*m); };
      const AnimKeyTrack* tr = L.Track(data_->skeleton.joints[bone].name);
      float t = time;
      if (md) t += md->start;
      bool here = false;
      if (tr)
        for (const AnimKey& k : tr->keys) here = here || std::fabs(k.time - t) < 0.5f / 60.f;
      note(std::format("이 레이어의 키 {}개{}", tr ? tr->keys.size() : 0, here ? " · 지금 시간에 키 있음" : ""));
    } else note("기즈모로 자세를 잡고 키를 넣으면 레이어가 생깁니다");
    if (!skel) {
      buttons({{"키 추가", [this, m] { AddKey(*m); }}, {"키 삭제", [this, m] { DeleteKey(*m); }}});
      buttons({{"레이어 추가", [this, m] { AddLayer(*m); }}, {"새 클립으로 굽기", [this, m] { Bake(*m); }}});
    }
    // 7-1b: this bone's ragdoll body, when the previewed object has a Ragdoll (Ragdoll.bones, undoable "set")
    SceneObject* ro = object.empty() ? nullptr : m->scene.Find(object);
    Component* rc = ro ? ro->Find("Ragdoll") : nullptr;
    if (skel && rc && data_->skeleton.joints[bone].skinned) {
      const Ragdoll& rag = *static_cast<const Ragdoll*>(rc->data);
      const std::string name = data_->skeleton.joints[bone].name;
      title("Ragdoll", "래그돌: 이 뼈의 물리 캡슐과 관절");
      auto write = [this, m](std::vector<RagdollBoneSetup> list, const char* what) {
        std::string v = "[";
        for (size_t i = 0; i < list.size(); ++i) {
          const RagdollBoneSetup& b = list[i];
          v += std::format("{}{{\"bone\":\"{}\",\"enabled\":{},\"radius\":{},\"swing\":{},\"twist\":{},\"weight\":{}}}", i ? "," : "", b.bone,
                           b.enabled ? "true" : "false", b.radius, b.swing, b.twist, b.weight);
        }
        Command c;
        c.name = "set";
        c.target = object;
        c.args = "{\"path\":\"Ragdoll.bones\",\"value\":" + v + "]}";
        std::string err;
        if (!m->bus.Execute(c, &err)) LogWarn("{}: {}", what, err);
      };
      const RagdollBoneSetup* cur = nullptr;
      for (const RagdollBoneSetup& b : rag.bones)
        if (b.bone == name) cur = &b;
      if (!cur) {
        note(rag.bones.empty() ? "자동 설정 사용 중 (뼈마다 캡슐)" : "이 뼈는 설정에 없음: 자동 값");
        buttons({{"뼈 설정 만들기", [this, m, write] {
                    SceneObject* o = m->scene.Find(object);
                    Component* c = o ? o->Find("Ragdoll") : nullptr;
                    if (!c) return;
                    Ragdoll copy = *static_cast<const Ragdoll*>(c->data);
                    GenerateRagdollSetup(data_->skeleton, copy);
                    write(copy.bones, "Generate ragdoll");
                  }}});
      } else {
        auto edit = [this, m, write, name](const char* what, std::function<void(RagdollBoneSetup&)> fn) {
          SceneObject* o = m->scene.Find(object);
          Component* c = o ? o->Find("Ragdoll") : nullptr;
          if (!c) return;
          std::vector<RagdollBoneSetup> list = static_cast<const Ragdoll*>(c->data)->bones;
          for (RagdollBoneSetup& b : list)
            if (b.bone == name) fn(b);
          write(list, what);
        };
        auto& on = details_->Add(MakeToggle("anim.d.ragon", "Simulate", cur->enabled));
        on.tooltip = "물리로 움직임 (끄면 부모 뼈를 따라감)";
        on.onChange = [edit](Widget& w) { const bool v = w.text2 == "true"; edit("Ragdoll bone", [v](RagdollBoneSetup& b) { b.enabled = v; }); };
        field("ragr", "Radius", secs(cur->radius), "캡슐 반지름 (m, 0 = 자동)", [edit](const std::string& v) { const float f = std::max(Num(v, 0), 0.f); edit("Ragdoll radius", [f](RagdollBoneSetup& b) { b.radius = f; }); });
        field("rags", "Swing", secs(cur->swing), "흔들림 한계 (도, -1 = 래그돌 기본값)", [edit](const std::string& v) { const float f = Num(v, -1); edit("Ragdoll swing", [f](RagdollBoneSetup& b) { b.swing = f; }); });
        field("ragt", "Twist", secs(cur->twist), "비틀림 한계 (도, -1 = 래그돌 기본값)", [edit](const std::string& v) { const float f = Num(v, -1); edit("Ragdoll twist", [f](RagdollBoneSetup& b) { b.twist = f; }); });
        field("ragw", "Weight", secs(cur->weight), "물리 비중 0..1 (섞일 때)", [edit](const std::string& v) { const float f = std::clamp(Num(v, 1), 0.f, 1.f); edit("Ragdoll weight", [f](RagdollBoneSetup& b) { b.weight = f; }); });
      }
    }
    if (skel) { // 7-1b: IK roles of this bone (AnimatorIK; the whole character's switches too)
      const std::string name = data_->skeleton.joints[bone].name;
      Component* ic = ro ? ro->Find("AnimatorIK") : nullptr;
      title("IK", "IK: 발·손·시선 (AnimatorIK 컴포넌트)");
      if (!ic) {
        note("이 오브젝트에는 AnimatorIK가 없습니다");
        buttons({{"IK 추가", [this, m] {
                    Command c;
                    c.name = "addcomp";
                    c.target = object;
                    c.args = R"({"type":"AnimatorIK"})";
                    std::string err;
                    if (!m->bus.Execute(c, &err)) LogWarn("Add AnimatorIK: {}", err);
                  }}});
      } else {
        const AnimatorIK& ik = *static_cast<const AnimatorIK*>(ic->data);
        auto setIK = [this, m](const std::string& prop, const std::string& value) {
          Command c;
          c.name = "set";
          c.target = object;
          c.args = "{\"path\":\"AnimatorIK." + prop + "\",\"value\":" + value + "}";
          std::string err;
          if (!m->bus.Execute(c, &err)) LogWarn("IK {}: {}", prop, err);
        };
        auto& foot = details_->Add(MakeToggle("anim.d.footik", "Foot IK", ik.footIK));
        foot.tooltip = "발이 발 밑의 바닥에 닿게 (경사, 계단)";
        foot.onChange = [setIK](Widget& w) { setIK("footIK", w.text2 == "true" ? "true" : "false"); };
        auto& hand = details_->Add(MakeToggle("anim.d.handik", "Hand IK", ik.handIK));
        hand.tooltip = "손이 앞의 벽이나 손잡이 오브젝트에 닿게";
        hand.onChange = [setIK](Widget& w) { setIK("handIK", w.text2 == "true" ? "true" : "false"); };
        struct Role { const char* label; const std::string* bone; const char* prop; };
        const Role roles[] = {{"왼발", &ik.leftFoot, "leftFoot"}, {"오른발", &ik.rightFoot, "rightFoot"}, {"왼손", &ik.leftHand, "leftHand"},
                              {"오른손", &ik.rightHand, "rightHand"}, {"머리 (시선)", &ik.head, "head"}};
        std::string current = "(없음)";
        std::vector<std::string> labels{"(없음)"};
        for (const Role& r : roles) {
          labels.push_back(r.label);
          if (*r.bone == name && current == "(없음)") current = r.label;
        }
        choice("ikrole", "IK 역할", labels, current, "이 뼈를 IK의 어느 자리로 쓸지 (고르면 AnimatorIK에 이 뼈 이름이 들어갑니다)", [roles, setIK, name](const std::string& v) {
          for (const Role& r : roles)
            if (v == r.label) setIK(r.prop, "\"" + name + "\"");
        });
        note(current == "(없음)" ? "이 뼈는 IK에 쓰이지 않습니다" : std::format("이 뼈는 IK의 {}로 쓰입니다", current));
      }
    }
    return;
  }
  if (md) {
    title(Stem(montage), "몽타주");
    note("Montage");
    choice("clip", "Clip", Clips(), md->clip, "클립", [this, m](const std::string& v) {
      MontageDef d = *MontageDoc();
      d.clip = v;
      WriteMontageDoc(*m, d, "Montage clip");
    });
    field("slot", "Slot", md->slot, "슬롯: 같은 슬롯의 몽타주는 서로 끊음", [this, m](const std::string& v) {
      MontageDef d = *MontageDoc();
      d.slot = v.empty() ? "DefaultSlot" : v;
      WriteMontageDoc(*m, d, "Montage slot");
    });
    choice("from", "From Bone", bones, md->fromBone.empty() ? bones[0] : md->fromBone, "이 뼈와 그 아래만 (상체 슬롯 등)", [this, m](const std::string& v) {
      MontageDef d = *MontageDoc();
      d.fromBone = v == "(오브젝트)" ? std::string() : v;
      WriteMontageDoc(*m, d, "Montage bones");
    });
    auto num = [&](const char* id, const char* label, float value, const char* tip, float MontageDef::*member) {
      field(id, label, secs(value), tip, [this, m, member](const std::string& v) {
        MontageDef d = *MontageDoc();
        d.*member = Num(v, d.*member);
        d.Normalize();
        WriteMontageDoc(*m, d, "Montage settings");
      });
    };
    num("bin", "Blend In", md->blendIn, "블렌드 인 (초)", &MontageDef::blendIn);
    num("bout", "Blend Out", md->blendOut, "블렌드 아웃 (초)", &MontageDef::blendOut);
    num("rate", "Rate", md->rate, "재생 속도", &MontageDef::rate);
    note(std::format("섹션 {}개 · 노티파이 {}개", md->sections.size(), md->notifies.size()));
    return;
  }
  const AnimClip* c = Clip();
  title(c ? c->name : "Details", "클립");
  note("Clip");
  if (c) {
    const AnimClipEdit e = EditCopy();
    note(std::format("{:.2f}초 · 키 레이어 {}개 · 노티파이 {}개", c->duration, e.layers.size(), e.notifies.size()));
  }
  note("뼈를 고르면 키, 노티파이를 고르면 그 설정이 여기 나옵니다");
  buttons({{"새 몽타주 만들기", [this, m] { NewMontage(*m); }}});
}

// ---- input ----
bool AnimEditor::HandleSkeleton(const InputEvent& ev) {
  using T = InputEvent::Type;
  const bool inside = ev.x >= skX_ && ev.y >= skY_ && ev.x < skX_ + skW_ && ev.y < skY_ + skH_;
  if (!inside) return false;
  if (ev.type == T::Wheel) {
    skScroll_ = std::max(0.f, skScroll_ - ev.wheel * kRowH * 3);
    return true;
  }
  if (ev.type == T::MouseDown && ev.button == 1) {
    const int row = (int)((ev.y - skY_ + skScroll_) / kRowH);
    if (data_ && row >= 0 && (size_t)row < skRows_.size()) SelectBone(data_->skeleton.joints[skRows_[row]].name);
    return true;
  }
  return ev.type == T::MouseUp;
}

bool AnimEditor::HandleTimeline(const InputEvent& ev, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  const bool inside = ev.x >= tlX_ && ev.y >= tlY_ && ev.x < tlX_ + tlW_ && ev.y < tlY_ + tlH_;
  if (ev.type == T::MouseMove && (drag_ == Drag::Scrub || drag_ == Drag::NotifyMove || drag_ == Drag::NotifyStart || drag_ == Drag::NotifyEnd)) {
    if (drag_ == Drag::Scrub) SetTime(TimeAt(ev.x));
    else dragTime_ = TimeAt(ev.x);
    return true;
  }
  if (ev.type == T::MouseUp && ev.button == 1 && drag_ != Drag::None && drag_ != Drag::Gizmo) {
    const Drag was = drag_;
    drag_ = Drag::None;
    const std::vector<AnimNotify>& list = Notifies();
    if (notify >= 0 && (size_t)notify < list.size()) {
      const AnimNotify n = list[notify];
      if (was == Drag::NotifyMove && std::fabs(dragTime_ - dragGrab_ - n.time) > 1e-4f) MoveNotify(model, notify, dragTime_ - dragGrab_, n.duration);
      else if (was == Drag::NotifyEnd) MoveNotify(model, notify, n.time, dragTime_ - n.time);
      else if (was == Drag::NotifyStart) MoveNotify(model, notify, std::min(dragTime_, n.End() - 0.02f), n.End() - std::min(dragTime_, n.End() - 0.02f));
    }
    return true;
  }
  if (!inside) return false;
  if (ev.type == T::Wheel) {
    const float len = Length();
    if (ev.ctrl && len > 0) { // zoom around the pointer
      const float at = TimeAt(ev.x), cur = viewLen_ > 0 ? viewLen_ : len;
      viewLen_ = std::clamp(cur * std::pow(0.8f, ev.wheel), std::min(0.05f, len), len);
      viewStart_ = std::clamp(at - (ev.x - trX_) / std::max(trW_, 1.f) * viewLen_, 0.f, std::max(len - viewLen_, 0.f));
      if (viewLen_ >= len - 1e-4f) viewLen_ = 0, viewStart_ = 0;
    } else if (ev.shift && viewLen_ > 0) viewStart_ = std::clamp(viewStart_ - ev.wheel * viewLen_ * 0.1f, 0.f, std::max(len - viewLen_, 0.f));
    else tlScroll_ = std::max(0.f, tlScroll_ - ev.wheel * kSubH * 2);
    return true;
  }
  if (ev.type == T::MouseUp || ev.type == T::MouseMove) return ev.type == T::MouseUp;
  if (ev.type != T::MouseDown) return false;
  for (const Control& c : controls_)
    if (c.tl && ev.x >= c.x && ev.y >= c.y && ev.x < c.x + c.w && ev.y < c.y + c.h) {
      if (ev.button == 1) Press(c.name, model, ui);
      return true;
    }
  const bool left = ev.button == 1, right = ev.button == 3;
  const float t = TimeAt(ev.x);
  if (ev.y < bodyTop_) { // the header (its controls took the click above) and the ruler: scrub (the playhead follows)
    if (left && ev.y >= rulerY_ && ev.x >= trX_) {
      drag_ = Drag::Scrub;
      SetTime(t);
    }
    return true;
  }
  auto md = MontageDoc();
  if (sectionY_ >= 0 && ev.y >= sectionY_ && ev.y < sectionY_ + kStripH) {
    int hit = -1;
    if (md)
      for (size_t i = 0; i < md->sections.size(); ++i)
        if (std::fabs(XAt(md->sections[i].time) - ev.x) <= 6 || (ev.x > XAt(md->sections[i].time) && ev.x < XAt(md->sections[i].time) + 70)) hit = (int)i;
    if (left) {
      if (hit >= 0) section = hit, sel = Sel::Section, notify = -1;
      else SetTime(t);
    } else if (right) {
      EditorModel* m = &model;
      std::vector<UIContext::MenuItem> items{{"여기에 섹션 추가", [this, m, t] { SetTime(t); AddSection(*m); }}};
      if (hit >= 0) {
        section = hit;
        sel = Sel::Section;
        items.push_back({"반복 켜기 / 끄기", [this, m] { ToggleSectionLoop(*m); }});
        if (hit > 0) items.push_back({"섹션 삭제", [this, m, hit] { RemoveSection(*m, hit); }});
      }
      items.push_back({"전체 보기", [this] { viewStart_ = 0, viewLen_ = 0; }, true, false, "F"});
      ui.OpenGroupedMenu(ev.x, ev.y, std::move(items), {"반복 켜기 / 끄기", "섹션 삭제"}, {"전체 보기"});
    }
    return true;
  }
  // the Key group: the header row (a click in its label folds it) and one row per layer
  auto keyClick = [&](int forLayer) {
    if (left) {
      float best = t;
      const AnimClipEdit e = EditCopy();
      const float start = md ? md->start : 0.f;
      if (forLayer >= 0) layer = forLayer;
      if ((size_t)layer < e.layers.size() && bone >= 0)
        if (const AnimKeyTrack* tr = e.layers[layer].Track(data_->skeleton.joints[bone].name))
          for (const AnimKey& k : tr->keys)
            if (std::fabs(XAt(k.time - start) - ev.x) <= 6) best = k.time - start;
      SetTime(best);
    } else if (right) {
      EditorModel* m = &model;
      SetTime(t);
      if (forLayer >= 0) layer = forLayer;
      // the same search popup as the Graph's: sections, type to narrow
      ui.OpenGroupedMenu(ev.x, ev.y, {{"키 추가", [this, m] { AddKey(*m); }, bone >= 0, false, "K"},
                                      {"여기에 섹션 추가", [this, m, t] { SetTime(t); AddSection(*m); }},
                                      {"키 삭제", [this, m] { DeleteKey(*m); }, bone >= 0},
                                      {"전체 보기", [this] { viewStart_ = 0, viewLen_ = 0; }, true, false, "F"}},
                         {"키 삭제"}, {"전체 보기"});
    }
    return true;
  };
  auto fold = [&](const char* group) {
    if (!folded_.erase(group)) folded_.insert(group);
    return true;
  };
  if (ev.y >= keyY_ && ev.y < keyY_ + kStripH) return left && ev.x < trX_ - 4 ? fold("key") : keyClick(-1);
  for (const LayerRow& lr : layerRows_)
    if (ev.y >= lr.y && ev.y < lr.y + kStripH - 4) return ev.x < trX_ - 4 ? (left ? (layer = lr.layer, true) : true) : keyClick(lr.layer);
  if (notifyHeadY_ >= 0 && ev.y >= notifyHeadY_ && ev.y < notifyHeadY_ + kGroupH) return left && ev.x < trX_ - 4 ? fold("notify") : true;
  // notify tracks
  for (const TrackRow& r : trackRows_) {
    if (ev.y < r.y || ev.y >= r.y + r.h) continue;
    if (ev.x < trX_ - 4) { // the track's name
      track = r.track;
      sel = Sel::Track;
      notify = -1;
      return true;
    }
    int hit = -1;
    Drag how = Drag::NotifyMove;
    for (auto it = notifyBoxes_.rbegin(); it != notifyBoxes_.rend(); ++it) {
      const NotifyBox& b = *it;
      if (ev.y < b.y || ev.y >= b.y + b.h) continue;
      if (b.state) {
        if (std::fabs(ev.x - b.x1) <= 5) { hit = b.index; how = Drag::NotifyEnd; break; }
        if (std::fabs(ev.x - b.x0) <= 4) { hit = b.index; how = Drag::NotifyStart; break; }
        if (ev.x > b.x0 && ev.x < b.x1) { hit = b.index; break; }
      } else if (std::fabs(ev.x - b.x0) <= 7) { hit = b.index; break; }
    }
    if (left) {
      if (hit >= 0) {
        notify = hit;
        sel = Sel::Notify;
        drag_ = how;
        dragTime_ = t;
        dragGrab_ = t - Notifies()[hit].time;
      } else if (sel == Sel::Notify) sel = Sel::None, notify = -1;
    } else if (right) {
      if (hit >= 0) notify = hit, sel = Sel::Notify;
      OpenTrackMenu(model, ui, ev.x, ev.y, r.track, t, hit);
    }
    return true;
  }
  return true;
}

bool AnimEditor::HandleViewport(const InputEvent& ev, const Widget& view, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  const bool inside = ev.x >= view.x && ev.y >= view.y && ev.x < view.x + view.w && ev.y < view.y + view.h;
  const glm::vec2 mouse(ev.x, ev.y);
  if (ev.type == T::MouseMove) {
    if (drag_ == Drag::Gizmo) {
      const GizmoDelta d = gizmo_.Update(mouse, false);
      glm::mat4 parent(world_);
      const int p = data_ ? data_->skeleton.joints[bone].parent : -1;
      if (p >= 0 && (size_t)p < poseModel_.size()) parent = world_ * poseModel_[p];
      glm::mat3 pr(parent);
      for (int i = 0; i < 3; ++i) pr[i] = glm::length(pr[i]) > 1e-6f ? glm::normalize(pr[i]) : pr[i];
      const glm::quat parentR = glm::quat_cast(pr);
      if (mode == GizmoMode::Rotate) PoseBone(dragT_, glm::inverse(parentR) * d.rotate * parentR * dragR_);
      else PoseBone(dragT_ + glm::inverse(glm::mat3(parent)) * d.move, dragR_);
      return true;
    }
    GizmoFrame f;
    hot_ = inside && bone >= 0 && MakeFrame(f) ? GizmoHit(mode, f, view_, mouse) : GizmoHandle::None;
    return false;
  }
  if (ev.type == T::MouseUp && ev.button == 1 && drag_ == Drag::Gizmo) {
    drag_ = Drag::None;
    return true;
  }
  if (!inside || ev.alt) return false;
  if (ev.type == T::Wheel) return ev.y < vy_ + Bar();
  if (ev.type == T::MouseUp) return ev.button == 1;
  if (ev.type != T::MouseDown || ev.button != 1) return false;
  if (PressModeBar(ev.x, ev.y, model, ui)) return true;
  for (const Control& c : controls_)
    if (!c.tl && ev.x >= c.x && ev.y >= c.y && ev.x < c.x + c.w && ev.y < c.y + c.h) {
      Press(c.name, model, ui);
      return true;
    }
  if (ev.y < vy_ + Bar()) return true;
  GizmoFrame f;
  if (bone >= 0 && MakeFrame(f)) {
    const GizmoHandle h = GizmoHit(mode, f, view_, mouse);
    if (h != GizmoHandle::None && gizmo_.Begin(mode, h, f, view_, mouse)) {
      LocalPose pose;
      CurrentPose(pose);
      dragT_ = pose.t[bone];
      dragR_ = pose.r[bone];
      drag_ = Drag::Gizmo;
      hot_ = h;
      return true;
    }
  }
  int best = -1;
  float bestD = 12.f;
  for (size_t j = 0; j < poseModel_.size(); ++j) {
    float x, y;
    if (!JointScreen((int)j, x, y)) continue;
    const float d = std::hypot(x - ev.x, y - ev.y);
    if (d < bestD) bestD = d, best = (int)j;
  }
  if (best >= 0) SelectBone(data_->skeleton.joints[best].name);
  return true;
}

void AnimEditor::HandleEvents(std::vector<InputEvent>& events, const Widget& view, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  if (model.playing || vw_ <= 0 || ui.ModalOpen()) return;
  std::erase_if(events, [&](const InputEvent& ev) {
    if (ev.type == T::MouseMove) {
      mouseX_ = ev.x, mouseY_ = ev.y;
      std::string over;
      for (const Control& c : controls_)
        if (ev.x >= c.x && ev.y >= c.y && ev.x < c.x + c.w && ev.y < c.y + c.h) over = c.name;
      for (const ModeHit& c : modeHits_)
        if (ev.x >= c.x && ev.y >= c.y && ev.x < c.x + c.w && ev.y < c.y + c.h) over = c.name;
      if (over != hoverName_) hoverName_ = over, hoverTime_ = 0;
    }
    if (ev.type == T::KeyDown) {
      if (ev.ctrl || ev.alt || drag_ != Drag::None) return false;
      switch (ev.key) {
        case Key::K: AddKey(model); return true;
        case Key::Space: Press("play", model, ui); return true;
        case Key::Delete:
          if (sel == Sel::Notify && notify >= 0) RemoveNotify(model, notify);
          else if (sel == Sel::Section && section > 0) RemoveSection(model, section);
          else DeleteKey(model);
          return true;
        case Key::F: viewStart_ = 0, viewLen_ = 0; return true; // fit: the whole clip (F fits in every editor)
        case Key::W: mode = GizmoMode::Move; return true;
        case Key::E: mode = GizmoMode::Rotate; return true;
        case Key::Left: SetTime(time - 1.f / 30.f); return true;
        case Key::Right: SetTime(time + 1.f / 30.f); return true;
        default: return false;
      }
    }
    if (ev.type == T::KeyUp) return false;
    if (drag_ == Drag::Gizmo) return HandleViewport(ev, view, model, ui);
    if (drag_ != Drag::None) return HandleTimeline(ev, model, ui);
    return HandleSkeleton(ev) || HandleAssets(ev, model, ui) || HandleTimeline(ev, model, ui) || HandleViewport(ev, view, model, ui);
  });
}

// ---- drawing ----
void AnimEditor::DrawTooltip(UIContext& ui) {
  if (hoverName_.empty() || hoverTime_ < 0.5f) return;
  for (const Control& c : controls_)
    if (c.name == hoverName_ && !c.tip.empty()) {
      const Theme& t = ui.Tokens();
      const float fs = t.FontSize("caption", 12), w = ui.Measure(fs, c.tip) + 16;
      const float x = std::min(c.x, std::max(vx_, c.x + c.w - w)), y = c.y + c.h + 4;
      ui.Batch().Rect(x, y, w, fs + 12, t.C("raise"), 4, 1, t.C("line-strong"));
      ui.Text(x + 8, y + 5, fs, t.C("fg"), c.tip);
      return;
    }
}

// The rig over the model: each IK chain the object's AnimatorIK solves (feet, hands, look-at, FABRIK) as a coloured line along its
// bones, a ring where its target is (an object, or the wall point a hand reaches for), the elbow / knee limit written at the joint,
// and the ragdoll's bodies as capsules. What each colour means is written under the model.
void AnimEditor::DrawRig(Batch2D& b, UIContext& ui, const Theme& t, EditorModel& model) {
  rigIK_ = rigTargets_ = rigBodies_ = 0;
  if (!data_ || !haveView_) return;
  const Skeleton& sk = data_->skeleton;
  SceneObject* obj = model.scene.Find(object);
  if (!obj) return;
  const float fs = t.FontSize("caption", 11);
  auto chain = [&](const std::vector<int>& js, Color c, const std::string& label, float limit) {
    if (js.size() < 2) return;
    float px = 0, py = 0;
    bool have = false;
    for (int j : js) {
      float x, y;
      if (!JointScreen(j, x, y)) { have = false; continue; }
      if (have) b.Line(px, py, x, y, 4.5f, Alpha(c, 0.55f));
      px = x, py = y;
      have = true;
    }
    float x, y;
    if (JointScreen(js.back(), x, y)) ui.Text(x + 8, y - fs - 2, fs, c, label);
    if (limit > 0 && js.size() >= 3 && JointScreen(js[js.size() - 2], x, y)) {
      b.Rect(x - 5, y - 5, 10, 10, Alpha(c, 0.25f), 5, 1.5f, c); // the joint with a limit
      if (showAngles) ui.Text(x + 7, y + 3, fs, Alpha(c, 0.9f), std::format("≥{:.0f}°", limit));
    }
    ++rigIK_;
  };
  auto ring = [&](const std::string& name, Color c, const char* what) {
    const SceneObject* o = name.empty() ? nullptr : model.scene.Find(name);
    glm::vec2 p;
    if (!o || !view_.Project(glm::vec3(model.scene.WorldMatrix(name)[3]), p)) return;
    b.Rect(p.x - 7, p.y - 7, 14, 14, {0, 0, 0, 0}, 7, 2.f, c);
    b.Rect(p.x - 2, p.y - 2, 4, 4, c, 2);
    ui.Text(p.x + 10, p.y - fs * 0.5f - 1, fs, c, std::string(what) + " " + name);
    ++rigTargets_;
  };
  if (Component* ic = showIK ? obj->Find("AnimatorIK") : nullptr) {
    const AnimatorIK& ik = *static_cast<const AnimatorIK*>(ic->data);
    if (ik.footIK) {
      chain(JointChain(sk, sk.Find(ik.leftFoot), 3), t.C("ok"), "발", ik.kneeMin);
      chain(JointChain(sk, sk.Find(ik.rightFoot), 3), t.C("ok"), "발", ik.kneeMin);
    }
    if (ik.handIK) {
      chain(JointChain(sk, sk.Find(ik.leftHand), 3), t.C("warn"), "손", ik.elbowMin);
      chain(JointChain(sk, sk.Find(ik.rightHand), 3), t.C("warn"), "손", ik.elbowMin);
      ring(ik.leftHandle, t.C("warn"), "손잡이");
      ring(ik.rightHandle, t.C("warn"), "손잡이");
    }
    if (!ik.reachTarget.empty() && ik.reachWeight > 0) {
      chain(JointChain(sk, sk.Find(ik.hand), 3), t.C("warn"), "손 뻗기", ik.elbowMin);
      ring(ik.reachTarget, t.C("warn"), "목표");
    }
    if (!ik.lookAt.empty() && ik.lookWeight > 0) {
      chain(JointChain(sk, sk.Find(ik.head), 3), t.C("prefab"), "시선", 0);
      ring(ik.lookAt, t.C("prefab"), "시선");
    }
    if (!ik.chainEnd.empty() && !ik.chainTarget.empty()) {
      chain(JointChain(sk, sk.Find(ik.chainEnd), std::max(ik.chainLength, 2)), t.C("focus"), "체인", 0);
      ring(ik.chainTarget, t.C("focus"), "체인");
    }
  }
  if (Component* rc = showBodies ? obj->Find("Ragdoll") : nullptr) { // the ragdoll's bodies as they would be made from this pose
    RagdollBuild build;
    if (BuildRagdoll(sk, poseModel_, world_, *static_cast<const Ragdoll*>(rc->data), -1, build))
      for (const PhysicsWorld::RagdollBone& rb : build.bones) {
        const glm::vec3 axis = rb.rotation * glm::vec3(0, rb.halfHeight, 0);
        glm::vec2 p0, p1, pr;
        if (!view_.Project(rb.position - axis, p0) || !view_.Project(rb.position + axis, p1) || !view_.Project(rb.position + glm::vec3(0, rb.radius, 0), pr)) continue;
        glm::vec2 pc;
        view_.Project(rb.position, pc);
        const float px = std::max(2.f, glm::length(pr - pc) * 2.f);
        b.Line(p0.x, p0.y, p1.x, p1.y, px, Alpha(t.C("err"), 0.28f));
        ++rigBodies_;
        if (rb.parent >= 0 && view_.Project(rb.anchor, pr)) b.Rect(pr.x - 2.5f, pr.y - 2.5f, 5, 5, t.C("err"), 2.5f); // the joint to its parent
      }
  }
  std::string legend; // bottom right (the axes are bottom left)
  if (showIK) legend += std::format("IK 체인 {} · 목표 {}", rigIK_, rigTargets_);
  if (showBodies) legend += std::format("{}래그돌 몸체 {}", legend.empty() ? "" : " · ", rigBodies_);
  if (rigIK_ + rigTargets_ + rigBodies_ > 0) ui.Text(vx_ + vw_ - 10 - ui.Measure(fs, legend), vy_ + vh_ - fs - 8, fs, t.C("fg-dim"), legend);
}

void AnimEditor::DrawViewport(Widget& view, UIContext& ui, EditorModel& model, SceneView& sv) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  vx_ = view.x, vy_ = view.y, vw_ = view.w, vh_ = view.h;
  haveView_ = sv.LastView(view_);
  std::erase_if(controls_, [](const Control& c) { return !c.tl; }); // the timeline's own stay
  const float fs = t.FontSize("caption", 12);
  const bool graph = workMode == Mode::Graph, keys = workMode == Mode::Animation || workMode == Mode::Montage;
  b.PushClip(vx_, vy_, vw_, vh_);
  if (model.playing) {
    b.Rect(vx_, vy_, vw_, 26, t.C("win"));
    ui.Text(vx_ + 10, vy_ + 6, fs, t.C("fg-dim"), "플레이 중에는 애니메이션을 편집할 수 없습니다");
    b.PopClip();
    return;
  }
  // the bones: the selected one (a line to its parent, a dot) and the gizmo; all of them when asked (always in Skeleton mode)
  if (data_ && haveView_ && !graph) {
    const Skeleton& sk = data_->skeleton;
    const bool all = showBones || workMode == Mode::Skeleton;
    for (size_t j = 0; j < poseModel_.size(); ++j) {
      if (!all && (int)j != bone) continue;
      float x, y, px, py;
      if (!JointScreen((int)j, x, y)) continue;
      const int p = sk.joints[j].parent;
      if (p >= 0 && JointScreen(p, px, py)) b.Line(px, py, x, y, (int)j == bone ? 2.5f : 1.5f, Alpha((int)j == bone ? t.C("focus") : t.C("fg"), 0.8f));
    }
    for (size_t j = 0; j < poseModel_.size(); ++j) {
      if (!all && (int)j != bone) continue;
      float x, y;
      if (!JointScreen((int)j, x, y)) continue;
      const bool s = (int)j == bone;
      const float r = s ? 5.f : 3.5f;
      b.Rect(x - r, y - r, r * 2, r * 2, s ? t.C("focus") : t.C("win"), r, 1.2f, t.C("fg"));
    }
    if (showIK || showBodies) DrawRig(b, ui, t, model);
    GizmoFrame f;
    if (bone >= 0 && MakeFrame(f)) DrawGizmo(b, t, mode, f, view_, drag_ == Drag::Gizmo ? gizmo_.Handle() : hot_);
  }
  if (graph) { // the preview of the graph: no toolbar, the mode switch is on the canvas (which draws it)
    overflow_.clear();
    b.PopClip();
    return;
  }
  // one toolbar row: the mode switch, 표시, the gizmo tools; what does not fit goes into "»"
  b.Rect(vx_, vy_, vw_, barH_, t.C("win"));
  b.Rect(vx_, vy_ + barH_ - 1, vw_, 1, t.C("line"));
  struct Item { std::string name, label, tip; float w; int kind; }; // kind 0 icon, 1 dropdown
  std::vector<Item> tail{{"display", "표시", "뼈, 충돌 몸체, IK, 각도 글자, 통계를 켜고 끄기", ui.Measure(fs, "표시") + 30, 1}};
  if (keys) {
    tail.push_back({"mode.rotate", "", "회전 (E)", 28, 0});
    tail.push_back({"mode.move", "", "이동 (W)", 28, 0});
  }
  float tailW = 0;
  for (const Item& it : tail) tailW += it.w + 4;
  const float y = vy_ + 4, h = barH_ - 8;
  const float modeW = DrawModeBar(ui, vx_ + 6, y, h, std::max(vw_ - 12 - tailW - 36, 60.f));
  float x = vx_ + 6 + modeW + 8;
  const bool needMore = x + tailW > vx_ + vw_ - 6;
  const float limit = vx_ + vw_ - 6 - (needMore ? 32 : 0);
  overflow_.clear();
  for (const Item& it : tail) {
    if (!overflow_.empty() || x + it.w > limit) {
      overflow_.push_back(it.name);
      continue;
    }
    const bool on = (it.name == "mode.rotate" && mode == GizmoMode::Rotate) || (it.name == "mode.move" && mode == GizmoMode::Move);
    const bool hot = hoverName_ == it.name;
    const bool enabled = data_ != nullptr;
    const Color fg = !enabled ? t.C("fg-faint") : on ? t.C("on-accent") : t.C("fg");
    b.Rect(x, y, it.w, h, on ? t.C("focus") : hot ? t.C("raise-hover") : t.C("raise"), 4);
    controls_.push_back({it.name, it.tip, x, y, it.w, h});
    const float cx = x + it.w * 0.5f, cy = y + h * 0.5f;
    if (it.kind == 1) {
      ui.Text(x + 9, y + (h - fs) * 0.5f - 1, fs, fg, ui.FitText(fs, it.label, it.w - 30));
      TriDown(b, x + it.w - 16, cy - 2, 8, 5, fg);
    } else if (!ui.Icon(it.name == "mode.rotate" ? "tool-rotate" : "tool-move", cx - 8, cy - 8, 16, fg))
      ui.Text(cx - 4, cy - fs * 0.5f - 1, fs, fg, it.name == "mode.rotate" ? "E" : "W");
    x += it.w + 4;
  }
  if (!overflow_.empty()) {
    const float mx = vx_ + vw_ - 6 - 28;
    b.Rect(mx, y, 28, h, hoverName_ == "more" ? t.C("raise-hover") : t.C("raise"), 4);
    ui.Text(mx + 9, y + (h - fs) * 0.5f - 1, fs, t.C("fg"), "»");
    controls_.push_back({"more", "더 보기", mx, y, 28, h});
  }
  if (statusTime_ > 0 && !status.empty()) { // under the bar, left (the Draw / Tris chip is at the right)
    const float w = std::min(ui.Measure(fs, status) + 16, std::max(vw_ - 200, 120.f));
    b.Rect(vx_ + 8, vy_ + barH_ + 8, w, 22, Alpha(t.C("win"), 0.92f), 4);
    ui.Text(vx_ + 16, vy_ + barH_ + 8 + (22 - fs) * 0.5f - 1, fs, t.C("fg"), ui.FitText(fs, status, w - 16));
  }
  if (!hoverName_.empty() && mouseY_ < vy_ + barH_) DrawTooltip(ui);
  b.PopClip();
}

void AnimEditor::DrawSkeleton(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  skX_ = w.x, skY_ = w.y, skW_ = w.w, skH_ = w.h;
  const float fs = t.FontSize("caption", 12);
  skRows_.clear();
  if (!data_) {
    ui.Text(w.x + 4, w.y + 6, fs, t.C("fg-faint"), ui.FitText(fs, "모델 없음", w.w - 8));
    return;
  }
  std::string filter;
  if (const Widget* s = ui.Find("anim.skel.search")) filter = Lower(s->text2);
  const Skeleton& sk = data_->skeleton;
  for (size_t j = 0; j < sk.joints.size(); ++j)
    if (filter.empty() || Lower(sk.joints[j].name).find(filter) != std::string::npos) skRows_.push_back((int)j);
  const AnimClipEdit e = EditCopy();
  skScroll_ = std::clamp(skScroll_, 0.f, std::max(0.f, skRows_.size() * kRowH - w.h));
  b.PushClip(w.x, w.y, w.w, w.h);
  for (size_t r = 0; r < skRows_.size(); ++r) {
    const int j = skRows_[r];
    const float ry = w.y + r * kRowH - skScroll_;
    if (ry + kRowH < w.y || ry > w.y + w.h) continue;
    int depth = 0;
    if (filter.empty())
      for (int p = sk.joints[j].parent; p >= 0; p = sk.joints[p].parent) ++depth;
    if (j == bone) b.Rect(w.x, ry, w.w, kRowH, t.C("selection"), 3);
    bool keyed = false;
    for (const AnimKeyLayer& kl : e.layers) keyed = keyed || (kl.Track(sk.joints[j].name) && !kl.Track(sk.joints[j].name)->keys.empty());
    const float ix = w.x + 6 + depth * 12.f;
    if (keyed) Diamond(b, ix + 3, ry + kRowH * 0.5f, 3.5f, t.C("warn"));
    else b.Rect(ix + 1, ry + kRowH * 0.5f - 2, 4, 4, sk.joints[j].skinned ? t.C("fg-dim") : t.C("fg-faint"), 2);
    ui.Text(ix + 12, ry + (kRowH - fs) * 0.5f - 1, fs, sk.joints[j].skinned ? t.C("fg") : t.C("fg-faint"), ui.FitText(fs, sk.joints[j].name, w.x + w.w - ix - 14));
  }
  b.PopClip();
}

// Assets (right, below Details): the model's clips, the montages and the anim graphs; a click opens one in the mode that edits it.
void AnimEditor::DrawAssets(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  asX_ = w.x, asY_ = w.y, asW_ = w.w, asH_ = w.h;
  const float fs = t.FontSize("caption", 12);
  assetRows_.clear();
  assetPlus_.clear();
  std::string filter;
  if (const Widget* sf = ui.Find("anim.asset.search")) filter = Lower(sf->text2);
  const std::string graph = currentGraph ? currentGraph() : std::string();
  struct Group { int kind; const char* title; std::vector<std::pair<std::string, std::string>> items; };
  std::vector<Group> groups(3);
  groups[0] = {0, "클립", {}};
  groups[1] = {1, "몽타주", {}};
  groups[2] = {2, "애님 그래프", {}};
  if (data_) {
    for (const std::string& c : Clips()) groups[0].items.push_back({c, c});
    for (const std::string& p : Montages()) groups[1].items.push_back({Stem(p), p});
  }
  for (const std::string& p : AnimAssets::Instance().List(".animgraph")) groups[2].items.push_back({Stem(p), p});
  float y = w.y - asScroll_, total = 0;
  for (const Group& g : groups) {
    std::vector<const std::pair<std::string, std::string>*> shown;
    for (const auto& it : g.items)
      if (filter.empty() || Lower(it.first).find(filter) != std::string::npos) shown.push_back(&it);
    assetRows_.push_back({g.kind, std::format("{} ({})", g.title, shown.size()), "", y, true});
    y += kRowH + 2, total += kRowH + 2;
    for (const auto* it : shown) {
      assetRows_.push_back({g.kind, it->first, it->second, y, false});
      y += kRowH, total += kRowH;
    }
    y += 4, total += 4;
  }
  asScroll_ = std::clamp(asScroll_, 0.f, std::max(0.f, total - w.h));
  b.PushClip(w.x, w.y, w.w, w.h);
  for (const AssetRow& r : assetRows_) {
    if (r.y + kRowH < w.y || r.y > w.y + w.h) continue;
    if (r.header) {
      b.Rect(w.x, r.y + kRowH + 1, w.w, 1, Alpha(t.C("line"), 0.7f));
      ui.Text(w.x + 6, r.y + (kRowH - fs) * 0.5f - 1, fs, t.C("fg-dim"), r.text);
      if (r.kind != 0) { // + a new montage / anim graph
        const float bx = w.x + w.w - 26, by = r.y + 1;
        const bool can = r.kind == 1 ? Clip() != nullptr : (bool)newGraph && !object.empty();
        const bool hot = hoverName_ == (r.kind == 1 ? "asset.new.montage" : "asset.new.graph");
        b.Rect(bx, by, 20, kRowH - 2, hot && can ? t.C("raise-hover") : t.C("raise"), 4);
        ui.Text(bx + 6, by + (kRowH - 2 - fs) * 0.5f - 1, fs, can ? t.C("fg") : t.C("fg-faint"), "+");
        assetPlus_.push_back({r.kind, bx, by, 20, kRowH - 2});
      }
      continue;
    }
    const AnimClip* openClip = Clip(); // `clip` is empty until a clip is picked: the model's first one is the open one
    const bool on = r.kind == 0 ? (montage.empty() && (openClip ? openClip->name : clip) == r.path && workMode != Mode::Graph) : r.kind == 1 ? r.path == montage : r.path == graph;
    if (on) b.Rect(w.x, r.y, w.w, kRowH, t.C("selection"), 3);
    ui.Text(w.x + 16, r.y + (kRowH - fs) * 0.5f - 1, fs, t.C("fg"), ui.FitText(fs, r.text, w.w - 22));
  }
  b.PopClip();
}

bool AnimEditor::HandleAssets(const InputEvent& ev, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  if (asW_ <= 0) return false;
  const bool inside = ev.x >= asX_ && ev.y >= asY_ && ev.x < asX_ + asW_ && ev.y < asY_ + asH_;
  if (!inside) return false;
  if (ev.type == T::Wheel) {
    asScroll_ = std::max(0.f, asScroll_ - ev.wheel * kRowH * 3);
    return true;
  }
  if (ev.type == T::MouseDown && ev.button == 1) {
    for (const Plus& p : assetPlus_)
      if (ev.x >= p.x && ev.y >= p.y && ev.x < p.x + p.w && ev.y < p.y + p.h) {
        if (p.kind == 1) NewMontage(model);
        else if (newGraph && !object.empty()) newGraph();
        return true;
      }
    for (const AssetRow& r : assetRows_)
      if (!r.header && ev.y >= r.y && ev.y < r.y + kRowH) {
        if (r.kind == 0) OpenClip(r.path);
        else if (r.kind == 1) OpenMontage(r.path);
        else if (openGraph) openGraph(r.path);
        return true;
      }
    return true;
  }
  (void)ui;
  return ev.type == T::MouseUp;
}

void AnimEditor::DrawTimeline(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  tlX_ = w.x, tlY_ = w.y, tlW_ = w.w, tlH_ = w.h;
  std::erase_if(controls_, [](const Control& c) { return c.tl; });
  tlOverflow_.clear();
  const float fs = t.FontSize("caption", 12);
  const float labelW = std::clamp(w.w * 0.2f, 100.f, 150.f);
  trX_ = w.x + labelW + 8;
  trW_ = std::max(w.w - labelW - 20, 10.f);
  rulerY_ = w.y + kHeadH;
  bodyTop_ = rulerY_ + kRulerH;
  b.Rect(w.x, w.y, w.w, w.h, t.C("win"));
  const float len = Length();
  const bool have = data_ && len > 0;
  if (Widget* dw = ui.Find("dock"); dw && dw->dock) // what is open, beside the Timeline tab
    dw->dock->notes["anim.timeline"] = !have ? std::string() : montage.empty() ? Clip()->name + " · 클립" : Stem(montage) + " · 몽타주";
  // header: step / play / step, time, key, delete key, key layer, and "+ 트랙" at the right; what does not fit goes into "»"
  b.Rect(w.x, w.y, w.w, kHeadH, t.C("sunk"));
  {
    struct Item { std::string name, label, tip; float w; int kind; }; // kind 0 icon, 1 dropdown, 2 text
    const AnimClipEdit e = EditCopy();
    const AnimKeyLayer* L = (size_t)layer < e.layers.size() ? &e.layers[layer] : nullptr;
    const std::string timeText = std::format("{:.2f} / {:.2f}", time, len);
    const std::string layerText = L ? std::format("{} · {:.0f}%{}", L->name, L->weight * 100.f, L->mute ? " · 뮤트" : "") : std::string("레이어 없음");
    const std::string addLabel = "+ 트랙";
    const float addW = ui.Measure(fs, addLabel) + 16;
    std::vector<Item> items{
        {"step.back", "", "이전 프레임 (←)", 28, 0},
        {"play", "", playing ? "정지 (Space)" : "재생 (Space)", 28, 0},
        {"step.fwd", "", "다음 프레임 (→)", 28, 0},
        {"time", timeText, "", ui.Measure(fs, "00.00 / 00.00") + 12, 2},
        {"key", "", "키 추가 (K)", 28, 0},
        {"unkey", "", "키 삭제 (Delete)", 28, 0},
        {"layer", layerText, "키 레이어: 고르기·가중치·뮤트·굽기", ui.Measure(fs, layerText) + 30, 1}};
    float total = 6;
    for (const Item& it : items) total += it.w + 4;
    const float right = w.x + w.w - 6 - addW - 4;
    const bool needMore = total > right - w.x;
    const float limit = right - (needMore ? 32 : 0);
    float x = w.x + 6;
    const float y = w.y + 4, h = kHeadH - 8;
    for (const Item& it : items) {
      if (!tlOverflow_.empty() || x + it.w > limit) {
        if (it.kind != 2) tlOverflow_.push_back(it.name);
        continue;
      }
      const bool on = it.name == "play" && playing, hot = hoverName_ == it.name;
      const bool enabled = have && ((it.name != "key" && it.name != "unkey") || bone >= 0);
      const Color fg = !enabled ? t.C("fg-faint") : on ? t.C("on-accent") : t.C("fg");
      if (it.kind != 2) {
        b.Rect(x, y, it.w, h, on ? t.C("focus") : hot ? t.C("raise-hover") : t.C("raise"), 4);
        controls_.push_back({it.name, it.tip, x, y, it.w, h, true});
      }
      const float cx = x + it.w * 0.5f, cy = y + h * 0.5f;
      if (it.kind == 1) {
        ui.Text(x + 9, y + (h - fs) * 0.5f - 1, fs, fg, ui.FitText(fs, it.label, it.w - 30));
        TriDown(b, x + it.w - 16, cy - 2, 8, 5, fg);
      } else if (it.kind == 2) {
        ui.Text(x + 6, y + (h - fs) * 0.5f - 1, fs, t.C("fg-dim"), it.label);
      } else if (it.name == "play") {
        if (playing) {
          b.Rect(cx - 5, cy - 6, 3.5f, 12, fg);
          b.Rect(cx + 1.5f, cy - 6, 3.5f, 12, fg);
        } else b.Triangle(cx - 4, cy - 6, 10, 12, fg);
      } else if (it.name == "step.back") {
        b.Rect(cx - 6, cy - 6, 2, 12, fg);
        TriLeft(b, cx - 3, cy - 6, 9, 12, fg);
      } else if (it.name == "step.fwd") {
        b.Triangle(cx - 6, cy - 6, 9, 12, fg);
        b.Rect(cx + 4, cy - 6, 2, 12, fg);
      } else if (it.name == "key") {
        Diamond(b, cx, cy, 6.5f, enabled ? t.C("warn") : fg);
      } else if (it.name == "unkey") {
        Diamond(b, cx, cy, 6.5f, fg);
        Diamond(b, cx, cy, 4.5f, hot ? t.C("raise-hover") : t.C("raise"));
        b.Line(cx - 6, cy + 6, cx + 6, cy - 6, 1.5f, fg);
      }
      x += it.w + 4;
    }
    if (!tlOverflow_.empty()) {
      const float mx = right - 28;
      b.Rect(mx, y, 28, h, hoverName_ == "tl.more" ? t.C("raise-hover") : t.C("raise"), 4);
      ui.Text(mx + 9, y + (h - fs) * 0.5f - 1, fs, t.C("fg"), "»");
      controls_.push_back({"tl.more", "더 보기", mx, y, 28, h, true});
    }
    const float ax = w.x + w.w - 6 - addW;
    b.Rect(ax, y, addW, h, hoverName_ == "track.add" ? t.C("raise-hover") : t.C("raise"), 4);
    ui.Text(ax + 8, y + (h - fs) * 0.5f - 1, fs, have ? t.C("fg") : t.C("fg-faint"), addLabel);
    controls_.push_back({"track.add", "노티파이 트랙 추가", ax, y, addW, h, true});
  }
  if (!have) {
    ui.Text(w.x + 10, rulerY_ + 8, fs, t.C("fg-faint"), "Animator와 스킨 모델이 있는 오브젝트를 고르세요");
    trackRows_.clear();
    notifyBoxes_.clear();
    layerRows_.clear();
    sectionY_ = keyY_ = notifyHeadY_ = -1;
    if (!hoverName_.empty() && mouseY_ >= tlY_) DrawTooltip(ui);
    return;
  }
  // the ruler
  if (viewLen_ > len) viewLen_ = 0;
  const float vlen = viewLen_ > 0 ? viewLen_ : len;
  b.Rect(w.x, rulerY_, w.w, kRulerH, t.C("ground"));
  float step = 0.05f;
  while (vlen / step > trW_ / 64.f) step *= step < 0.2f ? 2.f : 2.5f;
  b.PushClip(trX_ - 4, rulerY_, trW_ + 12, kRulerH);
  for (float tt = std::ceil(viewStart_ / step) * step; tt <= viewStart_ + vlen + 1e-4f; tt += step) {
    const float x = XAt(tt);
    b.Rect(x, rulerY_ + kRulerH - 8, 1, 8, t.C("line-strong"));
    ui.Text(x + 3, rulerY_ + 3, fs - 1, t.C("fg-faint"), std::format("{:.3g}", tt));
  }
  b.PopClip();
  // rows, in groups that open and close: Section (a montage), Key (the bone's keys, a row per layer), Notify (its tracks)
  float y = bodyTop_ - tlScroll_;
  b.PushClip(w.x, bodyTop_, w.w, w.h - (bodyTop_ - w.y));
  auto rowLabel = [&](float ry, float rh, const std::string& text, bool selected, float indent = 0, int chevron = -1) {
    if (selected) b.Rect(w.x, ry, labelW + 4, rh, t.C("selection"));
    float tx = w.x + 10 + indent;
    if (chevron >= 0) { // 1 open, 0 closed
      const float cy = ry + (std::min(rh, kStripH)) * 0.5f;
      if (chevron) TriDown(b, w.x + 8, cy - 2, 8, 5, t.C("fg-dim"));
      else b.Triangle(w.x + 10, cy - 4, 5, 8, t.C("fg-dim"));
      tx = w.x + 22;
    }
    ui.Text(tx, ry + (std::min(rh, kStripH) - fs) * 0.5f - 1, fs, t.C("fg-dim"), ui.FitText(fs, text, labelW - (tx - w.x) - 2));
    b.Rect(w.x, ry + rh - 1, w.w, 1, Alpha(t.C("line"), 0.6f));
  };
  auto md = MontageDoc();
  sectionY_ = -1;
  if (md) {
    sectionY_ = y;
    rowLabel(y, kStripH, "Section", false, 0);
    b.Rect(trX_, y + 2, trW_, kStripH - 4, Alpha(t.C("sunk"), 0.7f));
    for (size_t i = 0; i < md->sections.size(); ++i) {
      const MontageDef::Section& s = md->sections[i];
      const float sx = XAt(s.time), ex = XAt(i + 1 < md->sections.size() ? md->sections[i + 1].time : len);
      const bool selected = sel == Sel::Section && section == (int)i;
      if (sx > trX_ + trW_ + 2 || ex < trX_ - 2) continue;
      Color secText;
      const Color secFill = ReadableFill(Alpha(selected ? t.C("focus") : t.C("raise"), selected ? 0.45f : 0.9f), t.C("sunk"), t.C("fg"), t.C("fg"), t.C("ground"), &secText);
      b.Rect(std::max(sx, trX_), y + 3, std::max(std::min(ex, trX_ + trW_) - std::max(sx, trX_) - 1, 1.f), kStripH - 6, secFill, 3);
      b.Rect(sx, y + 2, 2, kStripH - 4, t.C("focus"));
      std::string lbl = s.name;
      if (s.next == s.name) lbl += " (반복)";
      else if (!s.next.empty() && (i + 1 >= md->sections.size() || md->sections[i + 1].name != s.next)) lbl += " > " + s.next;
      ui.Text(sx + 6, y + (kStripH - fs) * 0.5f - 1, fs, secText, ui.FitText(fs, lbl, std::max(ex - sx - 8, 20.f)));
    }
    y += kStripH;
  }
  // Key: the header row shows every layer's keys of the selected bone; open, each layer has its own row
  const AnimClipEdit ke = EditCopy();
  const float kstart = md ? md->start : 0.f;
  const bool keyOpen = !folded_.count("key");
  keyY_ = keyHeadY_ = y;
  layerRows_.clear();
  rowLabel(y, kStripH, bone >= 0 ? "Key · " + data_->skeleton.joints[bone].name : "Key", false, 0, keyOpen ? 1 : 0);
  auto keyDiamonds = [&](float ry, int only) {
    for (size_t li = 0; li < ke.layers.size(); ++li) {
      if (only >= 0 && (int)li != only) continue;
      const AnimKeyTrack* tr = bone >= 0 ? ke.layers[li].Track(data_->skeleton.joints[bone].name) : nullptr;
      if (!tr) continue;
      for (const AnimKey& k : tr->keys) {
        const float x = XAt(k.time - kstart);
        if (x < trX_ - 6 || x > trX_ + trW_ + 6) continue;
        Diamond(b, x, ry + kStripH * 0.5f, 5.f, (int)li == layer ? (ke.layers[li].mute ? t.C("fg-faint") : t.C("warn")) : Alpha(t.C("fg-dim"), 0.6f));
      }
    }
  };
  if (bone < 0) ui.Text(trX_ + 4, y + (kStripH - fs) * 0.5f - 1, fs, t.C("fg-faint"), "뼈를 고르면 키가 보입니다");
  keyDiamonds(y, -1);
  y += kStripH;
  if (keyOpen)
    for (size_t li = 0; li < ke.layers.size(); ++li) {
      layerRows_.push_back({(int)li, y});
      rowLabel(y, kStripH - 4, ke.layers[li].name, (int)li == layer, 14);
      b.Rect(trX_, y + 1, trW_, kStripH - 6, Alpha(t.C("sunk"), 0.4f));
      keyDiamonds(y - 2, (int)li);
      y += kStripH - 4;
    }
  // while playing: the live montage position and the notify states active now (Unreal's montage preview)
  float shownTime = time;
  std::vector<int> live;
  if (const AnimationSystem* sys = AnimationSystem::Active(); sys && !montage.empty())
    if (const std::vector<MontageInstance>* ms = sys->MontagesOf(object))
      for (auto it = ms->rbegin(); it != ms->rend(); ++it)
        if (it->Name() == montage) {
          shownTime = it->Position();
          live = it->Tracker().ActiveStates();
          break;
        }
  // notify tracks: overlapping items stack into sub-rows (first fit by on-screen extent, labels included)
  const std::vector<AnimNotify>& list = Notifies();
  const std::vector<std::string> names = TrackNames();
  subRow_.assign(list.size(), 0);
  std::vector<std::vector<float>> ends(names.size()); // per track: right edge used in each sub-row
  std::vector<int> order(list.size());
  for (size_t i = 0; i < list.size(); ++i) order[i] = (int)i;
  std::stable_sort(order.begin(), order.end(), [&](int a, int c2) { return list[a].time < list[c2].time; });
  auto shown = [&](int i) {
    AnimNotify n = list[i];
    if (i == notify && drag_ == Drag::NotifyMove) n.time = std::clamp(dragTime_ - dragGrab_, 0.f, std::max(len - n.duration, 0.f));
    if (i == notify && drag_ == Drag::NotifyEnd) n.duration = std::max(dragTime_ - n.time, 0.02f);
    if (i == notify && drag_ == Drag::NotifyStart) {
      const float s = std::min(dragTime_, n.End() - 0.02f);
      n.duration = n.End() - s;
      n.time = s;
    }
    return n;
  };
  for (int i : order) {
    const AnimNotify n = shown(i);
    const int ti = std::clamp(n.track, 0, (int)names.size() - 1);
    const float x0 = XAt(n.time) - (n.IsState() ? 0.f : 7.f);
    const float x1 = std::max(n.IsState() ? XAt(n.End()) : XAt(n.time) + 9, XAt(n.time) + ui.Measure(fs, n.Label()) + (n.IsState() ? 10 : 12));
    std::vector<float>& rows = ends[ti];
    int r = 0;
    while (r < (int)rows.size() && rows[r] > x0 - 2) ++r;
    if (r == (int)rows.size()) rows.push_back(x1);
    else rows[r] = x1;
    subRow_[i] = r;
  }
  trackRows_.clear();
  notifyBoxes_.clear();
  const bool notifyOpen = !folded_.count("notify");
  notifyHeadY_ = y;
  rowLabel(y, kGroupH, std::format("Notify ({})", list.size()), false, 0, notifyOpen ? 1 : 0);
  y += kGroupH;
  if (notifyOpen) {
    for (size_t ti = 0; ti < names.size(); ++ti) {
      const int subs = std::max(1, (int)ends[ti].size());
      const float rh = subs * kSubH + 6;
      trackRows_.push_back({(int)ti, y, rh, subs});
      if (ti % 2 == 0) b.Rect(trX_, y, trW_, rh - 1, Alpha(t.C("sunk"), 0.5f));
      rowLabel(y, rh, names[ti], sel == Sel::Track && track == (int)ti, 14);
      y += rh;
    }
    for (int i : order) {
      const AnimNotify n = shown(i);
      const int ti = std::clamp(n.track, 0, (int)names.size() - 1);
      const TrackRow& row = trackRows_[ti];
      const float ry = row.y + 3 + subRow_[i] * kSubH;
      const bool selected = (i == notify && sel == Sel::Notify) || std::find(live.begin(), live.end(), i) != live.end();
      const Color col = n.kind == AnimNotify::Kind::Sound ? t.C("axis-y") : n.kind == AnimNotify::Kind::Effect ? t.C("axis-z")
                        : n.kind == AnimNotify::Kind::Window ? t.C("axis-x") : t.C("focus");
      const float x0 = XAt(n.time);
      if (n.IsState()) {
        const float x1 = XAt(n.End());
        Color stText;
        const Color stFill = ReadableFill(Alpha(col, selected ? 0.85f : 0.5f), t.C("sunk"), t.C("fg"), t.C("fg"), t.C("ground"), &stText);
        b.Rect(x0, ry + 1, std::max(x1 - x0, 3.f), kSubH - 4, stFill, 3, selected ? 2.f : 1.f, selected ? t.C("fg") : Alpha(col, 0.9f));
        ui.Text(x0 + 5, ry + (kSubH - 2 - fs) * 0.5f - 1, fs, stText, n.Label());
        notifyBoxes_.push_back({i, x0, x1, ry, kSubH - 2, true});
      } else {
        if (selected) Diamond(b, x0, ry + (kSubH - 2) * 0.5f, 8.5f, t.C("fg"));
        Diamond(b, x0, ry + (kSubH - 2) * 0.5f, 6.5f, col);
        ui.Text(x0 + 10, ry + (kSubH - 2 - fs) * 0.5f - 1, fs, selected ? t.C("fg") : t.C("fg-dim"), n.Label());
        notifyBoxes_.push_back({i, x0, x0, ry, kSubH - 2, false});
      }
    }
  }
  b.PopClip();
  // playhead (over the ruler and every row)
  const float px = XAt(shownTime);
  if (px >= trX_ - 1 && px <= trX_ + trW_ + 1) {
    b.Rect(px - 0.75f, rulerY_ + 2, 1.5f, std::min(y, w.y + w.h) - rulerY_ - 2, t.C("err"));
    const float q[4][2] = {{px - 6, rulerY_ + 2}, {px + 6, rulerY_ + 2}, {px, rulerY_ + 12}, {px, rulerY_ + 12}};
    b.Quad(q, t.C("err"));
  }
  if (!hoverName_.empty() && mouseY_ >= tlY_) DrawTooltip(ui);
}
}

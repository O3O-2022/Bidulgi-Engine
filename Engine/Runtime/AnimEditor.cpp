#include "Runtime/AnimEditor.h"
#include "Assets/AssetDatabase.h"
#include "Core/Command.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Runtime/SceneView.h"
#include "Scene/Components.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>

namespace bdg {
namespace {
constexpr float kRowH = 18, kRulerH = 22, kKeyRowH = 20, kSectionH = 20, kNotifyRowH = 22;
constexpr int kNotifyRows = 3;
Color Alpha(Color c, float a) { return {c.r, c.g, c.b, a}; }
std::string Stem(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  std::string s = slash == std::string::npos ? path : path.substr(slash + 1);
  const size_t dot = s.find_last_of('.');
  return dot == std::string::npos ? s : s.substr(0, dot);
}
bool HasExt(const std::string& p, std::initializer_list<const char*> exts) {
  std::string low = p;
  for (char& c : low) c = (char)std::tolower((unsigned char)c);
  for (const char* e : exts)
    if (low.size() > std::strlen(e) && low.compare(low.size() - std::strlen(e), std::string::npos, e) == 0) return true;
  return false;
}
void Diamond(Batch2D& b, float x, float y, float r, Color c) {
  const float q[4][2] = {{x, y - r}, {x + r, y}, {x, y + r}, {x - r, y}};
  b.Quad(q, c);
}
}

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

bool AnimEditor::WriteEdit(EditorModel& model, const AnimClipEdit& e, const std::string& label) {
  const std::string text = WriteAnimEdit(e);
  Command c;
  c.name = "animasset";
  c.args = AnimAssetCommandArgs(AnimAssets::Instance().EditPath(e.model, e.clip), &text, label);
  std::string err;
  if (!model.bus.Execute(c, &err)) {
    status = "실패: " + err;
    return false;
  }
  return true;
}

bool AnimEditor::WriteMontage(EditorModel& model, const MontageDef& m, const std::string& label) {
  const std::string text = bdg::WriteMontage(m);
  Command c;
  c.name = "animasset";
  c.args = AnimAssetCommandArgs(montage, &text, label);
  std::string err;
  if (!model.bus.Execute(c, &err)) {
    status = "실패: " + err;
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
    bone = -1;
    notify = -1;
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
}

bool AnimEditor::CurrentPose(LocalPose& pose) const {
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

void AnimEditor::Tick(EditorModel& model, double dt) {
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
  Publish();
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
  hasOverride_ = false;
  status = "뼈: " + name;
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
  status = std::format("키 추가: {} @ {:.2f}s ({})", name, t, e.layers[layer].name);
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
    return {};
  }
  status = "새 클립: " + name + " (" + path + ")";
  return path;
}

bool AnimEditor::AddNotify(EditorModel& model, AnimNotify n) {
  if (!Clip()) return false;
  n.time = std::clamp(n.time, 0.f, Length());
  if (n.duration > 0) n.duration = std::min(n.duration, std::max(Length() - n.time, 0.05f));
  if (auto m = MontageDoc()) {
    MontageDef d = *m;
    d.notifies.push_back(n);
    notify = (int)d.notifies.size() - 1;
    return WriteMontage(model, d, "Add notify");
  }
  AnimClipEdit e = EditCopy();
  e.notifies.push_back(n);
  notify = (int)e.notifies.size() - 1;
  status = std::format("노티파이 추가: {} @ {:.2f}s", n.Label(), n.time);
  return WriteEdit(model, e, "Add notify");
}

bool AnimEditor::RemoveNotify(EditorModel& model, int index) {
  if (auto m = MontageDoc()) {
    MontageDef d = *m;
    if (index < 0 || (size_t)index >= d.notifies.size()) return false;
    d.notifies.erase(d.notifies.begin() + index);
    notify = -1;
    return WriteMontage(model, d, "Remove notify");
  }
  AnimClipEdit e = EditCopy();
  if (index < 0 || (size_t)index >= e.notifies.size()) return false;
  e.notifies.erase(e.notifies.begin() + index);
  notify = -1;
  return WriteEdit(model, e, "Remove notify");
}

bool AnimEditor::MoveNotify(EditorModel& model, int index, float t, float duration) {
  const float len = Length();
  auto fix = [&](AnimNotify& n) {
    n.duration = n.duration > 0 ? std::clamp(duration, 0.02f, std::max(len, 0.02f)) : 0.f;
    n.time = std::clamp(t, 0.f, std::max(len - n.duration, 0.f));
  };
  if (auto m = MontageDoc()) {
    MontageDef d = *m;
    if (index < 0 || (size_t)index >= d.notifies.size()) return false;
    fix(d.notifies[index]);
    return WriteMontage(model, d, "Move notify");
  }
  AnimClipEdit e = EditCopy();
  if (index < 0 || (size_t)index >= e.notifies.size()) return false;
  fix(e.notifies[index]);
  return WriteEdit(model, e, "Move notify");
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
  if (!WriteMontage(model, m, "New montage")) {
    montage.clear();
    return {};
  }
  time = 0;
  notify = -1;
  status = "새 몽타주: " + path;
  return path;
}

bool AnimEditor::AddSection(EditorModel& model) {
  auto m = MontageDoc();
  if (!m) {
    status = "먼저 몽타주를 여세요";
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
  status = "섹션 추가: " + name;
  return WriteMontage(model, d, "Add section");
}

bool AnimEditor::ToggleSectionLoop(EditorModel& model) {
  auto m = MontageDoc();
  if (!m) return false;
  MontageDef d = *m;
  const int at = d.SectionAt(time);
  MontageDef::Section& s = d.sections[at];
  if (s.next == s.name) s.next = (size_t)at + 1 < d.sections.size() ? d.sections[at + 1].name : std::string();
  else s.next = s.name;
  status = s.next == s.name ? "섹션 반복: " + s.name : "섹션 반복 끔: " + s.name;
  return WriteMontage(model, d, "Section loop");
}

void AnimEditor::CycleClip(int step) {
  const std::vector<std::string> list = Clips();
  if (list.empty()) return;
  auto it = std::find(list.begin(), list.end(), clip);
  int i = it == list.end() ? 0 : (int)(it - list.begin());
  i = ((i + step) % (int)list.size() + (int)list.size()) % (int)list.size();
  clip = list[i];
  montage.clear();
  SetTime(0);
  notify = -1;
}

void AnimEditor::CycleMontage(int step) {
  std::vector<std::string> list{""};
  for (const std::string& p : AnimAssets::Instance().List(".montage"))
    if (auto m = AnimAssets::Instance().Montage(p); m && (m->model.empty() || m->model == mesh_)) list.push_back(p);
  auto it = std::find(list.begin(), list.end(), montage);
  int i = it == list.end() ? 0 : (int)(it - list.begin());
  i = ((i + step) % (int)list.size() + (int)list.size()) % (int)list.size();
  montage = list[i];
  SetTime(0);
  notify = -1;
}

void AnimEditor::Press(const std::string& name, EditorModel& model) {
  auto firstAsset = [&](std::initializer_list<const char*> exts) {
    if (model.assets)
      for (const AssetRecord* r : model.assets->All())
        if (HasExt(r->path, exts)) return r->path;
    return std::string();
  };
  const std::string boneName = data_ && bone >= 0 ? data_->skeleton.joints[bone].name : std::string();
  if (name == "clip.prev") CycleClip(-1);
  else if (name == "clip.next") CycleClip(1);
  else if (name == "play") {
    if (!playing && time >= Length()) time = 0;
    playing = !playing;
  } else if (name == "key") AddKey(model);
  else if (name == "unkey") DeleteKey(model);
  else if (name == "mode") mode = mode == GizmoMode::Rotate ? GizmoMode::Move : GizmoMode::Rotate;
  else if (name == "layer") {
    const size_t n = EditCopy().layers.size();
    layer = n ? (layer + 1) % (int)n : 0;
  } else if (name == "weight.down" || name == "weight.up") {
    const AnimClipEdit e = EditCopy();
    if ((size_t)layer < e.layers.size()) SetLayerWeight(model, e.layers[layer].weight + (name == "weight.up" ? 0.1f : -0.1f));
  } else if (name == "mute") ToggleMute(model);
  else if (name == "layer.add") AddLayer(model);
  else if (name == "bake") Bake(model);
  else if (name == "montage") CycleMontage(1);
  else if (name == "montage.new") NewMontage(model);
  else if (name == "section.add") AddSection(model);
  else if (name == "section.loop") ToggleSectionLoop(model);
  else if (name == "n.sound") AddNotify(model, {AnimNotify::Kind::Sound, "", firstAsset({".wav", ".ogg", ".mp3", ".flac"}), boneName, time, 0, 1, 0});
  else if (name == "n.effect") AddNotify(model, {AnimNotify::Kind::Effect, "", firstAsset({".vfx"}), boneName, time, 0, 1, 1});
  else if (name == "n.event") AddNotify(model, {AnimNotify::Kind::Event, std::format("Notify{}", Notifies().size() + 1), "", "", time, 0, 1, 2});
  else if (name == "n.state") AddNotify(model, {AnimNotify::Kind::Window, std::format("Window{}", Notifies().size() + 1), "", "", time, 0.3f, 1, 2});
  else if (name == "n.span" && notify >= 0 && (size_t)notify < Notifies().size()) { // point <-> state
    const AnimNotify n = Notifies()[notify];
    if (auto m = MontageDoc()) {
      MontageDef d = *m;
      d.notifies[notify].duration = n.duration > 0 ? 0.f : std::min(0.3f, std::max(Length() - n.time, 0.05f));
      WriteMontage(model, d, "Notify span");
    } else {
      AnimClipEdit e = EditCopy();
      e.notifies[notify].duration = n.duration > 0 ? 0.f : std::min(0.3f, std::max(Length() - n.time, 0.05f));
      WriteEdit(model, e, "Notify span");
    }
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
  if (!haveView_ || !BoneWorld(bone, m)) return false;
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
  for (const Control& c : controls_)
    if (c.name == name) {
      x = c.x + c.w * 0.5f;
      y = c.y + c.h * 0.5f;
      return true;
    }
  return false;
}

bool AnimEditor::TimelineX(float t, float& x, float& y) const {
  const float len = Length();
  if (len <= 0 || tlW_ <= 1) return false;
  x = tlX_ + t / len * tlW_;
  y = tlY_ + kRulerH * 0.5f;
  return true;
}

float AnimEditor::TimeAt(float x) const {
  const float len = Length();
  return tlW_ > 1 ? std::clamp((x - tlX_) / tlW_, 0.f, 1.f) * len : 0.f;
}

int AnimEditor::NotifyAt(float x, float y, bool& onEnd) const {
  onEnd = false;
  const float rowsY = tlY_ + kRulerH + kKeyRowH + kSectionH, len = Length();
  if (y < rowsY || y >= rowsY + kNotifyRows * kNotifyRowH || len <= 0) return -1;
  const int row = (int)((y - rowsY) / kNotifyRowH);
  const std::vector<AnimNotify>& list = Notifies();
  for (int i = (int)list.size() - 1; i >= 0; --i) {
    const AnimNotify& n = list[i];
    if (std::clamp(n.track, 0, kNotifyRows - 1) != row) continue;
    const float x0 = tlX_ + n.time / len * tlW_, x1 = tlX_ + n.End() / len * tlW_;
    if (n.IsState()) {
      if (std::fabs(x - x1) <= 5) { onEnd = true; return i; }
      if (x >= x0 - 3 && x <= x1) return i;
    } else if (std::fabs(x - x0) <= 7) return i;
  }
  return -1;
}

// ---- input ----
void AnimEditor::HandleEvents(std::vector<InputEvent>& events, const Widget& view, EditorModel& model, SceneView& sv) {
  (void)sv;
  using T = InputEvent::Type;
  if (model.playing || vw_ <= 0) return;
  const float tlTop = vy_ + vh_ - timeH_;
  auto inPanel = [&](float x, float y) { return x >= view.x && y >= view.y && x < view.x + view.w && y < view.y + view.h; };
  std::erase_if(events, [&](const InputEvent& ev) {
    const bool inside = inPanel(ev.x, ev.y);
    if (ev.type == T::KeyDown) {
      if (ev.ctrl || ev.alt || drag_ != Drag::None) return false;
      switch (ev.key) {
        case Key::K: AddKey(model); return true;
        case Key::Space: Press("play", model); return true;
        case Key::Delete:
          if (notify >= 0) RemoveNotify(model, notify);
          else DeleteKey(model);
          return true;
        case Key::W: mode = GizmoMode::Move; return true;
        case Key::E: mode = GizmoMode::Rotate; return true;
        case Key::Left: SetTime(time - 1.f / 30.f); return true;
        case Key::Right: SetTime(time + 1.f / 30.f); return true;
        default: return false;
      }
    }
    if (ev.type == T::KeyUp) return false;
    if (ev.type == T::MouseMove) {
      const glm::vec2 mouse(ev.x, ev.y);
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
      if (drag_ == Drag::Scrub) {
        SetTime(TimeAt(ev.x));
        return true;
      }
      if (drag_ == Drag::NotifyMove || drag_ == Drag::NotifyEnd) {
        dragT_.x = TimeAt(ev.x); // the time under the pointer; applied on release
        return true;
      }
      GizmoFrame f;
      hot_ = bone >= 0 && MakeFrame(f) ? GizmoHit(mode, f, view_, mouse) : GizmoHandle::None;
      return false; // hover: the Scene view may want it too
    }
    if (ev.type == T::Wheel) {
      if (inside && ev.x < vx_ + treeW_ && ev.y > vy_ + barH_ * 2 && ev.y < tlTop) {
        treeScroll_ = std::max(0.f, treeScroll_ - ev.wheel * kRowH * 3);
        return true;
      }
      return inside && (ev.y < vy_ + barH_ * 2 || ev.y >= tlTop);
    }
    if (ev.type == T::MouseUp && ev.button == 1) {
      const Drag was = drag_;
      drag_ = Drag::None;
      if (was == Drag::NotifyMove && notify >= 0 && (size_t)notify < Notifies().size()) {
        const AnimNotify n = Notifies()[notify];
        const float t = dragT_.x - dragT_.y;
        if (std::fabs(t - n.time) > 1e-4f) MoveNotify(model, notify, t, n.duration);
      } else if (was == Drag::NotifyEnd && notify >= 0 && (size_t)notify < Notifies().size()) {
        const AnimNotify n = Notifies()[notify];
        MoveNotify(model, notify, n.time, dragT_.x - n.time);
      }
      return was != Drag::None || (inside && !ev.alt);
    }
    if (ev.type != T::MouseDown || ev.button != 1 || !inside || ev.alt) return false;
    // toolbar
    for (const Control& c : controls_)
      if (ev.x >= c.x && ev.y >= c.y && ev.x < c.x + c.w && ev.y < c.y + c.h) {
        Press(c.name, model);
        return true;
      }
    if (ev.y < vy_ + barH_ * 2 - 4) return true;
    // timeline
    if (ev.y >= tlTop) {
      if (ev.x < tlX_ - 4) return true;
      bool onEnd = false;
      const int hit = NotifyAt(ev.x, ev.y, onEnd);
      if (hit >= 0) {
        notify = hit;
        drag_ = onEnd ? Drag::NotifyEnd : Drag::NotifyMove;
        dragT_ = {TimeAt(ev.x), TimeAt(ev.x) - Notifies()[hit].time, 0}; // x: time under the pointer, y: grab offset
        return true;
      }
      if (ev.y < tlY_ + kRulerH + kKeyRowH + kSectionH) {
        drag_ = Drag::Scrub;
        SetTime(TimeAt(ev.x));
      } else notify = -1;
      return true;
    }
    // skeleton tree
    if (ev.x < vx_ + treeW_) {
      const int row = (int)((ev.y - (vy_ + barH_ * 2 + 1) + treeScroll_) / kRowH);
      if (data_ && row >= 0 && (size_t)row < data_->skeleton.joints.size()) SelectBone(data_->skeleton.joints[row].name);
      return true;
    }
    // viewport: the gizmo, else the nearest joint
    const glm::vec2 mouse(ev.x, ev.y);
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
      if (d < bestD) {
        bestD = d;
        best = (int)j;
      }
    }
    if (best >= 0) SelectBone(data_->skeleton.joints[best].name);
    return true;
  });
}

// ---- drawing ----
void AnimEditor::Draw(Widget& view, UIContext& ui, EditorModel& model, SceneView& sv) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  vx_ = view.x, vy_ = view.y, vw_ = view.w, vh_ = view.h;
  haveView_ = sv.LastView(view_);
  controls_.clear();
  const float fs = t.FontSize("caption", 12);
  b.PushClip(vx_, vy_, vw_, vh_);
  if (model.playing) {
    const std::string msg = "플레이 중에는 애니메이션을 편집할 수 없습니다";
    b.Rect(vx_, vy_, vw_, 28, Alpha(t.C("win"), 0.9f));
    ui.Text(vx_ + 10, vy_ + 7, fs, t.C("fg-dim"), msg);
    b.PopClip();
    return;
  }
  // ---- viewport overlay: skeleton and the bone gizmo ----
  if (data_ && haveView_) {
    const Skeleton& sk = data_->skeleton;
    for (size_t j = 0; j < poseModel_.size(); ++j) {
      float x, y, px, py;
      if (!JointScreen((int)j, x, y)) continue;
      const int p = sk.joints[j].parent;
      if (p >= 0 && JointScreen(p, px, py)) b.Line(px, py, x, y, (int)j == bone ? 2.5f : 1.5f, Alpha((int)j == bone ? t.C("accent") : t.C("fg"), 0.8f));
    }
    for (size_t j = 0; j < poseModel_.size(); ++j) {
      float x, y;
      if (!JointScreen((int)j, x, y)) continue;
      const bool sel = (int)j == bone;
      b.Rect(x - (sel ? 5 : 3.5f), y - (sel ? 5 : 3.5f), sel ? 10.f : 7.f, sel ? 10.f : 7.f, sel ? t.C("accent") : t.C("win"), sel ? 5 : 3.5f, 1.2f, t.C("fg"));
    }
    GizmoFrame f;
    if (bone >= 0 && MakeFrame(f)) DrawGizmo(b, t, mode, f, view_, drag_ == Drag::Gizmo ? gizmo_.Handle() : hot_);
  }
  // ---- toolbar (two rows) ----
  b.Rect(vx_, vy_, vw_, barH_ * 2 - 4, t.C("win"));
  b.Rect(vx_, vy_ + barH_ * 2 - 4, vw_, 1, t.C("line"));
  float x = vx_ + 8, y = vy_ + 4;
  auto button = [&](const std::string& name, const std::string& label, bool on = false, bool enabled = true) {
    const float w = ui.Measure(fs, label) + 16;
    b.Rect(x, y, w, 22, on ? t.C("accent") : t.C("raise"), 4);
    ui.Text(x + 8, y + (22 - fs) * 0.5f - 1, fs, on ? t.C("on-accent") : enabled ? t.C("fg") : t.C("fg-faint"), label);
    controls_.push_back({name, x, y, w, 22});
    x += w + 4;
  };
  auto label = [&](const std::string& s, Color c) {
    ui.Text(x, y + (22 - fs) * 0.5f - 1, fs, c, s);
    x += ui.Measure(fs, s) + 8;
  };
  auto gap = [&] { x += 8; };
  const AnimClip* c = Clip();
  const float len = Length();
  if (!data_) {
    label(object.empty() ? "Animator와 스킨 모델이 있는 오브젝트를 고르세요" : "이 오브젝트의 모델에는 뼈대가 없습니다", t.C("fg-dim"));
    b.PopClip();
    return;
  }
  const AnimClipEdit e = EditCopy();
  const AnimKeyLayer* L = (size_t)layer < e.layers.size() ? &e.layers[layer] : nullptr;
  button("clip.prev", "<");
  label(montage.empty() ? (c ? c->name : std::string("(클립 없음)")) : "몽타주 " + Stem(montage), t.C("fg"));
  button("clip.next", ">");
  gap();
  button("play", playing ? "정지" : "재생", playing);
  label(std::format("{:.2f} / {:.2f}s", time, len), t.C("fg-dim"));
  gap();
  button("key", "키 추가 (K)", false, bone >= 0);
  button("unkey", "키 삭제", false, bone >= 0);
  button("mode", mode == GizmoMode::Rotate ? "회전 (E)" : "이동 (W)");
  gap();
  button("layer", L ? "레이어: " + L->name : "레이어: (첫 키에 생김)");
  if (L) {
    button("weight.down", "-");
    label(std::format("{:.0f}%", L->weight * 100.f), t.C("fg"));
    button("weight.up", "+");
    button("mute", "뮤트", L->mute);
  }
  button("layer.add", "+레이어");
  button("bake", "새 클립으로 굽기", false, L != nullptr);
  x = vx_ + 8;
  y = vy_ + barH_;
  button("montage", montage.empty() ? "몽타주: 없음" : "몽타주: " + Stem(montage));
  button("montage.new", "새 몽타주");
  if (!montage.empty()) {
    button("section.add", "+섹션");
    button("section.loop", "섹션 반복");
  }
  gap();
  button("n.sound", "+소리");
  button("n.effect", "+이펙트");
  button("n.event", "+이벤트");
  button("n.state", "+스테이트");
  button("n.span", "점/구간", false, notify >= 0);
  gap();
  if (!status.empty()) label(status, t.C("fg-dim"));
  // ---- skeleton tree ----
  const float treeTop = vy_ + barH_ * 2 - 3, tlTop = vy_ + vh_ - timeH_;
  b.Rect(vx_, treeTop, treeW_, tlTop - treeTop, t.C("win"));
  b.Rect(vx_ + treeW_, treeTop, 1, tlTop - treeTop, t.C("line"));
  b.PushClip(vx_, treeTop, treeW_, tlTop - treeTop);
  const Skeleton& sk = data_->skeleton;
  for (size_t j = 0; j < sk.joints.size(); ++j) {
    const float ry = treeTop + 4 + (float)j * kRowH - treeScroll_;
    int depth = 0;
    for (int p = sk.joints[j].parent; p >= 0; p = sk.joints[p].parent) ++depth;
    if ((int)j == bone) b.Rect(vx_ + 2, ry, treeW_ - 4, kRowH, t.C("selection"), 3);
    bool keyed = false;
    for (const AnimKeyLayer& kl : e.layers) keyed = keyed || (kl.Track(sk.joints[j].name) && !kl.Track(sk.joints[j].name)->keys.empty());
    if (keyed) Diamond(b, vx_ + 10 + depth * 10.f, ry + kRowH * 0.5f, 3.5f, t.C("warn"));
    ui.Text(vx_ + 18 + depth * 10.f, ry + (kRowH - fs) * 0.5f - 1, fs, sk.joints[j].skinned ? t.C("fg") : t.C("fg-faint"), sk.joints[j].name);
  }
  b.PopClip();
  // ---- timeline ----
  b.Rect(vx_, tlTop, vw_, timeH_, t.C("win"));
  b.Rect(vx_, tlTop, vw_, 1, t.C("line"));
  tlX_ = vx_ + treeW_ + 10;
  tlW_ = std::max(vw_ - treeW_ - 24, 10.f);
  tlY_ = tlTop + 6;
  const float keyY = tlY_ + kRulerH, secY = keyY + kKeyRowH, nY = secY + kSectionH;
  const char* rows[] = {"시간", "키", "섹션", "노티파이 1", "노티파이 2", "노티파이 3"};
  const float rowYs[] = {tlY_, keyY, secY, nY, nY + kNotifyRowH, nY + 2 * kNotifyRowH};
  const float rowHs[] = {kRulerH, kKeyRowH, kSectionH, kNotifyRowH, kNotifyRowH, kNotifyRowH};
  for (int r = 0; r < 6; ++r) {
    if (r >= 3 && (r - 3) % 2 == 0) b.Rect(tlX_, rowYs[r], tlW_, rowHs[r], Alpha(t.C("sunk"), 0.6f));
    ui.Text(vx_ + 10, rowYs[r] + (rowHs[r] - fs) * 0.5f - 1, fs, t.C("fg-dim"), rows[r]);
  }
  auto tx = [&](float tt) { return tlX_ + (len > 0 ? tt / len : 0.f) * tlW_; };
  if (len > 0) {
    float step = 0.1f;
    while (len / step > tlW_ / 60.f) step *= step < 0.5f ? 2.5f : 2.f; // ~60 px between labels
    for (float tt = 0; tt <= len + 1e-4f; tt += step) {
      b.Rect(tx(tt), tlY_ + kRulerH - 8, 1, 8, t.C("line-strong"));
      ui.Text(tx(tt) + 3, tlY_ + 2, fs - 1, t.C("fg-faint"), std::format("{:.2g}", tt));
    }
    // keys: the selected bone's (this layer bright, others faint)
    const float clipStart = montage.empty() ? 0.f : (MontageDoc() ? MontageDoc()->start : 0.f);
    for (size_t li = 0; li < e.layers.size(); ++li) {
      const AnimKeyTrack* tr = bone >= 0 ? e.layers[li].Track(sk.joints[bone].name) : nullptr;
      if (!tr) continue;
      for (const AnimKey& k : tr->keys) {
        const float kt = k.time - clipStart;
        if (kt < -1e-4f || kt > len + 1e-4f) continue;
        Diamond(b, tx(kt), keyY + kKeyRowH * 0.5f, 5.f, (int)li == layer ? (e.layers[li].mute ? t.C("fg-faint") : t.C("warn")) : Alpha(t.C("fg-dim"), 0.6f));
      }
    }
    // montage sections
    if (auto md = MontageDoc())
      for (size_t si = 0; si < md->sections.size(); ++si) {
        const MontageDef::Section& s = md->sections[si];
        const float sx = tx(s.time);
        b.Rect(sx, secY + 2, 2, kSectionH - 4, t.C("accent"));
        std::string lbl = s.name;
        if (s.next == s.name) lbl += " (반복)";
        else if (!s.next.empty() && ((si + 1 >= md->sections.size()) || md->sections[si + 1].name != s.next)) lbl += " > " + s.next;
        ui.Text(sx + 5, secY + (kSectionH - fs) * 0.5f - 1, fs, t.C("fg"), lbl);
      }
    // notifies
    const std::vector<AnimNotify>& list = Notifies();
    for (size_t i = 0; i < list.size(); ++i) {
      AnimNotify n = list[i];
      if ((int)i == notify && drag_ == Drag::NotifyMove) n.time = std::clamp(dragT_.x - dragT_.y, 0.f, std::max(len - n.duration, 0.f));
      if ((int)i == notify && drag_ == Drag::NotifyEnd) n.duration = std::max(dragT_.x - n.time, 0.02f);
      const float ry = nY + std::clamp(n.track, 0, kNotifyRows - 1) * kNotifyRowH;
      const bool sel = (int)i == notify;
      const Color col = n.kind == AnimNotify::Kind::Sound ? t.C("axis-y") : n.kind == AnimNotify::Kind::Effect ? t.C("axis-z")
                        : n.kind == AnimNotify::Kind::Window ? t.C("axis-x") : t.C("accent");
      if (n.IsState()) {
        b.Rect(tx(n.time), ry + 3, std::max(tx(n.End()) - tx(n.time), 3.f), kNotifyRowH - 6, Alpha(col, 0.55f), 3, sel ? 1.5f : 0.f, t.C("fg"));
        ui.Text(tx(n.time) + 4, ry + (kNotifyRowH - fs) * 0.5f - 1, fs, t.C("fg"), n.Label());
      } else {
        Diamond(b, tx(n.time), ry + kNotifyRowH * 0.5f, sel ? 7.f : 6.f, sel ? t.C("fg") : col);
        ui.Text(tx(n.time) + 9, ry + (kNotifyRowH - fs) * 0.5f - 1, fs, t.C("fg"), n.Label());
      }
    }
    // playhead
    const float px = tx(time);
    b.Rect(px - 0.75f, tlY_, 1.5f, nY + kNotifyRows * kNotifyRowH - tlY_, t.C("err"));
    Diamond(b, px, tlY_ + 4, 5, t.C("err"));
  }
  b.PopClip();
}
}

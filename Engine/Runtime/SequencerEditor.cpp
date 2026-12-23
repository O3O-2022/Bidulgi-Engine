#include "Runtime/SequencerEditor.h"
#include "Anim/AnimAssets.h"
#include "Anim/AnimationSystem.h"
#include "Assets/AssetDatabase.h"
#include "Core/Command.h"
#include "Core/Reflection.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Scene/Components.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <format>
#include <map>

namespace bdg {
namespace {
constexpr float kRow = 26;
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
void TriLeft(Batch2D& b, float x, float y, float w, float h, Color c) {
  const float q[4][2] = {{x + w, y}, {x + w, y + h}, {x, y + h * 0.5f}, {x, y + h * 0.5f}};
  b.Quad(q, c);
}
void TriDown(Batch2D& b, float x, float y, float w, float h, Color c) {
  const float q[4][2] = {{x, y}, {x + w, y}, {x + w * 0.5f, y + h}, {x + w * 0.5f, y + h}};
  b.Quad(q, c);
}
float Num(const std::string& s, float def) {
  char* end = nullptr;
  const float v = std::strtof(s.c_str(), &end);
  return end && end != s.c_str() ? v : def;
}
const char* InterpValue(KeyInterp k) { // Korean value display (U12)
  switch (k) {
    case KeyInterp::Linear: return "선형";
    case KeyInterp::Constant: return "상수";
    case KeyInterp::Bezier: return "베지어";
    default: return "자동";
  }
}
const char* KindTerm(SeqTrack::Kind k) { // engine terms (English)
  switch (k) {
    case SeqTrack::Kind::Field: return "Field";
    case SeqTrack::Kind::Anim: return "Animation";
    case SeqTrack::Kind::Audio: return "Audio";
    case SeqTrack::Kind::Effect: return "Effect";
    case SeqTrack::Kind::Camera: return "Camera Cut";
    case SeqTrack::Kind::Event: return "Event";
    case SeqTrack::Kind::Sub: return "Sub Sequence";
    case SeqTrack::Kind::Path: return "Spline Path";
    default: return "Transform";
  }
}
std::vector<std::string> Objects(const Scene& scene, const char* withComponent) {
  std::vector<std::string> out;
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    const std::string id = stack.back();
    stack.pop_back();
    SceneObject* o = const_cast<Scene&>(scene).Find(id);
    if (!o) continue;
    for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack.push_back(*c);
    if (!withComponent || o->Find(withComponent)) out.push_back(id);
  }
  return out;
}
std::vector<std::string> AssetsWith(const EditorModel& m, std::initializer_list<const char*> exts) {
  std::vector<std::string> out;
  if (m.assets)
    for (const AssetRecord* r : m.assets->All())
      if (HasExt(r->path, exts)) out.push_back(r->path);
  return out;
}
} // namespace

// ---- documents ----
std::shared_ptr<const SequenceDef> SequencerEditor::Doc() const { return path.empty() ? nullptr : LoadSequence(path); }
float SequencerEditor::Length() const {
  auto d = Doc();
  return d ? d->length : 0.f;
}
std::vector<std::string> SequencerEditor::Sequences() const { return AnimAssets::Instance().List(".sequence"); }

bool SequencerEditor::Write(EditorModel& model, const SequenceDef& d, const std::string& label) {
  const std::string text = WriteSequence(d);
  Command c;
  c.name = "animasset";
  c.args = AnimAssetCommandArgs(path, &text, label);
  std::string err;
  if (!model.bus.Execute(c, &err)) {
    status = "실패: " + err;
    statusTime_ = 3;
    return false;
  }
  dirty_ = true;
  return true;
}
bool SequencerEditor::EditSequence(EditorModel& model, const SequenceDef& d, const std::string& label) { return !path.empty() && Write(model, d, label); }

std::string SequencerEditor::NewSequence(EditorModel& model) {
  RegisterAnimAssetCommand();
  AnimAssets& store = AnimAssets::Instance();
  if (model.assets && store.Root() != model.assets->Root()) store.SetRoot(model.assets->Root());
  std::string p;
  for (int n = 1; p.empty() || store.Exists(p); ++n) p = std::format("Cinematics/Sequence{}.sequence", n);
  Restore(model);
  path = p;
  if (!Write(model, SequenceDef{}, "New sequence")) {
    path.clear();
    return {};
  }
  time = 0;
  sel = Sel::None;
  track = section = channel = -1;
  viewLen_ = 0;
  status = "새 시퀀스를 만들었습니다: " + Stem(p);
  statusTime_ = 3;
  return p;
}

bool SequencerEditor::Open(EditorModel& model, const std::string& p) {
  if (p == path) return true;
  Restore(model);
  path = p;
  time = 0;
  playing = false;
  sel = Sel::None;
  track = section = channel = -1;
  viewLen_ = 0;
  dirty_ = true;
  return Doc() != nullptr;
}

void SequencerEditor::Close(EditorModel& model) {
  Restore(model);
  path.clear();
  playing = false;
  sel = Sel::None;
}

void SequencerEditor::Restore(EditorModel& model) {
  if (applier.Active()) {
    applier.Restore(model.scene);
    model.ValuesChanged();
  }
  appliedTime_ = -1;
  dirty_ = true;
}

void SequencerEditor::SetTime(float t) { time = std::clamp(t, 0.f, std::max(Length(), 0.f)); }

int SequencerEditor::AddTrack(EditorModel& model, SeqTrack t) {
  auto d0 = Doc();
  if (!d0) return -1;
  SequenceDef d = *d0;
  d.tracks.push_back(std::move(t));
  if (!Write(model, d, "Add track")) return -1;
  track = (int)d.tracks.size() - 1;
  sel = Sel::Track;
  return track;
}

bool SequencerEditor::RemoveTrack(EditorModel& model, int i) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->tracks.size()) return false;
  SequenceDef d = *d0;
  d.tracks.erase(d.tracks.begin() + i);
  Restore(model); // its values go back now (the others come back on the next preview)
  sel = Sel::None;
  track = -1;
  return Write(model, d, "Remove track");
}

bool SequencerEditor::AddSection(EditorModel& model, int i, SeqSection s) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->tracks.size()) return false;
  SequenceDef d = *d0;
  auto& secs = d.tracks[i].sections;
  s.start = std::clamp(s.start, 0.f, d.length);
  s.end = std::clamp(std::max(s.end, s.start), s.start, d.length);
  secs.insert(std::upper_bound(secs.begin(), secs.end(), s.start, [](float t, const SeqSection& x) { return t < x.start; }), s);
  track = i;
  section = (int)(std::find_if(secs.begin(), secs.end(), [&](const SeqSection& x) { return x.start == s.start && x.name == s.name && x.asset == s.asset; }) - secs.begin());
  sel = Sel::Section;
  return Write(model, d, "Add section");
}

bool SequencerEditor::RemoveSection(EditorModel& model, int i, int si) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->tracks.size() || si < 0 || (size_t)si >= d0->tracks[i].sections.size()) return false;
  SequenceDef d = *d0;
  d.tracks[i].sections.erase(d.tracks[i].sections.begin() + si);
  sel = Sel::Track;
  section = -1;
  return Write(model, d, "Remove section");
}

bool SequencerEditor::EditSection(EditorModel& model, int i, int si, const SeqSection& s) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->tracks.size() || si < 0 || (size_t)si >= d0->tracks[i].sections.size()) return false;
  SequenceDef d = *d0;
  SeqSection x = s;
  x.start = std::clamp(x.start, 0.f, d.length);
  x.end = std::clamp(std::max(x.end, x.start), x.start, d.length);
  d.tracks[i].sections[si] = x;
  std::stable_sort(d.tracks[i].sections.begin(), d.tracks[i].sections.end(), [](const SeqSection& a, const SeqSection& b) { return a.start < b.start; });
  for (size_t k = 0; k < d.tracks[i].sections.size(); ++k)
    if (d.tracks[i].sections[k].start == x.start && d.tracks[i].sections[k].name == x.name && d.tracks[i].sections[k].target == x.target) section = (int)k;
  return Write(model, d, "Edit section");
}

bool SequencerEditor::RemoveKeys(EditorModel& model, int i, float t, int only) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->tracks.size()) return false;
  SequenceDef d = *d0;
  bool any = false;
  for (size_t c = 0; c < d.tracks[i].curves.size(); ++c)
    if (only < 0 || (int)c == only) any = d.tracks[i].curves[c].Remove(t, 0.5f / d.fps) || any;
  if (!any) return false;
  sel = Sel::Track;
  return Write(model, d, "Delete key");
}

bool SequencerEditor::MoveKeys(EditorModel& model, int i, float from, float to, int only) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->tracks.size()) return false;
  SequenceDef d = *d0;
  to = std::clamp(std::round(to * d.fps) / d.fps, 0.f, d.length); // keys snap to frames
  for (size_t c = 0; c < d.tracks[i].curves.size(); ++c) {
    if (only >= 0 && (int)c != only) continue;
    Curve& cv = d.tracks[i].curves[c];
    for (const CurveKey& k : cv.keys)
      if (std::fabs(k.t - from) <= 0.5f / d.fps) {
        CurveKey moved = k;
        moved.t = to;
        cv.Remove(k.t, 1e-5f);
        cv.Remove(to, 0.5f / d.fps);
        cv.keys.insert(std::upper_bound(cv.keys.begin(), cv.keys.end(), to, [](float x, const CurveKey& a) { return x < a.t; }), moved);
        cv.AutoTangents();
        break;
      }
  }
  keyTime = to;
  return Write(model, d, "Move key");
}

bool SequencerEditor::SetKey(EditorModel& model, int i, int ch, float t, float v) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->tracks.size() || ch < 0 || (size_t)ch >= d0->tracks[i].curves.size()) return false;
  SequenceDef d = *d0;
  d.tracks[i].curves[ch].Set({t, v});
  return Write(model, d, "Set key");
}

bool SequencerEditor::SetInterp(EditorModel& model, int i, int ch, float t, KeyInterp m) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->tracks.size()) return false;
  SequenceDef d = *d0;
  for (size_t c = 0; c < d.tracks[i].curves.size(); ++c) {
    if (ch >= 0 && (int)c != ch) continue;
    for (CurveKey& k : d.tracks[i].curves[c].keys)
      if (std::fabs(k.t - t) <= 0.5f / d.fps) k.interp = m;
    d.tracks[i].curves[c].AutoTangents();
  }
  return Write(model, d, "Key interpolation");
}

bool SequencerEditor::SetTangent(EditorModel& model, int i, int ch, float t, float slope) {
  auto d0 = Doc();
  if (!d0 || i < 0 || (size_t)i >= d0->tracks.size() || ch < 0 || (size_t)ch >= d0->tracks[i].curves.size()) return false;
  SequenceDef d = *d0;
  for (CurveKey& k : d.tracks[i].curves[ch].keys)
    if (std::fabs(k.t - t) <= 0.5f / d.fps) k.interp = KeyInterp::Bezier, k.inTan = k.outTan = slope;
  return Write(model, d, "Key tangent");
}

bool SequencerEditor::KeySelected(EditorModel& model) {
  const std::string obj = model.Selected();
  if (obj.empty() || !model.scene.Find(obj)) {
    status = "키를 넣을 오브젝트를 먼저 고르세요";
    statusTime_ = 3;
    return false;
  }
  if (!Doc() && NewSequence(model).empty()) return false;
  SequenceDef d = *Doc();
  const float t = std::round(time * d.fps) / d.fps;
  bool hasTransform = false;
  for (const SeqTrack& tr : d.tracks) hasTransform = hasTransform || (tr.kind == SeqTrack::Kind::Transform && tr.object == obj);
  if (!hasTransform && model.scene.Find(obj)->Find("Transform")) d.tracks.push_back(MakeTransformTrack(obj));
  int keyed = 0;
  for (SeqTrack& tr : d.tracks) {
    if (!tr.Keyed() || tr.object != obj) continue;
    if (tr.kind == SeqTrack::Kind::Transform) {
      static const char* const paths[3] = {"Transform.position", "Transform.rotation", "Transform.scale"};
      for (int p = 0; p < 3; ++p) {
        std::string j;
        GetFieldJson(model.scene, obj, paths[p], j);
        const std::vector<float> v = JsonNumbers(j);
        for (int c = 0; c < 3 && c < (int)v.size(); ++c) tr.curves[p * 3 + c].Set({t, v[c]});
      }
    } else {
      std::string j;
      GetFieldJson(model.scene, obj, tr.field, j);
      const std::vector<float> v = JsonNumbers(j);
      for (size_t c = 0; c < tr.curves.size() && c < v.size(); ++c) tr.curves[c].Set({t, v[c]});
    }
    ++keyed;
  }
  if (!keyed) return false;
  keyTime = t;
  sel = Sel::Key;
  for (size_t i = 0; i < d.tracks.size(); ++i)
    if (d.tracks[i].kind == SeqTrack::Kind::Transform && d.tracks[i].object == obj) track = (int)i;
  const SceneObject* o = model.scene.Find(obj);
  status = std::format("키 추가: {} {:.2f}초", o ? o->name : obj, t);
  statusTime_ = 3;
  return Write(model, d, "Add key");
}

std::string SequencerEditor::TrackLabel(const EditorModel& model, int i) const {
  auto d = Doc();
  if (!d || i < 0 || (size_t)i >= d->tracks.size()) return {};
  const SeqTrack& t = d->tracks[i];
  if (!t.name.empty()) return t.name;
  const SceneObject* o = t.object.empty() ? nullptr : const_cast<Scene&>(model.scene).Find(t.object);
  const std::string term = t.kind == SeqTrack::Kind::Field ? t.field : KindTerm(t.kind);
  return t.object.empty() ? term : (o ? o->name : t.object) + " · " + term;
}

// ---- panel ----
void SequencerEditor::InstallPanel(Widget& dock, std::function<EditorModel*()> model) {
  modelOf_ = std::move(model);
  auto& p = dock.Add(MakeBox(Axis::Row, 0));
  p.id = "sequencer";
  auto& area = p.Add(MakeCustom("seq.view", [this](Widget& w, UIContext& ui) { Draw(w, ui); }));
  area.width = Length::Fill();
  area.height = Length::Fill();
  auto& det = p.Add(MakeBox(Axis::Column, 6));
  det.id = "seq.details";
  det.width = Length::Px(250);
  det.padL = 10, det.padR = 10, det.padT = 8;
  panel_ = &p;
  details_ = &det;
}

bool SequencerEditor::Shown() const { return panel_ && !panel_->hidden && panel_->w > 10; }

void SequencerEditor::Tick(EditorModel& model, UIContext& ui, double dt) {
  if (!hover_.empty()) hoverTime_ += (float)dt;
  statusTime_ = std::max(statusTime_ - (float)dt, 0.f);
  if (model.playing) return; // the game plays its own SequencePlayers; the preview was put back before Play
  RegisterAnimAssetCommand();
  AnimAssets& store = AnimAssets::Instance();
  if (model.assets && store.Root() != model.assets->Root()) store.SetRoot(model.assets->Root());
  auto d = Doc();
  if (playing && d) {
    time += (float)dt;
    if (time >= d->length) time = d->length, playing = false;
  }
  if (d && (dirty_ || time != appliedTime_ || store.Revision() != appliedRev_)) {
    applier.assets = model.assets;
    applier.posePreview = true;
    applier.Apply(model.scene, *d, time, SequenceFiles());
    appliedTime_ = time;
    appliedRev_ = store.Revision();
    dirty_ = false;
    model.ValuesChanged();
  }
  if (details_ && panel_) details_->hidden = (panel_->w < 620) != detailsToggle_; // a narrow panel keeps the timeline whole until 상세 is pressed
  BuildDetails(model, ui);
}

float SequencerEditor::XAt(float t) const {
  const float len = viewLen_ > 0 ? viewLen_ : std::max(Length(), 0.01f);
  return trX_ + (t - viewStart_) / len * trW_;
}
float SequencerEditor::TimeAt(float x) const {
  const float len = viewLen_ > 0 ? viewLen_ : std::max(Length(), 0.01f);
  return std::clamp(viewStart_ + (x - trX_) / std::max(trW_, 1.f) * len, 0.f, Length());
}
float SequencerEditor::YAt(float v) const { return curveY1_ - (v - curveLo_) / std::max(curveHi_ - curveLo_, 1e-6f) * (curveY1_ - curveY0_); }
float SequencerEditor::ValueAt(float y) const { return curveLo_ + (curveY1_ - y) / std::max(curveY1_ - curveY0_, 1.f) * (curveHi_ - curveLo_); }

bool SequencerEditor::ControlCenter(const std::string& name, float& x, float& y) const {
  for (const Control& c : controls_)
    if (c.name == name) {
      x = c.x + c.w * 0.5f, y = c.y + c.h * 0.5f;
      return true;
    }
  return false;
}

bool SequencerEditor::TrackPoint(int i, float t, float& x, float& y) const {
  for (const Row& r : rows_)
    if (r.track == i) {
      x = XAt(t);
      y = r.y + r.h * 0.5f;
      return x >= trX_ && x <= trX_ + trW_ && y > laneY_ && y < py_ + ph_;
    }
  return false;
}

bool SequencerEditor::Fits(std::string* why) const {
  for (const Control& c : controls_)
    if (c.x < px_ - 0.5f || c.x + c.w > px_ + pw_ + 0.5f) {
      if (why) *why = c.name + " clipped";
      return false;
    }
  if (!overflow_.empty() && std::none_of(controls_.begin(), controls_.end(), [](const Control& c) { return c.name == "more"; })) {
    if (why) *why = "no » for " + overflow_[0];
    return false;
  }
  if (pw_ < 280) {
    if (why) *why = std::format("view {:.0f} wide", pw_);
    return false;
  }
  return true;
}

// ---- menus ----
void SequencerEditor::OpenSequenceMenu(EditorModel& model, UIContext& ui, float x, float y) {
  EditorModel* m = &model;
  std::vector<UIContext::MenuItem> items{{"시퀀스", {}, true, false, {}, true}};
  for (const std::string& p : Sequences()) items.push_back({Stem(p), [this, m, p] { Open(*m, p); }, true, p == path});
  items.push_back({"새 시퀀스 만들기", [this, m] { NewSequence(*m); }});
  items.push_back({"닫기 (장면을 원래대로)", [this, m] { Close(*m); }, !path.empty()});
  ui.OpenMenu(x, y, std::move(items), items.size() > 14);
}

void SequencerEditor::OpenAddTrackMenu(EditorModel& model, UIContext& ui, float x, float y) {
  EditorModel* m = &model;
  UIContext* u = &ui;
  const std::string obj = model.Selected();
  const SceneObject* o = obj.empty() ? nullptr : model.scene.Find(obj);
  const bool has = o != nullptr && Doc() != nullptr;
  auto add = [this, m](SeqTrack t) { return [this, m, t] { AddTrack(*m, t); }; };
  auto simple = [&](SeqTrack::Kind k) {
    SeqTrack t;
    t.kind = k;
    t.object = obj;
    return t;
  };
  std::vector<UIContext::MenuItem> items{{o ? "선택한 오브젝트: " + o->name : "선택한 오브젝트 없음", {}, true, false, {}, true}};
  items.push_back({"Transform", add(MakeTransformTrack(obj)), has});
  items.push_back({"필드…", [this, m, u, x, y, obj] {
                     std::vector<UIContext::MenuItem> fields;
                     SceneObject* so = m->scene.Find(obj);
                     if (so)
                       for (const Component& c : so->components)
                         for (const FieldInfo& f : c.type->fields) {
                           std::string j;
                           if (!Registry::Get(c.data, *c.type, f.name, j) || j.empty() || j[0] == '"' || JsonNumbers(j).empty()) continue;
                           const std::string field = c.type->name + "." + f.name;
                           fields.push_back({field, [this, m, obj, field, j] { AddTrack(*m, MakeFieldTrack(obj, field, j)); }});
                         }
                     if (fields.empty()) fields.push_back({"숫자·색·참거짓 필드가 없습니다", {}, false});
                     u->OpenMenu(x, y, fields, fields.size() > 12);
                   }, has});
  items.push_back({"애니메이션", add(simple(SeqTrack::Kind::Anim)), has && const_cast<SceneObject*>(o)->Find("Animator")});
  items.push_back({"소리", add(simple(SeqTrack::Kind::Audio)), has});
  items.push_back({"이펙트", add(simple(SeqTrack::Kind::Effect)), has});
  items.push_back({"이벤트 (C#·그래프)", add(simple(SeqTrack::Kind::Event)), has});
  items.push_back({"스플라인 경로 (카메라 이동)", add(simple(SeqTrack::Kind::Path)), has}); // 6-5c
  items.push_back({"시퀀스", {}, true, false, {}, true});
  SeqTrack cam;
  cam.kind = SeqTrack::Kind::Camera;
  items.push_back({"카메라 컷", add(cam), Doc() != nullptr});
  SeqTrack sub;
  sub.kind = SeqTrack::Kind::Sub;
  items.push_back({"하위 시퀀스", add(sub), Doc() != nullptr});
  ui.OpenMenu(x, y, std::move(items));
}

void SequencerEditor::OpenLaneMenu(EditorModel& model, UIContext& ui, float x, float y, int i, float t) {
  auto d = Doc();
  if (!d || i < 0 || (size_t)i >= d->tracks.size()) return;
  const SeqTrack tr = d->tracks[i];
  EditorModel* m = &model;
  UIContext* u = &ui;
  t = std::round(t * d->fps) / d->fps;
  std::vector<UIContext::MenuItem> items;
  auto sec = [this, m, i](SeqSection s) { return [this, m, i, s] { AddSection(*m, i, s); }; };
  using K = SeqTrack::Kind;
  if (tr.Keyed()) {
    items.push_back({"키 추가", [this, m, i, t, tr] {
                       SetTime(t);
                       std::string sel0 = m->Selected();
                       if (sel0 != tr.object) m->SetSelection({tr.object});
                       KeySelected(*m);
                       track = i;
                     }, true, false, "K"});
    items.push_back({"이 시간의 키 삭제", [this, m, i, t] { RemoveKeys(*m, i, t); }});
  } else if (tr.kind == K::Camera) {
    std::vector<UIContext::MenuItem> cams;
    for (const std::string& id : Objects(model.scene, "Camera")) {
      const SceneObject* o = model.scene.Find(id);
      cams.push_back({o ? o->name : id, sec({t, std::min(t + 2.f, d->length), "", "", id, tr.sections.empty() ? 0.f : 0.5f})});
    }
    if (cams.empty()) cams.push_back({"장면에 카메라가 없습니다", {}, false});
    items.push_back({"카메라 컷 추가…", [u, x, y, cams] { u->OpenMenu(x, y, cams); }});
  } else if (tr.kind == K::Path) { // 6-5c: a section riding a spline
    std::vector<UIContext::MenuItem> splines;
    for (const std::string& id : Objects(model.scene, "Spline")) {
      const SceneObject* o = model.scene.Find(id);
      splines.push_back({o ? o->name : id, sec({t, std::min(t + 5.f, d->length), "", "", id})});
    }
    if (splines.empty()) splines.push_back({"장면에 스플라인이 없습니다", {}, false});
    items.push_back({"경로 구간 추가…", [u, x, y, splines] { u->OpenMenu(x, y, splines); }});
  } else if (tr.kind == K::Sub) {
    std::vector<UIContext::MenuItem> subs;
    for (const std::string& p : Sequences())
      if (p != path) {
        auto sd = LoadSequence(p);
        subs.push_back({Stem(p), sec({t, std::min(t + (sd ? sd->length : 2.f), d->length), p})});
      }
    if (subs.empty()) subs.push_back({"다른 시퀀스가 없습니다", {}, false});
    items.push_back({"하위 시퀀스 추가…", [u, x, y, subs] { u->OpenMenu(x, y, subs); }});
  } else {
    SeqSection s{t, std::min(t + 1.f, d->length)};
    if (tr.kind == K::Event) {
      s.end = t;
      s.name = std::format("Event{}", tr.sections.size() + 1);
    } else if (tr.kind == K::Audio) {
      const auto a = AssetsWith(model, {".wav", ".ogg", ".mp3", ".flac"});
      s.asset = a.empty() ? "" : a[0];
    } else if (tr.kind == K::Effect) {
      const auto a = AssetsWith(model, {".vfx"});
      s.asset = a.empty() ? "" : a[0];
      s.end = std::min(t + 0.5f, d->length);
    } else if (tr.kind == K::Anim) {
      if (SceneObject* o = model.scene.Find(tr.object))
        if (Component* mr = o->Find("MeshRenderer"))
          if (auto data = SkinnedModel(model.assets, static_cast<const MeshRenderer*>(mr->data)->mesh); data && !data->clips.empty()) {
            s.asset = data->clips[0].name;
            s.end = std::min(t + std::max(data->clips[0].duration, 0.1f), d->length);
          }
    }
    items.push_back({"섹션 추가", sec(s)});
  }
  items.push_back({"트랙 삭제", [this, m, i] { RemoveTrack(*m, i); }});
  ui.OpenGroupedMenu(x, y, std::move(items), {"이 시간의 키 삭제", "트랙 삭제"});
}

void SequencerEditor::Press(const std::string& name, EditorModel& model, UIContext& ui) {
  float cx = px_, cy = py_ + barH_;
  for (const Control& c : controls_)
    if (c.name == name) cx = c.x, cy = c.y + c.h;
  if (name == "seq") OpenSequenceMenu(model, ui, cx, cy);
  else if (name == "seq.new") NewSequence(model);
  else if (name == "track.add") OpenAddTrackMenu(model, ui, cx, cy);
  else if (name == "play") {
    if (!playing && time >= Length()) time = 0;
    playing = !playing && Doc() != nullptr;
  } else if (name == "step.back") SetTime(time - 1.f / (Doc() ? Doc()->fps : 30.f));
  else if (name == "step.fwd") SetTime(time + 1.f / (Doc() ? Doc()->fps : 30.f));
  else if (name == "key") KeySelected(model);
  else if (name == "view.dope") view = View::Dope;
  else if (name == "view.curve") view = View::Curve;
  else if (name == "details") detailsToggle_ = !detailsToggle_;
  else if (name == "more") {
    static const std::map<std::string, std::string> labels = {{"seq", "시퀀스 열기·새로 만들기"}, {"step.back", "이전 프레임"}, {"play", "재생 / 정지"},
                                                              {"step.fwd", "다음 프레임"}, {"key", "키 추가"}, {"track.add", "트랙 추가"},
                                                              {"view.dope", "도프시트"}, {"view.curve", "커브 편집기"}, {"details", "상세 패널"}};
    std::vector<UIContext::MenuItem> items;
    EditorModel* m = &model;
    UIContext* u = &ui;
    for (const std::string& o : overflow_)
      if (auto it = labels.find(o); it != labels.end()) items.push_back({it->second, [this, m, u, o] { Press(o, *m, *u); }});
    ui.OpenMenu(cx - 160, cy, std::move(items));
  }
}

// ---- input ----
bool SequencerEditor::HandleMouse(const InputEvent& ev, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  auto d = Doc();
  const bool inside = ev.x >= px_ && ev.y >= py_ && ev.x < px_ + pw_ && ev.y < py_ + ph_;
  if (ev.type == T::MouseMove) {
    mouseX_ = ev.x, mouseY_ = ev.y;
    std::string over;
    for (const Control& c : controls_)
      if (ev.x >= c.x && ev.y >= c.y && ev.x < c.x + c.w && ev.y < c.y + c.h) over = c.name;
    if (over != hover_) hover_ = over, hoverTime_ = 0;
    if (drag_ == Drag::Scrub) SetTime(TimeAt(ev.x));
    else if (drag_ != Drag::None) {
      dragNow_ = TimeAt(ev.x);
      dragValue_ = ValueAt(ev.y);
    }
    return drag_ != Drag::None;
  }
  if (ev.type == T::MouseUp && ev.button == 1 && drag_ != Drag::None) {
    const Drag was = drag_;
    drag_ = Drag::None;
    if (!d) return true;
    const float snapped = std::round((dragNow_ - dragGrab_) * d->fps) / d->fps;
    if (was == Drag::KeyMove && std::fabs(snapped - dragFrom_) > 1e-4f) MoveKeys(model, dragTrack_, dragFrom_, snapped);
    else if (was == Drag::CurveKey) {
      SequenceDef nd = *d;
      if ((size_t)dragTrack_ < nd.tracks.size() && (size_t)dragCh_ < nd.tracks[dragTrack_].curves.size()) {
        Curve& cv = nd.tracks[dragTrack_].curves[dragCh_];
        for (const CurveKey& k : cv.keys)
          if (std::fabs(k.t - dragFrom_) <= 0.5f / d->fps) {
            CurveKey moved = k;
            moved.t = std::clamp(snapped, 0.f, d->length);
            moved.v = dragValue_;
            cv.Remove(k.t, 1e-5f);
            cv.Remove(moved.t, 0.5f / d->fps);
            cv.keys.insert(std::upper_bound(cv.keys.begin(), cv.keys.end(), moved.t, [](float x, const CurveKey& a) { return x < a.t; }), moved);
            cv.AutoTangents();
            keyTime = moved.t;
            Write(model, nd, "Move key");
            break;
          }
      }
    } else if (was == Drag::Tangent) {
      const float dt = dragNow_ - dragFrom_;
      if (std::fabs(dt) > 1e-4f && (size_t)dragTrack_ < d->tracks.size()) {
        const float v0 = d->tracks[dragTrack_].curves[dragCh_].Eval(dragFrom_);
        SetTangent(model, dragTrack_, dragCh_, dragFrom_, (dragValue_ - v0) / dt);
      }
    } else if ((size_t)dragTrack_ < d->tracks.size() && (size_t)dragSection_ < d->tracks[dragTrack_].sections.size()) {
      SeqSection s = d->tracks[dragTrack_].sections[dragSection_];
      const float len = s.end - s.start, at = std::round(dragNow_ * d->fps) / d->fps;
      if (was == Drag::SectionMove) s.start = std::clamp(snapped, 0.f, d->length - len), s.end = s.start + len;
      else if (was == Drag::SectionStart) s.start = std::min(at, s.end);
      else if (was == Drag::SectionEnd) s.end = std::max(at, s.start);
      EditSection(model, dragTrack_, dragSection_, s);
    }
    return true;
  }
  if (!inside) return false;
  if (ev.type == T::Wheel) {
    const float len = Length();
    if (ev.ctrl && len > 0) {
      const float at = TimeAt(ev.x), cur = viewLen_ > 0 ? viewLen_ : len;
      viewLen_ = std::clamp(cur * std::pow(0.8f, ev.wheel), std::min(0.1f, len), len);
      viewStart_ = std::clamp(at - (ev.x - trX_) / std::max(trW_, 1.f) * viewLen_, 0.f, std::max(len - viewLen_, 0.f));
      if (viewLen_ >= len - 1e-4f) viewLen_ = 0, viewStart_ = 0;
    } else if (ev.shift && viewLen_ > 0) viewStart_ = std::clamp(viewStart_ - ev.wheel * viewLen_ * 0.1f, 0.f, std::max(len - viewLen_, 0.f));
    else scroll_ = std::max(0.f, scroll_ - ev.wheel * kRow * 2);
    return true;
  }
  if (ev.type == T::MouseUp) return true;
  if (ev.type != T::MouseDown) return false;
  const bool left = ev.button == 1, right = ev.button == 3;
  for (const Control& c : controls_)
    if (ev.x >= c.x && ev.y >= c.y && ev.x < c.x + c.w && ev.y < c.y + c.h) {
      if (left) Press(c.name, model, ui);
      return true;
    }
  if (!d || ev.y < py_ + barH_) return true;
  const float t = TimeAt(ev.x);
  if (ev.y < laneY_) { // the ruler
    if (left && ev.x >= trX_) drag_ = Drag::Scrub, SetTime(t);
    return true;
  }
  if (view == View::Curve) {
    if (ev.x < trX_ - 4) { // the channel list
      const int row = (int)((ev.y - laneY_) / kRow);
      if (track >= 0 && (size_t)track < d->tracks.size() && row >= 0 && (size_t)row < d->tracks[track].channels.size()) channel = row;
      return true;
    }
    // a bezier handle of the selected key
    if (sel == Sel::Key && channel >= 0 && left)
      for (const CurvePt& p : curvePts_)
        if (p.ch == channel && std::fabs(p.t - keyTime) <= 0.5f / d->fps) {
          const float hx = 36;
          for (float sgn : {-1.f, 1.f}) {
            const Curve& cv = d->tracks[track].curves[channel];
            float slope = 0;
            for (const CurveKey& k : cv.keys)
              if (std::fabs(k.t - keyTime) <= 0.5f / d->fps) slope = sgn > 0 ? k.outTan : k.inTan;
            const float ht = (TimeAt(p.x + hx) - TimeAt(p.x)) * sgn;
            const float hxp = XAt(p.t + ht), hyp = YAt(p.v + slope * ht);
            if (std::hypot(ev.x - hxp, ev.y - hyp) <= 6) {
              drag_ = Drag::Tangent, dragTrack_ = track, dragCh_ = channel, dragFrom_ = keyTime, dragNow_ = p.t + ht, dragValue_ = p.v + slope * ht;
              return true;
            }
          }
        }
    for (const CurvePt& p : curvePts_)
      if (std::hypot(ev.x - p.x, ev.y - p.y) <= 6) {
        channel = p.ch, keyTime = p.t, sel = Sel::Key;
        if (left) drag_ = Drag::CurveKey, dragTrack_ = track, dragCh_ = p.ch, dragFrom_ = p.t, dragNow_ = p.t, dragGrab_ = 0, dragValue_ = p.v;
        if (right) {
          EditorModel* m = &model;
          const int tr = track, ch = p.ch;
          const float kt = p.t;
          std::vector<UIContext::MenuItem> items;
          for (KeyInterp k : {KeyInterp::Auto, KeyInterp::Linear, KeyInterp::Constant, KeyInterp::Bezier})
            items.push_back({InterpValue(k), [this, m, tr, ch, kt, k] { SetInterp(*m, tr, ch, kt, k); }});
          items.push_back({"키 삭제", [this, m, tr, ch, kt] { RemoveKeys(*m, tr, kt, ch); }});
          ui.OpenMenu(ev.x, ev.y, std::move(items));
        }
        return true;
      }
    if (left) sel = track >= 0 ? Sel::Track : Sel::None;
    return true;
  }
  for (const Row& r : rows_) {
    if (ev.y < r.y || ev.y >= r.y + r.h) continue;
    if (ev.x < trX_ - 4) {
      track = r.track, sel = Sel::Track;
      if (right) {
        EditorModel* m = &model;
        const int i = r.track;
        ui.OpenGroupedMenu(ev.x, ev.y, {{"뮤트", [this, m, i] { SequenceDef nd = *Doc(); nd.tracks[i].mute = !nd.tracks[i].mute; Write(*m, nd, "Mute track"); }, true, d->tracks[i].mute},
                                 {"트랙 삭제", [this, m, i] { RemoveTrack(*m, i); }}}, {"뮤트", "트랙 삭제"});
      }
      return true;
    }
    const SeqTrack& tr = d->tracks[r.track];
    if (tr.Keyed()) {
      float hit = -1;
      for (const Curve& c : tr.curves)
        for (const CurveKey& k : c.keys)
          if (std::fabs(XAt(k.t) - ev.x) <= 6) hit = k.t;
      if (hit >= 0) {
        track = r.track, keyTime = hit, sel = Sel::Key;
        if (left) drag_ = Drag::KeyMove, dragTrack_ = r.track, dragFrom_ = hit, dragNow_ = t, dragGrab_ = t - hit;
        else if (right) OpenLaneMenu(model, ui, ev.x, ev.y, r.track, hit);
        return true;
      }
    } else
      for (auto it = boxes_.rbegin(); it != boxes_.rend(); ++it) {
        const Box& b = *it;
        if (b.track != r.track || ev.x < b.x0 - 6 || ev.x > b.x1 + 6) continue;
        track = b.track, section = b.section, sel = Sel::Section;
        if (left) {
          const bool point = b.x1 - b.x0 < 8;
          drag_ = point ? Drag::SectionMove : std::fabs(ev.x - b.x1) <= 5 ? Drag::SectionEnd : std::fabs(ev.x - b.x0) <= 5 ? Drag::SectionStart : Drag::SectionMove;
          dragTrack_ = b.track, dragSection_ = b.section, dragNow_ = t, dragGrab_ = t - d->tracks[b.track].sections[b.section].start;
        } else if (right) {
          EditorModel* m = &model;
          const int i = b.track, si = b.section;
          ui.OpenMenu(ev.x, ev.y, {{"섹션 삭제", [this, m, i, si] { RemoveSection(*m, i, si); }, true, false, "Delete"}});
        }
        return true;
      }
    track = r.track, sel = Sel::Track;
    if (right) OpenLaneMenu(model, ui, ev.x, ev.y, r.track, t);
    return true;
  }
  if (right && ev.x < trX_) OpenAddTrackMenu(model, ui, ev.x, ev.y);
  return true;
}

void SequencerEditor::HandleEvents(std::vector<InputEvent>& events, EditorModel& model, UIContext& ui, bool textFocused) {
  using T = InputEvent::Type;
  if (model.playing || !Shown() || ui.ModalOpen()) return;
  std::erase_if(events, [&](const InputEvent& ev) {
    const bool over = mouseX_ >= px_ && mouseY_ >= py_ && mouseX_ < px_ + pw_ && mouseY_ < py_ + ph_;
    if (ev.type == T::KeyDown) {
      if (textFocused || ev.ctrl || ev.alt || drag_ != Drag::None) return false;
      if (ev.key == Key::K && !path.empty()) { // K keys the selected object wherever the pointer is
        KeySelected(model);
        return true;
      }
      if (!over) return false;
      auto d = Doc();
      switch (ev.key) {
        case Key::Space: Press("play", model, ui); return true;
        case Key::F: viewStart_ = 0, viewLen_ = 0; return true; // fit: the whole length (F fits in every editor)
        case Key::Left: SetTime(time - 1.f / (d ? d->fps : 30.f)); return true;
        case Key::Right: SetTime(time + 1.f / (d ? d->fps : 30.f)); return true;
        case Key::Delete:
          if (sel == Sel::Key && track >= 0) RemoveKeys(model, track, keyTime, view == View::Curve ? channel : -1);
          else if (sel == Sel::Section && track >= 0) RemoveSection(model, track, section);
          else if (sel == Sel::Track && track >= 0) RemoveTrack(model, track);
          return true;
        default: return false;
      }
    }
    if (ev.type == T::KeyUp || ev.type == T::Text || ev.type == T::TextEditing) return false;
    return HandleMouse(ev, model, ui);
  });
}

// ---- drawing ----
void SequencerEditor::Draw(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  px_ = w.x, py_ = w.y, pw_ = w.w, ph_ = w.h;
  EditorModel* model = modelOf_ ? modelOf_() : nullptr;
  const float fs = t.FontSize("caption", 12);
  controls_.clear();
  b.Rect(w.x, w.y, w.w, w.h, t.C("win"));
  b.PushClip(w.x, w.y, w.w, w.h);
  // toolbar: one row, "»" for what does not fit
  b.Rect(w.x, w.y, w.w, barH_, t.C("sunk"));
  auto d = Doc();
  struct Item { std::string name, label, tip; float w; int kind; }; // 0 icon, 1 dropdown, 2 text
  const std::string seqLabel = d ? Stem(path) : std::string("시퀀스 없음");
  const std::string timeText = std::format("{:.2f} / {:.2f}", time, Length());
  std::vector<Item> items{{"seq", seqLabel, "시퀀스 열기·새로 만들기", ui.Measure(fs, seqLabel) + 30, 1},
                          {"step.back", "", "이전 프레임 (←)", 28, 0},
                          {"play", "", playing ? "정지 (Space)" : "재생 (Space)", 28, 0},
                          {"step.fwd", "", "다음 프레임 (→)", 28, 0},
                          {"time", timeText, "", ui.Measure(fs, "00.00 / 00.00") + 12, 2},
                          {"key", "", "키 추가 (K): 고른 오브젝트", 28, 0},
                          {"track.add", "+ 트랙", "트랙 추가", ui.Measure(fs, "+ 트랙") + 30, 1},
                          {"view.dope", "", "도프시트", 28, 0},
                          {"view.curve", "", "커브 편집기", 28, 0},
                          {"details", "상세", "상세 패널 보기·숨기기 (선택한 키·구간·트랙)", ui.Measure(fs, "상세") + 20, 3}};
  float total = 6;
  for (const Item& it : items) total += it.w + 4;
  const bool needMore = total > w.w - 6;
  const float limit = w.x + w.w - 6 - (needMore ? 32 : 0);
  overflow_.clear();
  float x = w.x + 6;
  const float y = w.y + 4, h = barH_ - 8;
  for (const Item& it : items) {
    if (!overflow_.empty() || x + it.w > limit) {
      if (it.kind != 2) overflow_.push_back(it.name);
      continue;
    }
    const bool on = (it.name == "details" && details_ && !details_->hidden) || (it.name == "play" && playing) || (it.name == "view.dope" && view == View::Dope) || (it.name == "view.curve" && view == View::Curve);
    const bool enabled = it.name == "seq" || d != nullptr;
    const Color fg = !enabled ? t.C("fg-faint") : on ? t.C("on-accent") : t.C("fg");
    if (it.kind != 2) {
      b.Rect(x, y, it.w, h, on ? t.C("focus") : hover_ == it.name ? t.C("raise-hover") : t.C("raise"), 4);
      controls_.push_back({it.name, it.tip, x, y, it.w, h});
    }
    const float cx = x + it.w * 0.5f, cy = y + h * 0.5f;
    if (it.kind == 1) {
      ui.Text(x + 9, y + (h - fs) * 0.5f - 1, fs, fg, ui.FitText(fs, it.label, it.w - 30));
      TriDown(b, x + it.w - 16, cy - 2, 8, 5, fg);
    } else if (it.kind == 3) ui.Text(x + 10, y + (h - fs) * 0.5f - 1, fs, fg, it.label);
    else if (it.kind == 2) ui.Text(x + 6, y + (h - fs) * 0.5f - 1, fs, t.C("fg-dim"), it.label);
    else if (it.name == "play") {
      if (playing) b.Rect(cx - 5, cy - 6, 3.5f, 12, fg), b.Rect(cx + 1.5f, cy - 6, 3.5f, 12, fg);
      else b.Triangle(cx - 4, cy - 6, 10, 12, fg);
    } else if (it.name == "step.back") b.Rect(cx - 6, cy - 6, 2, 12, fg), TriLeft(b, cx - 3, cy - 6, 9, 12, fg);
    else if (it.name == "step.fwd") b.Triangle(cx - 6, cy - 6, 9, 12, fg), b.Rect(cx + 4, cy - 6, 2, 12, fg);
    else if (it.name == "key") Diamond(b, cx, cy, 6.5f, enabled ? t.C("warn") : fg);
    else if (it.name == "view.dope") {
      for (int k = -1; k <= 1; ++k) Diamond(b, cx + k * 6.f, cy, 2.8f, fg);
    } else if (it.name == "view.curve") {
      float lx = cx - 8, ly = cy;
      for (int k = 1; k <= 8; ++k) {
        const float nx = cx - 8 + k * 2.f, ny = cy - std::sin(k * 0.8f) * 5.f;
        b.Line(lx, ly, nx, ny, 1.5f, fg);
        lx = nx, ly = ny;
      }
    }
    x += it.w + 4;
  }
  if (!overflow_.empty()) {
    const float mx = w.x + w.w - 6 - 28;
    b.Rect(mx, y, 28, h, hover_ == "more" ? t.C("raise-hover") : t.C("raise"), 4);
    ui.Text(mx + 9, y + (h - fs) * 0.5f - 1, fs, t.C("fg"), "»");
    controls_.push_back({"more", "더 보기", mx, y, 28, h});
  }
  listW_ = std::clamp(w.w * 0.24f, 110.f, 200.f);
  trX_ = w.x + listW_ + 8;
  trW_ = std::max(w.w - listW_ - 20, 10.f);
  laneY_ = w.y + barH_ + rulerH_;
  if (!d) {
    ui.Text(w.x + 12, w.y + barH_ + 14, fs, t.C("fg-dim"), ui.FitText(fs, "열린 시퀀스가 없습니다 · 컷신이나 카메라 연출은 시퀀스로 만듭니다", w.w - 24));
    { // the next step as a button (UI polish: empty states say what to do)
      const char* label = "새 시퀀스 만들기";
      const float bw = ui.Measure(fs, label) + 28, bh = 26, bx = w.x + 12, by = w.y + barH_ + 40;
      const bool hot = hover_ == "seq.new";
      b.Rect(bx, by, bw, bh, t.C("focus"), 4, hot ? 1.5f : 1.f, hot ? t.C("fg") : t.C("focus"));
      ui.Text(bx + 14, by + (bh - fs) * 0.5f - 1, fs, t.C("on-accent"), label);
      controls_.push_back({"seq.new", "", bx, by, bw, bh});
    }
    rows_.clear(), boxes_.clear(), curvePts_.clear();
  } else {
    // ruler
    const float len = d->length, vlen = viewLen_ > 0 ? viewLen_ : len;
    b.Rect(w.x, w.y + barH_, w.w, rulerH_, t.C("win"));
    float step = 0.05f;
    while (vlen / step > trW_ / 64.f) step *= step < 0.2f ? 2.f : 2.5f;
    b.PushClip(trX_ - 4, w.y + barH_, trW_ + 12, rulerH_);
    for (float tt = std::ceil(viewStart_ / step) * step; tt <= viewStart_ + vlen + 1e-4f; tt += step) {
      b.Rect(XAt(tt), w.y + barH_ + rulerH_ - 7, 1, 7, t.C("line-strong"));
      ui.Text(XAt(tt) + 3, w.y + barH_ + 3, fs - 1, t.C("fg-faint"), std::format("{:.3g}", tt));
    }
    b.PopClip();
    if (view == View::Dope) DrawDope(ui, model);
    else DrawCurve(ui);
    // playhead
    const float phx = XAt(time);
    if (phx >= trX_ - 1 && phx <= trX_ + trW_ + 1) {
      b.Rect(phx - 0.75f, w.y + barH_ + 2, 1.5f, w.h - barH_ - 2, t.C("err"));
      const float q[4][2] = {{phx - 6, w.y + barH_ + 2}, {phx + 6, w.y + barH_ + 2}, {phx, w.y + barH_ + 12}, {phx, w.y + barH_ + 12}};
      b.Quad(q, t.C("err"));
    }
  }
  if (statusTime_ > 0 && !status.empty()) {
    const float sw = ui.Measure(fs, status) + 16;
    b.Rect(w.x + w.w - sw - 8, w.y + w.h - 30, sw, 22, Alpha(t.C("raise"), 0.95f), 4);
    ui.Text(w.x + w.w - sw, w.y + w.h - 30 + (22 - fs) * 0.5f - 1, fs, t.C("fg"), status);
  }
  if (!hover_.empty() && hoverTime_ >= 0.5f)
    for (const Control& c : controls_)
      if (c.name == hover_ && !c.tip.empty()) {
        const float tw = ui.Measure(fs, c.tip) + 16, tx = std::min(c.x, w.x + w.w - tw - 2);
        b.Rect(tx, c.y + c.h + 4, tw, fs + 12, t.C("raise"), 4, 1, t.C("line-strong"));
        ui.Text(tx + 8, c.y + c.h + 9, fs, t.C("fg"), c.tip);
      }
  b.PopClip();
}

void SequencerEditor::DrawDope(UIContext& ui, EditorModel* model) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("caption", 12);
  auto d = Doc();
  rows_.clear();
  boxes_.clear();
  curvePts_.clear();
  b.PushClip(px_, laneY_, pw_, ph_ - (laneY_ - py_));
  float y = laneY_ - scroll_;
  for (size_t i = 0; i < d->tracks.size(); ++i) {
    const SeqTrack& tr = d->tracks[i];
    rows_.push_back({(int)i, y, kRow});
    const bool selected = track == (int)i && sel != Sel::None;
    if (i % 2 == 0) b.Rect(trX_, y, trW_, kRow - 1, Alpha(t.C("sunk"), 0.5f));
    if (selected) b.Rect(px_, y, listW_ + 4, kRow, t.C("selection"));
    const std::string label = model ? TrackLabel(*model, (int)i) : tr.object;
    ui.Text(px_ + 10, y + (kRow - fs) * 0.5f - 1, fs, tr.mute ? t.C("fg-faint") : t.C("fg"), ui.FitText(fs, label, listW_ - 14));
    b.Rect(px_, y + kRow - 1, pw_, 1, Alpha(t.C("line"), 0.6f));
    const float cy = y + kRow * 0.5f;
    const Color col = tr.kind == SeqTrack::Kind::Camera ? t.C("axis-z") : tr.kind == SeqTrack::Kind::Event ? t.C("focus") : tr.kind == SeqTrack::Kind::Audio ? t.C("axis-y")
                      : tr.kind == SeqTrack::Kind::Effect ? t.C("axis-x") : t.C("prefab");
    if (tr.Keyed()) {
      std::vector<float> times;
      for (const Curve& c : tr.curves)
        for (const CurveKey& k : c.keys)
          if (std::none_of(times.begin(), times.end(), [&](float x) { return std::fabs(x - k.t) < 1e-4f; })) times.push_back(k.t);
      for (float kt : times) {
        float kx = XAt(kt);
        if (drag_ == Drag::KeyMove && dragTrack_ == (int)i && std::fabs(kt - dragFrom_) < 1e-4f) kx = XAt(std::clamp(dragNow_ - dragGrab_, 0.f, d->length));
        if (kx < trX_ - 6 || kx > trX_ + trW_ + 6) continue;
        const bool ks = sel == Sel::Key && track == (int)i && std::fabs(kt - keyTime) < 1e-4f;
        if (ks) Diamond(b, kx, cy, 8, t.C("fg"));
        Diamond(b, kx, cy, 6, tr.mute ? t.C("fg-faint") : t.C("warn"));
      }
    } else {
      for (size_t s = 0; s < tr.sections.size(); ++s) {
        SeqSection sec = tr.sections[s];
        if (dragTrack_ == (int)i && dragSection_ == (int)s && drag_ != Drag::None) {
          const float len = sec.end - sec.start;
          if (drag_ == Drag::SectionMove) sec.start = std::clamp(dragNow_ - dragGrab_, 0.f, d->length - len), sec.end = sec.start + len;
          if (drag_ == Drag::SectionStart) sec.start = std::min(dragNow_, sec.end);
          if (drag_ == Drag::SectionEnd) sec.end = std::max(dragNow_, sec.start);
        }
        const float x0 = XAt(sec.start), x1 = XAt(sec.end);
        const bool ss = sel == Sel::Section && track == (int)i && section == (int)s;
        const bool byTarget = tr.kind == SeqTrack::Kind::Camera || tr.kind == SeqTrack::Kind::Path;
        std::string lbl = tr.kind == SeqTrack::Kind::Event ? sec.name : byTarget ? sec.target : Stem(sec.asset);
        if (byTarget && model)
          if (const SceneObject* o = model->scene.Find(sec.target)) lbl = o->name;
        if (tr.kind == SeqTrack::Kind::Event || x1 - x0 < 6) {
          if (ss) Diamond(b, x0, cy, 8.5f, t.C("fg"));
          Diamond(b, x0, cy, 6.5f, col);
          ui.Text(x0 + 10, y + (kRow - fs) * 0.5f - 1, fs, t.C("fg-dim"), lbl);
        } else {
          Color secText;
          const Color secFill = ReadableFill(Alpha(col, ss ? 0.85f : 0.5f), t.C("sunk"), t.C("fg"), t.C("fg"), t.C("ground"), &secText);
          b.Rect(x0, y + 3, std::max(x1 - x0, 3.f), kRow - 7, secFill, 3, ss ? 2.f : 1.f, ss ? t.C("fg") : Alpha(col, 0.9f));
          if (tr.kind == SeqTrack::Kind::Camera && sec.blend > 0 && s > 0) { // the blend in, as a ramp
            const float bx = XAt(sec.start + sec.blend);
            b.Line(x0, y + kRow - 5, bx, y + 4, 1.5f, t.C("fg"));
          }
          b.PushClip(x0, y, std::max(x1 - x0, 1.f), kRow);
          ui.Text(x0 + 5, y + (kRow - 1 - fs) * 0.5f - 1, fs, secText, lbl);
          b.PopClip();
        }
        boxes_.push_back({(int)i, (int)s, x0, x1, y, kRow});
      }
    }
    y += kRow;
  }
  if (d->tracks.empty())
    ui.Text(px_ + 10, laneY_ + 8, fs, t.C("fg-faint"), ui.FitText(fs, "오브젝트를 고르고 K, 또는 + 트랙", listW_ + trW_));
  b.PopClip();
}

void SequencerEditor::DrawCurve(UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("caption", 12);
  auto d = Doc();
  rows_.clear();
  boxes_.clear();
  curvePts_.clear();
  if (track < 0 || (size_t)track >= d->tracks.size() || !d->tracks[track].Keyed()) {
    ui.Text(px_ + 10, laneY_ + 8, fs, t.C("fg-faint"), ui.FitText(fs, "곡선을 볼 Transform·필드 트랙을 도프시트에서 고르세요", pw_ - 20));
    return;
  }
  const SeqTrack& tr = d->tracks[track];
  const Color cols[3] = {t.C("axis-x"), t.C("axis-y"), t.C("axis-z")};
  // channel list (only channels with keys)
  float y = laneY_;
  curveLo_ = 1e30f, curveHi_ = -1e30f;
  for (size_t c = 0; c < tr.channels.size(); ++c) {
    const Curve& cv = tr.curves[c];
    const bool sel0 = (int)c == channel;
    if (sel0) b.Rect(px_, y, listW_ + 4, kRow, t.C("selection"));
    b.Rect(px_ + 10, y + kRow * 0.5f - 4, 8, 8, cols[c % 3], 2);
    ui.Text(px_ + 24, y + (kRow - fs) * 0.5f - 1, fs, cv.Empty() ? t.C("fg-faint") : t.C("fg"), tr.channels[c]);
    y += kRow;
    for (const CurveKey& k : cv.keys) curveLo_ = std::min(curveLo_, k.v), curveHi_ = std::max(curveHi_, k.v);
  }
  if (curveLo_ > curveHi_) curveLo_ = 0, curveHi_ = 1;
  const float pad = std::max((curveHi_ - curveLo_) * 0.15f, 0.5f);
  curveLo_ -= pad, curveHi_ += pad;
  curveY0_ = laneY_ + 6, curveY1_ = py_ + ph_ - 8;
  b.PushClip(trX_ - 2, laneY_, trW_ + 6, ph_ - (laneY_ - py_));
  for (int g = 0; g <= 4; ++g) { // value grid
    const float v = curveLo_ + (curveHi_ - curveLo_) * g / 4.f, gy = YAt(v);
    b.Rect(trX_, gy, trW_, 1, Alpha(t.C("line"), 0.5f));
    ui.Text(trX_ + 2, gy - fs - 1, fs - 1, t.C("fg-faint"), std::format("{:.3g}", v));
  }
  for (size_t c = 0; c < tr.curves.size(); ++c) {
    const Curve& cv = tr.curves[c];
    if (cv.Empty()) continue;
    const Color col = (int)c == channel || channel < 0 ? cols[c % 3] : Alpha(cols[c % 3], 0.45f);
    float lx = trX_, ly = YAt(cv.Eval(TimeAt(trX_)));
    for (float sx = trX_ + 3; sx <= trX_ + trW_; sx += 3) {
      const float sy = YAt(cv.Eval(TimeAt(sx)));
      b.Line(lx, ly, sx, sy, (int)c == channel ? 2.f : 1.3f, col);
      lx = sx, ly = sy;
    }
    for (const CurveKey& k : cv.keys) {
      float kt = k.t, kv = k.v;
      if (drag_ == Drag::CurveKey && dragCh_ == (int)c && std::fabs(k.t - dragFrom_) < 1e-4f) kt = dragNow_, kv = dragValue_;
      const float kx = XAt(kt), ky = YAt(kv);
      curvePts_.push_back({(int)c, k.t, k.v, kx, ky});
      const bool ks = sel == Sel::Key && (int)c == channel && std::fabs(k.t - keyTime) < 1e-4f;
      b.Rect(kx - 4, ky - 4, 8, 8, ks ? t.C("fg") : col, 1.5f);
      if (ks) { // tangent handles (dragging one makes the key bezier)
        for (float sgn : {-1.f, 1.f}) {
          const float slope = sgn > 0 ? k.outTan : k.inTan, ht = (TimeAt(kx + 36) - TimeAt(kx)) * sgn;
          const float hx = XAt(k.t + ht), hy = YAt(k.v + slope * ht);
          b.Line(kx, ky, hx, hy, 1.2f, t.C("fg-dim"));
          b.Rect(hx - 3.5f, hy - 3.5f, 7, 7, t.C("fg-dim"), 3.5f);
        }
        ui.Text(kx + 8, ky + 6, fs - 1, t.C("fg-dim"), InterpValue(k.interp));
      }
    }
  }
  b.PopClip();
}

// ---- Details ----
void SequencerEditor::BuildDetails(EditorModel& model, UIContext& ui) {
  if (!details_ || details_->hidden) return;
  if (Widget* f = ui.Focused(); f && f->id.rfind("seq.d.", 0) == 0) return;
  const std::string key = std::format("{}|{}|{}|{}|{}|{}|{}|{}", (int)sel, track, section, channel, keyTime, path, AnimAssets::Instance().Revision(), (int)view);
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
    auto& f = details_->Add(MakeField("seq.d." + id, label, value));
    f.tooltip = tip;
    f.onCommit = [commit](Widget& w) { commit(w.text2); };
  };
  auto choice = [&](const std::string& id, const std::string& label, std::vector<std::string> options, const std::string& value, const std::string& tip,
                    std::function<void(const std::string&)> commit) {
    if (options.empty()) options.push_back(value);
    auto& c = details_->Add(MakeCombo("seq.d." + id, label, std::move(options), value));
    c.tooltip = tip;
    c.onChange = [commit](Widget& w) { commit(w.text2); };
  };
  auto button = [&](const std::string& label, std::function<void()> run) {
    auto& b = details_->Add(MakeButton("seq.d.b" + std::to_string(details_->children.size()), label));
    b.onClick = [run](Widget&) { run(); };
  };
  auto secs = [](float v) { return std::format("{:.3g}", v); };
  auto d = Doc();
  if (!d) {
    title("Sequence", "시퀀스");
    note("열린 시퀀스가 없습니다");
    return;
  }
  const bool trackOk = track >= 0 && (size_t)track < d->tracks.size();
  if (sel == Sel::Key && trackOk && d->tracks[track].Keyed()) {
    const SeqTrack& tr = d->tracks[track];
    const int i = track;
    const float kt = keyTime;
    title("Key", "키");
    note(TrackLabel(model, i));
    field("time", "Time", secs(kt), "시간 (초)", [this, m, i, kt](const std::string& v) { MoveKeys(*m, i, kt, Num(v, kt), view == View::Curve ? channel : -1); });
    KeyInterp interp = KeyInterp::Auto;
    for (const Curve& c : tr.curves)
      for (const CurveKey& k : c.keys)
        if (std::fabs(k.t - kt) < 1e-4f) interp = k.interp;
    if (view == View::Curve && channel >= 0 && (size_t)channel < tr.curves.size()) {
      const int ch = channel;
      field("value", "Value", secs(tr.curves[ch].Eval(kt)), "값", [this, m, i, ch, kt](const std::string& v) { SetKey(*m, i, ch, kt, Num(v, 0)); });
    }
    choice("interp", "Interp", {"자동", "선형", "상수", "베지어"}, InterpValue(interp), "보간: 이 키부터 다음 키까지", [this, m, i, kt](const std::string& v) {
      for (KeyInterp k : {KeyInterp::Auto, KeyInterp::Linear, KeyInterp::Constant, KeyInterp::Bezier})
        if (v == InterpValue(k)) SetInterp(*m, i, view == View::Curve ? channel : -1, kt, k);
    });
    button("키 삭제", [this, m, i, kt] { RemoveKeys(*m, i, kt, view == View::Curve ? channel : -1); });
    return;
  }
  if (sel == Sel::Section && trackOk && section >= 0 && (size_t)section < d->tracks[track].sections.size()) {
    const SeqTrack& tr = d->tracks[track];
    const SeqSection s = tr.sections[section];
    const int i = track, si = section;
    title(KindTerm(tr.kind), "섹션");
    note(TrackLabel(model, i));
    auto set = [this, m, i, si, s](std::function<void(SeqSection&, const std::string&)> f) {
      return [this, m, i, si, s, f](const std::string& v) {
        SeqSection x = s;
        f(x, v);
        EditSection(*m, i, si, x);
      };
    };
    field("start", "Start", secs(s.start), "시작 (초)", set([](SeqSection& x, const std::string& v) { const float len = x.end - x.start; x.start = Num(v, x.start); x.end = x.start + len; }));
    if (tr.kind != SeqTrack::Kind::Event)
      field("end", "End", secs(s.end), "끝 (초)", set([](SeqSection& x, const std::string& v) { x.end = Num(v, x.end); }));
    using K = SeqTrack::Kind;
    if (tr.kind == K::Event)
      field("name", "Name", s.name, "이름: 부를 C# 메서드 / 그래프 이벤트", set([](SeqSection& x, const std::string& v) { x.name = v; }));
    else if (tr.kind == K::Camera) {
      std::vector<std::string> cams = Objects(model.scene, "Camera");
      choice("target", "Target", cams, s.target, "카메라", set([](SeqSection& x, const std::string& v) { x.target = v; }));
      field("blend", "Blend", secs(s.blend), "블렌드 (초): 앞 컷에서 부드럽게", set([](SeqSection& x, const std::string& v) { x.blend = std::max(Num(v, x.blend), 0.f); }));
    } else if (tr.kind == K::Path) { // 6-5c
      std::vector<std::string> splines = Objects(model.scene, "Spline");
      choice("target", "Spline", splines, s.target, "따라갈 스플라인", set([](SeqSection& x, const std::string& v) { x.target = v; }));
    } else {
      std::vector<std::string> assets;
      if (tr.kind == K::Audio) assets = AssetsWith(model, {".wav", ".ogg", ".mp3", ".flac"});
      else if (tr.kind == K::Effect) assets = AssetsWith(model, {".vfx"});
      else if (tr.kind == K::Sub) {
        for (const std::string& p : Sequences())
          if (p != path) assets.push_back(p);
      } else if (tr.kind == K::Anim) {
        if (SceneObject* o = model.scene.Find(tr.object))
          if (Component* mr = o->Find("MeshRenderer"))
            if (auto data = SkinnedModel(model.assets, static_cast<const MeshRenderer*>(mr->data)->mesh))
              for (const AnimClip& c : data->clips) assets.push_back(c.name);
        for (const std::string& p : AnimAssets::Instance().List(".montage")) assets.push_back(p);
      }
      if (!s.asset.empty() && std::find(assets.begin(), assets.end(), s.asset) == assets.end()) assets.push_back(s.asset);
      choice("asset", "Asset", assets, s.asset, "에셋", set([](SeqSection& x, const std::string& v) { x.asset = v; }));
      if (tr.kind == K::Sub || tr.kind == K::Anim)
        field("offset", "Offset", secs(s.offset), "시작 위치 (초): 에셋의 이 시간부터", set([](SeqSection& x, const std::string& v) { x.offset = Num(v, x.offset); }));
    }
    button("섹션 삭제", [this, m, i, si] { RemoveSection(*m, i, si); });
    return;
  }
  if (sel == Sel::Track && trackOk) {
    const int i = track;
    const SeqTrack& tr = d->tracks[i];
    title(KindTerm(tr.kind), "트랙");
    field("name", "Name", tr.name.empty() ? TrackLabel(model, i) : tr.name, "이름", [this, m, i](const std::string& v) {
      SequenceDef nd = *Doc();
      nd.tracks[i].name = v;
      Write(*m, nd, "Rename track");
    });
    auto& mu = details_->Add(MakeToggle("seq.d.mute", "Mute", tr.mute));
    mu.tooltip = "뮤트: 이 트랙을 잠시 끔";
    mu.onChange = [this, m, i](Widget&) {
      SequenceDef nd = *Doc();
      nd.tracks[i].mute = !nd.tracks[i].mute;
      Write(*m, nd, "Mute track");
    };
    if (!tr.Keyed()) note("레인을 오른쪽 클릭해 섹션을 추가합니다");
    button("트랙 삭제", [this, m, i] { RemoveTrack(*m, i); });
    return;
  }
  title(Stem(path), "시퀀스");
  note("Sequence");
  field("length", "Length", secs(d->length), "길이 (초)", [this, m](const std::string& v) {
    SequenceDef nd = *Doc();
    nd.length = std::max(Num(v, nd.length), 0.1f);
    Write(*m, nd, "Sequence length");
  });
  field("fps", "FPS", secs(d->fps), "초당 프레임: 키가 맞춰지는 간격", [this, m](const std::string& v) {
    SequenceDef nd = *Doc();
    nd.fps = std::clamp(Num(v, nd.fps), 1.f, 240.f);
    Write(*m, nd, "Sequence frame rate");
  });
  note(std::format("트랙 {}개 · 오브젝트를 고르고 K로 키", d->tracks.size()));
}
}

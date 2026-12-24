#include "Runtime/VfxEditor.h"
#include "VFX/VfxGraph.h"
#include "VFX/VfxGraphDoc.h"
#include "Anim/AnimAssets.h"
#include "Assets/AssetDatabase.h"
#include "Core/Command.h"
#include "RHI/RHI.h"
#include "Render2D/Batch2D.h"
#include "Render3D/MeshGen.h"
#include "Runtime/EditorModel.h"
#include "UI/Dock.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include "VFX/VfxRender.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>

namespace bdg {
namespace {
using vfx::Kind;
using vfx::Stage;
constexpr float kRow = 24, kBar = 32;
const char* kStageTitle[] = {"Emitter Update", "Particle Spawn", "Particle Update", "Render"};
const float kSpeeds[] = {0.25f, 0.5f, 1.f, 2.f};

Color Alpha(Color c, float a) { return {c.r, c.g, c.b, a}; }
std::string Stem(const std::string& p) {
  const size_t slash = p.find_last_of("/\\");
  std::string s = slash == std::string::npos ? p : p.substr(slash + 1);
  const size_t dot = s.find_last_of('.');
  return dot == std::string::npos ? s : s.substr(0, dot);
}
std::string Num(float v) {
  std::string s = std::format("{:.3f}", v);
  while (s.back() == '0') s.pop_back();
  if (s.back() == '.') s.pop_back();
  return s;
}
float ToF(const std::string& s, float def) {
  char* end = nullptr;
  const float v = std::strtof(s.c_str(), &end);
  return end != s.c_str() && std::isfinite(v) ? v : def;
}
std::vector<float> Numbers(const std::string& s) {
  std::vector<float> out;
  const char* p = s.c_str();
  while (*p) {
    char* end = nullptr;
    const float v = std::strtof(p, &end);
    if (end == p) { ++p; continue; }
    if (std::isfinite(v)) out.push_back(v);
    p = end;
  }
  return out;
}
std::string RangeText(const vfx::Range& r) { return r.lo == r.hi ? Num(r.lo) : Num(r.lo) + ", " + Num(r.hi); }
vfx::Range ParseRange(const std::string& s, vfx::Range def) {
  const std::vector<float> n = Numbers(s);
  if (n.empty()) return def;
  vfx::Range r{n[0], n.size() > 1 ? n[1] : n[0]};
  if (r.lo > r.hi) std::swap(r.lo, r.hi);
  return r;
}
std::string Summary(const vfx::Module& m) {
  switch (m.kind) {
    case Kind::SpawnRate: return RangeText(m.value) + "/s";
    case Kind::SpawnBurst: return std::format("{}개{}", m.count, m.time > 0 ? " @" + Num(m.time) + "s" : "");
    case Kind::Lifetime: return RangeText(m.value) + " s";
    case Kind::Size: return RangeText(m.value) + " m";
    case Kind::Drag: return RangeText(m.value);
    case Kind::PositionSphere: return "r " + RangeText(m.value);
    case Kind::VelocityCone: return RangeText(m.speed) + " m/s";
    case Kind::Sprite: return m.blend == vfx::Blend::Additive ? "additive" : "alpha";
    case Kind::CurlNoise: return RangeText(m.value) + " m/s²";
    case Kind::Mesh: return m.shape == vfx::MeshShape::Cube ? "cube" : m.shape == vfx::MeshShape::Sphere ? "sphere" : "cone";
    case Kind::Ribbon: return Num(m.length) + " s";
    case Kind::Light: return Num(m.radius) + " m";
    case Kind::Custom: return m.program ? std::format("노드 {}개", m.program->body.steps.size()) : "오류: 건너뜀";
    default: return "";
  }
}
void Play(Batch2D& b, float cx, float cy, Color c, bool playing) {
  if (playing) b.Rect(cx - 5, cy - 6, 3.5f, 12, c), b.Rect(cx + 1.5f, cy - 6, 3.5f, 12, c);
  else b.Triangle(cx - 4, cy - 6, 10, 12, c);
}
bool In(float x, float y, float rx, float ry, float rw, float rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
} // namespace

// ---- document ----
std::shared_ptr<const vfx::EffectDef> VfxEditor::Doc() const {
  if (path.empty()) return nullptr;
  AnimAssets& store = AnimAssets::Instance();
  if (doc_ && docPath_ == path && docRev_ == store.Revision()) return doc_;
  std::string text, err;
  docPath_ = path;
  docRev_ = store.Revision();
  doc_ = nullptr;
  if (!store.Read(path, text)) return nullptr;
  auto d = std::make_shared<vfx::EffectDef>();
  if (!vfx::ParseEffect(text, *d, nullptr, &err) && d->raw.empty()) return nullptr; // a new effect has no emitter yet
  if (d->name.empty()) d->name = Stem(path);
  doc_ = d;
  return doc_;
}

std::vector<std::string> VfxEditor::Effects() const { return AnimAssets::Instance().List(".vfx"); }

const vfx::Module* VfxEditor::Selected() const {
  auto d = Doc();
  if (!d || emitter < 0 || emitter >= (int)d->emitters.size()) return nullptr;
  const auto& ms = d->emitters[emitter].modules;
  return module >= 0 && module < (int)ms.size() ? &ms[module] : nullptr;
}

bool VfxEditor::WriteDoc(EditorModel& model, const vfx::EffectDef& d, const std::string& label) {
  RegisterAnimAssetCommand();
  const std::string text = vfx::SaveEffect(d);
  Command c;
  c.name = "animasset";
  c.args = AnimAssetCommandArgs(path, &text, label);
  std::string err;
  if (!model.bus.Execute(c, &err)) {
    status = "실패: " + err;
    return false;
  }
  status.clear();
  return true;
}

bool VfxEditor::Change(EditorModel& model, const std::function<void(vfx::EffectDef&)>& f, const std::string& label) {
  auto d = Doc();
  if (!d) return false;
  vfx::EffectDef copy = *d;
  f(copy);
  vfx::ApplyDerived(copy);
  return WriteDoc(model, copy, label);
}

bool VfxEditor::Open(EditorModel& model, const std::string& vfxPath) {
  AnimAssets& store = AnimAssets::Instance();
  if (model.assets && store.Root() != model.assets->Root()) store.SetRoot(model.assets->Root());
  if (!store.Exists(vfxPath)) return false;
  path = vfxPath;
  emitter = 0;
  module = -1;
  scroll_ = 0;
  detailsKey_.clear();
  Restart();
  return Doc() != nullptr;
}

std::string VfxEditor::NewEffect(EditorModel& model, const std::string& name) {
  RegisterAnimAssetCommand();
  AnimAssets& store = AnimAssets::Instance();
  if (!model.assets) return {};
  if (store.Root() != model.assets->Root()) store.SetRoot(model.assets->Root());
  const std::string base = name.empty() ? "NewEffect" : name;
  std::string p = "Effects/" + base + ".vfx";
  for (int n = 2; store.Exists(p); ++n) p = std::format("Effects/{}{}.vfx", base, n);
  vfx::EffectDef d;
  d.name = Stem(p);
  path = p;
  emitter = 0;
  module = -1;
  if (!WriteDoc(model, d, "New effect")) return {};
  detailsKey_.clear();
  Restart();
  return p;
}

bool VfxEditor::AddEmitter(EditorModel& model, const std::string& name) {
  auto d = Doc();
  if (!d) return false;
  const bool ok = Change(model, [&](vfx::EffectDef& e) {
    vfx::EmitterDef em;
    em.name = name.empty() ? std::format("Emitter{}", e.emitters.size() + 1) : name;
    em.max = 200;
    // a new emitter is visible at once: rate, lifetime, a cone, size, colour, sprite
    for (Kind k : {Kind::SpawnRate, Kind::Lifetime, Kind::VelocityCone, Kind::Size, Kind::Color, Kind::Sprite})
      em.modules.push_back(vfx::DefaultModule(k));
    e.emitters.push_back(std::move(em));
  }, "Add emitter");
  if (ok) emitter = (int)Doc()->emitters.size() - 1, module = -1;
  return ok;
}

bool VfxEditor::RemoveEmitter(EditorModel& model, int e) {
  auto d = Doc();
  if (!d || e < 0 || e >= (int)d->emitters.size()) return false;
  const bool ok = Change(model, [&](vfx::EffectDef& x) { x.emitters.erase(x.emitters.begin() + e); }, "Remove emitter");
  if (ok) emitter = std::max(0, e - 1), module = -1;
  return ok;
}

bool VfxEditor::AddModule(EditorModel& model, int e, Kind k) {
  auto d = Doc();
  if (!d || e < 0 || e >= (int)d->emitters.size()) return false;
  int at = -1;
  const bool ok = Change(model, [&](vfx::EffectDef& x) {
    auto& ms = x.emitters[e].modules;
    // after the last module of its stage (or before the first later stage)
    const Stage st = vfx::StageOf(k);
    size_t pos = 0;
    for (size_t i = 0; i < ms.size(); ++i)
      if ((int)ms[i].stage <= (int)st) pos = i + 1;
    ms.insert(ms.begin() + (ptrdiff_t)pos, vfx::DefaultModule(k));
    at = (int)pos;
  }, std::format("Add {}", vfx::KindName(k)));
  if (ok) emitter = e, module = at;
  return ok;
}

bool VfxEditor::RemoveModule(EditorModel& model, int e, int m) {
  auto d = Doc();
  if (!d || e < 0 || e >= (int)d->emitters.size() || m < 0 || m >= (int)d->emitters[e].modules.size()) return false;
  const bool ok = Change(model, [&](vfx::EffectDef& x) { x.emitters[e].modules.erase(x.emitters[e].modules.begin() + m); }, "Remove module");
  if (ok) module = -1;
  return ok;
}

bool VfxEditor::ToggleModule(EditorModel& model, int e, int m) {
  return EditModule(model, e, m, [](vfx::Module& x) { x.enabled = !x.enabled; }, "Toggle module");
}

bool VfxEditor::MoveModule(EditorModel& model, int e, int from, int to) {
  auto d = Doc();
  if (!d || e < 0 || e >= (int)d->emitters.size()) return false;
  const auto& ms = d->emitters[e].modules;
  if (from < 0 || to < 0 || from >= (int)ms.size() || to >= (int)ms.size() || from == to || ms[from].stage != ms[to].stage) return false;
  const bool ok = Change(model, [&](vfx::EffectDef& x) {
    auto& v = x.emitters[e].modules;
    vfx::Module m = v[from];
    v.erase(v.begin() + from);
    v.insert(v.begin() + to, std::move(m));
  }, "Move module");
  if (ok) emitter = e, module = to;
  return ok;
}

bool VfxEditor::EditModule(EditorModel& model, int e, int m, const std::function<void(vfx::Module&)>& change, const std::string& label) {
  auto d = Doc();
  if (!d || e < 0 || e >= (int)d->emitters.size() || m < 0 || m >= (int)d->emitters[e].modules.size()) return false;
  return Change(model, [&](vfx::EffectDef& x) {
    vfx::Module& mm = x.emitters[e].modules[m];
    change(mm);
    mm.raw.clear();
  }, label);
}

bool VfxEditor::EditEmitter(EditorModel& model, int e, const std::function<void(vfx::EmitterDef&)>& change, const std::string& label) {
  auto d = Doc();
  if (!d || e < 0 || e >= (int)d->emitters.size()) return false;
  return Change(model, [&](vfx::EffectDef& x) {
    change(x.emitters[e]);
    x.emitters[e].raw.clear();
  }, label);
}

// ---- preview ----
void VfxEditor::Restart() {
  preview_.Reset();
  instance_ = 0;
  played_ = nullptr;
  restartIn_ = 0;
}

void VfxEditor::Advance(float seconds) {
  Sync();
  for (float t = 0; t < seconds; t += VfxWorld::kStep) preview_.Step(VfxWorld::kStep);
}

void VfxEditor::Sync() {
  std::shared_ptr<const vfx::EffectDef> d = Doc();
  if (!d || d->emitters.empty()) {
    if (preview_.Instances()) Restart();
    return;
  }
  if (!preview_.Active()) preview_.Reset();
  if (instance_ && preview_.Playing(instance_)) {
    std::shared_ptr<const vfx::EffectDef> use = d;
    if (drag_ == Drag::CurveKey || drag_ == Drag::GradientKey) { // live while a key is dragged; written on release
      auto copy = std::make_shared<vfx::EffectDef>(*d);
      if (emitter < (int)copy->emitters.size() && module >= 0 && module < (int)copy->emitters[emitter].modules.size()) {
        vfx::Module& m = copy->emitters[emitter].modules[module];
        if (drag_ == Drag::CurveKey) m.curve = curveWork_;
        else m.gradient = gradientWork_;
      }
      use = copy;
    } else if (use.get() == played_) {
      return;
    }
    if (preview_.Retune(instance_, use)) {
      played_ = use.get();
      return;
    }
    Restart();
  }
  if (instance_ && !preview_.Playing(instance_)) instance_ = 0;
  if (!instance_ && restartIn_ <= 0) {
    instance_ = preview_.Play(d, {0, 1, 0}, {1, 0, 0, 0}, 1234);
    played_ = d.get();
  }
}

void VfxEditor::Tick(EditorModel& model, Widget& dock, UIContext& ui, double dt) {
  if (!panel_ || !dock.dock) return;
  DockState& d = *dock.dock;
  d.titles["vfx"] = "VFX";
  d.menuOnly.insert("vfx");
  RegisterAnimAssetCommand();
  AnimAssets& store = AnimAssets::Instance();
  if (model.assets && store.Root() != model.assets->Root()) {
    store.SetRoot(model.assets->Root());
    path.clear();
    doc_ = nullptr;
    Restart();
  }
  // picking a .vfx in Project opens it here
  const std::string sel = model.ProjectSelected();
  if (sel != projectSeen_) {
    projectSeen_ = sel;
    if (sel.ends_with(".vfx") && sel != path && Open(model, sel) && openTab) openTab();
  }
  if (!path.empty() && !store.Exists(path)) path.clear(), Restart(); // undone "new effect" or a deleted file
  // before Shown(): in a narrow tab the details can leave the view no width at all, which would hide them never
  if (details_ && panel_ && !panel_->hidden && panel_->w > 10) details_->hidden = (panel_->w < 620) != detailsToggle_;
  if (!Shown()) return;
  if (auto doc = Doc()) {
    emitter = std::clamp(emitter, 0, std::max(0, (int)doc->emitters.size() - 1));
    if (doc->emitters.empty() || module >= (int)doc->emitters[emitter].modules.size()) module = -1;
  }
  Sync();
  if (!model.playing) Step(dt);
  if (!hover_.empty()) hoverTime_ += (float)dt;
  BuildDetails(model, ui);
}

void VfxEditor::Step(double dt) {
  if (!playing) return;
  const float step = (float)std::clamp(dt, 0.0, 0.05) * speed;
  const auto t0 = std::chrono::steady_clock::now();
  preview_.Tick(step);
  simMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  if (instance_ && !preview_.Playing(instance_)) instance_ = 0, restartIn_ = 0.6f; // a one-shot plays again after a pause
  restartIn_ = std::max(0.f, restartIn_ - step);
}

TextureHandle VfxEditor::PreviewFor(EditorModel& model, RHI& rhi, const std::string& vfxPath, int32_t w, int32_t h, float yaw, float pitch, float zoom,
                                    double dt) {
  if (path != vfxPath && !Open(model, vfxPath)) return {};
  if (!Shown()) { // else Tick has stepped it
    Sync();
    Step(dt);
  }
  if (!other_.Valid() || otherW_ != w || otherH_ != h) {
    if (other_.Valid()) rhi.DestroyRenderTarget(other_);
    other_ = rhi.CreateRenderTarget(w, h, 1);
    otherW_ = w, otherH_ = h;
  }
  if (!RenderTo(rhi, other_, w, h, yaw, pitch, 5.f / std::max(zoom, 0.1f))) return {};
  return rhi.RenderTargetColor(other_);
}

void VfxEditor::Render(RHI& rhi, float scale) {
  if (!Shown() || !view_) return;
  rhi_ = &rhi;
  const int32_t w = std::max(16, (int32_t)(view_->w * scale)), h = std::max(16, (int32_t)((view_->h - kBar) * scale));
  if (!rt_.Valid() || rtW_ != w || rtH_ != h) {
    if (rt_.Valid()) rhi.DestroyRenderTarget(rt_);
    rt_ = rhi.CreateRenderTarget(w, h, 1);
    rtW_ = w, rtH_ = h;
  }
  RenderTo(rhi, rt_, w, h, yaw_, pitch_, dist_);
}

bool VfxEditor::RenderTo(RHI& rhi, RenderTargetHandle target_, int32_t w, int32_t h, float yaw, float pitch, float dist) {
  rhi_ = &rhi;
  if (!r3d_) {
    r3d_ = std::make_unique<Renderer3D>();
    if (!r3d_->Init(rhi)) {
      r3d_.reset();
      return false;
    }
    ground_ = r3d_->CreateMesh(MakePlaneXZ(40, 40));
  }
  Camera3D cam;
  const glm::vec3 target{0, 1, 0};
  const float cp = std::cos(glm::radians(pitch)), sp = std::sin(glm::radians(pitch));
  const float cy = std::cos(glm::radians(yaw)), sy = std::sin(glm::radians(yaw));
  cam.position = target + glm::vec3(cp * sy, -sp, cp * cy) * dist;
  cam.target = target;
  Light3D light;
  light.intensity = 1.6f;
  std::vector<DrawItem3D> items(1);
  items[0].mesh = &ground_;
  items[0].material.baseColor = {0.035f, 0.038f, 0.045f, 1};
  items[0].material.roughness = 0.9f;
  RenderExtras extras;
  extras.grid = true;
  extras.needDepth = preview_.NeedsDepth();
  extras.transparent = [this, &rhi](const glm::mat4& v, const glm::mat4& p) { DrawParticles(rhi, preview_, v, p, r3d_->SceneGeometry()); };
  AppendParticleScene(preview_, *r3d_, meshes_, items, light.locals);
  r3d_->Render(target_, w, h, cam, light, items, {0.05f, 0.055f, 0.065f, 1}, &extras);
  return true;
}

void VfxEditor::Shutdown(RHI& rhi) {
  if (rt_.Valid()) rhi.DestroyRenderTarget(rt_);
  rt_ = {};
  if (other_.Valid()) rhi.DestroyRenderTarget(other_);
  other_ = {};
  if (r3d_) {
    r3d_->DestroyMesh(ground_);
    DestroyVfxMeshes(*r3d_, meshes_);
    r3d_->Shutdown();
    r3d_.reset();
  }
}

bool VfxEditor::ReadPreview(RHI& rhi, int32_t& w, int32_t& h, std::vector<uint8_t>& rgba) const {
  w = h = 0;
  if (rt_.Valid()) rhi.ReadRenderTarget(rt_, w, h, rgba);
  return w > 0 && h > 0;
}

// ---- layout ----
void VfxEditor::InstallPanel(Widget& dock, std::function<EditorModel*()> model) {
  modelOf_ = std::move(model);
  auto& p = dock.Add(MakeBox(Axis::Row, 0));
  p.id = "vfx";
  auto& st = p.Add(MakeCustom("vfx.stack", [this](Widget& w, UIContext& ui) { DrawStack(w, ui); }));
  st.width = Length::Px(250);
  st.height = Length::Fill();
  auto& vw = p.Add(MakeCustom("vfx.view", [this](Widget& w, UIContext& ui) { DrawView(w, ui); }));
  vw.width = Length::Fill();
  vw.height = Length::Fill();
  auto& det = p.Add(MakeBox(Axis::Column, 6));
  det.id = "vfx.details";
  det.width = Length::Px(260);
  det.padL = 10, det.padR = 10, det.padT = 8;
  panel_ = &p;
  stack_ = &st;
  view_ = &vw;
  details_ = &det;
}

bool VfxEditor::Shown() const { return panel_ && !panel_->hidden && panel_->w > 10 && view_ && view_->w > 10; }

// ---- drawing ----
void VfxEditor::DrawStack(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("caption", 12);
  std::erase_if(controls_, [](const Control& c) { return c.name.starts_with("stack.") || c.name == "effect" || c.name == "effect.new"; });
  rows_.clear();
  b.Rect(w.x, w.y, w.w, w.h, t.C("win"));
  b.PushClip(w.x, w.y, w.w, w.h);
  b.Rect(w.x, w.y, w.w, kBar, t.C("sunk"));
  auto button = [&](const std::string& name, const std::string& label, const std::string& tip, float x, float y, float bw, float bh) {
    b.Rect(x, y, bw, bh, hover_ == name ? t.C("raise-hover") : t.C("raise"), 4);
    ui.Text(x + (bw - ui.Measure(fs, label)) * 0.5f, y + (bh - fs) * 0.5f - 1, fs, t.C("fg"), label);
    controls_.push_back({name, tip, x, y, bw, bh});
  };
  const std::string effectLabel = path.empty() ? std::string("이펙트 열기…") : Stem(path);
  button("effect", ui.FitText(fs, effectLabel, w.w - 80), "이펙트 열기", w.x + 6, w.y + 4, w.w - 46, kBar - 8);
  button("effect.new", "+", "새 이펙트", w.x + w.w - 34, w.y + 4, 28, kBar - 8);

  auto d = Doc();
  b.PushClip(w.x, w.y + kBar, w.w, w.h - kBar);
  float y = w.y + kBar + 4 - scroll_;
  if (!d) {
    ui.Text(w.x + 10, y + 6, fs, t.C("fg-dim"), "+ 로 새 이펙트를 만들거나");
    ui.Text(w.x + 10, y + 24, fs, t.C("fg-dim"), "Project에서 .vfx를 고르세요");
  } else {
    for (size_t ei = 0; ei < d->emitters.size(); ++ei) {
      const vfx::EmitterDef& e = d->emitters[ei];
      const bool selE = (int)ei == emitter && module < 0;
      b.Rect(w.x + 4, y, w.w - 8, kRow, selE ? t.C("focus") : t.C("raise"), 4);
      ui.Text(w.x + 12, y + (kRow - fs) * 0.5f - 1, fs, selE ? t.C("on-accent") : t.C("fg"), ui.FitText(fs, e.name, w.w - 90));
      const std::string count = std::format("최대 {}", e.max);
      ui.Text(w.x + w.w - 12 - ui.Measure(fs, count), y + (kRow - fs) * 0.5f - 1, fs, selE ? t.C("on-accent") : t.C("fg-dim"), count);
      rows_.push_back({(int)ei, -1, -1, w.x + 4, y, w.w - 8, kRow});
      y += kRow + 2;
      for (int st = 0; st < 4; ++st) {
        ui.Text(w.x + 14, y + 5, fs, t.C("fg-faint"), kStageTitle[st]);
        const std::string plus = std::format("stack.add.{}.{}", ei, st);
        button(plus, "+", std::string(kStageTitle[st]) + " 모듈 추가", w.x + w.w - 30, y + 2, 22, kRow - 6);
        rows_.push_back({(int)ei, -2, st, w.x + 4, y, w.w - 8, kRow});
        y += kRow;
        for (size_t mi = 0; mi < e.modules.size(); ++mi) {
          const vfx::Module& m = e.modules[mi];
          if ((int)m.stage != st) continue;
          const bool sel = (int)ei == emitter && (int)mi == module;
          const bool dragged = drag_ == Drag::Row && dragRow_ == (int)mi && (int)ei == emitter;
          b.Rect(w.x + 14, y, w.w - 20, kRow, sel ? t.C("focus") : dragged ? t.C("raise-hover") : Alpha(t.C("raise"), 0.45f), 4);
          // the on/off box
          const float bx = w.x + 20, by = y + 5;
          b.Rect(bx, by, 14, 14, t.C("sunk"), 3);
          if (m.enabled) b.Rect(bx + 3, by + 3, 8, 8, sel ? t.C("on-accent") : t.C("focus"), 2);
          const Color fg = sel ? t.C("on-accent") : m.enabled ? t.C("fg") : t.C("fg-faint");
          const std::string sum = Summary(m);
          const float sw = sum.empty() ? 0 : ui.Measure(fs, sum);
          ui.Text(bx + 20, y + (kRow - fs) * 0.5f - 1, fs, fg, ui.FitText(fs, vfx::KindName(m.kind), w.w - 70 - sw));
          if (!sum.empty()) ui.Text(w.x + w.w - 12 - sw, y + (kRow - fs) * 0.5f - 1, fs, sel ? t.C("on-accent") : t.C("fg-dim"), sum);
          rows_.push_back({(int)ei, (int)mi, st, w.x + 14, y, w.w - 20, kRow});
          y += kRow + 1;
        }
      }
      y += 6;
    }
    button("stack.emitter", "+ 에미터", "에미터 추가", w.x + 6, y, w.w - 12, kRow);
    y += kRow + 8;
  }
  stackContent_ = y + scroll_ - (w.y + kBar);
  if (drag_ == Drag::Row && dropIndex_ >= 0)
    for (const Row& r : rows_)
      if (r.emitter == emitter && r.module == dropIndex_) b.Rect(r.x, dropIndex_ > dragRow_ ? r.y + r.h - 1 : r.y - 1, r.w, 2, t.C("warn"));
  b.PopClip();
  b.PopClip();
}

void VfxEditor::DrawView(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float fs = t.FontSize("caption", 12);
  std::erase_if(controls_, [](const Control& c) { return c.name.starts_with("view."); });
  b.PushClip(w.x, w.y, w.w, w.h);
  b.Rect(w.x, w.y, w.w, w.h, t.C("win"));
  if (rt_.Valid() && rhi_) b.Image(w.x, w.y + kBar, w.w, w.h - kBar, rhi_->RenderTargetColor(rt_), 0, 1, 1, 0);
  b.Rect(w.x, w.y, w.w, kBar, t.C("sunk"));
  float x = w.x + 6;
  float y = w.y + 4;
  const float h = kBar - 8;
  auto button = [&](const std::string& name, const std::string& tip, float bw, bool on) {
    b.Rect(x, y, bw, h, on ? t.C("focus") : hover_ == name ? t.C("raise-hover") : t.C("raise"), 4);
    controls_.push_back({name, tip, x, y, bw, h});
    const float at = x;
    x += bw + 4;
    return at;
  };
  float at = button("view.play", playing ? "정지 (Space)" : "재생 (Space)", 28, playing);
  Play(b, at + 14, y + h * 0.5f, playing ? t.C("on-accent") : t.C("fg"), playing);
  at = button("view.step", "한 프레임 (→)", 28, false);
  b.Triangle(at + 8, y + h * 0.5f - 6, 9, 12, t.C("fg"));
  b.Rect(at + 19, y + h * 0.5f - 6, 2, 12, t.C("fg"));
  at = button("view.restart", "처음부터 (R)", ui.Measure(fs, "처음부터") + 16, false);
  ui.Text(at + 8, y + (h - fs) * 0.5f - 1, fs, t.C("fg"), "처음부터");
  const std::string sp = "×" + Num(speed);
  at = button("view.speed", "시간 배율", ui.Measure(fs, "×0.25") + 16, false);
  ui.Text(at + 8, y + (h - fs) * 0.5f - 1, fs, t.C("fg"), sp);
  { // a narrow view has no room in the bar: the toggle drops below it (that is when hiding the panel matters most)
    if (x + ui.Measure(fs, "상세") + 16 > w.x + w.w) x = w.x + 6, y = w.y + kBar + 4;
    at = button("view.details", "상세 패널 보기·숨기기", ui.Measure(fs, "상세") + 16, details_ && !details_->hidden);
    ui.Text(at + 8, y + (h - fs) * 0.5f - 1, fs, details_ && !details_->hidden ? t.C("on-accent") : t.C("fg"), "상세");
  }

  // budget bar: live particles against the quality tier's scene budget, and the simulation time
  const size_t alive = preview_.Alive(), limit = preview_.Limit();
  const float frac = limit ? std::min(1.f, alive / (float)limit) : 0.f;
  const float bw = std::min(220.f, w.w - 20), bx = w.x + 10, by = w.y + w.h - 30;
  b.Rect(bx - 4, by - 20, bw + 8, 46, Alpha(t.C("sunk"), 0.85f), 6);
  const std::string text = std::format("파티클 {} / {} · 시뮬 {:.2f} ms", alive, limit, simMs_);
  ui.Text(bx, by - 16, fs, t.C("fg"), ui.FitText(fs, text, bw));
  b.Rect(bx, by + 4, bw, 8, t.C("raise"), 4);
  if (frac > 0) b.Rect(bx, by + 4, std::max(4.f, bw * frac), 8, frac > 0.9f ? t.C("warn") : t.C("focus"), 4);
  if (preview_.Totals().dropped)
    ui.Text(bx, by - 34, fs, t.C("warn"), std::format("예산을 넘어 {}개를 버렸습니다", preview_.Totals().dropped));
  auto d = Doc();
  if (!d || d->emitters.empty()) {
    const std::string hint = !d ? "이펙트가 없습니다" : "왼쪽의 '+ 에미터'를 누르세요";
    ui.Text(w.x + (w.w - ui.Measure(fs, hint)) * 0.5f, w.y + w.h * 0.5f, fs, t.C("fg-dim"), hint);
  }
  if (!status.empty()) ui.Text(w.x + 10, w.y + kBar + 8, fs, t.C("warn"), ui.FitText(fs, status, w.w - 20));
  b.PopClip();
}

// The curve (size over life) or gradient (colour over life) box in the details panel.
void VfxEditor::DrawCurve(Widget& w, UIContext& ui) {
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const vfx::Module* m = Selected();
  if (!m) return;
  gx_ = w.x + 6, gy_ = w.y + 6, gw_ = w.w - 12, gh_ = w.h - 12;
  b.Rect(w.x, w.y, w.w, w.h, t.C("sunk"), 6);
  if (m->kind == Kind::SizeOverLife) {
    const auto& keys = drag_ == Drag::CurveKey ? curveWork_ : m->curve;
    if (drag_ != Drag::CurveKey) {
      curveMax_ = 1;
      for (auto& k : keys) curveMax_ = std::max(curveMax_, k.second);
    }
    for (int i = 1; i < 4; ++i) b.Rect(gx_, gy_ + gh_ * i / 4.f, gw_, 1, Alpha(t.C("fg-faint"), 0.3f));
    float px = gx_, py = gy_ + gh_ * (1 - vfx::SampleCurve(keys, 0) / curveMax_);
    for (int i = 1; i <= 32; ++i) {
      const float nx = gx_ + gw_ * i / 32.f, ny = gy_ + gh_ * (1 - vfx::SampleCurve(keys, i / 32.f) / curveMax_);
      b.Line(px, py, nx, ny, 2, t.C("focus"));
      px = nx, py = ny;
    }
    for (size_t i = 0; i < keys.size(); ++i) {
      const float kx = gx_ + gw_ * keys[i].first, ky = gy_ + gh_ * (1 - std::max(0.f, keys[i].second) / curveMax_);
      b.Rect(kx - 5, ky - 5, 10, 10, (int)i == key_ ? t.C("warn") : t.C("fg"), 5);
    }
  } else if (m->kind == Kind::ColorOverLife) {
    const auto& keys = drag_ == Drag::GradientKey ? gradientWork_ : m->gradient;
    const float barH = gh_ - 18;
    for (int i = 0; i < 64; ++i) {
      const glm::vec4 c = vfx::SampleGradient(keys, (i + 0.5f) / 64.f);
      // over a dark checker so the alpha shows
      b.Rect(gx_ + gw_ * i / 64.f, gy_, gw_ / 64.f + 0.5f, barH, (i / 4) % 2 ? t.C("raise") : t.C("win"));
      b.Rect(gx_ + gw_ * i / 64.f, gy_, gw_ / 64.f + 0.5f, barH,
             {std::min(c.r, 1.f), std::min(c.g, 1.f), std::min(c.b, 1.f), std::clamp(c.a, 0.f, 1.f)});
    }
    for (size_t i = 0; i < keys.size(); ++i) {
      const float kx = gx_ + gw_ * keys[i].first;
      b.Triangle(kx - 6, gy_ + barH + 3, 12, 8, (int)i == key_ ? t.C("warn") : t.C("fg"));
      b.Rect(kx - 6, gy_ + barH + 11, 12, 6, {std::min(keys[i].second.r, 1.f), std::min(keys[i].second.g, 1.f), std::min(keys[i].second.b, 1.f), 1});
    }
  }
  (void)ui;
}

// ---- details ----
void VfxEditor::BuildDetails(EditorModel& model, UIContext& ui) {
  if (!details_ || details_->hidden) return;
  auto d = Doc();
  const vfx::Module* m = Selected();
  const std::string key = std::format("{}|{}|{}|{}|{}|{}", path, AnimAssets::Instance().Revision(), emitter, module, key_, d ? (int)d->emitters.size() : -1);
  if (key == detailsKey_) return;
  const Widget* f = ui.Focused();
  if (f && f->id.starts_with("vfx.d.") && key.substr(0, key.find('|')) == detailsKey_.substr(0, detailsKey_.find('|'))) return; // typing
  detailsKey_ = key;
  details_->children.clear();
  EditorModel* md = &model;
  const int e = emitter, mi = module;
  auto title = [&](const std::string& text) {
    auto& l = details_->Add(MakeLabel(text));
    l.fontSize = 13;
  };
  auto note = [&](const std::string& text) {
    auto& l = details_->Add(MakeLabel(text));
    l.fontSize = 12;
    l.variant = 1;
  };
  auto field = [&](const std::string& id, const std::string& label, const std::string& value, const std::string& tip,
                   std::function<void(const std::string&)> commit, int axes = 0) {
    auto& w = details_->Add(MakeField("vfx.d." + id, label, value));
    w.tooltip = tip;
    w.axes = axes;
    w.onCommit = [commit](Widget& x) { commit(x.text2); };
  };
  auto toggle = [&](const std::string& id, const std::string& label, bool on, const std::string& tip, std::function<void()> run) {
    auto& w = details_->Add(MakeToggle("vfx.d." + id, label, on));
    w.tooltip = tip;
    w.onChange = [run](Widget&) { run(); };
  };
  auto button = [&](const std::string& id, const std::string& label, std::function<void()> run) {
    auto& w = details_->Add(MakeButton("vfx.d." + id, label));
    w.onClick = [run](Widget&) { run(); };
  };
  if (!d || d->emitters.empty()) {
    note(d ? "에미터를 추가하면 여기에 설정이 나옵니다" : "열린 이펙트가 없습니다");
    ui.ForgetRemovedWidgets();
    return;
  }
  if (!m) { // the emitter
    const vfx::EmitterDef& em = d->emitters[e];
    title("Emitter");
    auto editE = [this, md, e](std::function<void(vfx::EmitterDef&)> f2, const char* label) { EditEmitter(*md, e, f2, label); };
    field("name", "Name", em.name, "에미터 이름", [editE](const std::string& v) {
      if (!v.empty()) editE([v](vfx::EmitterDef& x) { x.name = v; }, "Rename emitter");
    });
    field("max", "Max", std::to_string(em.max), "동시에 살아 있는 최대 개수", [editE](const std::string& v) {
      editE([v](vfx::EmitterDef& x) { x.max = std::clamp((int)ToF(v, (float)x.max), 1, 100000); }, "Emitter max");
    });
    field("duration", "Duration", Num(em.duration), "한 주기 (초)", [editE](const std::string& v) {
      editE([v](vfx::EmitterDef& x) { x.duration = std::max(ToF(v, x.duration), 0.01f); }, "Emitter duration");
    });
    field("delay", "Delay", Num(em.delay), "시작 지연 (초)", [editE](const std::string& v) {
      editE([v](vfx::EmitterDef& x) { x.delay = std::max(ToF(v, x.delay), 0.f); }, "Emitter delay");
    });
    toggle("loop", "Loop", em.loop, "반복", [editE] { editE([](vfx::EmitterDef& x) { x.loop = !x.loop; }, "Emitter loop"); });
    toggle("local", "Local space", em.local, "켜면 파티클이 오브젝트를 따라 움직임", [editE] {
      editE([](vfx::EmitterDef& x) { x.local = !x.local; }, "Emitter space");
    });
    toggle("gpu", "GPU", em.gpu, "컴퓨트 셰이더로 갱신 (수만 개 이상용, 품질 보통 이상; 아니면 CPU)", [this, editE] {
      editE([](vfx::EmitterDef& x) { x.gpu = !x.gpu; }, "Emitter sim");
      Restart(); // the running emitter has already picked its path
    });
    field("from", "From", em.from, "서브 에미터: 이 이름의 에미터 파티클에서 터짐 (SpawnBurst 개수만큼). 비우면 보통 에미터", [this, editE](const std::string& v) {
      editE([v](vfx::EmitterDef& x) { x.from = v; }, "Emitter from");
      Restart();
    });
    if (!em.from.empty()) {
      auto& on = details_->Add(MakeSegmented("vfx.d.on", "On", {"death", "collision"}, em.onCollision ? "collision" : "death"));
      on.onChange = [editE](Widget& w) {
        const bool hit = w.text2 == "collision";
        editE([hit](vfx::EmitterDef& x) { x.onCollision = hit; }, "Emitter event");
      };
      field("inherit", "Inherit", Num(em.inherit), "부모 파티클 속도를 물려받는 비율 0..1", [editE](const std::string& v) {
        editE([v](vfx::EmitterDef& x) { x.inherit = std::clamp(ToF(v, x.inherit), 0.f, 1.f); }, "Emitter inherit");
      });
    }
    button("del", "에미터 삭제", [this, md, e] { RemoveEmitter(*md, e); });
    ui.ForgetRemovedWidgets();
    return;
  }
  title(vfx::KindName(m->kind));
  note(kStageTitle[(int)m->stage]);
  auto editM = [this, md, e, mi](std::function<void(vfx::Module&)> f2, const char* label) { EditModule(*md, e, mi, f2, label); };
  toggle("enabled", "Enabled", m->enabled, "끄면 파일에 남고 실행되지 않음", [this, md, e, mi] { ToggleModule(*md, e, mi); });
  auto rangeField = [&](const std::string& id, const std::string& label, const vfx::Range& r, const std::string& tip, vfx::Range vfx::Module::*p) {
    field(id, label, RangeText(r), tip + " — 값 하나 또는 '최소, 최대'", [editM, p](const std::string& v) {
      editM([v, p](vfx::Module& x) { x.*p = ParseRange(v, x.*p); }, "Module value");
    });
  };
  auto numberField = [&](const std::string& id, const std::string& label, float value, const std::string& tip, float vfx::Module::*p, float lo, float hi) {
    field(id, label, Num(value), tip, [editM, p, lo, hi](const std::string& v) {
      editM([v, p, lo, hi](vfx::Module& x) { x.*p = std::clamp(ToF(v, x.*p), lo, hi); }, "Module value");
    });
  };
  auto vecField = [&](const std::string& id, const std::string& label, const glm::vec3& value, const std::string& tip, glm::vec3 vfx::Module::*p) {
    field(id, label, std::format("{}, {}, {}", Num(value.x), Num(value.y), Num(value.z)), tip, [editM, p](const std::string& v) {
      const std::vector<float> n = Numbers(v);
      if (n.size() == 3) editM([n, p](vfx::Module& x) { x.*p = {n[0], n[1], n[2]}; }, "Module value");
    }, 3);
  };
  switch (m->kind) {
    case Kind::SpawnRate: rangeField("rate", "Rate", m->value, "초당 개수", &vfx::Module::value); break;
    case Kind::SpawnBurst:
      field("count", "Count", std::to_string(m->count), "한 번에 뿜는 개수", [editM](const std::string& v) {
        editM([v](vfx::Module& x) { x.count = std::clamp((int)ToF(v, (float)x.count), 0, 100000); }, "Burst count");
      });
      numberField("time", "Time", m->time, "주기 안에서 뿜는 시각 (초)", &vfx::Module::time, 0, 1000);
      break;
    case Kind::Lifetime: rangeField("value", "Lifetime", m->value, "수명 (초)", &vfx::Module::value); break;
    case Kind::Size: rangeField("value", "Size", m->value, "크기 (m)", &vfx::Module::value); break;
    case Kind::Drag: rangeField("value", "Drag", m->value, "저항 (1/s)", &vfx::Module::value); break;
    case Kind::PositionPoint: vecField("value", "Offset", m->vec, "위치 (m)", &vfx::Module::vec); break;
    case Kind::PositionSphere:
      rangeField("radius", "Radius", m->value, "반지름 (m)", &vfx::Module::value);
      toggle("surface", "Surface", m->surface, "표면에서만", [editM] { editM([](vfx::Module& x) { x.surface = !x.surface; }, "Sphere surface"); });
      break;
    case Kind::PositionCone:
    case Kind::VelocityCone:
      numberField("angle", "Angle", m->angle, "원뿔 반각 (도)", &vfx::Module::angle, 0, 180);
      if (m->kind == Kind::PositionCone) rangeField("length", "Length", m->value, "길이 (m)", &vfx::Module::value);
      else rangeField("speed", "Speed", m->speed, "속도 (m/s)", &vfx::Module::speed);
      vecField("axis", "Axis", m->vec, "방향", &vfx::Module::vec);
      break;
    case Kind::Velocity:
      vecField("value", "Velocity", m->vec, "속도 (m/s)", &vfx::Module::vec);
      vecField("random", "Random", m->spread, "축마다 ± 랜덤", &vfx::Module::spread);
      break;
    case Kind::Color:
      field("value", "Color", std::format("{}, {}, {}, {}", Num(m->color.r), Num(m->color.g), Num(m->color.b), Num(m->color.a)), "색 R, G, B, A",
            [editM](const std::string& v) {
              const std::vector<float> n = Numbers(v);
              if (n.size() >= 3) editM([n](vfx::Module& x) { x.color = {n[0], n[1], n[2], n.size() > 3 ? n[3] : 1.f}; }, "Color");
            }, 4);
      break;
    case Kind::Gravity: vecField("value", "Gravity", m->vec, "가속도 (m/s²)", &vfx::Module::vec); break;
    case Kind::ColorOverLife:
    case Kind::SizeOverLife: {
      auto& c = details_->Add(MakeCustom("vfx.d.curve", [this](Widget& w, UIContext& u) { DrawCurve(w, u); }));
      c.height = Length::Px(m->kind == Kind::SizeOverLife ? 130.f : 56.f);
      c.width = Length::Fill();
      note("빈 곳 클릭: 키 추가 · 끌기: 이동 · 오른쪽 클릭: 삭제");
      if (m->kind == Kind::ColorOverLife && key_ >= 0 && key_ < (int)m->gradient.size()) {
        const auto k = m->gradient[key_];
        const int ki = key_;
        field("keycolor", "Key color", std::format("{}, {}, {}, {}", Num(k.second.r), Num(k.second.g), Num(k.second.b), Num(k.second.a)),
              "고른 키의 색 R, G, B, A", [editM, ki](const std::string& v) {
                const std::vector<float> n = Numbers(v);
                if (n.size() >= 3)
                  editM([n, ki](vfx::Module& x) {
                    if (ki < (int)x.gradient.size()) x.gradient[ki].second = {n[0], n[1], n[2], n.size() > 3 ? n[3] : 1.f};
                  }, "Gradient color");
              }, 4);
      } else if (m->kind == Kind::SizeOverLife && key_ >= 0 && key_ < (int)m->curve.size()) {
        const int ki = key_;
        field("keyvalue", "Key value", Num(m->curve[ki].second), "고른 키의 크기 배율", [editM, ki](const std::string& v) {
          editM([v, ki](vfx::Module& x) {
            if (ki < (int)x.curve.size()) x.curve[ki].second = std::max(0.f, ToF(v, x.curve[ki].second));
          }, "Curve key");
        });
      }
      break;
    }
    case Kind::Collision:
      numberField("plane", "Plane", m->plane, "땅 높이 (world y)", &vfx::Module::plane, -10000, 10000);
      numberField("bounce", "Bounce", m->bounce, "튕길 때 남는 속도", &vfx::Module::bounce, 0, 1);
      numberField("friction", "Friction", m->friction, "미끄러질 때 잃는 속도", &vfx::Module::friction, 0, 1);
      toggle("depth", "Depth", m->depth, "GPU 에미터: 화면에 보이는 물체에도 튕김 (깊이 그림)", [editM] {
        editM([](vfx::Module& x) { x.depth = !x.depth; }, "Depth collision");
      });
      toggle("kill", "Kill", m->kill, "닿으면 사라짐", [editM] { editM([](vfx::Module& x) { x.kill = !x.kill; }, "Collision kill"); });
      break;
    case Kind::Sprite: {
      auto& c = details_->Add(MakeSegmented("vfx.d.blend", "Blend", {"alpha", "additive"}, m->blend == vfx::Blend::Additive ? "additive" : "alpha"));
      c.onChange = [editM](Widget& w) {
        const bool add = w.text2 == "additive";
        editM([add](vfx::Module& x) { x.blend = add ? vfx::Blend::Additive : vfx::Blend::Alpha; }, "Blend");
      };
      numberField("intensity", "Intensity", m->intensity, "밝기 (1보다 크면 블룸)", &vfx::Module::intensity, 0, 100);
      numberField("soft", "Soft", m->soft, "벽과 닿는 곳을 부드럽게: 이 거리(m) 안에서 옅어짐 (0 = 끔)", &vfx::Module::soft, 0, 100);
      break;
    }
    case Kind::CurlNoise:
      rangeField("value", "Strength", m->value, "휘젓는 가속도 (m/s²)", &vfx::Module::value);
      numberField("frequency", "Frequency", m->frequency, "소용돌이 크기: 클수록 잘게 (1/m)", &vfx::Module::frequency, 0.01f, 100);
      numberField("scroll", "Scroll", m->scroll, "노이즈가 흐르는 속도", &vfx::Module::scroll, -100, 100);
      break;
    case Kind::Mesh: {
      auto& c = details_->Add(MakeSegmented("vfx.d.shape", "Shape", {"cube", "sphere", "cone"}, Summary(*m)));
      c.onChange = [editM](Widget& w) {
        const vfx::MeshShape shape = w.text2 == "sphere" ? vfx::MeshShape::Sphere : w.text2 == "cone" ? vfx::MeshShape::Cone : vfx::MeshShape::Cube;
        editM([shape](vfx::Module& x) { x.shape = shape; }, "Mesh shape");
      };
      numberField("spin", "Spin", m->spin, "회전 (도/초)", &vfx::Module::spin, -3600, 3600);
      break;
    }
    case Kind::Ribbon: {
      auto& c = details_->Add(MakeSegmented("vfx.d.blend", "Blend", {"alpha", "additive"}, m->blend == vfx::Blend::Additive ? "additive" : "alpha"));
      c.onChange = [editM](Widget& w) {
        const bool add = w.text2 == "additive";
        editM([add](vfx::Module& x) { x.blend = add ? vfx::Blend::Additive : vfx::Blend::Alpha; }, "Blend");
      };
      numberField("intensity", "Intensity", m->intensity, "밝기", &vfx::Module::intensity, 0, 100);
      numberField("length", "Length", m->length, "꼬리에 남는 시간 (초)", &vfx::Module::length, 0.02f, 5);
      break;
    }
    case Kind::Light:
      numberField("radius", "Radius", m->radius, "빛이 닿는 거리 (m); 색은 파티클 색", &vfx::Module::radius, 0.1f, 200);
      numberField("intensity", "Intensity", m->intensity, "밝기 (알파를 따라 꺼짐); 에미터당 8개까지", &vfx::Module::intensity, 0, 1000);
      break;
    case Kind::Custom: { // the graph is edited in the .vfx file until the graph screen hosts it
      button("edit", "그래프 편집", [this, e, mi] {
        if (editGraph) editGraph(VfxGraphKey(path, e, mi));
      });
      for (const auto& [node, message] : m->graphErrors) details_->Add(MakeLabel((node.empty() ? "" : "노드 " + node + ": ") + message));
      break;
    }
  }
  button("del", "모듈 삭제", [this, md, e, mi] { RemoveModule(*md, e, mi); });
  ui.ForgetRemovedWidgets();
}

// ---- input ----
void VfxEditor::OpenEffectMenu(EditorModel& model, UIContext& ui, float x, float y) {
  std::vector<UIContext::MenuItem> items;
  EditorModel* m = &model;
  for (const std::string& p : Effects()) items.push_back({Stem(p), [this, m, p] { Open(*m, p); }, true, p == path, {}, false, p});
  items.push_back({"새 이펙트", [this, m] { NewEffect(*m); }});
  ui.OpenMenu(x, y, std::move(items), items.size() > 12);
}

void VfxEditor::OpenModuleMenu(EditorModel& model, UIContext& ui, float x, float y, int e, int stage) {
  std::vector<UIContext::MenuItem> items;
  EditorModel* m = &model;
  for (Kind k : vfx::AllKinds())
    if ((int)vfx::StageOf(k) == stage) items.push_back({vfx::KindName(k), [this, m, e, k] { AddModule(*m, e, k); }});
  ui.OpenMenu(x, y, std::move(items));
}

void VfxEditor::Press(const std::string& name, EditorModel& model, UIContext& ui) {
  float cx = 0, cy = 0;
  ControlCenter(name, cx, cy);
  if (name == "effect") OpenEffectMenu(model, ui, cx - 100, cy + 12);
  else if (name == "effect.new") NewEffect(model);
  else if (name == "stack.emitter") AddEmitter(model);
  else if (name.starts_with("stack.add.")) { // "stack.add.<emitter>.<stage>"
    const size_t dot = name.find('.', 10);
    if (dot != std::string::npos) OpenModuleMenu(model, ui, cx - 160, cy + 10, std::atoi(name.c_str() + 10), std::atoi(name.c_str() + dot + 1));
  } else if (name == "view.play") playing = !playing;
  else if (name == "view.step") {
    playing = false;
    Sync();
    preview_.Step(VfxWorld::kStep);
  } else if (name == "view.restart") Restart();
  else if (name == "view.speed") {
    size_t i = 0;
    while (i < std::size(kSpeeds) && kSpeeds[i] != speed) ++i;
    speed = kSpeeds[(i + 1) % std::size(kSpeeds)];
  } else if (name == "view.details") detailsToggle_ = !detailsToggle_;
}

bool VfxEditor::GraphMouse(const InputEvent& ev, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  const vfx::Module* m = Selected();
  if (!m || !details_ || details_->hidden || (m->kind != Kind::SizeOverLife && m->kind != Kind::ColorOverLife)) return false;
  const bool curve = m->kind == Kind::SizeOverLife;
  const float t = gw_ > 0 ? std::clamp((ev.x - gx_) / gw_, 0.f, 1.f) : 0.f;
  const float v = gh_ > 0 ? std::max(0.f, (1 - (ev.y - gy_) / gh_) * curveMax_) : 0.f;
  if (ev.type == T::MouseMove && (drag_ == Drag::CurveKey || drag_ == Drag::GradientKey)) {
    // a key stays between its neighbours, so dragging never reorders the list
    auto clampT = [&](const auto& keys) {
      const float lo = dragKey_ > 0 ? keys[dragKey_ - 1].first : 0.f;
      const float hi = dragKey_ + 1 < (int)keys.size() ? keys[dragKey_ + 1].first : 1.f;
      return std::clamp(t, lo, hi);
    };
    if (drag_ == Drag::CurveKey) curveWork_[dragKey_] = {clampT(curveWork_), v};
    else gradientWork_[dragKey_].first = clampT(gradientWork_);
    return true;
  }
  if (ev.type == T::MouseUp && ev.button == 1 && (drag_ == Drag::CurveKey || drag_ == Drag::GradientKey)) {
    const Drag was = drag_;
    drag_ = Drag::None;
    dragging_ = false;
    if (was == Drag::CurveKey) EditModule(model, emitter, module, [w = curveWork_](vfx::Module& x) { x.curve = w; }, "Curve key");
    else EditModule(model, emitter, module, [w = gradientWork_](vfx::Module& x) { x.gradient = w; }, "Gradient key");
    return true;
  }
  if (ev.type != T::MouseDown || !In(ev.x, ev.y, gx_ - 6, gy_ - 6, gw_ + 12, gh_ + 12) || (ui.Focused() && ui.Focused()->kind == WidgetKind::Field)) return false;
  int hit = -1;
  if (curve) {
    for (size_t i = 0; i < m->curve.size(); ++i)
      if (std::hypot(ev.x - (gx_ + gw_ * m->curve[i].first), ev.y - (gy_ + gh_ * (1 - m->curve[i].second / curveMax_))) <= 8) hit = (int)i;
  } else {
    for (size_t i = 0; i < m->gradient.size(); ++i)
      if (std::fabs(ev.x - (gx_ + gw_ * m->gradient[i].first)) <= 7) hit = (int)i;
  }
  if (ev.button == 3) {
    const size_t n = curve ? m->curve.size() : m->gradient.size();
    if (hit >= 0 && n > 1) {
      EditModule(model, emitter, module, [curve, hit](vfx::Module& x) {
        if (curve) x.curve.erase(x.curve.begin() + hit);
        else x.gradient.erase(x.gradient.begin() + hit);
      }, "Remove key");
      key_ = 0;
    }
    return true;
  }
  if (ev.button != 1) return true;
  if (hit < 0) { // a new key on the line
    if (curve) {
      auto keys = m->curve;
      size_t at = 0;
      while (at < keys.size() && keys[at].first < t) ++at;
      keys.insert(keys.begin() + (ptrdiff_t)at, {t, v});
      key_ = (int)at;
      EditModule(model, emitter, module, [keys](vfx::Module& x) { x.curve = keys; }, "Add key");
    } else {
      auto keys = m->gradient;
      size_t at = 0;
      while (at < keys.size() && keys[at].first < t) ++at;
      keys.insert(keys.begin() + (ptrdiff_t)at, {t, vfx::SampleGradient(m->gradient, t)});
      key_ = (int)at;
      EditModule(model, emitter, module, [keys](vfx::Module& x) { x.gradient = keys; }, "Add key");
    }
    return true;
  }
  key_ = dragKey_ = hit;
  curveWork_ = m->curve;
  gradientWork_ = m->gradient;
  drag_ = curve ? Drag::CurveKey : Drag::GradientKey;
  dragging_ = true;
  return true;
}

bool VfxEditor::HandleMouse(const InputEvent& ev, EditorModel& model, UIContext& ui) {
  using T = InputEvent::Type;
  if (GraphMouse(ev, model, ui)) return true;
  const bool overStack = stack_ && In(mouseX_, mouseY_, stack_->x, stack_->y, stack_->w, stack_->h);
  const bool overView = view_ && In(mouseX_, mouseY_, view_->x, view_->y, view_->w, view_->h);
  if (ev.type == T::MouseMove) {
    mouseX_ = ev.x, mouseY_ = ev.y;
    std::string over;
    for (const Control& c : controls_)
      if (In(ev.x, ev.y, c.x, c.y, c.w, c.h)) over = c.name;
    if (over != hover_) hover_ = over, hoverTime_ = 0;
    if (drag_ == Drag::Orbit) {
      yaw_ -= (ev.x - lastX_) * 0.5f;
      pitch_ = std::clamp(pitch_ - (ev.y - lastY_) * 0.4f, -85.f, 20.f);
      lastX_ = ev.x, lastY_ = ev.y;
    }
    if (drag_ == Drag::Row) {
      dropIndex_ = -1;
      auto d = Doc();
      if (d && std::fabs(ev.y - dragStartY_) > 6)
        for (const Row& r : rows_)
          if (r.emitter == emitter && r.module >= 0 && ev.y >= r.y && ev.y < r.y + r.h && r.module != dragRow_ &&
              d->emitters[emitter].modules[r.module].stage == d->emitters[emitter].modules[dragRow_].stage)
            dropIndex_ = r.module;
    }
    return drag_ != Drag::None;
  }
  if (ev.type == T::MouseUp && drag_ != Drag::None) {
    const Drag was = drag_;
    drag_ = Drag::None;
    dragging_ = false;
    if (was == Drag::Row && dropIndex_ >= 0) MoveModule(model, emitter, dragRow_, dropIndex_);
    dropIndex_ = -1;
    return true;
  }
  if (ev.type == T::Wheel) {
    if (overStack) {
      scroll_ = std::clamp(scroll_ - ev.wheel * 40, 0.f, std::max(0.f, stackContent_ - (stack_->h - kBar)));
      return true;
    }
    if (overView) {
      dist_ = std::clamp(dist_ * std::pow(0.9f, ev.wheel), 1.f, 40.f);
      return true;
    }
    return false;
  }
  if (ev.type != T::MouseDown) return false;
  mouseX_ = ev.x, mouseY_ = ev.y;
  const bool inStack = stack_ && In(ev.x, ev.y, stack_->x, stack_->y, stack_->w, stack_->h);
  const bool inView = view_ && In(ev.x, ev.y, view_->x, view_->y, view_->w, view_->h);
  if (!inStack && !inView) return false;
  ui.Focus(nullptr);
  if (ev.button == 1)
    for (const Control& c : controls_)
      if (In(ev.x, ev.y, c.x, c.y, c.w, c.h)) {
        Press(std::string(c.name), model, ui);
        return true;
      }
  if (inView) {
    drag_ = Drag::Orbit;
    lastX_ = ev.x, lastY_ = ev.y;
    return true;
  }
  auto d = Doc();
  if (!d) return true;
  for (const Row& r : rows_) {
    if (ev.y < r.y || ev.y >= r.y + r.h || r.y < stack_->y + kBar) continue;
    if (r.module == -2) {
      if (ev.button == 3) OpenModuleMenu(model, ui, ev.x, ev.y, r.emitter, r.stage);
      return true;
    }
    emitter = r.emitter;
    module = r.module;
    key_ = 0;
    detailsKey_.clear();
    EditorModel* m = &model;
    const int e = r.emitter, mi = r.module;
    if (ev.button == 1 && mi >= 0) {
      if (ev.x >= r.x + 4 && ev.x < r.x + 24) ToggleModule(model, e, mi);
      else drag_ = Drag::Row, dragRow_ = mi, dragStartY_ = ev.y, dragging_ = true;
    } else if (ev.button == 3 && mi >= 0) {
      std::vector<UIContext::MenuItem> items{{"켜기 / 끄기", [this, m, e, mi] { ToggleModule(*m, e, mi); }},
                                             {"위로", [this, m, e, mi] { MoveModule(*m, e, mi, mi - 1); }},
                                             {"아래로", [this, m, e, mi] { MoveModule(*m, e, mi, mi + 1); }},
                                             {"모듈 삭제", [this, m, e, mi] { RemoveModule(*m, e, mi); }, true, false, "Delete"}};
      ui.OpenGroupedMenu(ev.x, ev.y, std::move(items), {"켜기 / 끄기", "위로", "아래로", "모듈 삭제"});
    } else if (ev.button == 3) {
      std::vector<UIContext::MenuItem> items{{"에미터 추가", [this, m] { AddEmitter(*m); }},
                                             {"에미터 삭제", [this, m, e] { RemoveEmitter(*m, e); }, true, false, "Delete"}};
      ui.OpenGroupedMenu(ev.x, ev.y, std::move(items), {"에미터 삭제"});
    }
    return true;
  }
  return true;
}

void VfxEditor::HandleEvents(std::vector<InputEvent>& events, EditorModel& model, UIContext& ui, bool textFocused) {
  using T = InputEvent::Type;
  if (!Shown() || ui.ModalOpen()) return;
  std::erase_if(events, [&](const InputEvent& ev) {
    if (ev.type == T::KeyDown) {
      const bool over = panel_ && In(mouseX_, mouseY_, panel_->x, panel_->y, panel_->w, panel_->h);
      if (textFocused || ev.ctrl || ev.alt || !over) return false;
      switch (ev.key) {
        case Key::Space: Press("view.play", model, ui); return true;
        case Key::R: Press("view.restart", model, ui); return true;
        case Key::Right: Press("view.step", model, ui); return true;
        case Key::Delete:
          if (module >= 0) RemoveModule(model, emitter, module);
          else RemoveEmitter(model, emitter);
          return true;
        default: return false;
      }
    }
    if (ev.type == T::KeyUp || ev.type == T::Text || ev.type == T::TextEditing || ev.type == T::DropFile) return false;
    return HandleMouse(ev, model, ui);
  });
}

// ---- test hooks ----
bool VfxEditor::ControlCenter(const std::string& name, float& x, float& y) const {
  for (const Control& c : controls_)
    if (c.name == name) {
      x = c.x + c.w * 0.5f, y = c.y + c.h * 0.5f;
      return true;
    }
  return false;
}

bool VfxEditor::RowPoint(int e, int m, bool onBox, float& x, float& y) const {
  for (const Row& r : rows_)
    if (r.emitter == e && r.module == m) {
      x = onBox ? r.x + 13 : r.x + r.w * 0.5f, y = r.y + r.h * 0.5f;
      return true;
    }
  return false;
}
bool VfxEditor::CurvePoint(float t, float v01, float& x, float& y) const {
  if (gw_ <= 0) return false;
  x = gx_ + gw_ * t, y = gy_ + gh_ * (1 - v01);
  return true;
}

bool VfxEditor::Fits(std::string* why) const {
  for (const Control& c : controls_) {
    const Widget* host = c.name.starts_with("view.") ? view_ : stack_;
    if (host && (c.x < host->x - 0.5f || c.x + c.w > host->x + host->w + 0.5f)) {
      if (why) *why = c.name + " clipped";
      return false;
    }
  }
  return true;
}

} // namespace bdg

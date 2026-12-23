#include "Runtime/DropGuide.h"
#include "Core/Command.h"
#include "Core/Log.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Runtime/SceneView.h"
#include "Scene/Prefab.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <cmath>
#include <filesystem>
#include <format>
#include <functional>

namespace bdg {
namespace {
std::string CanonicalPrefab(const std::string& prefab) {
  std::string c;
  return ResolvePrefab(prefab, c) ? c : std::string();
}
} // namespace

float DropGuide::NearestSame(const EditorModel& model, const std::string& prefab, const glm::vec3& at, std::string* name) {
  const std::string canon = CanonicalPrefab(prefab);
  if (canon.empty()) return -1.f;
  float best = -1.f;
  std::function<void(const std::string&)> walk = [&](const std::string& id) {
    const SceneObject* o = model.scene.Find(id);
    if (!o) return;
    if (o->prefabRef == canon && o->prefabRoot == o->id) {
      const Vec3 p = model.scene.WorldPosition(id);
      const float d = std::hypot(p.x - at.x, p.y - at.y, p.z - at.z);
      if (best < 0 || d < best) best = d, name ? (void)(*name = o->name) : (void)0;
    }
    for (const std::string& c : o->children) walk(c);
  };
  for (const std::string& r : model.scene.Roots()) walk(r);
  return best;
}

std::string DropGuide::HintLine(float nearest) {
  return nearest >= 0 ? std::format("R 돌리기, Shift 여러 개, 옆과 {:.1f} m", nearest) : std::string("R 돌리기, Shift 여러 개");
}

std::string DropGuide::Place(SceneView& view, EditorModel& model, const std::string& prefab, float x, float y) {
  model.bus.BeginGroup("프리팹 놓기", "ui");
  const std::string id = view.PlacePrefabAt(model, prefab, x, y);
  if (!id.empty() && std::fmod(yaw, 360.f) != 0.f) {
    Command c;
    c.name = "set";
    c.target = id;
    c.args = std::format(R"({{"path":"Transform.rotation","value":[0,{},0]}})", yaw);
    std::string err;
    if (!model.bus.Execute(c, &err)) LogWarn("place: rotate {}: {}", id, err);
  }
  model.bus.EndGroup();
  return id;
}

void DropGuide::Draw(UIContext& ui, SceneView& view, const EditorModel& model, const std::string& prefab) {
  lastTitle.clear();
  lastHint.clear();
  if (prefab.empty()) return;
  const float mx = view.HoverX(), my = view.HoverY();
  glm::vec3 at;
  if (!view.DropPoint(model, mx, my, at)) return;
  float sx = 0, sy = 0;
  if (!view.ProjectUI(at, sx, sy)) return;
  const Theme& t = ui.Tokens();
  Batch2D& b = ui.Batch();
  const float r = 18.f;
  for (int i = 0; i < 24; i += 2) { // dashed ring
    const float a0 = (float)i / 24.f * 6.2831853f, a1 = (float)(i + 1) / 24.f * 6.2831853f;
    b.Line(sx + std::cos(a0) * r, sy + std::sin(a0) * r * 0.6f, sx + std::cos(a1) * r, sy + std::sin(a1) * r * 0.6f, 2.f, t.C("focus"));
  }
  const float yr = yaw * 3.14159265f / 180.f; // the turn: a short tick at the ring's edge
  b.Line(sx, sy, sx + std::sin(yr) * r, sy - std::cos(yr) * r * 0.6f, 2.f, t.C("focus"));
  std::string stem = std::filesystem::path(prefab).stem().string();
  lastTitle = stem + " 놓기";
  lastHint = HintLine(NearestSame(model, prefab, at));
  const float fs = t.FontSize("label", 12);
  const float w = std::max(ui.Measure(fs, lastTitle), ui.Measure(fs - 1, lastHint)) + 20, h = fs * 2 + 14;
  const float bx = sx + 24, by = sy - h - 6;
  b.Rect(bx, by, w, h, t.C("raise"), t.N("radius-sm", 3), 1, t.C("focus"));
  ui.Text(bx + 10, by + 6, fs, t.C("fg"), lastTitle);
  ui.Text(bx + 10, by + 8 + fs, fs - 1, t.C("fg-dim"), lastHint);
}
} // namespace bdg

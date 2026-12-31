// UX-1 quick actions: a short row of buttons over the selected objects in the Scene view (복제, 바닥에, 프리팹, 물리,
// 스크립트, ⋯), and 바닥에 itself (DropToGround: rest the selection on the meshes below it, no collider needed).
// The row sits above the selection's screen bounds, moves up past the gizmo when they would overlap, stays inside the
// view (below the toolbar rows), and hides while a drag or the camera moves. The grip at its left end moves it.
#include "Runtime/SceneView.h"
#include "Core/Log.h"
#include "Core/Space.h"
#include "Physics/PhysicsWorld.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Scene/Prefab.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <glm/gtc/quaternion.hpp>

namespace bdg {
namespace {
Color Fade(Color c, float a) { return {c.r, c.g, c.b, a}; }

glm::quat RotationOf(const glm::mat4& m) {
  glm::mat3 r;
  for (int i = 0; i < 3; ++i) {
    glm::vec3 c = glm::vec3(m[i]);
    r[i] = glm::length(c) > 1e-8f ? glm::normalize(c) : glm::mat3(1.f)[i];
  }
  return glm::normalize(glm::quat_cast(r));
}

glm::quat Between(const glm::vec3& a, const glm::vec3& b) { // shortest turn taking unit a onto unit b
  const float d = glm::dot(a, b);
  if (d > 0.99999f) return glm::quat(1, 0, 0, 0);
  if (d < -0.99999f) return glm::angleAxis(glm::pi<float>(), glm::vec3(1, 0, 0));
  return glm::normalize(glm::quat(1.f + d, glm::cross(a, b)));
}
}

bool SceneView::LowestAlong(const EditorModel& model, const std::string& id, const glm::vec3& dir, float& out) const {
  bool any = false;
  const std::set<std::string> ids{id};
  auto take = [&](const glm::vec3& p) { const float d = glm::dot(p, dir); out = any ? std::min(out, d) : d; any = true; };
  for (size_t i = 0; i < items_.size(); ++i) {
    if (!info_[i].cpu || !Owned(model, info_[i].owner, ids)) continue;
    const glm::mat4 m = ItemMatrix(model, i);
    if (info_[i].posed) { // 7-1 skinned: the pose's box
      for (int c = 0; c < 8; ++c)
        take(glm::vec3(m * glm::vec4((c & 1) ? info_[i].boxHi.x : info_[i].boxLo.x, (c & 2) ? info_[i].boxHi.y : info_[i].boxLo.y,
                                     (c & 4) ? info_[i].boxHi.z : info_[i].boxLo.z, 1.f)));
    } else
      for (const Vertex3D& v : info_[i].cpu->vertices) take(glm::vec3(m * glm::vec4(v.px, v.py, v.pz, 1.f)));
  }
  return any;
}

int SceneView::DropToGround(EditorModel& model, bool alignSlope, std::string* note) {
  std::set<std::string> sel(model.Selection().begin(), model.Selection().end());
  std::vector<std::string> ids; // top-level picks only: a selected parent carries its children
  for (const std::string& id : model.Selection()) {
    SceneObject* o = model.scene.Find(id);
    if (o && o->Find("Transform") && !(!o->parent.empty() && Owned(model, o->parent, sel))) ids.push_back(id);
  }
  model.bus.BeginGroup(alignSlope ? "바닥 기울기에 맞추기" : "바닥에 붙이기", "ui");
  int moved = 0, onGround = 0;
  for (const std::string& id : ids) {
    const SceneObject* o = model.scene.Find(id);
    const glm::mat4 world = model.scene.WorldMatrix(id);
    glm::vec3 lo, hi;
    if (!ObjectBounds(model, id, lo, hi)) lo = hi = glm::vec3(world[3]);
    // Five rays down from the top of the bounds (centre and inset corners): the highest surface wins, so a thin
    // object over a gap still lands on the edge it would rest on. The selection itself is skipped.
    const glm::vec3 c = (lo + hi) * 0.5f, half = (hi - lo) * 0.35f;
    const glm::vec2 offs[5] = {{0, 0}, {-1, -1}, {1, -1}, {-1, 1}, {1, 1}};
    float best = -1e30f;
    glm::vec3 normal(0, 1, 0), centreHit(0);
    bool found = false, centre = false;
    for (int k = 0; k < 5; ++k) {
      const glm::vec3 from(c.x + offs[k].x * half.x, hi.y + 0.01f, c.z + offs[k].y * half.z);
      glm::vec3 hit, n;
      if (!RaycastWorld(model, from, glm::vec3(0, -1, 0), sel, hit, n) || hit.y <= best) continue;
      best = hit.y;
      if (k == 0 || !found) normal = n;
      if (k == 0) { centre = true; centreHit = hit; }
      found = true;
    }
    if (!found) { best = 0; normal = glm::vec3(0, 1, 0); ++onGround; } // nothing below: the ground plane
    const glm::mat4 parentWorld = o->parent.empty() ? glm::mat4(1.f) : model.scene.WorldMatrix(o->parent);
    const glm::mat4 toParent = glm::inverse(parentWorld);
    std::string err;
    if (alignSlope && normal.y > 0.2f) { // walls are not slopes
      const glm::quat now = RotationOf(world);
      const glm::quat turned = Between(glm::normalize(now * glm::vec3(0, 1, 0)), normal) * now;
      const glm::quat local = glm::inverse(RotationOf(parentWorld)) * turned;
      const Vec3 e = space::QuatToEulerDegrees(glm::normalize(local));
      Command r;
      r.name = "set";
      r.target = id;
      r.args = std::format(R"({{"path":"Transform.rotation","value":[{},{},{}]}})", e.x, e.y, e.z);
      if (model.bus.Execute(r, &err)) ++moved;
      else LogWarn("drop to ground: {}", err);
      if (!ObjectBounds(model, id, lo, hi)) lo = hi = glm::vec3(model.scene.WorldMatrix(id)[3]); // bounds after the turn
    }
    float dy = best - lo.y;
    float low = 0;
    if (alignSlope && centre && normal.y > 0.2f && LowestAlong(model, id, normal, low))
      dy = (glm::dot(centreHit, normal) - low) / normal.y; // straight down until its face meets the slope under its centre
    if (std::abs(dy) < 1e-5f) continue;
    glm::vec3 pos = glm::vec3(model.scene.WorldMatrix(id)[3]);
    pos.y += dy;
    const glm::vec3 local = glm::vec3(toParent * glm::vec4(pos, 1.f));
    Command cmd;
    cmd.name = "set";
    cmd.target = id;
    cmd.args = std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", local.x, local.y, local.z);
    if (model.bus.Execute(cmd, &err)) ++moved;
    else LogWarn("drop to ground: {}", err);
  }
  if (moved) model.bus.EndGroup();
  else { std::string err; model.bus.CancelGroup(&err); }
  if (note) *note = ids.empty() ? "고른 오브젝트가 없습니다" : moved == 0 ? "이미 바닥에 있습니다"
                    : onGround ? std::format("{}개를 바닥(높이 0)에 놓았습니다", onGround) : std::format("{}개를 붙였습니다", ids.size());
  return moved;
}

void SceneView::DrawQuickBar(Batch2D& b, const Theme& t, UIContext& ui, const Widget& w, const EditorModel& model, float topLimit) {
  quickShown_ = false;
  if (model.Selection() != quickFor_) { quickFor_ = model.Selection(); quickOffset_ = glm::vec2(0); } // a new pick: back over it
  if (!quickBar || model.Selection().empty() || model.tool == "terrain" || model.tool == "spline" || model.tool == "tilemap") return;
  const bool moving = drag_ == Drag::Orbit || drag_ == Drag::Pan || drag_ == Drag::Fly || drag_ == Drag::Gizmo || drag_ == Drag::Face ||
                      drag_ == Drag::Measure || frameT_ < 1.f || !held_.empty();
  if (moving && !quickDrag_) return;
  // The selection's screen box: its mesh bounds' corners, or its pivots.
  float sx0 = 1e30f, sy0 = 1e30f, sx1 = -1e30f, sy1 = -1e30f;
  auto add = [&](const glm::vec3& p) {
    float x, y;
    if (!ProjectUI(p, x, y)) return;
    sx0 = std::min(sx0, x); sy0 = std::min(sy0, y); sx1 = std::max(sx1, x); sy1 = std::max(sy1, y);
  };
  bool single = model.Selection().size() == 1, needPhysics = false;
  for (const std::string& id : model.Selection()) {
    SceneObject* o = const_cast<Scene&>(model.scene).Find(id);
    if (!o) continue;
    glm::vec3 lo, hi;
    if (ObjectBounds(model, id, lo, hi)) {
      for (int k = 0; k < 8; ++k) add({k & 1 ? hi.x : lo.x, k & 2 ? hi.y : lo.y, k & 4 ? hi.z : lo.z});
    } else add(glm::vec3(model.scene.WorldMatrix(id)[3]));
    if (!o->Find("UIElement") && !o->Find("UICanvas")) needPhysics = needPhysics || !PhysicsWorld::AddPhysicsCommands(model.scene, id).empty();
  }
  if (sx0 > sx1) return;                                                                          // all behind the camera
  if (sx1 < w.x || sx0 > w.x + w.w || sy1 < w.y || sy0 > w.y + w.h) return; // off the picture: nothing to point at
  struct Item { const char* name; std::string text; bool primary; };
  std::vector<Item> items = {{"dup", "복제", false}, {"ground", "바닥에", true}};
  if (single && model.assets && InstanceRootOf(model.scene, model.Selection()[0]).empty()) items.push_back({"prefab", "프리팹", false});
  if (needPhysics) items.push_back({"physics", "물리", false});
  if (single) items.push_back({"script", "스크립트", false});
  items.push_back({"more", "⋯", false});
  const float fs = t.FontSize("overlay", 11), h = 24, pad = 10, gap = 2, grip = 12;
  float total = grip + 4;
  std::vector<float> widths;
  for (const Item& it : items) { widths.push_back(ui.Measure(fs, it.text) + pad * 2); total += widths.back() + gap; }
  total += 4 - gap;
  // Above the selection, centred; up past the gizmo if it would cover it; inside the view below the toolbar. When the
  // room above is too short (the pick near the top), below the pick and its gizmo instead.
  float bx = (sx0 + sx1) * 0.5f - total * 0.5f;
  float gx0 = 1e30f, gy0 = 1e30f, gx1 = -1e30f, gy1 = -1e30f;
  GizmoMode gm;
  GizmoFrame gf;
  GizmoView gv;
  if (CurrentGizmo(model, gm, gf, gv))
    for (int k = -1; k < 3; ++k) {
      float x, y;
      const glm::vec3 p = k < 0 ? gf.origin : gf.origin + gf.axes[k] * gf.size * 1.15f;
      if (!ProjectUI(p, x, y)) continue;
      gx0 = std::min(gx0, x - 10); gy0 = std::min(gy0, y - 10); gx1 = std::max(gx1, x + 10); gy1 = std::max(gy1, y + 10);
    }
  const bool gizmo = gx0 < gx1;
  bx = std::clamp(bx + quickOffset_.x, w.x + 6, std::max(w.x + 6, w.x + w.w - total - 6));
  const float top = topLimit + 4, bottomMost = std::max(top, w.y + w.h - h - 6);
  auto overGizmo = [&](float y) { return gizmo && bx < gx1 && bx + total > gx0 && y < gy1 && y + h > gy0; };
  float by = sy0 - h - 12;
  if (overGizmo(by)) by = gy0 - h - 6;
  if (by < top && quickOffset_.y == 0) { // no room above: below the pick (and its gizmo), if that fits
    const float below = std::max(sy1, gizmo && bx < gx1 && bx + total > gx0 ? gy1 : sy1) + 8;
    if (below <= bottomMost) by = below;
  }
  by = std::clamp(by + quickOffset_.y, top, bottomMost);
  quickRect_ = {bx, by, total, h};
  quickShown_ = true;
  b.Rect(bx, by, total, h, Fade(t.C("win"), 0.94f), t.N("radius-sm", 6), 1, t.C("line"));
  for (int k = 0; k < 3; ++k) // the grip: drag to move the row
    for (int j = 0; j < 2; ++j) b.Rect(bx + 5 + j * 4, by + 7 + k * 4, 2, 2, t.C("fg-dim"), 1);
  chips_.push_back({"qa.grip", bx, by, grip + 4, h});
  float x = bx + grip + 4;
  for (size_t i = 0; i < items.size(); ++i) {
    const Item& it = items[i];
    const std::string name = std::string("qa.") + it.name;
    const bool hot = hover_ && hoverX_ >= x && hoverX_ < x + widths[i] && hoverY_ >= by && hoverY_ < by + h;
    // the main action is light like the viewport bar's active tool, not orange (orange is Play and a dialog's OK)
    if (it.primary) b.Rect(x, by + 3, widths[i], h - 6, quickMainFill_ = Fade(t.C("fg"), hot ? 0.8f : 0.92f), t.N("radius-xs", 4));
    else if (hot) b.Rect(x, by + 3, widths[i], h - 6, t.C("raise-hover"), t.N("radius-xs", 4));
    ui.Text(x + pad, by + (h - fs) * 0.5f - 1, fs, it.primary ? t.C("ground") : t.C("fg"), it.text);
    chips_.push_back({name, x, by, widths[i], h});
    x += widths[i] + gap;
  }
}
}

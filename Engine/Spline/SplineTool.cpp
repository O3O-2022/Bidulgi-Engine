#include "Spline/SplineTool.h"
#include "Core/Command.h"
#include "Core/Log.h"
#include "Core/Reflection.h"
#include "Core/Space.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Scene/Components.h"
#include "Spline/SplineCurve.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>
#include <format>

namespace bdg {
namespace {
constexpr float kGrab = 9.f;          // UI units: points and handles
constexpr float kCurveGrab = 12.f;    // UI units: Alt + drag on the curve
constexpr float kRow = 22.f;

const Spline* SplineOf(const SceneObject* o) {
  const Component* c = o ? const_cast<SceneObject*>(o)->Find("Spline") : nullptr;
  return c ? static_cast<const Spline*>(c->data) : nullptr;
}
Color Alpha(Color c, float a) { return {c.r, c.g, c.b, a}; }
std::string Q(const std::string& s) { return "\"" + s + "\""; }
bool Run(EditorModel& m, const std::string& name, const std::string& target, const std::string& args) {
  Command c;
  c.name = name;
  c.target = target;
  c.args = args;
  std::string err;
  if (m.bus.Execute(c, &err)) return true;
  LogWarn("spline tool: {} failed: {}", name, err);
  return false;
}
void Ray(const Widget& v, const Camera3D& cam, float x, float y, glm::vec3& from, glm::vec3& dir) {
  const float aspect = std::max(v.w, 1.f) / std::max(v.h, 1.f);
  const glm::mat4 inv = glm::inverse(cam.Projection(aspect) * cam.View());
  const float nx = (x - v.x) / std::max(v.w, 1.f) * 2 - 1, ny = 1 - (y - v.y) / std::max(v.h, 1.f) * 2;
  const glm::vec4 a = inv * glm::vec4(nx, ny, -1, 1), b = inv * glm::vec4(nx, ny, 1, 1);
  from = glm::vec3(a) / a.w;
  dir = glm::normalize(glm::vec3(b) / b.w - from);
}
bool OnPlane(const glm::vec3& from, const glm::vec3& dir, float height, glm::vec3& hit) { // y = height
  if (std::abs(dir.y) < 1e-5f) return false;
  const float t = (height - from.y) / dir.y;
  if (t <= 0) return false;
  hit = from + dir * t;
  return true;
}
std::string PointsJson(const std::vector<SplinePoint>& pts) {
  Spline s;
  s.points = pts;
  std::string json;
  Registry::Get(&s, Spline::StaticType(), "points", json);
  return json;
}
} // namespace

std::string SplineTool::Target(const EditorModel& model) const {
  const SceneObject* o = model.scene.Find(model.Selected());
  return SplineOf(o) ? o->id : std::string();
}

bool SplineTool::SetPoints(EditorModel& model, const std::vector<SplinePoint>& points) {
  return Run(model, "set", object_, R"({"path":"Spline.points","value":)" + PointsJson(points) + "}");
}

bool SplineTool::Handle(const InputEvent& e, const Widget& view, const Camera3D& cam, EditorModel& model, const Surface& surface, const Project& project) {
  using T = InputEvent::Type;
  if (e.type == T::MouseMove) { mouseX_ = e.x; mouseY_ = e.y; }
  const std::string target = Target(model);
  if (target != object_ && drag_ == Drag::None) { object_ = target; selectedPoint = -1; }
  const SceneObject* so = model.scene.Find(object_);
  const Spline* sp = SplineOf(so);
  if (e.type == T::MouseDown && e.button == 1) {
    if (e.x < view.x || e.y < view.y || e.x >= view.x + view.w || e.y >= view.y + view.h) return false; // not in the view
    for (const Chip& c : chips_) // the panel
      if (e.x >= c.x && e.y >= c.y && e.x < c.x + c.w && e.y < c.y + c.h) return ChipClick(c.name, model) || true;
    glm::vec3 from, dir;
    Ray(view, cam, e.x, e.y, from, dir);
    if (sp) {
      const glm::mat4 W = model.scene.WorldMatrix(object_), inv = glm::inverse(W);
      const auto& pts = sp->points;
      auto grabbed = [&](const glm::vec3& world) {
        float x, y;
        return project(world, x, y) && std::hypot(x - e.x, y - e.y) <= kGrab;
      };
      // handles of the selected point, then the points
      if (selectedPoint >= 0 && selectedPoint < (int)pts.size()) {
        glm::vec3 tin, tout;
        ResolvedTangents(pts, sp->closed, (size_t)selectedPoint, tin, tout);
        const glm::vec3 p(pts[selectedPoint].position.x, pts[selectedPoint].position.y, pts[selectedPoint].position.z);
        for (int k = 0; k < 2; ++k)
          if (grabbed(glm::vec3(W * glm::vec4(p + (k ? tout : tin), 1.f)))) {
            drag_ = k ? Drag::TangentOut : Drag::TangentIn;
            dragHeight_ = glm::vec3(W * glm::vec4(p, 1.f)).y;
            model.bus.BeginGroup("스플라인 핸들 이동", "ui");
            group_ = true;
            return true;
          }
      }
      for (int i = (int)pts.size() - 1; i >= 0; --i) {
        const glm::vec3 w = glm::vec3(W * glm::vec4(pts[i].position.x, pts[i].position.y, pts[i].position.z, 1.f));
        if (!grabbed(w)) continue;
        selectedPoint = i;
        drag_ = Drag::Point;
        dragHeight_ = w.y;
        model.bus.BeginGroup("스플라인 점 이동", "ui");
        group_ = true;
        return true;
      }
      // Alt + drag on the curve: a new point there
      if (e.alt && pts.size() >= 2) {
        const SplineCurve curve = SplineCurve::Of(*sp, W);
        float bestD = -1, best = kCurveGrab;
        const float step = std::max(curve.Length() / 400.f, 0.05f);
        for (float d = 0; d <= curve.Length(); d += step) {
          float x, y;
          if (!project(curve.AtDistance(d), x, y)) continue;
          const float dist = std::hypot(x - e.x, y - e.y);
          if (dist < best) { best = dist; bestD = d; }
        }
        if (bestD >= 0) {
          float u;
          const int seg = curve.SegmentAt(bestD, u);
          SplinePoint np;
          const glm::vec3 l = glm::vec3(inv * glm::vec4(curve.AtDistance(bestD), 1.f));
          np.position = {l.x, l.y, l.z};
          // the neighbours' roll and scale, blended
          const SplinePoint& a = pts[(size_t)seg];
          const SplinePoint& b = pts[((size_t)seg + 1) % pts.size()];
          np.roll = a.roll + (b.roll - a.roll) * u;
          np.scale = {a.scale.x + (b.scale.x - a.scale.x) * u, a.scale.y + (b.scale.y - a.scale.y) * u};
          std::vector<SplinePoint> next = pts;
          next.insert(next.begin() + seg + 1, np);
          model.bus.BeginGroup("스플라인 점 끼워 넣기", "ui");
          group_ = true;
          SetPoints(model, next);
          selectedPoint = seg + 1;
          drag_ = Drag::Point;
          dragHeight_ = curve.AtDistance(bestD).y;
          ++inserted;
          return true;
        }
      }
      if (e.alt) return false; // Alt + drag elsewhere: the camera
    }
    if (e.alt) return false;
    // a click on the world: a new point (a new spline when none is selected)
    glm::vec3 hit(0.f);
    const bool snap = !sp || sp->snapToGround;
    bool ok = snap && surface(e.x, e.y, object_, hit);
    if (ok && sp) hit.y += sp->groundOffset;
    if (!ok) {
      float h = 0;
      if (sp && !sp->points.empty()) {
        const SplinePoint& last = sp->points[selectedPoint >= 0 && selectedPoint < (int)sp->points.size() ? (size_t)selectedPoint : sp->points.size() - 1];
        h = glm::vec3(model.scene.WorldMatrix(object_) * glm::vec4(last.position.x, last.position.y, last.position.z, 1.f)).y;
      }
      ok = OnPlane(from, dir, h, hit);
    }
    if (!ok) return true;
    if (!sp) { // a new spline object, its origin at the click
      const std::string id = model.scene.NewId();
      model.bus.BeginGroup("스플라인 만들기", "ui");
      bool made = Run(model, "add", "", std::format(R"({{"name":"Spline","id":{}}})", Q(id))) &&
                  Run(model, "set", id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", hit.x, hit.y, hit.z)) &&
                  Run(model, "addcomp", id, R"({"type":"Spline","value":{"points":[{"position":[0,0,0]}]}})");
      model.bus.EndGroup();
      if (made) {
        model.Select(id);
        object_ = id;
        selectedPoint = 0;
        ++added;
      }
      return true;
    }
    const glm::vec3 l = glm::vec3(glm::inverse(model.scene.WorldMatrix(object_)) * glm::vec4(hit, 1.f));
    SplinePoint np;
    np.position = {l.x, l.y, l.z};
    std::vector<SplinePoint> next = sp->points;
    int at = (int)next.size();
    if (selectedPoint == 0 && next.size() > 1 && !sp->closed) at = 0; // the start selected: grow from the start
    else if (!next.empty()) {
      const SplinePoint& from0 = next[(size_t)(at == 0 ? 0 : at - 1)];
      np.roll = from0.roll;
      np.scale = from0.scale;
    }
    next.insert(next.begin() + at, np);
    if (SetPoints(model, next)) {
      selectedPoint = at;
      ++added;
    }
    return true;
  }
  if (e.type == T::MouseMove && drag_ != Drag::None) {
    if (!sp || selectedPoint < 0 || selectedPoint >= (int)sp->points.size()) return true;
    glm::vec3 from, dir;
    Ray(view, cam, e.x, e.y, from, dir);
    const glm::mat4 W = model.scene.WorldMatrix(object_), inv = glm::inverse(W);
    std::vector<SplinePoint> next = sp->points;
    SplinePoint& p = next[(size_t)selectedPoint];
    glm::vec3 hit(0.f);
    if (drag_ == Drag::Point) {
      bool ok = sp->snapToGround && surface(e.x, e.y, object_, hit);
      if (ok) hit.y += sp->groundOffset;
      else ok = OnPlane(from, dir, dragHeight_, hit);
      if (!ok) return true;
      const glm::vec3 l = glm::vec3(inv * glm::vec4(hit, 1.f));
      p.position = {l.x, l.y, l.z};
    } else {
      if (!OnPlane(from, dir, dragHeight_, hit)) return true;
      const glm::vec3 pos(p.position.x, p.position.y, p.position.z);
      glm::vec3 t = glm::vec3(inv * glm::vec4(hit, 1.f)) - pos;
      if (drag_ == Drag::TangentIn) t = -t; // stored as the outgoing direction below
      if (p.mode != SplineTangent::Bezier) { // keep the handle lengths the point had
        glm::vec3 ti, to;
        ResolvedTangents(sp->points, sp->closed, (size_t)selectedPoint, ti, to);
        p.mode = SplineTangent::Bezier;
        p.tangentIn = {ti.x, ti.y, ti.z};
        p.tangentOut = {to.x, to.y, to.z};
      }
      if (drag_ == Drag::TangentOut) {
        p.tangentOut = {t.x, t.y, t.z};
        const float len = glm::length(glm::vec3(p.tangentIn.x, p.tangentIn.y, p.tangentIn.z));
        const glm::vec3 m = glm::length(t) > 1e-5f ? -glm::normalize(t) * len : glm::vec3(0);
        p.tangentIn = {m.x, m.y, m.z}; // mirrored direction, its own length
      } else {
        p.tangentIn = {-t.x, -t.y, -t.z};
        const float len = glm::length(glm::vec3(p.tangentOut.x, p.tangentOut.y, p.tangentOut.z));
        const glm::vec3 m = glm::length(t) > 1e-5f ? glm::normalize(t) * len : glm::vec3(0);
        p.tangentOut = {m.x, m.y, m.z};
      }
    }
    if (SetPoints(model, next)) ++moved;
    return true;
  }
  if (e.type == T::MouseUp && e.button == 1 && drag_ != Drag::None) {
    drag_ = Drag::None;
    if (group_) model.bus.EndGroup();
    group_ = false;
    return true;
  }
  return false;
}

std::vector<SplineTool::Chip> SplineTool::Chips(const UIContext& ui, const Widget& view, const Spline* s, float rightEdge) const {
  std::vector<Chip> out;
  overflow_.clear();
  if (!s) return out;
  const bool havePoint = selectedPoint >= 0 && selectedPoint < (int)s->points.size();
  const SplineTangent mode = havePoint ? s->points[(size_t)selectedPoint].mode : SplineTangent::Auto;
  // one compact row under the Scene view's toolbar; what does not fit goes into "»"
  struct Item { std::string name, label, tip; bool on; int group; };
  std::vector<Item> items;
  items.push_back({"info", havePoint ? std::format("점 {} / {}", selectedPoint + 1, s->points.size()) : std::format("점 {}개", s->points.size()),
                   "클릭: 점 추가 · Alt+드래그: 곡선에 끼워 넣기 · 점·핸들 드래그: 이동", false, 0});
  if (havePoint) {
    items.push_back({"auto", "Auto", "자동: 이웃 점을 지나는 부드러운 곡선", mode == SplineTangent::Auto, 1});
    items.push_back({"bezier", "Bezier", "베지어: 핸들로 모양을 잡습니다", mode == SplineTangent::Bezier, 1});
    items.push_back({"linear", "Linear", "직선: 이웃 점까지 곧게", mode == SplineTangent::Linear, 1});
  }
  items.push_back({"scatter", "배치", "SplineScatter 설정대로 곡선을 따라 프리팹을 놓습니다", false, 2});
  items.push_back({"loop", "Loop", "닫힌 곡선: 끝 점을 첫 점에 잇습니다", s->closed, 3});
  if (havePoint) {
    items.push_back({"roll-", "Roll −", "기울기 −15° (선택한 점)", false, 4});
    items.push_back({"roll+", "Roll +", "기울기 +15° (선택한 점)", false, 4});
    items.push_back({"scale-", "Scale −", "폭·높이 배율 −0.25 (선택한 점)", false, 5});
    items.push_back({"scale+", "Scale +", "폭·높이 배율 +0.25 (선택한 점)", false, 5});
    items.push_back({"delete", "점 삭제", "선택한 점을 지웁니다", false, 6});
  }
  const float fs = ui.Tokens().FontSize("overlay", 11), moreW = 26;
  const float right = std::min(view.x + view.w - 8, rightEdge), y = view.y + 36;
  float x = view.x + 8;
  int lastGroup = -1;
  for (size_t i = 0; i < items.size(); ++i) {
    const Item& it = items[i];
    const float w = ui.Measure(fs, it.label) + 18;
    const float gap = lastGroup < 0 ? 0.f : it.group == lastGroup ? 2.f : 6.f;
    const bool lastOne = i + 1 == items.size();
    if (overflow_.empty() && x + gap + w + (lastOne ? 0.f : moreW + 6) <= right) {
      out.push_back({it.name, it.label, it.tip, x + gap, y, w, kRow, it.on});
      x += gap + w;
      lastGroup = it.group;
    } else {
      overflow_.push_back({it.name, it.label, it.tip, 0, 0, 0, 0, it.on});
    }
  }
  if (!overflow_.empty()) out.push_back({"more", "»", "나머지 도구", x + 6, y, moreW, kRow, false});
  return out;
}

bool SplineTool::ChipClick(const std::string& name, EditorModel& model) {
  const Spline* sp = SplineOf(model.scene.Find(object_));
  if (!sp) return false;
  if (name == "more") { // what did not fit in the row
    if (!ui_) return false;
    std::vector<UIContext::MenuItem> items;
    EditorModel* m = &model;
    for (const Chip& c : overflow_)
      if (c.name != "info") items.push_back({c.label, [this, m, n = c.name] { ChipClick(n, *m); }, true, c.on});
    for (const Chip& c : chips_)
      if (c.name == "more") ui_->OpenMenu(c.x, c.y + c.h + 2, std::move(items));
    return true;
  }
  if (name == "info") return true;
  if (name == "loop") return Run(model, "set", object_, std::format(R"({{"path":"Spline.closed","value":{}}})", sp->closed ? "false" : "true"));
  if (name == "scatter") return Scatter(model, object_) >= 0;
  if (selectedPoint < 0 || selectedPoint >= (int)sp->points.size()) return false;
  std::vector<SplinePoint> next = sp->points;
  SplinePoint& p = next[(size_t)selectedPoint];
  if (name == "auto") p.mode = SplineTangent::Auto;
  else if (name == "linear") p.mode = SplineTangent::Linear;
  else if (name == "bezier") {
    if (p.mode != SplineTangent::Bezier) { // start from the handles it has now
      glm::vec3 ti, to;
      ResolvedTangents(sp->points, sp->closed, (size_t)selectedPoint, ti, to);
      p.tangentIn = {ti.x, ti.y, ti.z};
      p.tangentOut = {to.x, to.y, to.z};
    }
    p.mode = SplineTangent::Bezier;
  } else if (name == "roll-" || name == "roll+") p.roll = std::clamp(p.roll + (name == "roll+" ? 15.f : -15.f), -180.f, 180.f);
  else if (name == "scale-" || name == "scale+") {
    const float d = name == "scale+" ? 0.25f : -0.25f;
    p.scale = {std::max(p.scale.x + d, 0.05f), std::max(p.scale.y + d, 0.05f)};
  } else if (name == "delete") {
    next.erase(next.begin() + selectedPoint);
    selectedPoint = std::min(selectedPoint, (int)next.size() - 1);
  } else return false;
  return SetPoints(model, next);
}

void SplineTool::DrawSelected(UIContext& ui, const EditorModel& model, const Project& project) {
  Batch2D& b = ui.Batch();
  const Color c = Alpha(ui.Tokens().C("accent"), 0.9f);
  for (const std::string& id : model.Selection()) {
    const Spline* sp = SplineOf(model.scene.Find(id));
    if (!sp) continue;
    const SplineCurve curve = SplineCurve::Of(*sp, model.scene.WorldMatrix(id));
    float px = 0, py = 0;
    bool have = false;
    for (const glm::vec3& p : curve.Polyline(std::max(curve.Length() / 200.f, 0.1f))) {
      float x, y;
      const bool ok = project(p, x, y);
      if (ok && have) b.Line(px, py, x, y, 2.f, c);
      px = x;
      py = y;
      have = ok;
    }
  }
}

void SplineTool::Draw(UIContext& ui, const Widget& view, const EditorModel& model, const Project& project, float rightEdge) const {
  Batch2D& b = ui.Batch();
  const Theme& t = ui.Tokens();
  // every spline faintly; the edited one with its points and handles
  std::vector<std::string> stack(model.scene.Roots().begin(), model.scene.Roots().end());
  while (!stack.empty()) {
    const SceneObject* o = model.scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.begin(), o->children.end());
    const Spline* sp = SplineOf(o);
    if (!sp) continue;
    const bool editing = o->id == Target(model);
    const glm::mat4 W = model.scene.WorldMatrix(o->id);
    const SplineCurve curve = SplineCurve::Of(*sp, W);
    const Color lc = editing ? t.C("accent") : Alpha(t.C("fg-dim"), 0.7f);
    float px = 0, py = 0;
    bool have = false;
    for (const glm::vec3& p : curve.Polyline(std::max(curve.Length() / 300.f, 0.1f))) {
      float x, y;
      const bool ok = project(p, x, y);
      if (ok && have) b.Line(px, py, x, y, editing ? 3.f : 1.5f, lc);
      px = x;
      py = y;
      have = ok;
    }
    if (!editing) continue;
    for (size_t i = 0; i < sp->points.size(); ++i) {
      const glm::vec3 pl(sp->points[i].position.x, sp->points[i].position.y, sp->points[i].position.z);
      float x, y;
      if (!project(glm::vec3(W * glm::vec4(pl, 1.f)), x, y)) continue;
      const bool sel = (int)i == selectedPoint;
      if (sel) { // handles
        glm::vec3 tin, tout;
        ResolvedTangents(sp->points, sp->closed, i, tin, tout);
        for (const glm::vec3& h : {tin, tout}) {
          float hx, hy;
          if (!project(glm::vec3(W * glm::vec4(pl + h, 1.f)), hx, hy)) continue;
          b.Line(x, y, hx, hy, 1.5f, t.C("fg"));
          b.Rect(hx - 4, hy - 4, 8, 8, t.C("warn"), 4, 1, t.C("sunk"));
        }
      }
      const float r = sel ? 6.f : 5.f;
      b.Rect(x - r, y - r, 2 * r, 2 * r, sel ? t.C("warn") : t.C("fg"), 2, 1.5f, t.C("sunk"));
    }
  }
  // the point row
  ui_ = &ui;
  const SceneObject* target = model.scene.Find(Target(model));
  chips_ = Chips(ui, view, SplineOf(target), rightEdge);
  const float fs = t.FontSize("overlay", 11);
  const Chip* hover = nullptr;
  for (const Chip& c : chips_) {
    const bool info = c.name == "info";
    b.Rect(c.x, c.y, c.w, c.h, info ? Alpha(t.C("win"), 0.92f) : c.on ? Alpha(t.C("accent"), 0.9f) : Alpha(t.C("win"), 0.85f), t.N("radius-md", 4), 1, t.C("line"));
    const Color fg = c.on ? t.C("on-accent") : info ? t.C("fg-dim") : t.C("fg");
    const float tw = ui.Measure(fs, c.label);
    ui.Text(c.x + std::max((c.w - tw) * 0.5f, 4.f), c.y + 4, fs, fg, c.label);
    if (mouseX_ >= c.x && mouseY_ >= c.y && mouseX_ < c.x + c.w && mouseY_ < c.y + c.h) hover = &c;
  }
  if (hover) { // its Korean tooltip, under the row
    const float tw = ui.Measure(fs, hover->tip) + 16;
    const float x = std::clamp(hover->x, view.x + 4, std::max(view.x + 4, view.x + view.w - tw - 4));
    b.Rect(x, hover->y + kRow + 4, tw, kRow, Alpha(t.C("sunk"), 0.95f), t.N("radius-md", 4), 1, t.C("line"));
    ui.Text(x + 8, hover->y + kRow + 8, fs, t.C("fg"), hover->tip);
  }
}

bool SplineTool::ChipCenter(const std::string& name, float& x, float& y) const {
  for (const Chip& c : chips_)
    if (c.name == name) {
      x = c.x + c.w * 0.5f;
      y = c.y + c.h * 0.5f;
      return true;
    }
  return false;
}

bool SplineTool::PanelFits(const Widget& view) const {
  for (const Chip& c : chips_)
    if (c.x < view.x || c.y < view.y || c.x + c.w > view.x + view.w + 0.5f || c.y + c.h > view.y + view.h + 0.5f) return false;
  return !chips_.empty();
}

int SplineTool::Scatter(EditorModel& model, const std::string& id) {
  SceneObject* o = model.scene.Find(id);
  const Spline* sp = SplineOf(o);
  const Component* sc = o ? o->Find("SplineScatter") : nullptr;
  if (!sp) return -1;
  SplineScatter settings;
  if (sc) settings = *static_cast<const SplineScatter*>(sc->data);
  const std::vector<SplinePlacement> places = ScatterAlong(SplineCurve::Of(*sp), settings); // object space: children
  model.bus.BeginGroup("스플라인 배치: " + o->name, "ui");
  if (!sc) Run(model, "addcomp", id, R"({"type":"SplineScatter"})");
  for (const std::string& child : std::vector<std::string>(o->children))
    if (const SceneObject* c = model.scene.Find(child); c && c->name == "Scatter") Run(model, "del", child, "{}");
  const std::string group = model.scene.NewId();
  Run(model, "add", "", std::format(R"({{"name":"Scatter","id":{},"parent":{}}})", Q(group), Q(id)));
  int placed = 0;
  for (size_t i = 0; i < places.size() && i < 500; ++i) {
    const SplinePlacement& p = places[i];
    const Vec3 rot = space::QuatToEulerDegrees(p.rotation);
    const std::string cid = model.scene.NewId();
    bool ok;
    if (!settings.prefab.empty())
      ok = Run(model, "addprefab", "", std::format(R"({{"prefab":{},"id":{},"parent":{},"pos":[{},{},{}]}})", Q(settings.prefab), Q(cid), Q(group), p.position.x, p.position.y, p.position.z));
    else
      ok = Run(model, "add", "", std::format(R"({{"name":"Piece","id":{},"parent":{}}})", Q(cid), Q(group))) &&
           Run(model, "set", cid, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", p.position.x, p.position.y, p.position.z)) &&
           Run(model, "addcomp", cid, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":{}}}}})", Q(settings.mesh)));
    if (!ok) break;
    Run(model, "set", cid, std::format(R"({{"path":"Transform.rotation","value":[{},{},{}]}})", rot.x, rot.y, rot.z));
    if (!(settings.scale == Vec3{1.f, 1.f, 1.f}))
      Run(model, "set", cid, std::format(R"({{"path":"Transform.scale","value":[{},{},{}]}})", settings.scale.x, settings.scale.y, settings.scale.z));
    ++placed;
  }
  model.bus.EndGroup();
  LogInfo("spline: scattered {} along {} ({})", placed, o->name, id);
  return placed;
}

void SplineTool::RunPendingScatters(EditorModel& model) {
  std::vector<std::string> todo;
  std::vector<std::string> stack(model.scene.Roots().begin(), model.scene.Roots().end());
  while (!stack.empty()) {
    SceneObject* o = model.scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.begin(), o->children.end());
    if (Component* c = o->Find("SplineScatter"); c && static_cast<SplineScatter*>(c->data)->pending > 0) {
      static_cast<SplineScatter*>(c->data)->pending = 0;
      todo.push_back(o->id);
    }
  }
  for (const std::string& id : todo) Scatter(model, id);
}

} // namespace bdg

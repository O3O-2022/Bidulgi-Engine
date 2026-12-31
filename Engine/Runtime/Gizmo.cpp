#include "Runtime/Gizmo.h"
#include "Render2D/Batch2D.h"
#include "UI/Theme.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace bdg {
namespace {
constexpr int kRingSegments = 64;
const float kPi = 3.14159265f;

int AxisIndex(GizmoHandle h) { return h == GizmoHandle::X ? 0 : h == GizmoHandle::Y ? 1 : h == GizmoHandle::Z ? 2 : -1; }
// Plane handles: normal axis and the two axes spanning the square.
int PlaneNormal(GizmoHandle h) { return h == GizmoHandle::YZ ? 0 : h == GizmoHandle::XZ ? 1 : h == GizmoHandle::XY ? 2 : -1; }

float SegDist(const glm::vec2& p, const glm::vec2& a, const glm::vec2& b) {
  glm::vec2 ab = b - a;
  float t = glm::dot(ab, ab) > 0 ? std::clamp(glm::dot(p - a, ab) / glm::dot(ab, ab), 0.f, 1.f) : 0.f;
  return glm::length(p - (a + ab * t));
}

float Cross2(const glm::vec2& a, const glm::vec2& b) { return a.x * b.y - a.y * b.x; }

bool InQuad(const glm::vec2& p, const glm::vec2 q[4]) {
  float s = 0;
  for (int i = 0; i < 4; ++i) {
    float c = Cross2(q[(i + 1) % 4] - q[i], p - q[i]);
    if (c != 0) {
      if (s != 0 && (c > 0) != (s > 0)) return false;
      s = c;
    }
  }
  return true;
}

float QuadArea(const glm::vec2 q[4]) { return std::fabs(Cross2(q[2] - q[0], q[3] - q[1])) * 0.5f; }

glm::vec3 RingPoint(const GizmoFrame& f, int axis, float theta, float radiusScale = 1.f) {
  glm::vec3 u = f.axes[(axis + 1) % 3], w = f.axes[(axis + 2) % 3];
  return f.origin + (u * std::cos(theta) + w * std::sin(theta)) * f.size * radiusScale;
}

void PlaneCorners(const GizmoFrame& f, int normal, glm::vec3 out[4]) {
  glm::vec3 u = f.axes[(normal + 1) % 3], w = f.axes[(normal + 2) % 3];
  const float a = 0.25f * f.size, b = 0.5f * f.size;
  out[0] = f.origin + u * a + w * a;
  out[1] = f.origin + u * b + w * a;
  out[2] = f.origin + u * b + w * b;
  out[3] = f.origin + u * a + w * b;
}

glm::vec3 CameraForward(const Camera3D& c) { return glm::normalize(c.target - c.position); }

float ViewRingPixels(const GizmoFrame& f, const GizmoView& v) {
  glm::vec3 right = glm::normalize(glm::cross(CameraForward(v.camera), glm::vec3(0, 1, 0)));
  if (!std::isfinite(right.x)) right = {1, 0, 0};
  glm::vec2 o, r;
  if (!v.Project(f.origin, o) || !v.Project(f.origin + right * f.size * 1.2f, r)) return 0;
  return glm::length(r - o);
}

// Screen angle of the mouse around the projected origin, counter-clockwise in degrees (screen y points down).
float ScreenAngle(const GizmoView& v, const glm::vec3& origin, const glm::vec2& m) {
  glm::vec2 o;
  if (!v.Project(origin, o)) return 0;
  return glm::degrees(std::atan2(-(m.y - o.y), m.x - o.x));
}

bool RayPlane(const glm::vec3& ro, const glm::vec3& rd, const glm::vec3& p, const glm::vec3& n, glm::vec3& hit) {
  float den = glm::dot(rd, n);
  if (std::fabs(den) < 1e-4f) return false;
  float t = glm::dot(p - ro, n) / den;
  if (t < 0) return false;
  hit = ro + rd * t;
  return true;
}

// Parameter s of the point on the line origin + s * axis closest to the ray (axis and dir unit length).
bool ClosestOnAxis(const glm::vec3& origin, const glm::vec3& axis, const glm::vec3& ro, const glm::vec3& rd, float& s) {
  glm::vec3 w0 = origin - ro;
  float b = glm::dot(axis, rd), den = 1.f - b * b;
  if (den < 1e-4f) return false; // looking straight down the axis
  s = (b * glm::dot(rd, w0) - glm::dot(axis, w0)) / den;
  return true;
}

float Snap(float v, float step) { return std::round(v / step) * step; }
}

bool GizmoView::Project(const glm::vec3& p, glm::vec2& out) const {
  glm::vec4 c = camera.Projection(w / std::max(h, 1e-3f)) * camera.View() * glm::vec4(p, 1.f);
  if (c.w <= 1e-6f) return false;
  out = {x + (c.x / c.w * 0.5f + 0.5f) * w, y + (0.5f - c.y / c.w * 0.5f) * h};
  return true;
}

void GizmoView::Ray(const glm::vec2& s, glm::vec3& origin, glm::vec3& dir) const {
  glm::mat4 inv = glm::inverse(camera.Projection(w / std::max(h, 1e-3f)) * camera.View());
  float nx = (s.x - x) / w * 2.f - 1.f, ny = 1.f - (s.y - y) / h * 2.f;
  glm::vec4 a = inv * glm::vec4(nx, ny, -1, 1), b = inv * glm::vec4(nx, ny, 1, 1);
  origin = glm::vec3(a) / a.w;
  dir = glm::normalize(glm::vec3(b) / b.w - origin);
}

GizmoFrame MakeGizmoFrame(const GizmoView& v, const glm::vec3& origin, const glm::mat3& axes) {
  GizmoFrame f;
  f.origin = origin;
  for (int i = 0; i < 3; ++i) f.axes[i] = glm::normalize(axes[i]);
  float depth = std::max(glm::dot(origin - v.camera.position, CameraForward(v.camera)), 1e-3f);
  float worldPerPixel = v.camera.orthoSize > 0.f ? 2.f * v.camera.orthoSize / std::max(v.h, 1.f)
                                                 : 2.f * depth * std::tan(glm::radians(v.camera.fovY * 0.5f)) / std::max(v.h, 1.f);
  f.size = kGizmoPixels * worldPerPixel;
  return f;
}

GizmoHandle GizmoHit(GizmoMode mode, const GizmoFrame& f, const GizmoView& v, const glm::vec2& m) {
  glm::vec2 o;
  if (!v.Project(f.origin, o)) return GizmoHandle::None;
  const GizmoHandle axisHandles[3] = {GizmoHandle::X, GizmoHandle::Y, GizmoHandle::Z};
  GizmoHandle best = GizmoHandle::None;
  float bestD = 7.f;
  if (mode == GizmoMode::Rotate) {
    for (int i = 0; i < 3; ++i) {
      glm::vec2 prev;
      bool havePrev = v.Project(RingPoint(f, i, 0), prev);
      for (int k = 1; k <= kRingSegments; ++k) {
        glm::vec2 cur;
        bool haveCur = v.Project(RingPoint(f, i, 2 * kPi * k / kRingSegments), cur);
        if (havePrev && haveCur) {
          float d = SegDist(m, prev, cur);
          if (d < bestD) { bestD = d; best = axisHandles[i]; }
        }
        prev = cur;
        havePrev = haveCur;
      }
    }
    if (best != GizmoHandle::None) return best;
    float r = ViewRingPixels(f, v);
    return r > 0 && std::fabs(glm::length(m - o) - r) < 7.f ? GizmoHandle::View : GizmoHandle::None;
  }
  if (glm::length(m - o) < (mode == GizmoMode::Scale ? 10.f : 9.f)) return GizmoHandle::Center;
  for (int i = 0; i < 3; ++i) {
    glm::vec2 tip;
    if (!v.Project(f.origin + f.axes[i] * f.size, tip) || glm::length(tip - o) < 8.f) continue; // axis points at us
    float d = SegDist(m, o + (tip - o) * 0.2f, tip + glm::normalize(tip - o) * 4.f);
    if (d < bestD) { bestD = d; best = axisHandles[i]; }
  }
  if (best != GizmoHandle::None || mode != GizmoMode::Move) return best;
  const GizmoHandle planes[3] = {GizmoHandle::YZ, GizmoHandle::XZ, GizmoHandle::XY};
  for (int n = 0; n < 3; ++n) {
    glm::vec3 c[4];
    PlaneCorners(f, n, c);
    glm::vec2 q[4];
    bool ok = true;
    for (int k = 0; k < 4; ++k) ok = ok && v.Project(c[k], q[k]);
    if (ok && QuadArea(q) > 30.f && InQuad(m, q)) return planes[n];
  }
  return GizmoHandle::None;
}

bool GizmoHandlePoint(GizmoMode mode, GizmoHandle h, const GizmoFrame& f, const GizmoView& v, glm::vec2& out) {
  glm::vec2 o;
  if (!v.Project(f.origin, o)) return false;
  if (h == GizmoHandle::Center) { out = o; return true; }
  int a = AxisIndex(h);
  if (mode == GizmoMode::Rotate && h == GizmoHandle::View) {
    out = o + glm::vec2(ViewRingPixels(f, v), 0);
    return true;
  }
  if (mode == GizmoMode::Rotate && a >= 0) { // front-facing ring point, as far as possible from the other rings
    glm::vec3 toCam = glm::normalize(v.camera.position - f.origin);
    float bestScore = -1e9f;
    for (int k = 0; k < kRingSegments; ++k) {
      glm::vec3 p = RingPoint(f, a, 2 * kPi * k / kRingSegments);
      glm::vec2 s;
      if (!v.Project(p, s) || glm::dot(p - f.origin, toCam) < 0) continue;
      float sep = 1e9f;
      for (int other = 0; other < 3; ++other) {
        if (other == a) continue;
        for (int j = 0; j < kRingSegments; ++j) {
          glm::vec2 q;
          if (v.Project(RingPoint(f, other, 2 * kPi * j / kRingSegments), q)) sep = std::min(sep, glm::length(q - s));
        }
      }
      if (sep > bestScore) { bestScore = sep; out = s; }
    }
    return bestScore > 0;
  }
  if (a >= 0) {
    glm::vec2 tip;
    if (!v.Project(f.origin + f.axes[a] * f.size, tip)) return false;
    out = o + (tip - o) * (mode == GizmoMode::Scale ? 0.8f : 0.7f);
    return true;
  }
  int n = PlaneNormal(h);
  if (n < 0) return false;
  glm::vec3 c[4];
  PlaneCorners(f, n, c);
  return v.Project((c[0] + c[2]) * 0.5f, out);
}

bool GizmoDrag::Begin(GizmoMode mode, GizmoHandle handle, const GizmoFrame& frame, const GizmoView& view, const glm::vec2& mouse) {
  mode_ = mode;
  handle_ = handle;
  frame_ = frame;
  view_ = view;
  start_ = mouse;
  glm::vec3 ro, rd;
  view.Ray(mouse, ro, rd);
  int a = AxisIndex(handle);
  if (mode == GizmoMode::Move) {
    if (a >= 0) {
      axis_ = frame.axes[a];
      return ClosestOnAxis(frame.origin, axis_, ro, rd, startParam_);
    }
    int n = PlaneNormal(handle);
    planeNormal_ = n >= 0 ? frame.axes[n] : CameraForward(view.camera);
    return RayPlane(ro, rd, frame.origin, planeNormal_, startHit_);
  }
  if (mode == GizmoMode::Rotate) {
    axis_ = a >= 0 ? frame.axes[a] : -CameraForward(view.camera);
    startAngle_ = ScreenAngle(view, frame.origin, mouse);
    return a >= 0 || handle == GizmoHandle::View;
  }
  axis_ = a >= 0 ? frame.axes[a] : glm::vec3(0);
  return a >= 0 || handle == GizmoHandle::Center;
}

GizmoDelta GizmoDrag::Update(const glm::vec2& mouse, bool snap, const SnapSettings& steps) const {
  GizmoDelta d;
  glm::vec3 ro, rd;
  view_.Ray(mouse, ro, rd);
  int a = AxisIndex(handle_);
  if (mode_ == GizmoMode::Move) {
    if (a >= 0) {
      float s;
      if (!ClosestOnAxis(frame_.origin, axis_, ro, rd, s)) return d;
      float t = s - startParam_;
      int world = -1; // a world axis: land on the grid there
      for (int i = 0; i < 3; ++i)
        if (std::abs(std::abs(axis_[i]) - 1.f) < 1e-5f) world = i;
      if (snap && world >= 0) d.move = SnapMoveToGrid(frame_.origin, axis_ * t, glm::bvec3(world == 0, world == 1, world == 2), steps.move);
      else d.move = axis_ * (snap ? Snap(t, steps.move) : t);
    } else {
      glm::vec3 hit;
      if (!RayPlane(ro, rd, frame_.origin, planeNormal_, hit)) return d;
      glm::vec3 move = hit - startHit_;
      const bool worldAxes = handle_ == GizmoHandle::Center || frame_.axes == glm::mat3(1.f);
      if (snap && worldAxes) { // land on the grid on the axes this handle moves along
        glm::bvec3 moved = handle_ == GizmoHandle::XY ? glm::bvec3(true, true, false) : handle_ == GizmoHandle::YZ ? glm::bvec3(false, true, true)
                         : handle_ == GizmoHandle::XZ ? glm::bvec3(true, false, true) : glm::greaterThan(glm::abs(move), glm::vec3(1e-4f));
        move = SnapMoveToGrid(frame_.origin, move, moved, steps.move);
      } else if (snap) { // round along the frame axes
        glm::vec3 local = glm::transpose(frame_.axes) * move;
        move = frame_.axes * glm::vec3(Snap(local.x, steps.move), Snap(local.y, steps.move), Snap(local.z, steps.move));
      }
      d.move = move;
    }
    return d;
  }
  if (mode_ == GizmoMode::Rotate) {
    float delta = ScreenAngle(view_, frame_.origin, mouse) - startAngle_;
    while (delta > 180.f) delta -= 360.f;
    while (delta <= -180.f) delta += 360.f;
    // Counter-clockwise on screen is a positive turn when the axis points toward the viewer (right-hand rule).
    if (glm::dot(axis_, view_.camera.position - frame_.origin) < 0) delta = -delta;
    if (snap) delta = Snap(delta, steps.rotate);
    d.angle = delta;
    d.rotate = glm::angleAxis(glm::radians(delta), glm::normalize(axis_));
    return d;
  }
  glm::vec2 o;
  if (!view_.Project(frame_.origin, o)) return d;
  float factor = 1.f;
  if (a >= 0) {
    glm::vec2 tip;
    if (!view_.Project(frame_.origin + frame_.axes[a] * frame_.size, tip) || glm::length(tip - o) < 1.f) return d;
    glm::vec2 u = glm::normalize(tip - o);
    factor = 1.f + glm::dot(mouse - start_, u) / glm::length(tip - o);
  } else {
    factor = 1.f + ((mouse.x - start_.x) - (mouse.y - start_.y)) / kGizmoPixels;
  }
  if (snap) factor = Snap(factor, steps.scale);
  factor = std::max(factor, 0.01f);
  if (a >= 0) d.scale[a] = factor;
  else d.scale = glm::vec3(factor);
  return d;
}

namespace {
// A small solid drawn as shaded faces over the picture: real 3D shapes (they turn and foreshorten with the view) without
// a render pass of their own. Faces turned away are dropped; `lit` shades by the face's normal.
struct SolidPainter {
  Batch2D& b;
  const GizmoView& v;
  glm::vec3 light;

  Color Lit(const Color& c, const glm::vec3& normal) const {
    const float k = glm::clamp(0.72f + 0.45f * glm::dot(normal, light), 0.5f, 1.15f);
    return {std::min(1.f, c.r * k), std::min(1.f, c.g * k), std::min(1.f, c.b * k), c.a};
  }
  // Corners counter-clockwise from outside (n = 3 or 4). A thin line along the face's edges softens the outline.
  void Face(const glm::vec3* p, int n, const glm::vec3& normal, const Color& c) const {
    glm::vec2 q[4];
    for (int k = 0; k < n; ++k)
      if (!v.Project(p[k], q[k])) return;
    if (n == 3) q[3] = q[2];
    float area = 0;
    for (int k = 0; k < 4; ++k) area += q[k].x * q[(k + 1) % 4].y - q[(k + 1) % 4].x * q[k].y;
    if (area >= 0) return; // screen y points down: a face towards the camera runs clockwise in these numbers
    const Color lit = Lit(c, normal);
    const float pts[4][2] = {{q[0].x, q[0].y}, {q[1].x, q[1].y}, {q[2].x, q[2].y}, {q[3].x, q[3].y}};
    b.Quad(pts, lit);
    for (int k = 0; k < n; ++k) b.Line(q[k].x, q[k].y, q[(k + 1) % n].x, q[(k + 1) % n].y, 0.6f, lit);
  }
  // Cone from its base centre along `dir` (unit), u and w across it.
  void Cone(const glm::vec3& base, const glm::vec3& dir, const glm::vec3& u, const glm::vec3& w, float radius, float length, const Color& c) const {
    constexpr int kSides = 20;
    auto rim = [&](int k) { const float a = 2 * kPi * k / kSides; return u * std::cos(a) + w * std::sin(a); };
    const glm::vec3 tip = base + dir * length;
    for (int k = 0; k < kSides; ++k) { // the flat end
      const glm::vec3 p[3] = {base, base + rim(k + 1) * radius, base + rim(k) * radius};
      Face(p, 3, -dir, c);
    }
    for (int k = 0; k < kSides; ++k) {
      const glm::vec3 p[3] = {base + rim(k) * radius, base + rim(k + 1) * radius, tip};
      Face(p, 3, glm::normalize(glm::normalize(rim(k) + rim(k + 1)) * length + dir * radius), c);
    }
  }
  void Box(const glm::vec3& centre, const glm::mat3& axes, float half, const Color& c) const {
    for (int i = 0; i < 3; ++i)
      for (float side : {-1.f, 1.f}) {
        const glm::vec3 n = axes[i] * side, a = axes[(i + 1) % 3] * half, e = axes[(i + 2) % 3] * (half * side), m = centre + n * half;
        const glm::vec3 p[4] = {m - a - e, m + a - e, m + a + e, m - a + e};
        Face(p, 4, n, c);
      }
  }
};
} // namespace

void DrawGizmo(Batch2D& b, const Theme& t, GizmoMode mode, const GizmoFrame& f, const GizmoView& v, GizmoHandle hot) {
  glm::vec2 o;
  if (!v.Project(f.origin, o)) return;
  const Color hotColor = t.C("gizmo-hot"); // the handle under the mouse
  const Color base[3] = {t.C("axis-x"), t.C("axis-y"), t.C("axis-z")};
  const GizmoHandle axisHandles[3] = {GizmoHandle::X, GizmoHandle::Y, GizmoHandle::Z};
  const glm::vec3 toCam = glm::normalize(v.camera.position - f.origin);
  auto colorOf = [&](int i) { return hot == axisHandles[i] ? hotColor : base[i]; };
  if (mode == GizmoMode::Rotate) {
    const float r = ViewRingPixels(f, v);
    const Color viewColor = hot == GizmoHandle::View ? hotColor : Color{t.C("fg").r, t.C("fg").g, t.C("fg").b, 0.8f};
    float pts[kRingSegments + 1][2];
    for (int k = 0; k <= kRingSegments; ++k) { // outer view ring
      const float a = 2 * kPi * (k % kRingSegments) / kRingSegments;
      pts[k][0] = o.x + std::cos(a) * r, pts[k][1] = o.y + std::sin(a) * r;
    }
    b.Strip(pts, kRingSegments + 1, 1.5f, viewColor);
    for (const bool front : {false, true}) // the far halves first, thin and faint
      for (int i = 0; i < 3; ++i) {
        const Color c = colorOf(i);
        auto isFront = [&](int k) {
          return glm::dot((RingPoint(f, i, 2 * kPi * k / kRingSegments) + RingPoint(f, i, 2 * kPi * (k + 1) / kRingSegments)) * 0.5f - f.origin, toCam) >= -1e-4f * f.size;
        };
        int start = 0; // begin where a run starts, so a half ring is one strip
        while (start < kRingSegments && !(isFront(start) == front && isFront(start + kRingSegments - 1) != front)) ++start;
        if (start == kRingSegments) start = 0;
        int n = 0;
        auto flush = [&] {
          if (n > 1) b.Strip(pts, n, front ? 3.f : 1.2f, front ? c : Color{c.r, c.g, c.b, 0.3f});
          n = 0;
        };
        for (int j = 0; j < kRingSegments; ++j) {
          const int k = start + j;
          glm::vec2 s0, s1;
          if (isFront(k) != front || !v.Project(RingPoint(f, i, 2 * kPi * k / kRingSegments), s0) || !v.Project(RingPoint(f, i, 2 * kPi * (k + 1) / kRingSegments), s1)) {
            flush();
            continue;
          }
          if (n == 0) pts[n][0] = s0.x, pts[n][1] = s0.y, ++n;
          pts[n][0] = s1.x, pts[n][1] = s1.y, ++n;
        }
        flush();
      }
    return;
  }
  if (mode == GizmoMode::Move) { // plane squares under the arrows
    const GizmoHandle planes[3] = {GizmoHandle::YZ, GizmoHandle::XZ, GizmoHandle::XY};
    for (int n = 0; n < 3; ++n) {
      glm::vec3 c[4];
      PlaneCorners(f, n, c);
      glm::vec2 q[4];
      bool ok = true;
      for (int k = 0; k < 4; ++k) ok = ok && v.Project(c[k], q[k]);
      if (!ok || QuadArea(q) <= 30.f) continue;
      const Color col = hot == planes[n] ? hotColor : base[n];
      const float pts[5][2] = {{q[0].x, q[0].y}, {q[1].x, q[1].y}, {q[2].x, q[2].y}, {q[3].x, q[3].y}, {q[0].x, q[0].y}};
      b.Quad(pts, {col.r, col.g, col.b, hot == planes[n] ? 0.55f : 0.3f});
      b.Strip(pts, 5, 1.4f, {col.r, col.g, col.b, 0.9f});
    }
  }
  // Arrows (cones) or scale boxes: solids in the scene's space, the farthest axis first. The light comes from the
  // camera's upper left, so a shape reads as round from every side.
  glm::vec3 right = glm::cross(glm::vec3(0, 1, 0), toCam);
  right = glm::length(right) > 1e-3f ? glm::normalize(right) : glm::vec3(1, 0, 0);
  const SolidPainter solid{b, v, glm::normalize(toCam * 0.65f + glm::cross(toCam, right) * 0.6f - right * 0.4f)};
  const float px = f.size / kGizmoPixels; // world length of one pixel at the gizmo
  int order[3] = {0, 1, 2};
  std::sort(order, order + 3, [&](int p, int q) { return glm::dot(f.axes[p], toCam) < glm::dot(f.axes[q], toCam); });
  const Color centre = hot == GizmoHandle::Center ? hotColor : Color{t.C("fg").r, t.C("fg").g, t.C("fg").b, 1.f};
  bool centreDrawn = false;
  auto drawCentre = [&] {
    centreDrawn = true;
    if (mode == GizmoMode::Scale) { solid.Box(f.origin, f.axes, 6.f * px, centre); return; }
    const Color shade{centre.r * 0.62f, centre.g * 0.62f, centre.b * 0.62f, 1.f}; // a ball: shade, body, highlight
    b.Rect(o.x - 6, o.y - 6, 12, 12, shade, 6.f);
    b.Rect(o.x - 5.6f, o.y - 5.8f, 10.4f, 10.4f, centre, 5.2f);
    b.Rect(o.x - 3.6f, o.y - 4.2f, 4, 4, {1, 1, 1, 0.75f}, 2.f);
  };
  for (int i : order) {
    const glm::vec3 dir = f.axes[i];
    if (!centreDrawn && glm::dot(dir, toCam) > 0) drawCentre();
    glm::vec2 tip, neck;
    if (!v.Project(f.origin + dir * f.size, tip) || glm::length(tip - o) < 8.f) continue; // pointing at the camera: no handle
    const Color c = colorOf(i);
    const float head = mode == GizmoMode::Move ? 24.f * px : 5.5f * px; // from the tip back to where the shaft ends
    if (!v.Project(f.origin + dir * (f.size - head), neck)) continue;
    auto shaft = [&] {
      const glm::vec2 d = neck - o;
      if (glm::length(d) > 7.f) { const glm::vec2 a = o + glm::normalize(d) * 5.f; b.Line(a.x, a.y, neck.x, neck.y, 3.2f, c); }
    };
    auto top = [&] {
      if (mode == GizmoMode::Move) solid.Cone(f.origin + dir * (f.size - head), dir, f.axes[(i + 1) % 3], f.axes[(i + 2) % 3], 7.5f * px, head, c);
      else solid.Box(f.origin + dir * f.size, f.axes, 5.5f * px, c);
    };
    if (glm::dot(dir, toCam) >= 0) { shaft(); top(); } // the nearer part last
    else { top(); shaft(); }
  }
  if (!centreDrawn) drawCentre();
}
}

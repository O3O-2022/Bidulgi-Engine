#include "Debug/DebugDraw.h"
#include "Render2D/Batch2D.h"
#include "Render3D/Renderer3D.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>

namespace bdg {

DebugDraw& DebugDraw::Instance() {
  static DebugDraw d;
  return d;
}

void DebugDraw::Add(Shape s) {
  if (!enabled) return;
  if (shapes_.size() > 20000) shapes_.erase(shapes_.begin(), shapes_.begin() + 5000); // a runaway script cannot fill memory
  shapes_.push_back(std::move(s));
}
void DebugDraw::Line(glm::vec3 a, glm::vec3 b, Color c, float d) { Shape s; s.kind = Kind::Line; s.a = a; s.b = b; s.color = c; s.remaining = d; Add(std::move(s)); }
void DebugDraw::Ray(glm::vec3 o, glm::vec3 dir, float len, Color c, float d) {
  const float l = glm::length(dir);
  Line(o, o + (l > 1e-6f ? dir / l : glm::vec3(0, 0, -1)) * len, c, d);
}
void DebugDraw::Arrow(glm::vec3 a, glm::vec3 b, Color c, float d) { Shape s; s.kind = Kind::Arrow; s.a = a; s.b = b; s.color = c; s.remaining = d; Add(std::move(s)); }
void DebugDraw::Box(glm::vec3 centre, glm::vec3 size, Color c, float d) { Shape s; s.kind = Kind::Box; s.a = centre; s.size = size; s.color = c; s.remaining = d; Add(std::move(s)); }
void DebugDraw::Sphere(glm::vec3 centre, float r, Color c, float d) { Shape s; s.kind = Kind::Sphere; s.a = centre; s.radius = r; s.color = c; s.remaining = d; Add(std::move(s)); }
void DebugDraw::Capsule(glm::vec3 a, glm::vec3 b, float r, Color c, float d) { Shape s; s.kind = Kind::Capsule; s.a = a; s.b = b; s.radius = r; s.color = c; s.remaining = d; Add(std::move(s)); }
void DebugDraw::Text(glm::vec3 at, const std::string& text, Color c, float d) { Shape s; s.kind = Kind::Text; s.a = at; s.text = text; s.color = c; s.remaining = d; Add(std::move(s)); }

void DebugDraw::Tick(double dt) {
  for (Shape& s : shapes_) {
    ++s.age;
    if (s.remaining > 0) s.remaining -= (float)dt;
  }
  std::erase_if(shapes_, [](const Shape& s) { return s.remaining <= 0; }); // a one-frame shape (0) goes at the first Tick after it was drawn
}

void DebugDraw::Clear() { shapes_.clear(); }

int DebugDraw::Draw(Batch2D& b, UIContext* ui, const Camera3D& cam, int pw, int ph, float vx, float vy, float vw, float vh) const {
  if (!enabled || shapes_.empty() || pw <= 0 || ph <= 0) return 0;
  const glm::mat4 V = cam.View();
  const float lim = cam.nearZ * 1.5f;
  int drawn = 0;
  auto project = [&](const glm::vec3& p, float& x, float& y) {
    float px = 0, py = 0;
    if (!ProjectToPixel(cam, pw, ph, p, px, py)) return false;
    x = vx + px / (float)pw * vw;
    y = vy + (1.f - py / (float)ph) * vh;
    return true;
  };
  auto line = [&](glm::vec3 p0, glm::vec3 p1, Color c, float th) {
    const float d0 = -(V * glm::vec4(p0, 1)).z, d1 = -(V * glm::vec4(p1, 1)).z;
    if (d0 < lim && d1 < lim) return;
    if (d0 < lim) p0 = glm::mix(p0, p1, (lim - d0) / (d1 - d0));
    else if (d1 < lim) p1 = glm::mix(p1, p0, (lim - d1) / (d0 - d1));
    float x0, y0, x1, y1;
    if (!project(p0, x0, y0) || !project(p1, x1, y1)) return;
    b.Line(x0, y0, x1, y1, th, c);
    ++drawn;
  };
  auto circle = [&](const glm::vec3& c, const glm::vec3& u, const glm::vec3& v, float r, Color col) {
    constexpr int kSeg = 24;
    glm::vec3 prev = c + u * r;
    for (int i = 1; i <= kSeg; ++i) {
      const float a = 6.2831853f * (float)i / kSeg;
      const glm::vec3 p = c + (u * std::cos(a) + v * std::sin(a)) * r;
      line(prev, p, col, 1.4f);
      prev = p;
    }
  };
  for (const Shape& s : shapes_) {
    const Color c = s.color;
    switch (s.kind) {
      case Kind::Line: line(s.a, s.b, c, 1.6f); break;
      case Kind::Arrow: {
        line(s.a, s.b, c, 1.6f);
        const glm::vec3 d = s.b - s.a;
        const float len = glm::length(d);
        if (len < 1e-5f) break;
        const glm::vec3 f = d / len;
        const glm::vec3 side = glm::normalize(std::fabs(f.y) > 0.9f ? glm::cross(f, glm::vec3(1, 0, 0)) : glm::cross(f, glm::vec3(0, 1, 0)));
        const glm::vec3 up = glm::cross(side, f);
        const float h = std::min(len * 0.25f, 0.5f);
        for (const glm::vec3& o : {side, -side, up, -up}) line(s.b, s.b - f * h + o * h * 0.4f, c, 1.6f);
        break;
      }
      case Kind::Box: {
        const glm::vec3 h = s.size * 0.5f;
        glm::vec3 p[8];
        for (int i = 0; i < 8; ++i) p[i] = s.a + glm::vec3((i & 1 ? h.x : -h.x), (i & 2 ? h.y : -h.y), (i & 4 ? h.z : -h.z));
        for (int i = 0; i < 8; ++i)
          for (int bit = 1; bit <= 4; bit <<= 1)
            if (!(i & bit)) line(p[i], p[i | bit], c, 1.4f);
        break;
      }
      case Kind::Sphere:
        circle(s.a, {1, 0, 0}, {0, 1, 0}, s.radius, c);
        circle(s.a, {1, 0, 0}, {0, 0, 1}, s.radius, c);
        circle(s.a, {0, 1, 0}, {0, 0, 1}, s.radius, c);
        break;
      case Kind::Capsule: {
        const glm::vec3 d = s.b - s.a;
        const float len = glm::length(d);
        const glm::vec3 f = len > 1e-6f ? d / len : glm::vec3(0, 1, 0);
        const glm::vec3 u = glm::normalize(std::fabs(f.y) > 0.9f ? glm::cross(f, glm::vec3(1, 0, 0)) : glm::cross(f, glm::vec3(0, 1, 0)));
        const glm::vec3 v = glm::cross(f, u);
        circle(s.a, u, v, s.radius, c);
        circle(s.b, u, v, s.radius, c);
        for (const glm::vec3& o : {u, -u, v, -v}) line(s.a + o * s.radius, s.b + o * s.radius, c, 1.4f);
        // the rounded ends: half circles
        for (const glm::vec3& side : {u, v}) {
          glm::vec3 pa = s.a + side * s.radius, pb = s.b + side * s.radius;
          for (int i = 1; i <= 8; ++i) {
            const float a = 3.1415927f * (float)i / 8;
            const glm::vec3 na = s.a + (side * std::cos(a) - f * std::sin(a)) * s.radius, nb = s.b + (side * std::cos(a) + f * std::sin(a)) * s.radius;
            line(pa, na, c, 1.4f);
            line(pb, nb, c, 1.4f);
            pa = na;
            pb = nb;
          }
        }
        break;
      }
      case Kind::Text: {
        const float d = -(V * glm::vec4(s.a, 1)).z;
        float x, y;
        if (!ui || d < lim || !project(s.a, x, y)) break;
        const float fs = 13.f;
        const float w = ui->Measure(fs, s.text);
        b.Rect(x - 3, y - fs * 0.5f - 3, w + 6, fs + 6, {0, 0, 0, 0.55f}, 3);
        ui->Text(x, y - fs * 0.5f - 1, fs, c, s.text);
        ++drawn;
        break;
      }
    }
  }
  lastDrawn_ = drawn;
  return drawn;
}

} // namespace bdg

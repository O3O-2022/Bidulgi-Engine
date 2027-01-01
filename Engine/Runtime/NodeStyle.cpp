#include "Runtime/NodeStyle.h"
#include "Render2D/Batch2D.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>

namespace bdg::nodestyle {
namespace {
// false: every header is the same neutral grey (the look of 2026-12-23: colour only on pins and wires).
constexpr bool kColouredHeaders = true;

Color Rgb(unsigned v, float a = 1) { return {((v >> 16) & 255) / 255.f, ((v >> 8) & 255) / 255.f, (v & 255) / 255.f, a}; }
Color Alpha(Color c, float a) { return {c.r, c.g, c.b, a}; }
void Strip(Batch2D& b, const std::vector<std::pair<float, float>>& points, float thickness, Color color) {
  if (points.size() < 2) return;
  std::vector<float> xy;
  xy.reserve(points.size() * 2);
  for (const auto& [x, y] : points) {
    if (!xy.empty() && std::fabs(x - xy[xy.size() - 2]) < 0.01f && std::fabs(y - xy.back()) < 0.01f) continue;
    xy.push_back(x);
    xy.push_back(y);
  }
  if (xy.size() >= 4) b.Strip(reinterpret_cast<const float(*)[2]>(xy.data()), (int)(xy.size() / 2), thickness, color);
}
} // namespace

Color HeaderColor(Kind kind, const UIContext& ui) {
  if (!kColouredHeaders) return ui.Tokens().C("raise-hover");
  switch (kind) {
    case Kind::Event: return Rgb(0x7E3434);
    case Kind::Flow: return Rgb(0x555564);
    case Kind::Function: return Rgb(0x2C5A85);
    case Kind::Value: return Rgb(0x2E674C);
    case Kind::Pose: return Rgb(0x2D6276);
    case Kind::State: return Rgb(0x584878);
    case Kind::Output: return Rgb(0x49703A);
    default: return ui.Tokens().C("raise-hover");
  }
}

Color TypeColor(std::string_view type) {
  if (type == "exec") return {1, 1, 1, 0.92f};
  if (type == "number") return Rgb(0x5DCAA5);
  if (type == "bool") return Rgb(0xF0997B);
  if (type == "vector") return Rgb(0xE8C468);
  if (type == "text") return Rgb(0xC9A0E8);
  if (type == "object") return Rgb(0x85B7EB);
  if (type == "pose") return {0.86f, 0.88f, 0.9f, 1};
  return Rgb(0x9AA0A6);
}

float TitleSize(const UIContext& ui, float zoom) {
  const float base = ui.Tokens().FontSize("body", 13);
  return std::max(base * zoom, std::min(base * 0.78f, base * (zoom + 0.3f)));
}
float LabelSize(const UIContext& ui, float zoom) {
  const float base = ui.Tokens().FontSize("label", 12);
  return std::max(base * zoom, std::min(base * 0.72f, base * (zoom + 0.2f)));
}
bool ShowLabels(float zoom) { return zoom >= 0.5f; }
bool ShowTitle(float zoom) { return zoom >= 0.3f; }

std::string Fit(const UIContext& ui, std::string_view text, float size, float width) {
  std::string s(text);
  if (ui.Measure(size, s) <= width) return s;
  while (!s.empty()) {
    do s.pop_back(); // one UTF-8 character
    while (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0x80);
    if (!s.empty() && ((unsigned char)s.back() & 0xC0) == 0xC0) s.pop_back();
    if (ui.Measure(size, s + "…") <= width) return s + "…";
  }
  return {};
}

void Node(Batch2D& b, UIContext& ui, float x, float y, float w, float h, float header, float zoom, Kind kind, std::string_view title,
          std::string_view subtitle, const Marks& marks) {
  const Theme& t = ui.Tokens();
  const float r = std::max(2.f, kRadius * zoom);
  b.Shadow(x, y + 3 * zoom, w, h, {0, 0, 0, 0.45f}, r, 10 * zoom);
  b.Rect(x, y, w, h, t.C("raise"), r);
  header = std::min(header, h);
  if (header > 0) {
    const float radii[4] = {r, r, header >= h ? r : 0.f, header >= h ? r : 0.f};
    b.RoundRect(x, y, w, header, radii, HeaderColor(kind, ui));
    if (ShowTitle(zoom)) {
      const float pad = std::max(3.f, 10 * zoom), ts = TitleSize(ui, zoom), ss = LabelSize(ui, zoom) - 1;
      const bool sub = !subtitle.empty() && ShowLabels(zoom) && header >= ts + ss + 4;
      const float ty = sub ? y + std::max(1.f, (header - ts - ss - 3) * 0.5f) : y + (header - ts) * 0.5f - 1;
      b.PushClip(x, y, w, std::max(header, ts + 2));
      ui.Text(x + pad, ty, ts, t.C("fg"), Fit(ui, title, ts, w - 2 * pad));
      if (sub) ui.Text(x + pad, ty + ts + 3, ss, Alpha(t.C("fg"), 0.65f), Fit(ui, subtitle, ss, w - 2 * pad));
      b.PopClip();
    }
  }
  if (marks.error) b.Rect(x, y, w, h, Alpha(t.C("axis-x"), 0.16f), r);
  const Color edge = marks.selected ? t.C("focus") : marks.error ? t.C("axis-x") : marks.hovered ? t.C("fg-dim") : t.C("line-strong");
  b.Rect(x, y, w, h, {0, 0, 0, 0}, r, marks.selected || marks.error || marks.hovered ? 2.f : 1.f, edge);
  if (marks.running) b.Rect(x - 3, y - 3, w + 6, h + 6, {0, 0, 0, 0}, r + 3, 2.5f, t.C("accent"));
}

void Pin(Batch2D& b, const UIContext& ui, float cx, float cy, float edgeX, float zoom, PinShape shape, Color color, bool connected) {
  const float s = std::max(5.f, kPinSize * zoom), half = s * 0.5f;
  const Color empty = ui.Tokens().C("sunk");
  if (connected && std::fabs(edgeX - cx) > half) b.Line(edgeX, cy, cx + (edgeX < cx ? -half : half), cy, std::max(1.f, 2 * zoom), color);
  switch (shape) {
    case PinShape::Exec: b.Triangle(cx - half, cy - half - 0.5f, s + 1, s + 1, connected ? color : Alpha(color, 0.1f), 1.5f, color); break;
    case PinShape::Value: b.Rect(cx - half, cy - half, s, s, connected ? color : empty, half, 1.5f, color); break;
    case PinShape::Pose: b.Rect(cx - half, cy - half, s, s, connected ? color : empty, std::max(1.f, 2 * zoom), 1.5f, color); break;
  }
}

std::vector<std::pair<float, float>> RoundedPath(const std::vector<std::pair<float, float>>& pts, float radius) {
  if (pts.size() < 3) return pts;
  std::vector<std::pair<float, float>> out{pts.front()};
  for (size_t i = 1; i + 1 < pts.size(); ++i) {
    const auto &a = pts[i - 1], &c = pts[i], &d = pts[i + 1];
    const float l0 = std::hypot(c.first - a.first, c.second - a.second), l1 = std::hypot(d.first - c.first, d.second - c.second);
    const float r = std::min({radius, l0 * 0.5f, l1 * 0.5f});
    if (r < 0.5f) {
      out.push_back(c);
      continue;
    }
    const std::pair<float, float> p0{c.first + (a.first - c.first) / l0 * r, c.second + (a.second - c.second) / l0 * r};
    const std::pair<float, float> p1{c.first + (d.first - c.first) / l1 * r, c.second + (d.second - c.second) / l1 * r};
    for (int k = 0; k <= 8; ++k) {
      const float u = k / 8.f, v = 1 - u;
      out.push_back({v * v * p0.first + 2 * u * v * c.first + u * u * p1.first, v * v * p0.second + 2 * u * v * c.second + u * u * p1.second});
    }
  }
  out.push_back(pts.back());
  return out;
}

std::vector<std::pair<float, float>> CurvePoints(float x0, float y0, float x1, float y1) {
  // handles: half the run, at least a few rows when the wire has to turn back
  const float run = x1 - x0, rise = std::fabs(y1 - y0);
  const float k = run >= 0 ? std::max(run * 0.5f, std::min(rise * 0.5f, 60.f)) : std::min(-run * 0.5f + 60.f, 180.f);
  const int n = std::clamp((int)((std::fabs(run) + rise) / 12.f), 8, 48);
  std::vector<std::pair<float, float>> out;
  out.reserve((size_t)n + 1);
  for (int i = 0; i <= n; ++i) {
    const float u = (float)i / (float)n, v = 1 - u;
    const float a = v * v * v, c1 = 3 * v * v * u, c2 = 3 * v * u * u, d = u * u * u;
    out.push_back({a * x0 + c1 * (x0 + k) + c2 * (x1 - k) + d * x1, (a + c1) * y0 + (c2 + d) * y1});
  }
  return out;
}

void Wire(Batch2D& b, const std::vector<std::pair<float, float>>& points, float radius, float thickness, Color color) {
  Strip(b, RoundedPath(points, radius), thickness, color);
}
void Curve(Batch2D& b, float x0, float y0, float x1, float y1, float thickness, Color color) { Strip(b, CurvePoints(x0, y0, x1, y1), thickness, color); }

} // namespace bdg::nodestyle

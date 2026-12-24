#include "Spline/SplineCurve.h"
#include "Core/Space.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>

namespace bdg {
namespace {
constexpr int kLut = 48; // arc-length samples per segment
glm::vec3 G(const Vec3& v) { return {v.x, v.y, v.z}; }
float Lerp(float a, float b, float t) { return a + (b - a) * t; }
thread_local const glm::mat4* g_callWorld = nullptr;
} // namespace

const glm::mat4* CallWorld() { return g_callWorld; }
CallWorldScope::CallWorldScope(const glm::mat4& world) : m(world), prev(g_callWorld) { g_callWorld = &m; }
CallWorldScope::~CallWorldScope() { g_callWorld = prev; }

void ResolvedTangents(const std::vector<SplinePoint>& pts, bool closed, size_t i, glm::vec3& in, glm::vec3& out) {
  const size_t n = pts.size();
  const SplinePoint& p = pts[i];
  const glm::vec3 here = G(p.position);
  const bool hasPrev = closed ? n > 1 : i > 0, hasNext = closed ? n > 1 : i + 1 < n;
  const glm::vec3 prev = hasPrev ? G(pts[(i + n - 1) % n].position) : here;
  const glm::vec3 next = hasNext ? G(pts[(i + 1) % n].position) : here;
  switch (p.mode) {
    case SplineTangent::Bezier:
      in = G(p.tangentIn);
      out = G(p.tangentOut);
      return;
    case SplineTangent::Linear:
      in = (prev - here) / 3.f;
      out = (next - here) / 3.f;
      return;
    case SplineTangent::Auto:
    default: {
      // Catmull-Rom: a third of the way to the neighbours' average direction; an open end aims at its neighbour
      glm::vec3 t = hasPrev && hasNext ? (next - prev) / 6.f : hasNext ? (next - here) / 3.f : (here - prev) / 3.f;
      out = t;
      in = -t;
      return;
    }
  }
}

SplineCurve::SplineCurve(const std::vector<SplinePoint>& pts, bool closed, const glm::mat4& toWorld) : closed_(closed) {
  const size_t n = pts.size();
  if (n < 2) { closed_ = false; return; }
  upAxis = glm::length(glm::vec3(toWorld[1])) > 1e-6f ? glm::normalize(glm::vec3(toWorld[1])) : glm::vec3(0, 1, 0);
  std::vector<glm::vec3> tin(n), tout(n);
  for (size_t i = 0; i < n; ++i) ResolvedTangents(pts, closed, i, tin[i], tout[i]);
  auto W = [&](const glm::vec3& p) { return glm::vec3(toWorld * glm::vec4(p, 1.f)); };
  const size_t count = closed ? n : n - 1;
  for (size_t i = 0; i < count; ++i) {
    const size_t j = (i + 1) % n;
    Seg s;
    const glm::vec3 a = G(pts[i].position), b = G(pts[j].position);
    s.p0 = W(a);
    s.c0 = W(a + tout[i]);
    s.c1 = W(b + tin[j]);
    s.p1 = W(b);
    s.roll0 = pts[i].roll;
    s.roll1 = pts[j].roll;
    s.s0 = {pts[i].scale.x, pts[i].scale.y};
    s.s1 = {pts[j].scale.x, pts[j].scale.y};
    s.start = length_;
    s.lut.resize(kLut + 1);
    s.lut[0] = 0;
    glm::vec3 last = s.p0;
    for (int k = 1; k <= kLut; ++k) {
      const glm::vec3 q = Pos(s, (float)k / kLut);
      s.lut[k] = s.lut[k - 1] + glm::length(q - last);
      last = q;
    }
    s.length = s.lut[kLut];
    length_ += s.length;
    segs_.push_back(std::move(s));
  }
}

glm::vec3 SplineCurve::Pos(const Seg& s, float u) const {
  const float v = 1 - u;
  return v * v * v * s.p0 + 3 * v * v * u * s.c0 + 3 * v * u * u * s.c1 + u * u * u * s.p1;
}

glm::vec3 SplineCurve::Deriv(const Seg& s, float u) const {
  const float v = 1 - u;
  return 3 * v * v * (s.c0 - s.p0) + 6 * v * u * (s.c1 - s.c0) + 3 * u * u * (s.p1 - s.c1);
}

float SplineCurve::ParamAt(const Seg& s, float local) const {
  if (s.length <= 0) return 0;
  local = std::clamp(local, 0.f, s.length);
  auto it = std::upper_bound(s.lut.begin(), s.lut.end(), local);
  int k = (int)(it - s.lut.begin()) - 1;
  k = std::clamp(k, 0, kLut - 1);
  const float a = s.lut[k], b = s.lut[k + 1];
  const float f = b > a ? (local - a) / (b - a) : 0;
  return ((float)k + f) / kLut;
}

int SplineCurve::SegmentAt(float d, float& u) const {
  if (segs_.empty()) { u = 0; return -1; }
  if (closed_ && length_ > 0) {
    d = std::fmod(d, length_);
    if (d < 0) d += length_;
  } else {
    d = std::clamp(d, 0.f, length_);
  }
  size_t i = 0;
  while (i + 1 < segs_.size() && d > segs_[i].start + segs_[i].length) ++i;
  u = ParamAt(segs_[i], d - segs_[i].start);
  return (int)i;
}

float SplineCurve::SegmentStart(int seg) const {
  if (seg <= 0 || segs_.empty()) return 0;
  if (seg >= (int)segs_.size()) return length_;
  return segs_[seg].start;
}

void SplineCurve::Controls(int seg, glm::vec3& p0, glm::vec3& c0, glm::vec3& c1, glm::vec3& p1) const {
  const Seg& s = segs_[std::clamp(seg, 0, (int)segs_.size() - 1)];
  p0 = s.p0;
  c0 = s.c0;
  c1 = s.c1;
  p1 = s.p1;
}

glm::vec3 SplineCurve::AtDistance(float d) const {
  float u;
  const int i = SegmentAt(d, u);
  return i < 0 ? glm::vec3(0) : Pos(segs_[i], u);
}

glm::vec3 SplineCurve::DirectionAtDistance(float d) const {
  float u;
  const int i = SegmentAt(d, u);
  if (i < 0) return {0, 0, 1};
  glm::vec3 t = Deriv(segs_[i], u);
  if (glm::length(t) < 1e-6f) t = segs_[i].p1 - segs_[i].p0; // handles on the points: aim at the other end
  return glm::length(t) > 1e-6f ? glm::normalize(t) : glm::vec3(0, 0, 1);
}

SplineFrame SplineCurve::FrameAtDistance(float d) const {
  SplineFrame f;
  float u;
  const int i = SegmentAt(d, u);
  if (i < 0) return f;
  const Seg& s = segs_[i];
  f.position = Pos(s, u);
  f.forward = DirectionAtDistance(d);
  glm::vec3 up = upAxis;
  if (std::abs(glm::dot(up, f.forward)) > 0.999f) up = std::abs(f.forward.z) < 0.9f ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
  f.side = glm::normalize(glm::cross(up, f.forward));
  f.up = glm::cross(f.forward, f.side);
  f.roll = Lerp(s.roll0, s.roll1, u);
  if (f.roll != 0) {
    const float r = glm::radians(f.roll), c = std::cos(r), sn = std::sin(r);
    const glm::vec3 side = f.side * c + f.up * sn, upr = f.up * c - f.side * sn;
    f.side = side;
    f.up = upr;
  }
  f.scale = s.s0 + (s.s1 - s.s0) * u;
  return f;
}

float SplineCurve::ClosestDistance(const glm::vec3& p, glm::vec3* point) const {
  if (segs_.empty()) { if (point) *point = glm::vec3(0); return 0; }
  // coarse: the nearest table sample; then refine its parameter (golden-section search on the squared distance)
  size_t bestSeg = 0;
  int bestK = 0;
  float best = 1e30f;
  for (size_t i = 0; i < segs_.size(); ++i)
    for (int k = 0; k <= kLut; ++k) {
      const float dd = glm::dot(Pos(segs_[i], (float)k / kLut) - p, Pos(segs_[i], (float)k / kLut) - p);
      if (dd < best) { best = dd; bestSeg = i; bestK = k; }
    }
  const Seg& s = segs_[bestSeg];
  float lo = std::max(0.f, (float)(bestK - 1) / kLut), hi = std::min(1.f, (float)(bestK + 1) / kLut);
  auto f = [&](float u) { const glm::vec3 q = Pos(s, u) - p; return glm::dot(q, q); };
  const float g = 0.6180339887f;
  float a = hi - g * (hi - lo), b = lo + g * (hi - lo), fa = f(a), fb = f(b);
  for (int it = 0; it < 40; ++it) {
    if (fa < fb) { hi = b; b = a; fb = fa; a = hi - g * (hi - lo); fa = f(a); }
    else { lo = a; a = b; fa = fb; b = lo + g * (hi - lo); fb = f(b); }
  }
  const float u = (lo + hi) * 0.5f;
  if (point) *point = Pos(s, u);
  // distance of u along the segment: from the table
  const float x = u * kLut;
  const int k = std::clamp((int)x, 0, kLut - 1);
  return s.start + Lerp(s.lut[k], s.lut[k + 1], x - (float)k);
}

std::vector<glm::vec3> SplineCurve::Polyline(float step) const {
  std::vector<glm::vec3> out;
  step = std::max(step, 0.01f);
  for (const Seg& s : segs_) {
    const int n = std::clamp((int)std::ceil(s.length / step), 1, 512);
    for (int k = 0; k < n; ++k) out.push_back(Pos(s, ParamAt(s, s.length * (float)k / n)));
  }
  if (!segs_.empty()) out.push_back(segs_.back().p1);
  return out;
}

// ---- Spline functions (C#, Lua, Graph): world space when called on an object ----
namespace {
SplineCurve CurveFor(const Spline& s) { return SplineCurve::Of(s, CallWorld() ? *CallWorld() : glm::mat4(1.f)); }
Vec3 V(const glm::vec3& v) { return {v.x, v.y, v.z}; }
} // namespace
Vec3 Spline::Evaluate(float t) const { return V(CurveFor(*this).Evaluate(std::clamp(t, 0.f, 1.f))); }
Vec3 Spline::ClosestPoint(Vec3 position) const {
  glm::vec3 q(0);
  CurveFor(*this).ClosestDistance(G(position), &q);
  return V(q);
}
float Spline::ClosestT(Vec3 position) const {
  const SplineCurve c = CurveFor(*this);
  return c.Length() > 0 ? c.ClosestDistance(G(position)) / c.Length() : 0.f;
}
Vec3 Spline::Direction(float t) const {
  const SplineCurve c = CurveFor(*this);
  return V(c.DirectionAtDistance(std::clamp(t, 0.f, 1.f) * c.Length()));
}
float Spline::Length() const { return CurveFor(*this).Length(); }

// ---- meshes ----
MeshData DeformAlong(const MeshData& src, const SplineCurve& curve, SplineMeshFit fit, float pieceLength, glm::vec2 size, float tileV) {
  MeshData out;
  if (!curve.Valid() || src.vertices.empty() || curve.Length() <= 0) return out;
  glm::vec3 lo(1e30f), hi(-1e30f);
  for (const Vertex3D& v : src.vertices) {
    lo = glm::min(lo, glm::vec3(v.px, v.py, v.pz));
    hi = glm::max(hi, glm::vec3(v.px, v.py, v.pz));
  }
  const float meshLen = std::max(hi.z - lo.z, 1e-4f);
  const float L = curve.Length();
  int copies = 1;
  if (fit == SplineMeshFit::Repeat) copies = std::clamp((int)std::lround(L / std::max(pieceLength, 0.01f)), 1, 4096);
  const float piece = L / (float)copies;
  out.vertices.reserve(src.vertices.size() * copies);
  out.indices.reserve(src.indices.size() * copies);
  for (int c = 0; c < copies; ++c) {
    const uint32_t base = (uint32_t)out.vertices.size();
    for (const Vertex3D& v : src.vertices) {
      const float d = (float)c * piece + (v.pz - lo.z) / meshLen * piece;
      const SplineFrame f = curve.FrameAtDistance(curve.Closed() ? std::min(d, L - 1e-4f) : d);
      const float kx = size.x * f.scale.x, ky = size.y * f.scale.y;
      Vertex3D o = v;
      const glm::vec3 p = f.position + f.side * (v.px * kx) + f.up * (v.py * ky);
      o.px = p.x; o.py = p.y; o.pz = p.z;
      // normals: the inverse scale (x / y were stretched), then into the frame
      glm::vec3 n = f.side * (v.nx / std::max(kx, 1e-4f)) + f.up * (v.ny / std::max(ky, 1e-4f)) + f.forward * (v.nz / (piece / meshLen));
      n = glm::length(n) > 1e-8f ? glm::normalize(n) : f.up;
      o.nx = n.x; o.ny = n.y; o.nz = n.z;
      glm::vec3 t = f.side * v.tx + f.up * v.ty + f.forward * v.tz;
      if (glm::length(t) > 1e-8f) { t = glm::normalize(t); o.tx = t.x; o.ty = t.y; o.tz = t.z; }
      if (tileV > 0) o.v = d / tileV;
      out.vertices.push_back(o);
    }
    for (uint32_t i : src.indices) out.indices.push_back(base + i);
  }
  return out;
}

namespace {
// A slab across x -0.5..0.5, y -1..0 (top at the curve), z 0..1 in `rings` slices: top, bottom, sides, end caps.
MeshData Slab(int rings) {
  MeshData m;
  auto quadStrip = [&](glm::vec3 a0, glm::vec3 a1, glm::vec3 n, float u0, float u1) { // a0 -> a1 across, swept along z
    const uint32_t base = (uint32_t)m.vertices.size();
    for (int r = 0; r <= rings; ++r) {
      const float z = (float)r / rings;
      m.vertices.push_back({a0.x, a0.y, z, n.x, n.y, n.z, u0, z, 0, 0, 1, 1});
      m.vertices.push_back({a1.x, a1.y, z, n.x, n.y, n.z, u1, z, 0, 0, 1, 1});
    }
    for (int r = 0; r < rings; ++r) {
      const uint32_t i = base + (uint32_t)r * 2;
      m.indices.insert(m.indices.end(), {i, i + 1, i + 2, i + 1, i + 3, i + 2});
    }
  };
  quadStrip({0.5f, 0, 0}, {-0.5f, 0, 0}, {0, 1, 0}, 1, 0);    // top
  quadStrip({-0.5f, -1, 0}, {0.5f, -1, 0}, {0, -1, 0}, 0, 1); // bottom
  quadStrip({0.5f, -1, 0}, {0.5f, 0, 0}, {1, 0, 0}, 0, 0.1f);  // +x side
  quadStrip({-0.5f, 0, 0}, {-0.5f, -1, 0}, {-1, 0, 0}, 0, 0.1f); // -x side
  for (int end = 0; end < 2; ++end) { // caps
    const float z = (float)end, nz = end ? 1.f : -1.f;
    const uint32_t b = (uint32_t)m.vertices.size();
    m.vertices.push_back({-0.5f, -1, z, 0, 0, nz, 0, 0, 1, 0, 0, 1});
    m.vertices.push_back({0.5f, -1, z, 0, 0, nz, 1, 0, 1, 0, 0, 1});
    m.vertices.push_back({0.5f, 0, z, 0, 0, nz, 1, 0.1f, 1, 0, 0, 1});
    m.vertices.push_back({-0.5f, 0, z, 0, 0, nz, 0, 0.1f, 1, 0, 0, 1});
    if (end) m.indices.insert(m.indices.end(), {b, b + 1, b + 2, b, b + 2, b + 3});
    else m.indices.insert(m.indices.end(), {b, b + 2, b + 1, b, b + 3, b + 2});
  }
  return m;
}
// A tube of radius 0.5 around the z axis (0..1), `sides` around, `rings` along.
MeshData Tube(int rings, int sides) {
  MeshData m;
  for (int r = 0; r <= rings; ++r)
    for (int k = 0; k <= sides; ++k) {
      const float a = 6.2831853f * (float)k / sides, z = (float)r / rings;
      const float x = std::cos(a), y = std::sin(a);
      m.vertices.push_back({0.5f * x, 0.5f * y, z, x, y, 0, (float)k / sides, z, 0, 0, 1, 1});
    }
  const uint32_t row = (uint32_t)sides + 1;
  for (int r = 0; r < rings; ++r)
    for (int k = 0; k < sides; ++k) {
      const uint32_t i = (uint32_t)r * row + (uint32_t)k;
      m.indices.insert(m.indices.end(), {i, i + 1, i + row, i + 1, i + row + 1, i + row});
    }
  return m;
}
} // namespace

MeshData BuildSplineMesh(const SplineMesh& sm, const SplineCurve& curve, const MeshData* source) {
  if (!curve.Valid()) return {};
  const float seg = std::max(sm.segmentLength, 0.1f);
  const int rings = std::clamp((int)std::ceil(curve.Length() / seg) + curve.Segments(), 1, 4096);
  switch (sm.shape) {
    case SplineMeshShape::Road: return DeformAlong(Slab(rings), curve, SplineMeshFit::Stretch, 0, {sm.width, sm.thickness}, std::max(sm.width, 0.05f));
    case SplineMeshShape::Pipe: return DeformAlong(Tube(rings, 16), curve, SplineMeshFit::Stretch, 0, {sm.width, sm.width}, std::max(sm.width * 3.14159f, 0.05f));
    case SplineMeshShape::Mesh:
    default: {
      if (!source || source->vertices.empty()) return {};
      glm::vec3 lo(1e30f), hi(-1e30f);
      for (const Vertex3D& v : source->vertices) {
        lo = glm::min(lo, glm::vec3(v.px, v.py, v.pz));
        hi = glm::max(hi, glm::vec3(v.px, v.py, v.pz));
      }
      const glm::vec2 k(sm.width / std::max(hi.x - lo.x, 1e-4f), sm.thickness / std::max(hi.y - lo.y, 1e-4f));
      return DeformAlong(*source, curve, sm.fit, seg, k);
    }
  }
}

bool BuiltinMeshData(const std::string& name, MeshData& out) {
  std::string n = name;
  if (n.rfind("bdg:", 0) == 0) n = n.substr(4);
  for (char& c : n) c = (char)std::tolower((unsigned char)c);
  auto centred = [](MeshData m) {
    for (Vertex3D& v : m.vertices) v.py -= 0.5f;
    return m;
  };
  if (n == "cube") out = MakeBox(1, 1, 1);
  else if (n == "sphere") out = MakeSphere(0.5f);
  else if (n == "cylinder") out = centred(MakeCylinder(0.5f, 1));
  else if (n == "cone") out = centred(MakeCone(0.5f, 1));
  else if (n == "plane") out = MakePlaneXZ(1, 1);
  else return false;
  return true;
}

// ---- scatter ----
std::vector<SplinePlacement> ScatterAlong(const SplineCurve& curve, const SplineScatter& sc) {
  std::vector<SplinePlacement> out;
  if (!curve.Valid()) return out;
  const float spacing = std::max(sc.spacing, 0.1f), L = curve.Length();
  uint32_t state = (uint32_t)sc.seed * 2654435761u + 0x9E3779B9u;
  auto rnd = [&]() { // xorshift32: -1..1
    state ^= state << 13;
    state ^= state >> 17;
    state ^= state << 5;
    return (float)(state & 0xFFFFFF) / (float)0x7FFFFF - 1.f;
  };
  const int count = std::min((int)std::floor(L / spacing + 1e-3f) + (curve.Closed() ? 0 : 1), 4096);
  for (int i = 0; i < count; ++i) {
    const SplineFrame f = curve.FrameAtDistance((float)i * spacing);
    SplinePlacement p;
    p.position = f.position + f.side * sc.sideOffset;
    const float ox = rnd() * sc.randomOffset, oz = rnd() * sc.randomOffset, yaw = rnd() * sc.randomYaw;
    p.position += f.side * ox + f.forward * oz;
    glm::vec3 fwd = sc.align ? f.forward : glm::vec3(0, 0, -1);
    fwd = glm::length(glm::vec3(fwd.x, 0, fwd.z)) > 1e-4f ? glm::normalize(glm::vec3(fwd.x, 0, fwd.z)) : glm::vec3(0, 0, -1);
    p.rotation = glm::angleAxis(glm::radians(yaw), glm::vec3(0, 1, 0)) * FacingRotation(fwd, {0, 1, 0});
    out.push_back(p);
  }
  return out;
}

// ---- play mode ----
glm::quat FacingRotation(const glm::vec3& forward, const glm::vec3& up) {
  const glm::vec3 z = -glm::normalize(forward); // engine forward is -Z
  glm::vec3 x = glm::cross(up, z);
  if (glm::length(x) < 1e-5f) x = glm::cross(glm::vec3(0, 0, 1), z);
  x = glm::normalize(x);
  const glm::vec3 y = glm::cross(z, x);
  return glm::quat_cast(glm::mat3(x, y, z));
}

void SetWorldPose(Scene& scene, const std::string& id, const glm::vec3& position, const glm::quat* rotation) {
  SceneObject* o = scene.Find(id);
  Component* tc = o ? o->Find("Transform") : nullptr;
  if (!tc) return;
  Transform& t = *static_cast<Transform*>(tc->data);
  const glm::mat4 parent = o->parent.empty() ? glm::mat4(1.f) : scene.WorldMatrix(o->parent);
  const glm::mat4 inv = glm::inverse(parent);
  const glm::vec3 local = glm::vec3(inv * glm::vec4(position, 1.f));
  t.position = {local.x, local.y, local.z};
  if (rotation) {
    glm::mat3 pb(parent);
    for (int k = 0; k < 3; ++k)
      if (glm::length(pb[k]) > 1e-8f) pb[k] = glm::normalize(pb[k]);
    const glm::quat lq = glm::inverse(glm::quat_cast(pb)) * *rotation;
    t.rotation = space::QuatToEulerDegrees(lq);
  }
}

bool TickSplineFollowers(Scene& scene, float dt) {
  bool moved = false;
  std::vector<std::string> stack(scene.Roots().begin(), scene.Roots().end());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.begin(), o->children.end());
    Component* fc = o->Find("SplineFollower");
    if (!fc) continue;
    SplineFollower& f = *static_cast<SplineFollower*>(fc->data);
    const std::string sid = f.spline.empty() ? o->parent : f.spline;
    SceneObject* so = sid.empty() ? nullptr : scene.Find(sid);
    Component* sc = so ? so->Find("Spline") : nullptr;
    if (!sc) continue;
    const SplineCurve curve = SplineCurve::Of(*static_cast<const Spline*>(sc->data), scene.WorldMatrix(sid));
    const float L = curve.Length();
    if (!curve.Valid() || L <= 0) continue;
    if (f.direction == 0) { // first frame: the start point
      f.direction = 1;
      f.distance = std::clamp(f.startAt, 0.f, 1.f) * L;
    } else if (f.playing) {
      f.distance += (float)f.direction * f.speed * dt;
      switch (f.mode) {
        case SplineFollowMode::Once: f.distance = std::clamp(f.distance, 0.f, L); break;
        case SplineFollowMode::Loop:
          f.distance = std::fmod(f.distance, L);
          if (f.distance < 0) f.distance += L;
          break;
        case SplineFollowMode::PingPong:
          for (int guard = 0; guard < 8 && (f.distance > L || f.distance < 0); ++guard) {
            if (f.distance > L) { f.distance = 2 * L - f.distance; f.direction = -1; }
            if (f.distance < 0) { f.distance = -f.distance; f.direction = 1; }
          }
          f.distance = std::clamp(f.distance, 0.f, L);
          break;
      }
    }
    const SplineFrame fr = curve.FrameAtDistance(f.distance);
    const glm::vec3 pos = fr.position + fr.up * f.heightOffset;
    if (f.align) {
      const glm::quat q = FacingRotation(fr.forward * (float)f.direction, fr.up);
      SetWorldPose(scene, o->id, pos, &q);
    } else {
      SetWorldPose(scene, o->id, pos, nullptr);
    }
    moved = true;
  }
  return moved;
}

} // namespace bdg

#include "Render3D/RtReflect.h"
#include <algorithm>
#include <cmath>
#include <numeric>
#ifndef __EMSCRIPTEN__
#include <execution>
#define BDG_PAR std::execution::par,
#else
#define BDG_PAR
#endif

namespace bdg {
namespace {
constexpr float kPi = 3.14159265f;
glm::vec3 V(const Color& c, float s = 1.f) { return glm::vec3(c.r, c.g, c.b) * s; }
uint32_t Hash(uint32_t x) {
  x ^= x >> 16;
  x *= 0x7feb352dU;
  x ^= x >> 15;
  x *= 0x846ca68bU;
  x ^= x >> 16;
  return x;
}
float U01(uint32_t h) { return (float)(h >> 8) * (1.f / 16777216.f); }
} // namespace

glm::vec3 RtReflect::ShadeHit(const DynamicGI& world, const Light3D& light, const glm::vec3& p, const glm::vec3& n, const glm::vec3& albedo, const glm::vec3& emissive, bool withAmbient) {
  const RayScene& scene = world.Scene();
  const glm::vec3 L = glm::length(light.toLight) > 1e-6f ? glm::normalize(light.toLight) : glm::vec3(0, 1, 0);
  glm::vec3 e(0.f); // light arriving at the hit, before / pi
  const float nl = glm::dot(n, L);
  if (light.intensity > 0 && nl > 0 && !(light.shadows && scene.Occluded(p + n * 0.01f, L, 1e30f))) e += V(light.color, light.intensity) * nl;
  for (const LocalLight3D& l : light.locals) {
    const glm::vec3 toL = l.position - p;
    const float d2 = std::max(glm::dot(toL, toL), 1e-4f), range = std::max(l.range, 1e-3f);
    if (d2 >= range * range || l.intensity <= 0) continue;
    const glm::vec3 dir = toL / std::sqrt(d2);
    const float ln = glm::dot(n, dir);
    if (ln <= 0) continue;
    const float win = std::clamp(1.f - (d2 * d2) / (range * range * range * range), 0.f, 1.f);
    float atten = win * win / (d2 + 1.f);
    if (l.spot) {
      const float co = std::cos(glm::radians(std::max(l.outerAngle, 0.1f) * 0.5f)),
                  ci = std::cos(glm::radians(std::clamp(l.innerAngle, 0.f, l.outerAngle - 0.01f) * 0.5f));
      const float t = std::clamp((glm::dot(-dir, glm::normalize(l.direction)) - co) / std::max(ci - co, 1e-4f), 0.f, 1.f);
      atten *= t * t * (3 - 2 * t);
    }
    if (atten <= 0 || scene.Occluded(p + n * 0.01f, dir, std::sqrt(d2) - 0.02f)) continue;
    e += V(l.color, l.intensity) * atten * ln;
  }
  if (!withAmbient) return albedo * (e / kPi) + emissive;
  glm::vec3 ambient;
  if (world.Probes() > 0 && world.Seeded()) ambient = world.Irradiance(p + n * 0.05f, n, true);
  else if (light.background.draw) { // no grid: the sky's own colours (what the sky probe holds), up half zenith and horizon, down the ground
    const SkyBackground3D& bg = light.background;
    ambient = glm::mix(V(bg.ground, bg.intensity), 0.5f * (V(bg.zenith, bg.intensity) + V(bg.horizon, bg.intensity)), n.y * 0.5f + 0.5f);
  } else ambient = glm::mix(V(light.ground), V(light.sky), n.y * 0.5f + 0.5f); // no grid: the hemisphere the forward shader falls back to
  return albedo * (e / kPi + ambient) + emissive;
}

void RtReflect::Trace(const DynamicGI& world, const Light3D& light, const Camera& cam, int w, int h, uint32_t frame, int rays, Rows& out) const {
  out.y.clear();
  out.rgba.clear();
  if (w <= 0 || h <= 0) return;
  const RayScene& scene = world.Scene();
  const int perFrame = std::clamp((rays + w - 1) / std::max(w, 1), 1, h);
  // rows in a stride that is coprime with the height, so what one frame traces is spread over the picture
  int stride = 7;
  while (std::gcd(stride, h) != 1) ++stride;
  for (int j = 0; j < perFrame; ++j) out.y.push_back((int)(((uint64_t)frame * perFrame + j) * stride % (uint64_t)h));
  out.rgba.assign((size_t)perFrame * w * 4, 0.f);
  const bool have = scene.Triangles() > 0;
  const std::vector<glm::vec3>& normal = world.Normals();
  const std::vector<glm::vec3>& albedo = world.Albedos();
  const std::vector<glm::vec3>& glow = world.Emissives();
  const std::vector<float>& rough = world.Roughs();
  std::vector<int> ids((size_t)perFrame * w);
  std::iota(ids.begin(), ids.end(), 0);
  std::for_each(BDG_PAR ids.begin(), ids.end(), [&](int k) {
    float* px = &out.rgba[(size_t)k * 4];
    if (!have) return;
    const int x = k % w, y = out.y[(size_t)(k / w)];
    const glm::vec2 ndc = (glm::vec2(x + 0.5f, y + 0.5f) / glm::vec2((float)w, (float)h)) * 2.f - 1.f;
    const glm::vec4 farP = cam.invViewProj * glm::vec4(ndc, 1.f, 1.f);
    const glm::vec3 d = glm::normalize(glm::vec3(farP) / farP.w - cam.pos);
    RayHit hit;
    if (!scene.Intersect(cam.pos, d, 1e30f, hit) || hit.backface) return;
    const float r = rough[hit.tri];
    if (r > kOffAbove) return;
    const glm::vec3 n = normal[hit.tri], p = cam.pos + d * hit.t;
    glm::vec3 R = glm::reflect(d, n);
    if (r > kMirrorBelow) { // inside the lobe: a microfacet normal by GGX, a different one every frame (the accumulation averages them)
      const uint32_t s = Hash((uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u); // a low-discrepancy step per frame from a per-pixel start
      const float a2 = r * r * r * r, u1 = glm::fract(U01(s) + (float)(frame % 1024) * 0.7548776662f), u2 = glm::fract(U01(Hash(s + 1u)) + (float)(frame % 1024) * 0.5698402909f);
      const float cosT = std::sqrt((1.f - u1) / (1.f + (a2 - 1.f) * u1)), sinT = std::sqrt(std::max(1.f - cosT * cosT, 0.f)), phi = 2.f * kPi * u2;
      const glm::vec3 t = glm::normalize(std::fabs(n.x) > 0.5f ? glm::cross(n, glm::vec3(0, 1, 0)) : glm::cross(n, glm::vec3(1, 0, 0))), b = glm::cross(n, t);
      const glm::vec3 H = t * (sinT * std::cos(phi)) + b * (sinT * std::sin(phi)) + n * cosT;
      const glm::vec3 R2 = glm::reflect(d, H);
      if (glm::dot(R2, n) > 0.f) R = R2;
    }
    px[3] = -(1.f + r);
    RayHit h2;
    const bool got = scene.Intersect(p + n * 0.01f, R, 1e30f, h2);
    if (!got || h2.backface) return; // nothing there (the sky): the probe knows it better
    const glm::vec3 p2 = p + n * 0.01f + R * h2.t;
    const glm::vec3 c = ShadeHit(world, light, p2, normal[h2.tri], albedo[h2.tri], glow[h2.tri]);
    px[0] = c.x;
    px[1] = c.y;
    px[2] = c.z;
    px[3] = 1.f + r;
  });
}

glm::vec3 RtReflect::GiSample(const DynamicGI& world, const Light3D& light, const glm::vec3& p, const glm::vec3& n, uint32_t seed, float range) {
  const RayScene& scene = world.Scene();
  const bool probes = world.Probes() > 0 && world.Seeded();
  const uint32_t s = Hash(seed);
  const float u1 = U01(s), u2 = U01(Hash(s + 1u)), r = std::sqrt(u1), phi = 2.f * kPi * u2;
  const glm::vec3 t = glm::normalize(std::fabs(n.x) > 0.5f ? glm::cross(n, glm::vec3(0, 1, 0)) : glm::cross(n, glm::vec3(1, 0, 0))), b = glm::cross(n, t);
  const glm::vec3 d = glm::normalize(t * (r * std::cos(phi)) + b * (r * std::sin(phi)) + n * std::sqrt(1.f - u1));
  RayHit h;
  const glm::vec3 o = p + n * 0.01f;
  if (!scene.Intersect(o, d, 1e30f, h)) return world.Sky(light, d); // left the scene: the sky, whatever the range
  if (probes && h.t > range) return world.Irradiance(p + n * 0.05f, n, true); // far surfaces are the probes' business (their value is the light from all directions)
  const std::vector<glm::vec3>& normal = world.Normals();
  // The surface the ray found: what it lights directly, and one more bounce by a second ray (its own hit then has the probe's ambient), so that the
  // probes' error is damped by the albedo twice and the light that bounces twice in a room comes from rays rather than from the probe.
  glm::vec3 n2 = normal[h.tri]; // a surface is lit on the side the ray comes from (thin and double-sided things, windings that disagree)
  if (glm::dot(n2, d) > 0.f) n2 = -n2;
  const glm::vec3 p2 = o + d * h.t, a2 = world.Albedos()[h.tri];
  glm::vec3 c = ShadeHit(world, light, p2, n2, a2, world.Emissives()[h.tri], false);
  const uint32_t s2 = Hash(s + 7u);
  const float v1 = U01(s2), v2 = U01(Hash(s2 + 1u)), r2 = std::sqrt(v1), ph2 = 2.f * kPi * v2;
  const glm::vec3 t2 = glm::normalize(std::fabs(n2.x) > 0.5f ? glm::cross(n2, glm::vec3(0, 1, 0)) : glm::cross(n2, glm::vec3(1, 0, 0))), b2 = glm::cross(n2, t2);
  const glm::vec3 d2 = glm::normalize(t2 * (r2 * std::cos(ph2)) + b2 * (r2 * std::sin(ph2)) + n2 * std::sqrt(1.f - v1));
  RayHit h3;
  const glm::vec3 o2 = p2 + n2 * 0.01f;
  glm::vec3 li(0.f);
  if (!scene.Intersect(o2, d2, 1e30f, h3)) li = world.Sky(light, d2);
  else {
    if (probes && h3.t > range) li = world.Irradiance(p2 + n2 * 0.05f, n2, true);
    else {
      glm::vec3 n3 = normal[h3.tri];
      if (glm::dot(n3, d2) > 0.f) n3 = -n3;
      li = ShadeHit(world, light, o2 + d2 * h3.t, n3, world.Albedos()[h3.tri], world.Emissives()[h3.tri]);
    }
  }
  return c + a2 * li;
}

void RtReflect::TraceGi(const DynamicGI& world, const Light3D& light, const Camera& cam, int w, int h, uint32_t frame, int rays, Rows& out) const {
  out.y.clear();
  out.rgba.clear();
  if (w <= 0 || h <= 0) return;
  const RayScene& scene = world.Scene();
  const float stamp = Stamp(frame);
  const int perFrame = std::clamp((rays + w - 1) / std::max(w, 1), 1, h);
  int stride = 7;
  while (std::gcd(stride, h) != 1) ++stride;
  for (int j = 0; j < perFrame; ++j) out.y.push_back((int)(((uint64_t)frame * perFrame + j) * stride % (uint64_t)h));
  out.rgba.assign((size_t)perFrame * w * 4, 0.f);
  const bool have = scene.Triangles() > 0;
  const std::vector<glm::vec3>& normal = world.Normals();
  std::vector<int> ids((size_t)perFrame * w);
  std::iota(ids.begin(), ids.end(), 0);
  std::for_each(BDG_PAR ids.begin(), ids.end(), [&](int k) {
    float* px = &out.rgba[(size_t)k * 4];
    px[3] = -stamp;
    if (!have) return;
    const int x = k % w, y = out.y[(size_t)(k / w)];
    const glm::vec2 ndc = (glm::vec2(x + 0.5f, y + 0.5f) / glm::vec2((float)w, (float)h)) * 2.f - 1.f;
    const glm::vec4 farP = cam.invViewProj * glm::vec4(ndc, 1.f, 1.f);
    const glm::vec3 d = glm::normalize(glm::vec3(farP) / farP.w - cam.pos);
    RayHit hit;
    if (!scene.Intersect(cam.pos, d, 1e30f, hit)) return;
    glm::vec3 n = normal[hit.tri];
    if (glm::dot(n, d) > 0.f) n = -n;
    const glm::vec3 p = cam.pos + d * hit.t;
    const glm::vec3 c = GiSample(world, light, p, n, (uint32_t)x * 73856093u ^ (uint32_t)y * 19349663u ^ frame * 83492791u, kGiRange);
    px[0] = c.x;
    px[1] = c.y;
    px[2] = c.z;
    px[3] = stamp;
  });
}
} // namespace bdg

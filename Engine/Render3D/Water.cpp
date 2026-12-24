#include "Render3D/Water.h"
#include <algorithm>
#include <cmath>

namespace bdg {

void WaterWaves(const WaterSurface3D& w, WaterWave out[kWaterWaves]) {
  // one long swell and three shorter waves across it
  constexpr float kTurn[kWaterWaves] = {0, 32, -41, 77}, kLength[kWaterWaves] = {1, 0.62f, 0.37f, 0.21f},
                  kShare[kWaterWaves] = {0.5f, 0.27f, 0.15f, 0.08f};
  for (int i = 0; i < kWaterWaves; ++i) {
    const float a = glm::radians(w.direction + kTurn[i]), length = std::max(w.waveLength * kLength[i], 0.05f);
    WaterWave& v = out[i];
    v.dir = {std::cos(a), std::sin(a)};
    v.k = 6.2831853f / length;
    v.amplitude = std::max(w.waveHeight, 0.f) * 0.5f * kShare[i];
    v.speed = std::sqrt(9.81f / v.k) * w.waveSpeed;
    // sharper crests, never so sharp that the surface folds over itself
    v.steepness = v.amplitude > 0 ? std::min(0.7f, 0.8f / (v.k * v.amplitude * kWaterWaves)) : 0;
  }
}

glm::vec3 WaterDisplace(const WaterSurface3D& w, glm::vec2 p) {
  WaterWave waves[kWaterWaves];
  WaterWaves(w, waves);
  glm::vec3 d(0);
  for (const WaterWave& v : waves) {
    const float phase = v.k * (glm::dot(v.dir, p) - v.speed * w.time);
    const float c = std::cos(phase);
    d.x += v.steepness * v.amplitude * v.dir.x * c;
    d.z += v.steepness * v.amplitude * v.dir.y * c;
    d.y += v.amplitude * std::sin(phase);
  }
  return d;
}

float WaterHeight(const WaterSurface3D& w, glm::vec2 at) {
  glm::vec2 rest = at; // the rest point that moves to `at` (the waves shift sideways a little)
  for (int i = 0; i < 4; ++i) {
    const glm::vec3 d = WaterDisplace(w, rest);
    rest = at - glm::vec2(d.x, d.z);
  }
  return WaterDisplace(w, rest).y;
}

bool WaterContains(const WaterSurface3D& w, glm::vec2 at) {
  return std::abs(at.x - w.center.x) <= w.size.x * 0.5f && std::abs(at.y - w.center.z) <= w.size.y * 0.5f;
}

float WaterBuoyancy(const WaterSurface3D& w, const glm::vec3& centre, const glm::mat3& axes, const glm::vec3& half, const glm::vec3& velocity,
                    const glm::vec3& spin, float mass, float gravity, float buoyancy, float drag, glm::vec3& force, glm::vec3& torque) {
  // height of the box as it lies now
  const float tall = std::abs(axes[0].y) * half.x + std::abs(axes[1].y) * half.y + std::abs(axes[2].y) * half.z;
  float under = 0;
  for (int i = 0; i < 4; ++i) {
    const glm::vec3 arm = axes[0] * (half.x * (i & 1 ? 0.7f : -0.7f)) + axes[2] * (half.z * (i & 2 ? 0.7f : -0.7f));
    const glm::vec3 p = centre + arm;
    const glm::vec2 at(p.x, p.z);
    if (!WaterContains(w, at) || p.y < w.center.y - w.depth - tall) continue;
    const float surface = w.center.y + WaterHeight(w, at);
    const float share = std::clamp((surface - (p.y - tall)) / std::max(tall * 2.f, 1e-3f), 0.f, 1.f);
    if (share <= 0) continue;
    const glm::vec3 point = velocity + glm::cross(spin, arm);
    const glm::vec3 f = (glm::vec3(0, gravity * buoyancy, 0) - point * drag) * (mass * share * 0.25f);
    force += f;
    torque += glm::cross(arm, f);
    under += share * 0.25f;
  }
  torque -= spin * (mass * drag * under * glm::dot(half, half) * 0.3f);
  return under;
}

} // namespace bdg

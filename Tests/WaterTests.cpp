// Water (graphics upgrades GFX-2): the CPU waves and the buoyancy on them.
#include "Render3D/Water.h"
#include "bdg_test.h"
#include <cmath>

using namespace bdg;

TEST_CASE("water: waves stay within their height, move with time and are found where they stand (GFX-2)") {
  WaterSurface3D w;
  w.waveHeight = 1.f;
  w.waveLength = 9.f;
  float low = 0, high = 0;
  for (int i = 0; i < 400; ++i) {
    const glm::vec2 rest(i * 0.37f, i * 0.11f);
    const glm::vec3 d = WaterDisplace(w, rest);
    low = std::min(low, d.y);
    high = std::max(high, d.y);
    // the height asked at the moved point is the height of the point that moved there
    CHECK(std::abs(WaterHeight(w, rest + glm::vec2(d.x, d.z)) - d.y) < 0.02f);
  }
  CHECK(high > 0.25f && high <= 0.5f && low < -0.25f && low >= -0.5f);
  const float before = WaterHeight(w, {1, 2});
  w.time = 1.3f;
  CHECK(std::abs(WaterHeight(w, {1, 2}) - before) > 0.01f);
  w.waveHeight = 0;
  CHECK(WaterHeight(w, {1, 2}) == 0.f);
}

TEST_CASE("water: a box settles where its buoyancy balances its weight (GFX-2)") {
  WaterSurface3D w;
  w.waveHeight = 0;
  auto settle = [&](float buoyancy, float start) {
    float y = start, v = 0;
    for (int i = 0; i < 1200; ++i) {
      glm::vec3 force(0), torque(0);
      WaterBuoyancy(w, {0, y, 0}, glm::mat3(1), glm::vec3(0.5f), {0, v, 0}, glm::vec3(0), 2.f, 9.81f, buoyancy, 2.f, force, torque);
      v += (force.y / 2.f - 9.81f) / 60.f;
      y += v / 60.f;
    }
    return y;
  };
  CHECK(std::abs(settle(2.f, 2.f)) < 0.02f);          // half out: its centre at the surface
  CHECK(std::abs(settle(4.f, -1.f) - 0.25f) < 0.02f); // a quarter under
  CHECK(settle(0.f, 1.f) < -20.f);                    // no buoyancy: falls through
  glm::vec3 force(0), torque(0);
  CHECK(WaterBuoyancy(w, {100, 0, 0}, glm::mat3(1), glm::vec3(0.5f), glm::vec3(0), glm::vec3(0), 1, 9.81f, 2, 2, force, torque) == 0.f);
  CHECK(force == glm::vec3(0) && torque == glm::vec3(0));
  CHECK(WaterContains(w, {19.9f, -19.9f}) && !WaterContains(w, {20.1f, 0}));
}

#pragma once
// Water (graphics upgrades GFX-2): a rectangle of waves at height `center.y` with `depth` metres of water below it.
// The wave maths here is the CPU twin of the vertex shader in Renderer3D (buoyancy asks it where the surface is).
#include "RHI/RHI.h"
#include <glm/glm.hpp>

namespace bdg {

struct WaterSurface3D {
  glm::vec3 center{0};
  glm::vec2 size{40, 40};     // metres along x and z
  float depth = 20;           // water below the surface (underwater fog, buoyancy)
  float waveHeight = 0.3f;    // crest to trough, about
  float waveLength = 8;       // of the longest of the four waves
  float waveSpeed = 1;        // times the deep-water speed of that length
  float direction = 30;       // degrees from +x toward +z
  Color shallow{0.10f, 0.45f, 0.45f, 1}, deep{0.005f, 0.05f, 0.09f, 1}; // linear
  float clarity = 4;          // metres of water that let about a third of the light through
  float foam = 0.4f;          // depth in metres where the shore foam ends (0 = none)
  float roughness = 0.08f;
  float time = 0;             // seconds
};

struct WaterWave { glm::vec2 dir; float k, amplitude, speed, steepness; };
constexpr int kWaterWaves = 4;
void WaterWaves(const WaterSurface3D& w, WaterWave out[kWaterWaves]);
// Gerstner: where the rest point p (world x, z) has moved to, relative to the flat surface.
glm::vec3 WaterDisplace(const WaterSurface3D& w, glm::vec2 p);
// Height of the surface above the flat level at world (x, z).
float WaterHeight(const WaterSurface3D& w, glm::vec2 at);
bool WaterContains(const WaterSurface3D& w, glm::vec2 at); // inside the rectangle

// Buoyancy on a box (half extents, rotated by `axes`, columns normalised) moving at `velocity` with `spin` (rad/s):
// the lift and drag at its four lower corners, added to `force` and `torque`. `buoyancy` 1 = neutral, 2 = half out.
// Returns the share of the box under water (0 = dry: nothing added).
float WaterBuoyancy(const WaterSurface3D& w, const glm::vec3& centre, const glm::mat3& axes, const glm::vec3& half, const glm::vec3& velocity,
                    const glm::vec3& spin, float mass, float gravity, float buoyancy, float drag, glm::vec3& force, glm::vec3& torque);

} // namespace bdg

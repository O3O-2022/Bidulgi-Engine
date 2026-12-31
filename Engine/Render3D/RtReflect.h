#pragma once
// Reflections of what is off screen (GFX-10, Docs/features/ray-reflections.md): a ray per pixel of a half-size grid along
// the reflected direction, lit at its hit like the forward shader lights a diffuse surface (sun with a shadow ray, local
// lights, the GI probes, the surface's colour and glow). A ray that finds nothing, or a surface rougher than the reflection
// reaches, leaves the pixel to the probe / SSR.
//
// This is the CPU source of those rays (RayScene, the same triangles the GI probes trace): rows of the grid per frame, so the
// reflection of a still camera is complete within a second and a moving one fills in behind it. The GPU tracer (lane B's
// Vulkan ray queries, GFX-9) writes the same half-size image, so everything after it (accumulation, blur, blend) stays.
#include "Render3D/DynamicGI.h"
#include "Render3D/Renderer3D.h"
#include <cstdint>
#include <vector>

namespace bdg {
class RtReflect {
public:
  static constexpr float kMirrorBelow = 0.1f, kOffAbove = 0.85f; // roughness: one exact ray, no ray at all
  struct Camera {
    glm::vec3 pos{0};
    glm::mat4 invViewProj{1.f};
  };
  // One row of the grid: x, y of the first texel is (0, y); rgba per texel, w floats * 4. For reflections the alpha is
  // what RtDenoise reads (+(1 + roughness): hit, rgb its radiance; -(1 + roughness): nothing hit; 0: no ray here); for
  // the indirect light (TraceGi) it is +-Stamp(frame).
  struct Rows {
    std::vector<int> y;
    std::vector<float> rgba;
  };
  static float Stamp(uint32_t frame) { return (float)(1 + (frame & 255)); }
  // Traces `rays` pixels of the w x h grid (whole rows, at least one) and returns them. `world` supplies the triangles and
  // the probes (its own scene when the GI is off: see Own()).
  void Trace(const DynamicGI& world, const Light3D& light, const Camera& cam, int w, int h, uint32_t frame, int rays, Rows& out) const;
  // What a surface at p with normal n, colour a and glow e sends back: the sun (shadow ray), local lights, the ambient.
  static glm::vec3 ShadeHit(const DynamicGI& world, const Light3D& light, const glm::vec3& p, const glm::vec3& n, const glm::vec3& albedo, const glm::vec3& emissive, bool withAmbient = true);
  // GFX-11 fine indirect light: one cosine ray from a surface point. A hit within `range` is lit like a reflection's hit; a ray that
  // leaves (or goes beyond the range) takes what the probes have there; with no probe grid running the range is unlimited and the
  // ray that leaves sees the sky. Returns the light arriving along the ray (the same units as the probes' irradiance / pi).
  static glm::vec3 GiSample(const DynamicGI& world, const Light3D& light, const glm::vec3& p, const glm::vec3& n, uint32_t seed, float range);
  // Metres a ray's hit is lit directly; farther, the probes stand in. 4 m let the coarse probes leak light into recesses
  // (Bistro windows, Sponza arches: 2-3/255 too bright against whole paths), so only very far hits take them now.
  static constexpr float kGiRange = 1000.f;
  // The same rows as Trace, for the diffuse light of the surface each pixel sees: alpha +stamp with rgb the sample, -stamp for sky.
  void TraceGi(const DynamicGI& world, const Light3D& light, const Camera& cam, int w, int h, uint32_t frame, int rays, Rows& out) const;
  DynamicGI& Own() { return own_; } // a scene of its own for when no GI grid is running
private:
  DynamicGI own_;
};
}

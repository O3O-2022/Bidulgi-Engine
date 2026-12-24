#pragma once
// Drawing particles (queue 6-VFX P-1): camera-facing soft round sprites, built on the CPU each frame and drawn inside
// the 3D renderer's scene pass (RenderExtras::transparent), so they are depth-tested against the scene, in linear
// light, with bloom on bright additive ones. Alpha-blended particles are sorted back to front; additive ones need no
// order. Materials, flipbooks, soft particles and lit particles come later (particles.md).
#include "RHI/RHI.h"
#include "Render3D/Renderer3D.h"
#include <glm/glm.hpp>
#include <cstddef>

namespace bdg {
class VfxWorld;

// Returns the number of particles drawn. geo: the renderer's scene normal + view depth (soft particles, depth
// collision; invalid = none). Also runs the GPU emitters' pending compute steps.
size_t DrawParticles(RHI& rhi, VfxWorld& world, const glm::mat4& view, const glm::mat4& proj, TextureHandle geo = {});
bool ParticleComputeAvailable(RHI& rhi);

// Mesh and Light renderers: real scene objects and lights, added to the frame's draw list before Renderer3D::Render
// (at most 500 meshes and 32 lights). The meshes belong to the renderer that drew them.
struct VfxMeshes {
  Mesh3D shape[3]; // cube, sphere, cone
  bool made = false;
};
void AppendParticleScene(const VfxWorld& world, Renderer3D& renderer, VfxMeshes& meshes, std::vector<DrawItem3D>& items,
                         std::vector<LocalLight3D>& lights);
void DestroyVfxMeshes(Renderer3D& renderer, VfxMeshes& meshes);
void ShutdownParticleRenderer(RHI& rhi);
} // namespace bdg

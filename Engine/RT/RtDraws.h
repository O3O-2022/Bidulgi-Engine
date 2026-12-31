#pragma once
// The renderer's draw list as the traced scene (GFX-9). Blended surfaces and meshes without a CPU copy (skinned
// targets) are left out; they keep their place in the list, so instance indices match item indices.
#include "Render3D/Renderer3D.h"
#include "RT/VulkanRT.h"

namespace bdg::rt {

inline void RtInstances(const std::vector<DrawItem3D>& items, std::vector<RtInstance>& out) {
  out.assign(items.size(), {});
  for (size_t i = 0; i < items.size(); ++i) {
    const DrawItem3D& it = items[i];
    const Material3D& m = it.material;
    if (!it.mesh || m.alpha == Material3D::Alpha::Blend) continue;
    RtInstance& r = out[i];
    r.mesh = it.mesh->source;
    if (!r.mesh && it.mesh->bind && it.mesh->poseSerial) { // a skinned target: its posed vertices live on the GPU
      r.mesh = it.mesh->bind;
      r.posed = it.mesh->vertices;
      r.pose = it.mesh->poseSerial;
    }
    r.model = it.model;
    r.material = {{m.baseColor.r, m.baseColor.g, m.baseColor.b}, {m.emissive.r, m.emissive.g, m.emissive.b}, m.metallic, m.roughness, m.alphaCutoff,
                  m.baseMap, m.emissiveMap, m.alpha == Material3D::Alpha::Mask};
  }
}

} // namespace bdg::rt

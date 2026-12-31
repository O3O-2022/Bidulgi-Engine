#pragma once
// The renderer's draw list as the traced scene (GFX-9). Blended surfaces and meshes without a CPU copy (skinned
// targets) are left out; they keep their place in the list, so instance indices match item indices.
#include "Render3D/Renderer3D.h"
#include "RT/VulkanRT.h"

#include <algorithm>
#include <functional>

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

// The surfaces as the CPU tracer counts them (DynamicGI::SetScene): metal darkens, the metal-rough map counts, an unlit
// surface glows with its own colour. `mean`: a texture's mean linear colour.
inline void RtShading(const std::vector<DrawItem3D>& items, std::vector<RtInstance>& scene, const std::function<glm::vec3(TextureHandle)>& mean) {
  for (size_t i = 0; i < scene.size() && i < items.size(); ++i) {
    if (!scene[i].mesh) continue;
    RtMaterial& m = scene[i].material;
    const Material3D& from = items[i].material;
    float metal = from.metallic;
    if (from.metalRoughMap.Valid()) {
      const glm::vec3 mr = mean(from.metalRoughMap);
      metal *= std::clamp(mr.z, 0.f, 1.f);
      m.roughness = std::clamp(m.roughness * std::clamp(mr.y, 0.f, 1.f), 0.f, 1.f);
    }
    if (from.unlit) {
      m.emissive = m.emissive * (from.emissiveMap.Valid() ? mean(from.emissiveMap) : glm::vec3(1.f)) +
                   m.baseColor * (from.baseMap.Valid() ? mean(from.baseMap) : glm::vec3(1.f));
      m.emissiveMap = {};
      m.baseColor = glm::vec3(0.f);
    }
    m.metallic = std::clamp(metal, 0.f, 1.f);
    m.baseColor *= 1.f - 0.8f * m.metallic;
  }
}

} // namespace bdg::rt

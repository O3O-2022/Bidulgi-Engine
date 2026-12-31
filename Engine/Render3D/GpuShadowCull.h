#pragma once
// GFX-15: the shadow casters of each cascade picked on the GPU (Docs/features/gpu-culling.md). The caster list is grouped once (by the renderer's shadow key: alike
// casters share a draw) and kept while its hash stays the same; every frame a compute shader keeps, per cascade, the casters inside the cascade's frustum that can
// throw a shadow on what the camera sees and are not too small to matter, and the draws read the counts (indirect draws). Same tests as the CPU lists.
#include "Render3D/Renderer3D.h"
#include <vector>

namespace bdg {
class GpuShadowCull {
public:
  bool Create(RHI& rhi);
  void Destroy(RHI& rhi);
  bool Ready() const { return pipe_.Valid(); }
  struct Run { uint32_t item, first, count; }; // item: one of the group (mesh, base map); first/count: its stretch of the instance stream
  // `casters` sorted so alike ones are next to each other, `groupFirst` the positions where a new group starts; lo/hi the world boxes, hasBox per item.
  void Build(RHI& rhi, const std::vector<DrawItem3D>& items, const std::vector<size_t>& casters, const std::vector<size_t>& groupFirst, const std::vector<glm::vec3>& lo,
             const std::vector<glm::vec3>& hi, uint64_t layoutHash);
  void Upload(RHI& rhi, const std::vector<DrawItem3D>& items, const std::vector<glm::vec3>& lo, const std::vector<glm::vec3>& hi, uint64_t dataHash); // the boxes
  uint64_t LayoutHash() const { return layoutHash_; }
  uint64_t DataHash() const { return dataHash_; }
  struct Params {
    glm::vec4 planes[6];     // the cascade's frustum
    bool culling = true;     // QualitySettings::culling
    float smallFactor = 0.f; // > 0: a caster whose box diagonal times this is under 1.5 texels is left out
    bool sweep = false;      // can the shadow reach what the camera sees? (swept down to the lowest ground)
    glm::vec3 toLight{0, 1, 0};
    float minY = 0.f;
    glm::vec4 camPlanes[6];  // the camera's frustum, without the TAA jitter
    glm::vec3 sliceLo{0}, sliceHi{0}; // the part of the camera's frustum this cascade receives shadows on
  };
  void Cull(RHI& rhi, int cascade, const Params& p);
  const std::vector<Run>& Runs() const { return runs_; }
  BufferHandle Commands(int cascade) const { return cmd_[cascade]; }
  BufferHandle Ids(int cascade) const { return ids_[cascade]; }
  size_t Items() const { return items_; }

private:
  PipelineHandle pipe_;
  BufferHandle ubo_, bounds_, cmd_[4], ids_[4];
  size_t boundsCap_ = 0, cmdCap_ = 0, idsCap_ = 0, items_ = 0, slots_ = 0;
  std::vector<Run> runs_;
  std::vector<int32_t> runOf_;
  std::vector<uint32_t> indexCount_; // per run
  uint64_t layoutHash_ = 0, dataHash_ = 0;
};
}

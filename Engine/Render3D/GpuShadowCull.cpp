#include "Render3D/GpuShadowCull.h"
#include <algorithm>
#include <cstring>

namespace bdg {
namespace {
const char* kCullShadowCS = R"(#version 450 core
layout(local_size_x = 64) in;
layout(std430, binding = 0) readonly buffer Bounds { vec4 uBound[]; };   // per item: lo.xyz + run (-1: not a caster), hi.xyz + 1 when it has a box
layout(std430, binding = 1) buffer Commands { uint uCmd[]; };           // per run: indexCount, instanceCount, firstIndex, baseVertex, baseInstance
layout(std430, binding = 2) writeonly buffer Ids { float uIds[]; };
layout(std140, binding = 3) uniform Cull {
  vec4 uPlane[6];    // the cascade's frustum
  vec4 uInfo;        // x items, y culling on, z sweep on, w small factor (0 = off)
  vec4 uLight;       // xyz toward the light, w lowest ground
  vec4 uCamPlane[6];
  vec4 uSliceLo;
  vec4 uSliceHi;
};
bool Inside(vec4 plane[6], vec3 lo, vec3 hi) {
  vec3 c = (lo + hi) * 0.5, e = (hi - lo) * 0.5;
  for (int k = 0; k < 6; ++k) {
    float r = dot(e, abs(plane[k].xyz));
    if (dot(plane[k].xyz, c) + plane[k].w < -r) return false;
  }
  return true;
}
void main() {
  uint i = gl_GlobalInvocationID.x;
  if (i >= uint(uInfo.x)) return;
  vec4 a = uBound[2u * i], b = uBound[2u * i + 1u];
  int run = int(a.w);
  if (run < 0) return;
  if (b.w > 0.5) {
    if (uInfo.y > 0.5 && !Inside(uPlane, a.xyz, b.xyz)) return;
    if (uInfo.z > 0.5) { // swept down to the ground along the light: can it shade anything the camera sees?
      float len = clamp((b.y - uLight.w) / uLight.y, 0.0, 150.0);
      vec3 off = -uLight.xyz * len;
      vec3 sLo = min(a.xyz, a.xyz + off) - vec3(1.0), sHi = max(b.xyz, b.xyz + off) + vec3(1.0);
      if (!Inside(uCamPlane, sLo, sHi)) return;
      if (any(greaterThan(sLo, uSliceHi.xyz)) || any(lessThan(sHi, uSliceLo.xyz))) return;
    }
    if (uInfo.w > 0.0 && length(b.xyz - a.xyz) * uInfo.w < 1.5) return;
  }
  uint slot = atomicAdd(uCmd[uint(run) * 5u + 1u], 1u);
  uIds[uCmd[uint(run) * 5u + 4u] + slot] = float(i);
}
)";
} // namespace

bool GpuShadowCull::Create(RHI& rhi) {
  if (!rhi.SupportsCompute()) return false;
  pipe_ = rhi.CreateComputePipeline(kCullShadowCS, "cull.shadow");
  ubo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, 512, true);
  return pipe_.Valid();
}

void GpuShadowCull::Destroy(RHI& rhi) {
  rhi.DestroyPipeline(pipe_);
  for (BufferHandle b : {ubo_, bounds_, cmd_[0], cmd_[1], cmd_[2], cmd_[3], ids_[0], ids_[1], ids_[2], ids_[3]}) rhi.DestroyBuffer(b);
  *this = GpuShadowCull();
}

void GpuShadowCull::Build(RHI& rhi, const std::vector<DrawItem3D>& items, const std::vector<size_t>& casters, const std::vector<size_t>& groupFirst, const std::vector<glm::vec3>&,
                          const std::vector<glm::vec3>&, uint64_t layoutHash) {
  runs_.clear();
  indexCount_.clear();
  runOf_.assign(items.size(), -1);
  uint32_t slot = 0;
  for (size_t g = 0; g < groupFirst.size(); ++g) {
    const size_t k = groupFirst[g], e = g + 1 < groupFirst.size() ? groupFirst[g + 1] : casters.size();
    for (size_t j = k; j < e; ++j) runOf_[casters[j]] = (int32_t)runs_.size();
    runs_.push_back({(uint32_t)casters[k], slot, (uint32_t)(e - k)});
    indexCount_.push_back(items[casters[k]].mesh->indexCount);
    slot += (uint32_t)(e - k);
  }
  slots_ = slot;
  items_ = items.size();
  layoutHash_ = layoutHash;
  dataHash_ = ~0ull; // the boxes follow (Upload)
  if (cmdCap_ < runs_.size() * 20) {
    cmdCap_ = std::max<size_t>(runs_.size(), 64) * 20 * 2;
    for (BufferHandle& b : cmd_) { rhi.DestroyBuffer(b); b = rhi.CreateBuffer(BufferUsage::Storage, nullptr, cmdCap_, true); }
  }
  if (idsCap_ < slots_ * 4) {
    idsCap_ = std::max<size_t>(slots_, 256) * 4 * 2;
    for (BufferHandle& b : ids_) { rhi.DestroyBuffer(b); b = rhi.CreateBuffer(BufferUsage::Vertex, nullptr, idsCap_, true); }
  }
}

void GpuShadowCull::Upload(RHI& rhi, const std::vector<DrawItem3D>& items, const std::vector<glm::vec3>& lo, const std::vector<glm::vec3>& hi, uint64_t dataHash) {
  std::vector<float> bd(items.size() * 8, 0.f);
  for (size_t i = 0; i < items.size(); ++i) {
    float* o = &bd[i * 8];
    o[3] = (float)(i < runOf_.size() ? runOf_[i] : -1);
    if (o[3] < 0.f) continue;
    o[0] = lo[i].x; o[1] = lo[i].y; o[2] = lo[i].z;
    o[4] = hi[i].x; o[5] = hi[i].y; o[6] = hi[i].z;
    o[7] = items[i].mesh->boundsMin != items[i].mesh->boundsMax ? 1.f : 0.f;
  }
  if (bd.size() * sizeof(float) > boundsCap_) {
    rhi.DestroyBuffer(bounds_);
    boundsCap_ = bd.size() * sizeof(float) * 2;
    bounds_ = rhi.CreateBuffer(BufferUsage::Storage, nullptr, boundsCap_, true);
  }
  if (!bd.empty()) rhi.UpdateBuffer(bounds_, bd.data(), bd.size() * sizeof(float));
  dataHash_ = dataHash;
}

void GpuShadowCull::Cull(RHI& rhi, int cascade, const Params& p) {
  if (runs_.empty() || cascade < 0 || cascade > 3) return;
  std::vector<uint32_t> cmd(runs_.size() * 5, 0u);
  for (size_t r = 0; r < runs_.size(); ++r) {
    cmd[r * 5] = indexCount_[r];
    cmd[r * 5 + 4] = runs_[r].first;
  }
  struct CullData { float plane[6][4]; float info[4]; float light[4]; float camPlane[6][4]; float sliceLo[4]; float sliceHi[4]; } d{};
  for (int k = 0; k < 6; ++k) {
    std::memcpy(d.plane[k], &p.planes[k], 16);
    std::memcpy(d.camPlane[k], &p.camPlanes[k], 16);
  }
  d.info[0] = (float)items_;
  d.info[1] = p.culling ? 1.f : 0.f;
  d.info[2] = p.sweep ? 1.f : 0.f;
  d.info[3] = p.smallFactor;
  d.light[0] = p.toLight.x; d.light[1] = p.toLight.y; d.light[2] = p.toLight.z; d.light[3] = p.minY;
  d.sliceLo[0] = p.sliceLo.x; d.sliceLo[1] = p.sliceLo.y; d.sliceLo[2] = p.sliceLo.z;
  d.sliceHi[0] = p.sliceHi.x; d.sliceHi[1] = p.sliceHi.y; d.sliceHi[2] = p.sliceHi.z;
  rhi.UpdateBuffer(cmd_[cascade], cmd.data(), cmd.size() * sizeof(uint32_t));
  rhi.UpdateBuffer(ubo_, &d, sizeof(d));
  rhi.BindStorageBuffer(0, bounds_);
  rhi.BindStorageBuffer(1, cmd_[cascade]);
  rhi.BindStorageBuffer(2, ids_[cascade]);
  rhi.BindUniformBuffer(3, ubo_);
  rhi.Dispatch(pipe_, (uint32_t)((items_ + 63) / 64));
}
}

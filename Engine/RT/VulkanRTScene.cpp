// Acceleration structures of the traced scene and ray queries against them (GFX-9 steps 2 and 4).
#ifdef _WIN32
#include "RT/VulkanRTImpl.h"
#include "RT/shaders/trace.spv.h"

#include <algorithm>
#include <chrono>
#include <cstring>

namespace bdg::rt {
namespace {
constexpr VkDeviceSize kBlockBytes = 32 * 1024 * 1024;
constexpr VkDeviceSize kScratchBatch = 64 * 1024 * 1024; // builds are batched up to this much scratch memory
constexpr VkDeviceSize Up(VkDeviceSize v, VkDeviceSize a) { return (v + a - 1) / a * a; }

void Barrier(PFN_vkCmdPipelineBarrier cmd, VkCommandBuffer c, VkPipelineStageFlags from, VkAccessFlags wrote, VkPipelineStageFlags to, VkAccessFlags reads) {
  VkMemoryBarrier m{VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, wrote, reads};
  cmd(c, from, to, 0, 1, &m, 0, nullptr, 0, nullptr);
}
constexpr VkPipelineStageFlags kBuild = VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR;
constexpr VkAccessFlags kAsRead = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR, kAsWrite = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
} // namespace

bool VulkanRT::Impl::CreateBuffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host) {
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
  info.size = b.size = std::max<VkDeviceSize>(size, 16);
  info.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
  if (!Ok(vkCreateBuffer(device, &info, nullptr, &b.buffer), "buffer")) return false;
  VkMemoryRequirements need;
  vkGetBufferMemoryRequirements(device, b.buffer, &need);
  VkPhysicalDeviceMemoryProperties m;
  vkGetPhysicalDeviceMemoryProperties(physical, &m);
  const VkMemoryPropertyFlags want = host ? VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT : VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
  VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO};
  flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags};
  ai.allocationSize = need.size;
  while (ai.memoryTypeIndex < m.memoryTypeCount &&
         !((need.memoryTypeBits & (1u << ai.memoryTypeIndex)) && (m.memoryTypes[ai.memoryTypeIndex].propertyFlags & want) == want))
    ++ai.memoryTypeIndex;
  if (!Ok(vkAllocateMemory(device, &ai, nullptr, &b.memory), "buffer memory")) return false;
  if (!Ok(vkBindBufferMemory(device, b.buffer, b.memory, 0), "bind buffer")) return false;
  if (host && !Ok(vkMapMemory(device, b.memory, 0, VK_WHOLE_SIZE, 0, &b.mapped), "map")) return false;
  const VkBufferDeviceAddressInfo address{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, b.buffer};
  b.address = vkGetBufferDeviceAddress(device, &address);
  return true;
}

void VulkanRT::Impl::Destroy(Buffer& b) {
  if (b.buffer) vkDestroyBuffer(device, b.buffer, nullptr);
  if (b.memory) vkFreeMemory(device, b.memory, nullptr);
  b = {};
}

// Room for one bottom-level structure in a shared buffer.
bool VulkanRT::Impl::Place(Arena& arena, VkDeviceSize size, uint32_t& block, VkDeviceSize& offset) {
  std::vector<Block>& blocks = arena.blocks;
  for (block = 0; block < blocks.size(); ++block) {
    Block& k = blocks[block];
    if (k.buffer.buffer && Up(k.used, 256) + size <= k.buffer.size) break;
  }
  if (block == blocks.size()) {
    for (block = 0; block < blocks.size() && blocks[block].buffer.buffer; ++block) {}
    if (block == blocks.size()) blocks.emplace_back();
    if (!CreateBuffer(blocks[block].buffer, std::max(size, kBlockBytes), arena.usage, false)) return false;
  }
  Block& k = blocks[block];
  offset = Up(k.used, 256);
  k.used = offset + size;
  ++k.live;
  return true;
}

void VulkanRT::Impl::Free(Arena& arena, uint32_t block) {
  if (block < arena.blocks.size() && --arena.blocks[block].live == 0) {
    Destroy(arena.blocks[block].buffer);
    arena.blocks[block].used = 0;
  }
}

void VulkanRT::Impl::Release(Blas& b) {
  if (b.as) {
    vkDestroyAccelerationStructureKHR(device, b.as, nullptr);
    Free(structures, b.block);
    Free(vertexData, b.data.block);
  }
  b = {};
}

void VulkanRT::Impl::Release(Skinned& s) {
  if (s.as) vkDestroyAccelerationStructureKHR(device, s.as, nullptr);
  if (s.gl.Valid()) rhi->DestroyBuffer(s.gl);
  Destroy(s.vertices), Destroy(s.indices), Destroy(s.storage), Destroy(s.scratch);
  s = {};
}

// The buffers of one skinned target: the vertices (shared with OpenGL) and the indices (the mesh's, once).
bool VulkanRT::Impl::CreateSkinned(Skinned& s, const std::shared_ptr<const MeshData>& mesh) {
  s.mesh = mesh;
  const VkDeviceSize bytes = mesh->vertices.size() * sizeof(Vertex3D);
  VkExternalMemoryBufferCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_BUFFER_CREATE_INFO};
  external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
  VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, &external};
  info.size = s.vertices.size = bytes;
  info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR |
               VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
  if (!Ok(vkCreateBuffer(device, &info, nullptr, &s.vertices.buffer), "skinned buffer")) return false;
  VkMemoryRequirements need;
  vkGetBufferMemoryRequirements(device, s.vertices.buffer, &need);
  VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
  dedicated.buffer = s.vertices.buffer;
  VkExportMemoryAllocateInfo exported{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, &dedicated};
  exported.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
  VkMemoryAllocateFlagsInfo flags{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO, &exported};
  flags.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
  VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &flags};
  ai.allocationSize = need.size;
  ai.memoryTypeIndex = MemoryType(need.memoryTypeBits);
  if (!Ok(vkAllocateMemory(device, &ai, nullptr, &s.vertices.memory), "skinned memory")) return false;
  if (!Ok(vkBindBufferMemory(device, s.vertices.buffer, s.vertices.memory, 0), "bind skinned")) return false;
  VkMemoryGetWin32HandleInfoKHR get{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR};
  get.memory = s.vertices.memory;
  get.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
  HANDLE handle = nullptr;
  if (!Ok(vkGetMemoryWin32HandleKHR(device, &get, &handle), "skinned handle")) return false;
  s.gl = rhi->ImportBuffer(handle, need.size);
  CloseHandle(handle);
  if (!s.gl.Valid()) return false;
  const VkBufferDeviceAddressInfo address{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, s.vertices.buffer};
  s.vertices.address = vkGetBufferDeviceAddress(device, &address);
  if (!CreateBuffer(s.indices, mesh->indices.size() * sizeof(uint32_t),
                    VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true))
    return false;
  std::memcpy(s.indices.mapped, mesh->indices.data(), mesh->indices.size() * sizeof(uint32_t));
  return true;
}

glm::vec3 VulkanRT::Impl::Mean(TextureHandle t) {
  if (auto it = means.find(t.id); it != means.end()) return it->second;
  float m[4] = {};
  bool srgb = false;
  glm::vec3 c(0.5f);
  if (rhi->ReadTextureMean(t, m, &srgb)) {
    c = glm::clamp(glm::vec3(m[0], m[1], m[2]), glm::vec3(0.f), glm::vec3(1.f));
    if (srgb) c = glm::pow(c, glm::vec3(2.2f));
  }
  return means[t.id] = c;
}

// The alpha of a base map, at most 128 x 128 texels (nearest of a small mip level: reading a 4k picture back would
// stall a frame), one byte each.
VulkanRT::Impl::Alpha VulkanRT::Impl::Coverage(TextureHandle t) {
  if (auto it = alphaOf.find(t.id); it != alphaOf.end()) return it->second;
  Alpha a; // size 0: solid
  std::vector<float> px;
  int32_t w = 0, h = 0;
  int32_t level = 0;
  rhi->TextureSize(t, w, h);
  for (int32_t lw = 0, lh = 0; std::max(w, h) > 256 && rhi->TextureSize(t, lw, lh, level + 1); ++level) w = lw, h = lh;
  if (w > 0 && h > 0 && (int64_t)w * h <= 8192 * 8192 && rhi->ReadTexture(t, w, h, px, level)) {
    const int32_t gw = std::min(w, 128), gh = std::min(h, 128);
    a.offset = (uint32_t)alphaBytes.size();
    a.size = (uint32_t)gw | ((uint32_t)gh << 16);
    alphaBytes.resize(alphaBytes.size() + ((size_t)gw * gh + 3) / 4, 0u);
    for (int32_t y = 0; y < gh; ++y)
      for (int32_t x = 0; x < gw; ++x) {
        const size_t from = ((size_t)((2 * y + 1) * h / (2 * gh)) * w + (size_t)((2 * x + 1) * w / (2 * gw))) * 4 + 3;
        const size_t k = (size_t)y * gw + x;
        alphaBytes[a.offset + k / 4] |= (uint32_t)std::lround(std::clamp(px[from], 0.f, 1.f) * 255.f) << (8 * (k % 4));
      }
  }
  return alphaOf[t.id] = a;
}

// Builds in one command buffer, asks for the compacted sizes, then copies into structures of exactly that size.
bool VulkanRT::Impl::BuildBlas(const std::vector<std::shared_ptr<const MeshData>>& meshes) {
  for (size_t first = 0; first < meshes.size();) {
    struct Job {
      VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
      VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
      VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
      VkDeviceSize positions = 0, indices = 0, attrs = 0, storage = 0, scratch = 0;
      uint32_t triangles = 0;
    };
    std::vector<Job> jobs;
    VkDeviceSize input = 0, scratch = 0, storage = 0;
    size_t last = first;
    for (; last < meshes.size() && (jobs.empty() || scratch < kScratchBatch); ++last) {
      const MeshData& d = *meshes[last];
      Job j;
      j.triangles = (uint32_t)d.indices.size() / 3;
      j.positions = input;
      input += d.vertices.size() * sizeof(glm::vec3);
      j.attrs = input; // normals and texture coordinates, then the indices again: what the shader keeps
      input += d.vertices.size() * 5 * sizeof(float);
      j.indices = input;
      input += d.indices.size() * sizeof(uint32_t);
      j.geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
      auto& t = j.geometry.geometry.triangles;
      t = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
      t.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
      t.vertexStride = sizeof(glm::vec3);
      t.maxVertex = (uint32_t)d.vertices.size() - 1;
      t.indexType = VK_INDEX_TYPE_UINT32;
      j.info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
      j.info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
      j.info.geometryCount = 1;
      j.info.pGeometries = &j.geometry;
      vkGetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &j.info, &j.triangles, &j.sizes);
      j.scratch = scratch;
      scratch += Up(j.sizes.buildScratchSize, scratchAlign);
      j.storage = storage;
      storage += Up(j.sizes.accelerationStructureSize, 256);
      jobs.push_back(j);
    }

    Buffer in, work, big;
    std::vector<VkAccelerationStructureKHR> made(jobs.size(), VK_NULL_HANDLE);
    VkQueryPool query = VK_NULL_HANDLE;
    auto drop = [&] {
      for (auto as : made)
        if (as) vkDestroyAccelerationStructureKHR(device, as, nullptr);
      if (query) vkDestroyQueryPool(device, query, nullptr);
      Destroy(in), Destroy(work), Destroy(big);
    };
    bool ok = CreateBuffer(in, input, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_TRANSFER_SRC_BIT, true) &&
              CreateBuffer(work, scratch + scratchAlign, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false) &&
              CreateBuffer(big, storage, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false);
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR;
    qi.queryCount = (uint32_t)jobs.size();
    ok = ok && Ok(vkCreateQueryPool(device, &qi, nullptr, &query), "query pool");
    std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos;
    std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges(jobs.size());
    std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> rangePointers;
    for (size_t i = 0; ok && i < jobs.size(); ++i) {
      Job& j = jobs[i];
      const MeshData& d = *meshes[first + i];
      auto* positions = reinterpret_cast<glm::vec3*>(static_cast<uint8_t*>(in.mapped) + j.positions);
      for (size_t v = 0; v < d.vertices.size(); ++v) positions[v] = {d.vertices[v].px, d.vertices[v].py, d.vertices[v].pz};
      auto* attrs = reinterpret_cast<float*>(static_cast<uint8_t*>(in.mapped) + j.attrs);
      for (size_t v = 0; v < d.vertices.size(); ++v) {
        const Vertex3D& x = d.vertices[v];
        const float five[5] = {x.nx, x.ny, x.nz, x.u, x.v};
        std::memcpy(attrs + v * 5, five, sizeof(five));
      }
      std::memcpy(static_cast<uint8_t*>(in.mapped) + j.indices, d.indices.data(), d.indices.size() * sizeof(uint32_t));
      VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
      ci.buffer = big.buffer;
      ci.offset = j.storage;
      ci.size = j.sizes.accelerationStructureSize;
      ci.type = j.info.type;
      ok = Ok(vkCreateAccelerationStructureKHR(device, &ci, nullptr, &made[i]), "bottom level");
      j.geometry.geometry.triangles.vertexData.deviceAddress = in.address + j.positions;
      j.geometry.geometry.triangles.indexData.deviceAddress = in.address + j.indices;
      j.info.pGeometries = &j.geometry;
      j.info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
      j.info.dstAccelerationStructure = made[i];
      j.info.scratchData.deviceAddress = Up(work.address, scratchAlign) + j.scratch;
      infos.push_back(j.info);
      ranges[i] = {j.triangles, 0, 0, 0};
      rangePointers.push_back(&ranges[i]);
    }
    VkCommandBuffer c = ok ? Begin() : VK_NULL_HANDLE;
    if (!c) return drop(), false;
    vkCmdResetQueryPool(c, query, 0, qi.queryCount);
    vkCmdBuildAccelerationStructuresKHR(c, (uint32_t)infos.size(), infos.data(), rangePointers.data());
    Barrier(vkCmdPipelineBarrier, c, kBuild, kAsWrite, kBuild, kAsRead);
    vkCmdWriteAccelerationStructuresPropertiesKHR(c, (uint32_t)made.size(), made.data(), qi.queryType, query, 0);
    std::vector<VkDeviceSize> compact(jobs.size());
    if (!Submit(c, false) || !Ok(vkDeviceWaitIdle(device), "idle") ||
        !Ok(vkGetQueryPoolResults(device, query, 0, qi.queryCount, compact.size() * sizeof(VkDeviceSize), compact.data(), sizeof(VkDeviceSize),
                                  VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT), "compacted sizes"))
      return drop(), false;

    c = Begin();
    if (!c) return drop(), false;
    for (size_t i = 0; i < jobs.size(); ++i) {
      Blas b;
      b.mesh = meshes[first + i];
      VkDeviceSize offset = 0;
      if (!Place(structures, compact[i], b.block, offset)) return drop(), false;
      const VkDeviceSize attrBytes = b.mesh->vertices.size() * 5 * sizeof(float), indexBytes = b.mesh->indices.size() * sizeof(uint32_t);
      if (!Place(vertexData, attrBytes + indexBytes, b.data.block, b.data.offset)) return drop(), false;
      b.indexOffset = b.data.offset + attrBytes;
      const VkBufferCopy keep{jobs[i].attrs, b.data.offset, attrBytes + indexBytes}; // attrs and indices lie together
      vkCmdCopyBuffer(c, in.buffer, vertexData.blocks[b.data.block].buffer.buffer, 1, &keep);
      VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
      ci.buffer = structures.blocks[b.block].buffer.buffer;
      ci.offset = offset;
      ci.size = compact[i];
      ci.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
      if (!Ok(vkCreateAccelerationStructureKHR(device, &ci, nullptr, &b.as), "compacted bottom level")) return Free(structures, b.block), Free(vertexData, b.data.block), drop(), false;
      VkCopyAccelerationStructureInfoKHR copy{VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR, nullptr, made[i], b.as,
                                              VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR};
      vkCmdCopyAccelerationStructureKHR(c, &copy);
      const VkAccelerationStructureDeviceAddressInfoKHR address{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR, nullptr, b.as};
      b.address = vkGetAccelerationStructureDeviceAddressKHR(device, &address);
      b.lastUsed = sceneSerial;
      stats.blasBytes += compact[i];
      blas[b.mesh.get()] = b;
    }
    const bool done = Submit(c, false) && Ok(vkDeviceWaitIdle(device), "idle");
    drop();
    if (!done) return false;
    stats.built += (uint32_t)jobs.size();
    first = last;
  }
  return true;
}

bool VulkanRT::Impl::SetScene(const std::vector<RtInstance>& instances, double budgetMs) {
  if (lost) return false;
  const auto t0 = std::chrono::steady_clock::now();
  ++sceneSerial;
  stats.built = 0;
  auto usable = [](const RtInstance& i) { return i.mesh && !i.mesh->vertices.empty() && i.mesh->indices.size() >= 3; };
  std::vector<std::shared_ptr<const MeshData>> missing;
  std::unordered_map<const MeshData*, bool> wanted;
  for (const RtInstance& i : instances) {
    if (!usable(i) || i.posed.Valid()) continue;
    if (auto it = blas.find(i.mesh.get()); it != blas.end()) it->second.lastUsed = sceneSerial;
    else if (wanted.emplace(i.mesh.get(), true).second) missing.push_back(i.mesh);
  }
  auto late = [&] { return budgetMs > 0 && std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() >= budgetMs; };
  if (budgetMs <= 0) {
    if (!missing.empty() && !BuildBlas(missing)) return false;
  } else { // a few at a time until the time is up: the rest next call
    for (size_t at = 0; at < missing.size() && !late();) {
      std::vector<std::shared_ptr<const MeshData>> some;
      size_t triangles = 0;
      for (; at < missing.size() && some.size() < 32 && triangles < 50000; ++at) some.push_back(missing[at]), triangles += missing[at]->indices.size() / 3;
      if (!BuildBlas(some)) return false;
    }
  }
  // meshes nobody has placed for a while are dropped (nothing on the GPU may still read them)
  bool idle = false;
  for (auto it = blas.begin(); it != blas.end();) {
    if (sceneSerial - it->second.lastUsed < 600) {
      ++it;
      continue;
    }
    if (!idle) vkDeviceWaitIdle(device), idle = true;
    Release(it->second);
    it = blas.erase(it);
  }

  // skinned targets: a structure each, its buffers made at the first sight
  struct Change { Skinned* s; BufferHandle from; uint64_t pose; };
  std::vector<Change> changed;
  for (const RtInstance& i : instances) {
    if (!usable(i) || !i.posed.Valid()) continue;
    Skinned& s = skinned[i.posed.id];
    if (s.mesh != i.mesh) {
      if (s.mesh) vkDeviceWaitIdle(device), Release(s);
      if (!CreateSkinned(s, i.mesh)) {
        Release(s);
        skinned.erase(i.posed.id);
        continue;
      }
    }
    if (s.lastUsed != sceneSerial && (!s.built || s.pose != i.pose)) changed.push_back({&s, i.posed, i.pose});
    s.lastUsed = sceneSerial;
  }
  for (auto it = skinned.begin(); it != skinned.end();) {
    if (sceneSerial - it->second.lastUsed < 600) {
      ++it;
      continue;
    }
    if (!idle) vkDeviceWaitIdle(device), idle = true;
    Release(it->second);
    it = skinned.erase(it);
  }

  tlasNow = (tlasNow + 1) % kTlas;
  Tlas& t = tlas[tlasNow];
  VkCommandBuffer c = Begin();
  if (!c) return false;
  const uint32_t n = (uint32_t)instances.size();
  VkAccelerationStructureGeometryKHR geometry{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
  geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
  geometry.geometry.instances = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR};
  VkAccelerationStructureBuildGeometryInfoKHR info{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
  info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
  info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
  info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
  info.geometryCount = 1;
  info.pGeometries = &geometry;
  if (!t.as || n > t.capacity) {
    vkDeviceWaitIdle(device);
    if (t.as) vkDestroyAccelerationStructureKHR(device, t.as, nullptr), t.as = VK_NULL_HANDLE;
    Destroy(t.storage), Destroy(t.scratch), Destroy(t.instances), Destroy(t.surfaces);
    t.capacity = std::max(n + n / 4, 64u);
    VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
    vkGetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &t.capacity, &sizes);
    if (!CreateBuffer(t.storage, sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false) ||
        !CreateBuffer(t.scratch, sizes.buildScratchSize + scratchAlign, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false) ||
        !CreateBuffer(t.surfaces, t.capacity * sizeof(Surface), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true) ||
        !CreateBuffer(t.instances, t.capacity * sizeof(VkAccelerationStructureInstanceKHR), VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true))
      return false;
    VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
    ci.buffer = t.storage.buffer;
    ci.size = sizes.accelerationStructureSize;
    ci.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
    if (!Ok(vkCreateAccelerationStructureKHR(device, &ci, nullptr, &t.as), "top level")) return false;
  } else if (t.timed) { // the time of this structure's build three scenes ago
    uint64_t ticks[2] = {};
    if (vkGetQueryPoolResults(device, t.query, 0, 2, sizeof(ticks), ticks, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
      stats.tlasMs = (double)(ticks[1] - ticks[0]) * nsPerTick / 1e6;
  }
  if (!t.query) {
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = 2;
    if (!Ok(vkCreateQueryPool(device, &qi, nullptr, &t.query), "timestamps")) return false;
  }
  auto* surfaces = static_cast<Surface*>(t.surfaces.mapped);
  auto* out = static_cast<VkAccelerationStructureInstanceKHR*>(t.instances.mapped);
  uint32_t placed = 0;
  stats.pending = 0;
  // (the structures of the skinned targets are made before the top level below refers to them: sizes and addresses now,
  // the builds are recorded after)
  std::vector<VkAccelerationStructureGeometryKHR> shapes(changed.size());
  std::vector<VkAccelerationStructureBuildGeometryInfoKHR> builds(changed.size());
  std::vector<VkAccelerationStructureBuildRangeInfoKHR> counts(changed.size());
  for (size_t k = 0; k < changed.size(); ++k) {
    Skinned& s = *changed[k].s;
    VkAccelerationStructureGeometryKHR& g = shapes[k];
    g = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR};
    g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
    auto& tri = g.geometry.triangles;
    tri = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR};
    tri.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
    tri.vertexStride = sizeof(Vertex3D);
    tri.maxVertex = (uint32_t)s.mesh->vertices.size() - 1;
    tri.indexType = VK_INDEX_TYPE_UINT32;
    tri.vertexData.deviceAddress = s.vertices.address;
    tri.indexData.deviceAddress = s.indices.address;
    auto& build = builds[k];
    build = {VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR};
    build.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
    build.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
    build.geometryCount = 1;
    build.pGeometries = &g;
    counts[k] = {(uint32_t)s.mesh->indices.size() / 3, 0, 0, 0};
    if (!s.as) {
      VkAccelerationStructureBuildSizesInfoKHR sizes{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR};
      vkGetAccelerationStructureBuildSizesKHR(device, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &build, &counts[k].primitiveCount, &sizes);
      if (!CreateBuffer(s.storage, sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false) ||
          !CreateBuffer(s.scratch, std::max(sizes.buildScratchSize, sizes.updateScratchSize) + scratchAlign, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false))
        return false;
      VkAccelerationStructureCreateInfoKHR ci{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR};
      ci.buffer = s.storage.buffer;
      ci.size = sizes.accelerationStructureSize;
      ci.type = build.type;
      if (!Ok(vkCreateAccelerationStructureKHR(device, &ci, nullptr, &s.as), "skinned structure")) return false;
      const VkAccelerationStructureDeviceAddressInfoKHR address{VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR, nullptr, s.as};
      s.address = vkGetAccelerationStructureDeviceAddressKHR(device, &address);
    }
    build.mode = s.built ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
    build.srcAccelerationStructure = s.built ? s.as : VK_NULL_HANDLE;
    build.dstAccelerationStructure = s.as;
    build.scratchData.deviceAddress = Up(s.scratch.address, scratchAlign);
  }
  for (uint32_t i = 0; i < n; ++i) {
    const RtInstance& in = instances[i];
    if (!usable(in)) continue;
    const auto moving = in.posed.Valid() ? skinned.find(in.posed.id) : skinned.end();
    const auto built = in.posed.Valid() ? blas.end() : blas.find(in.mesh.get());
    const RtMaterial& m = in.material;
    const bool reads = (m.baseMap.Valid() && !means.count(m.baseMap.id)) || (m.emissiveMap.Valid() && !means.count(m.emissiveMap.id)) ||
                       (m.masked && m.baseMap.Valid() && !alphaOf.count(m.baseMap.id));
    if ((built == blas.end() && moving == skinned.end()) || (reads && late())) { // not built yet, or its textures are read by a later call
      ++stats.pending;
      continue;
    }
    Surface s;
    VkDeviceAddress structure = 0;
    if (moving != skinned.end()) { // normals and texture coordinates lie together inside each posed vertex
      s.attrs = moving->second.vertices.address + offsetof(Vertex3D, nx);
      s.indices = moving->second.indices.address;
      s.stride = sizeof(Vertex3D) / sizeof(float);
      structure = moving->second.address;
    } else {
      const Blas& b = built->second;
      s.attrs = vertexData.blocks[b.data.block].buffer.address + b.data.offset;
      s.indices = vertexData.blocks[b.data.block].buffer.address + b.indexOffset;
      structure = b.address;
    }
    const glm::vec3 albedo = m.baseMap.Valid() ? m.baseColor * Mean(m.baseMap) : m.baseColor;
    const glm::vec3 emissive = m.emissiveMap.Valid() ? m.emissive * Mean(m.emissiveMap) : m.emissive;
    std::memcpy(s.albedo, &albedo, sizeof(s.albedo));
    std::memcpy(s.emissive, &emissive, sizeof(s.emissive));
    s.roughness = m.roughness;
    s.metallic = m.metallic;
    if (m.masked && m.baseMap.Valid()) {
      const Alpha a = Coverage(m.baseMap);
      s.alphaOffset = a.offset;
      s.alphaSize = a.size;
      s.alphaCutoff = m.alphaCutoff;
    }
    std::memcpy(&surfaces[i], &s, sizeof(s));
    VkAccelerationStructureInstanceKHR x{};
    for (int row = 0; row < 3; ++row)
      for (int col = 0; col < 4; ++col) x.transform.matrix[row][col] = in.model[col][row];
    x.instanceCustomIndex = i;
    x.mask = 0xFF;
    // Front faces wind counter-clockwise (Core/Space.h). Vulkan judges the winding in the mesh's own space, where its
    // default agrees, so the outer side stays the front in a mirrored placement too.
    x.flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR |
              (m.masked ? (uint32_t)VK_GEOMETRY_INSTANCE_FORCE_NO_OPAQUE_BIT_KHR : (uint32_t)VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR);
    x.accelerationStructureReference = structure;
    std::memcpy(&out[placed++], &x, sizeof(x));
  }
  if (alphaBytes.size() != alphaUploaded) {
    if (alphaBytes.size() * sizeof(uint32_t) > alpha.size) {
      vkDeviceWaitIdle(device);
      Destroy(alpha);
      if (!CreateBuffer(alpha, alphaBytes.size() * sizeof(uint32_t) * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true)) return false;
    }
    std::memcpy(alpha.mapped, alphaBytes.data(), alphaBytes.size() * sizeof(uint32_t)); // only appended to
    alphaUploaded = alphaBytes.size();
  }
  geometry.geometry.instances.data.deviceAddress = t.instances.address;
  info.dstAccelerationStructure = t.as;
  info.scratchData.deviceAddress = Up(t.scratch.address, scratchAlign);
  const VkAccelerationStructureBuildRangeInfoKHR range{placed, 0, 0, 0};
  const VkAccelerationStructureBuildRangeInfoKHR* ranges = &range;
  vkCmdResetQueryPool(c, t.query, 0, 2);
  vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, t.query, 0);
  if (!changed.empty()) { // the posed vertices are OpenGL's until here; the rays of the frame before may still read the structures
    std::vector<VkBufferMemoryBarrier> taken;
    for (const Change& k : changed) {
      VkBufferMemoryBarrier b{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
      b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
      b.dstQueueFamilyIndex = family;
      b.buffer = k.s->vertices.buffer;
      b.size = VK_WHOLE_SIZE;
      b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
      taken.push_back(b);
    }
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, kBuild, 0, 0, nullptr, (uint32_t)taken.size(), taken.data(), 0, nullptr);
    std::vector<const VkAccelerationStructureBuildRangeInfoKHR*> each;
    for (const auto& r : counts) each.push_back(&r);
    vkCmdBuildAccelerationStructuresKHR(c, (uint32_t)builds.size(), builds.data(), each.data());
  }
  Barrier(vkCmdPipelineBarrier, c, kBuild, kAsWrite, kBuild, kAsRead | kAsWrite);
  vkCmdBuildAccelerationStructuresKHR(c, 1, &info, &ranges);
  Barrier(vkCmdPipelineBarrier, c, kBuild, kAsWrite, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, kAsRead);
  vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, t.query, 1);
  if (!changed.empty()) { // OpenGL copies the new poses over, and the builds wait for it
    std::vector<BufferHandle> handed;
    for (const Change& k : changed) {
      rhi->CopyBuffer(k.from, k.s->gl, k.s->mesh->vertices.size() * sizeof(Vertex3D));
      handed.push_back(k.s->gl);
    }
    rhi->SignalSemaphore(glDoneGL, nullptr, 0, handed.data(), (uint32_t)handed.size());
    rhi->Flush();
    for (const Change& k : changed) k.s->pose = k.pose, k.s->built = true;
  }
  if (!Submit(c, false, !changed.empty())) return false;
  t.timed = true;
  stats.updated = (uint32_t)changed.size();
  stats.skinned = (uint32_t)skinned.size();
  hasScene = true;
  stats.instances = placed;
  stats.meshes = (uint32_t)blas.size();
  stats.cpuMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return true;
}

bool VulkanRT::Impl::InitTrace() {
  const VkDescriptorSetLayoutBinding bindings[5] = {
      {0, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
      {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
      {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
      {3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr},
      {4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr}};
  VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  si.bindingCount = 5;
  si.pBindings = bindings;
  if (!Ok(vkCreateDescriptorSetLayout(device, &si, nullptr, &traceSetLayout), "trace set layout")) return false;
  const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t)};
  VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  li.setLayoutCount = 1;
  li.pSetLayouts = &traceSetLayout;
  li.pushConstantRangeCount = 1;
  li.pPushConstantRanges = &push;
  if (!Ok(vkCreatePipelineLayout(device, &li, nullptr, &traceLayout), "trace layout")) return false;
  VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  mi.codeSize = sizeof(kSpirv_trace);
  mi.pCode = kSpirv_trace;
  VkShaderModule module = VK_NULL_HANDLE;
  if (!Ok(vkCreateShaderModule(device, &mi, nullptr, &module), "trace shader")) return false;
  VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
  ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
  ci.layout = traceLayout;
  const bool made = Ok(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &tracePipeline), "trace pipeline");
  vkDestroyShaderModule(device, module, nullptr);
  if (!made) return false;
  const VkDescriptorPoolSize sizes[2] = {{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 4}};
  VkDescriptorPoolCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  di.maxSets = 1;
  di.poolSizeCount = 2;
  di.pPoolSizes = sizes;
  if (!Ok(vkCreateDescriptorPool(device, &di, nullptr, &traceDescriptors), "trace pool")) return false;
  VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  ai.descriptorPool = traceDescriptors;
  ai.descriptorSetCount = 1;
  ai.pSetLayouts = &traceSetLayout;
  return Ok(vkAllocateDescriptorSets(device, &ai, &traceSet), "trace set");
}

bool VulkanRT::Impl::Trace(const std::vector<RtRay>& in, std::vector<RtHit>& out) {
  static_assert(sizeof(RtRay) == 32 && sizeof(RtHit) == 64 && sizeof(Surface) == 64); // the shader's layout
  out.assign(in.size(), {});
  if (lost || !hasScene) return false;
  if (in.empty()) return true;
  if (!Ok(vkDeviceWaitIdle(device), "idle")) return false; // the descriptor set and the ray buffers are free
  if (in.size() * sizeof(RtRay) > rays.size) {
    Destroy(rays), Destroy(hits);
    if (!CreateBuffer(rays, in.size() * sizeof(RtRay), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true) ||
        !CreateBuffer(hits, in.size() * sizeof(RtHit), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true))
      return false;
  }
  std::memcpy(rays.mapped, in.data(), in.size() * sizeof(RtRay));
  VkWriteDescriptorSetAccelerationStructureKHR scene{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
  scene.accelerationStructureCount = 1;
  scene.pAccelerationStructures = &tlas[tlasNow].as;
  const VkDescriptorBufferInfo buffers[4] = {{rays.buffer, 0, VK_WHOLE_SIZE}, {hits.buffer, 0, VK_WHOLE_SIZE},
                                             {tlas[tlasNow].surfaces.buffer, 0, VK_WHOLE_SIZE}, {alpha.buffer, 0, VK_WHOLE_SIZE}};
  VkWriteDescriptorSet writes[5];
  for (uint32_t i = 0; i < 5; ++i) {
    writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    writes[i].dstSet = traceSet;
    writes[i].dstBinding = i;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = i ? VK_DESCRIPTOR_TYPE_STORAGE_BUFFER : VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
    if (i) writes[i].pBufferInfo = &buffers[i - 1];
    else writes[i].pNext = &scene;
  }
  vkUpdateDescriptorSets(device, 5, writes, 0, nullptr);
  VkCommandBuffer c = Begin();
  if (!c) return false;
  const uint32_t count = (uint32_t)in.size();
  vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, tracePipeline);
  vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, traceLayout, 0, 1, &traceSet, 0, nullptr);
  vkCmdPushConstants(c, traceLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(count), &count);
  vkCmdDispatch(c, (count + 63) / 64, 1, 1);
  Barrier(vkCmdPipelineBarrier, c, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_HOST_READ_BIT);
  if (!Submit(c, false) || !Ok(vkDeviceWaitIdle(device), "idle")) return false;
  std::memcpy(out.data(), hits.mapped, out.size() * sizeof(RtHit));
  return true;
}

void VulkanRT::Impl::DestroyScene() {
  for (auto& [id, s] : skinned) Release(s);
  skinned.clear();
  for (auto& [mesh, b] : blas) Release(b);
  blas.clear();
  for (Arena* a : {&structures, &vertexData}) {
    for (Block& k : a->blocks) Destroy(k.buffer);
    a->blocks.clear();
  }
  Destroy(alpha);
  for (Tlas& t : tlas) {
    if (t.as) vkDestroyAccelerationStructureKHR(device, t.as, nullptr);
    if (t.query) vkDestroyQueryPool(device, t.query, nullptr);
    Destroy(t.storage), Destroy(t.scratch), Destroy(t.instances), Destroy(t.surfaces);
    t = {};
  }
  Destroy(rays), Destroy(hits);
  if (traceDescriptors) vkDestroyDescriptorPool(device, traceDescriptors, nullptr);
  if (tracePipeline) vkDestroyPipeline(device, tracePipeline, nullptr);
  if (traceLayout) vkDestroyPipelineLayout(device, traceLayout, nullptr);
  if (traceSetLayout) vkDestroyDescriptorSetLayout(device, traceSetLayout, nullptr);
}

} // namespace bdg::rt
#endif

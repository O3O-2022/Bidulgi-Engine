// Reflections of what is off screen as a compute pass over the traced scene (GFX-10, shaders/reflect.comp).
#ifdef _WIN32
#include "RT/VulkanRTImpl.h"
#include "RT/shaders/reflect.spv.h"
#include "RT/shaders/shadow.spv.h"
#include "RT/shaders/gi.spv.h"

#include <cstring>

namespace bdg::rt {
namespace {
// reflect.comp's Frame block (std430), followed by the lights
struct Params {
  glm::mat4 invViewProj;
  glm::vec4 camPos, sunDir, sunColor, sky, ground, boxMin, boxMax;
  glm::ivec4 probeCount;
  glm::uvec4 grid, misc;
  glm::vec4 limits, zenith, horizon, skyGround, camFwd;
};
static_assert(sizeof(Params) == 64 + 7 * 16 + 8 * 16 && sizeof(RtLight) == 64);
} // namespace

bool VulkanRT::Impl::InitReflect() {
  VkDescriptorSetLayoutBinding bindings[8]; // 7: the prepass surfaces (shadow.comp)
  for (uint32_t i = 0; i < 8; ++i) bindings[i] = {i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
  bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
  bindings[7].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
  VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  si.bindingCount = 8;
  si.pBindings = bindings;
  if (!Ok(vkCreateDescriptorSetLayout(device, &si, nullptr, &reflectSetLayout), "reflect set layout")) return false;
  VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  li.setLayoutCount = 1;
  li.pSetLayouts = &reflectSetLayout;
  if (!Ok(vkCreatePipelineLayout(device, &li, nullptr, &reflectLayout), "reflect layout")) return false;
  auto make = [this](const uint32_t* code, size_t bytes, VkPipeline& out) {
    VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    mi.codeSize = bytes;
    mi.pCode = code;
    VkShaderModule module = VK_NULL_HANDLE;
    if (!Ok(vkCreateShaderModule(device, &mi, nullptr, &module), "ray shader")) return false;
    VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
    ci.layout = reflectLayout;
    const bool made = Ok(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &out), "ray pipeline");
    vkDestroyShaderModule(device, module, nullptr);
    return made;
  };
  if (!make(kSpirv_reflect, sizeof(kSpirv_reflect), reflectPipeline) || !make(kSpirv_shadow, sizeof(kSpirv_shadow), shadowPipeline) ||
      !make(kSpirv_gi, sizeof(kSpirv_gi), giPipeline))
    return false;
  const VkDescriptorPoolSize sizes[3] = {{VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, kFrames},
                                         {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 2 * kFrames},
                                         {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 5 * kFrames}};
  VkDescriptorPoolCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  di.maxSets = kFrames;
  di.poolSizeCount = 3;
  di.pPoolSizes = sizes;
  if (!Ok(vkCreateDescriptorPool(device, &di, nullptr, &reflectDescriptors), "reflect pool")) return false;
  for (Mirror& m : mirror) {
    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = reflectDescriptors;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &reflectSetLayout;
    if (!Ok(vkAllocateDescriptorSets(device, &ai, &m.set), "reflect set")) return false;
    VkQueryPoolCreateInfo qi{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
    qi.queryType = VK_QUERY_TYPE_TIMESTAMP;
    qi.queryCount = 2;
    if (!Ok(vkCreateQueryPool(device, &qi, nullptr, &m.query), "reflect timestamps")) return false;
  }
  return true;
}

bool VulkanRT::Impl::Reflect(const SharedImage& image, const RtReflectFrame& frame) {
  const auto found = images.find(image.id);
  if (lost || !hasScene || found == images.end()) return false;
  const auto surface = images.find(frame.surface.id);
  const bool fromSurface = frame.pass == RtReflectFrame::Pass::SunShadows;
  if (fromSurface && surface == images.end()) return false;
  VkCommandBuffer c = Begin(); // from here the slot's buffers are free
  if (!c) return false;
  Mirror& m = mirror[slot];
  if (m.timed) {
    uint64_t ticks[2] = {};
    if (vkGetQueryPoolResults(device, m.query, 0, 2, sizeof(ticks), ticks, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS)
      stats.reflectMs = (double)(ticks[1] - ticks[0]) * nsPerTick / 1e6;
  }
  auto room = [this](Buffer& b, VkDeviceSize size) {
    if (b.buffer && b.size >= size) return true;
    Destroy(b);
    return CreateBuffer(b, size + size / 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true);
  };
  const bool probes = frame.probeSH && frame.probeVisibility && !frame.probeSH->empty() && !frame.probeVisibility->empty();
  const size_t lightBytes = frame.lights.size() * sizeof(RtLight);
  if (!room(m.params, sizeof(Params) + std::max(lightBytes, sizeof(RtLight)))) return false;
  if (!m.sh.buffer || (probes && m.probes != frame.probeVersion)) {
    const size_t sh = probes ? frame.probeSH->size() * sizeof(float) : 16, vis = probes ? frame.probeVisibility->size() * sizeof(float) : 16;
    if (!room(m.sh, sh) || !room(m.vis, vis)) return false;
    if (probes) {
      std::memcpy(m.sh.mapped, frame.probeSH->data(), sh);
      std::memcpy(m.vis.mapped, frame.probeVisibility->data(), vis);
      m.probes = frame.probeVersion;
    }
  }
  Params p{};
  p.invViewProj = frame.invViewProj;
  p.camPos = glm::vec4(frame.camPos, 0);
  p.sunDir = glm::vec4(frame.toSun, frame.sunIntensity);
  p.sunColor = glm::vec4(frame.sunColor, frame.sunShadows ? 1.f : 0.f);
  p.sky = glm::vec4(frame.sky, 0);
  p.ground = glm::vec4(frame.ground, 0);
  p.boxMin = glm::vec4(frame.boxMin, frame.probeIntensity);
  p.boxMax = glm::vec4(frame.boxMax, 0);
  p.probeCount = glm::ivec4(frame.probeCount, probes ? 1 : 0);
  p.grid = glm::uvec4(image.w, image.h, frame.frame, 0);
  p.misc = glm::uvec4(frame.sunRays, (uint32_t)frame.lights.size(), 0, 0);
  p.limits = glm::vec4(frame.sunRadius, frame.mirrorBelow, frame.offAbove, frame.giRange);
  p.zenith = glm::vec4(frame.zenith, frame.skyDrawn ? 1.f : 0.f);
  p.horizon = glm::vec4(frame.horizon, 0);
  p.skyGround = glm::vec4(frame.skyGround, 0);
  p.camFwd = glm::vec4(frame.camFwd, 0);
  std::memcpy(m.params.mapped, &p, sizeof(p));
  if (lightBytes) std::memcpy(static_cast<uint8_t*>(m.params.mapped) + sizeof(p), frame.lights.data(), lightBytes);

  VkWriteDescriptorSetAccelerationStructureKHR scene{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR};
  scene.accelerationStructureCount = 1;
  scene.pAccelerationStructures = &tlas[tlasNow].as;
  const VkDescriptorImageInfo target{VK_NULL_HANDLE, found->second.view, VK_IMAGE_LAYOUT_GENERAL};
  const VkDescriptorBufferInfo buffers[5] = {{m.params.buffer, 0, VK_WHOLE_SIZE}, {tlas[tlasNow].surfaces.buffer, 0, VK_WHOLE_SIZE},
                                             {alpha.buffer, 0, VK_WHOLE_SIZE}, {m.sh.buffer, 0, VK_WHOLE_SIZE}, {m.vis.buffer, 0, VK_WHOLE_SIZE}};
  VkWriteDescriptorSet writes[7];
  for (uint32_t i = 0; i < 7; ++i) {
    writes[i] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    writes[i].dstSet = m.set;
    writes[i].dstBinding = i;
    writes[i].descriptorCount = 1;
    writes[i].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    if (i >= 2) writes[i].pBufferInfo = &buffers[i - 2];
  }
  writes[0].descriptorType = VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR;
  writes[0].pNext = &scene;
  writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
  writes[1].pImageInfo = &target;
  vkUpdateDescriptorSets(device, 7, writes, 0, nullptr);
  if (fromSurface) {
    const VkDescriptorImageInfo from{VK_NULL_HANDLE, surface->second.view, VK_IMAGE_LAYOUT_GENERAL};
    VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    w.dstSet = m.set;
    w.dstBinding = 7;
    w.descriptorCount = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    w.pImageInfo = &from;
    vkUpdateDescriptorSets(device, 1, &w, 0, nullptr);
  }

  // taken over from OpenGL, written, and given back (the layout stays general)
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.oldLayout = b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
  b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
  b.dstQueueFamilyIndex = family;
  b.image = found->second.image;
  b.subresourceRange = kColor;
  b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
  if (fromSurface) {
    VkImageMemoryBarrier in = b;
    in.image = surface->second.image;
    in.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &in);
  }
  vkCmdResetQueryPool(c, m.query, 0, 2);
  vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m.query, 0);
  vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, frame.pass == RtReflectFrame::Pass::SunShadows ? shadowPipeline
                                                       : frame.pass == RtReflectFrame::Pass::IndirectLight ? giPipeline : reflectPipeline);
  vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, reflectLayout, 0, 1, &m.set, 0, nullptr);
  vkCmdDispatch(c, (uint32_t)(image.w + 7) / 8, (uint32_t)(image.h + 7) / 8, 1);
  vkCmdWriteTimestamp(c, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m.query, 1);
  b.srcQueueFamilyIndex = family;
  b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
  b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  b.dstAccessMask = 0;
  vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
  const TextureHandle handed[2] = {image.texture, fromSurface ? frame.surface.texture : TextureHandle{}};
  rhi->SignalSemaphore(glDoneGL, handed, fromSurface ? 2 : 1);
  rhi->Flush(); // Vulkan waits for this signal
  if (!Submit(c, true)) return false;
  m.timed = true;
  rhi->WaitSemaphore(vkDoneGL, handed, fromSurface ? 2 : 1);
  rhi->Flush(); // without it the driver holds the wait until the frame ends
  return true;
}

void VulkanRT::Impl::DestroyReflect() {
  for (Mirror& m : mirror) {
    Destroy(m.params), Destroy(m.sh), Destroy(m.vis);
    if (m.query) vkDestroyQueryPool(device, m.query, nullptr);
    m = {};
  }
  if (reflectDescriptors) vkDestroyDescriptorPool(device, reflectDescriptors, nullptr);
  if (reflectPipeline) vkDestroyPipeline(device, reflectPipeline, nullptr);
  if (shadowPipeline) vkDestroyPipeline(device, shadowPipeline, nullptr);
  if (giPipeline) vkDestroyPipeline(device, giPipeline, nullptr);
  if (reflectLayout) vkDestroyPipelineLayout(device, reflectLayout, nullptr);
  if (reflectSetLayout) vkDestroyDescriptorSetLayout(device, reflectSetLayout, nullptr);
}

} // namespace bdg::rt
#endif

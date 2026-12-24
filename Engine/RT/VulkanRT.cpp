#include "RT/VulkanRT.h"
#include "Core/Log.h"

#ifdef _WIN32
#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <vulkan/vulkan.h>

#include "RT/shaders/pattern.spv.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace bdg::rt {
namespace {
// Every entry point comes from vkGetInstanceProcAddr: no link dependency on the loader.
#define BDG_VK_INSTANCE(X)                                                                                             \
  X(vkDestroyInstance) X(vkEnumeratePhysicalDevices) X(vkGetPhysicalDeviceProperties2) X(vkGetPhysicalDeviceFeatures2) \
  X(vkGetPhysicalDeviceMemoryProperties) X(vkGetPhysicalDeviceQueueFamilyProperties)                                   \
  X(vkEnumerateDeviceExtensionProperties) X(vkCreateDevice) X(vkGetDeviceProcAddr)
#define BDG_VK_DEVICE(X)                                                                                               \
  X(vkDestroyDevice) X(vkGetDeviceQueue) X(vkDeviceWaitIdle) X(vkQueueSubmit)                                          \
  X(vkCreateCommandPool) X(vkDestroyCommandPool) X(vkAllocateCommandBuffers) X(vkBeginCommandBuffer)                    \
  X(vkEndCommandBuffer) X(vkCreateFence) X(vkDestroyFence) X(vkWaitForFences) X(vkResetFences)                          \
  X(vkCreateSemaphore) X(vkDestroySemaphore) X(vkGetSemaphoreWin32HandleKHR) X(vkCreateImage) X(vkDestroyImage)         \
  X(vkGetImageMemoryRequirements) X(vkAllocateMemory) X(vkFreeMemory) X(vkBindImageMemory) X(vkGetMemoryWin32HandleKHR) \
  X(vkCreateImageView) X(vkDestroyImageView) X(vkCreateShaderModule) X(vkDestroyShaderModule)                           \
  X(vkCreateDescriptorSetLayout) X(vkDestroyDescriptorSetLayout) X(vkCreatePipelineLayout) X(vkDestroyPipelineLayout)   \
  X(vkCreateComputePipelines) X(vkDestroyPipeline) X(vkCreateDescriptorPool) X(vkDestroyDescriptorPool)                 \
  X(vkAllocateDescriptorSets) X(vkFreeDescriptorSets) X(vkUpdateDescriptorSets) X(vkCmdPipelineBarrier)                 \
  X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdDispatch)
#define BDG_VK_DECLARE(name) PFN_##name name = nullptr;

constexpr uint32_t kFrames = 2; // command buffers in flight
constexpr VkImageSubresourceRange kColor{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
} // namespace

struct VulkanRT::Impl {
  RHI* rhi = nullptr;
  HMODULE dll = nullptr;
  PFN_vkGetInstanceProcAddr vkGetInstanceProcAddr = nullptr;
  BDG_VK_INSTANCE(BDG_VK_DECLARE)
  BDG_VK_DEVICE(BDG_VK_DECLARE)
  PFN_vkDestroyDebugUtilsMessengerEXT vkDestroyDebugUtilsMessengerEXT = nullptr;
  VkInstance instance = VK_NULL_HANDLE;
  VkDebugUtilsMessengerEXT messenger = VK_NULL_HANDLE;
  VkPhysicalDevice physical = VK_NULL_HANDLE;
  VkDevice device = VK_NULL_HANDLE;
  VkQueue queue = VK_NULL_HANDLE;
  uint32_t family = 0;
  std::string name;
  std::atomic<int> messages{0};
  bool validating = false, lost = false;

  VkCommandPool pool = VK_NULL_HANDLE;
  VkCommandBuffer cmd[kFrames] = {};
  VkFence fence[kFrames] = {};
  uint32_t slot = 0;
  VkSemaphore glDone = VK_NULL_HANDLE, vkDone = VK_NULL_HANDLE; // OpenGL signals the first, Vulkan the second
  SemaphoreHandle glDoneGL, vkDoneGL;

  VkDescriptorSetLayout setLayout = VK_NULL_HANDLE;
  VkPipelineLayout layout = VK_NULL_HANDLE;
  VkPipeline pattern = VK_NULL_HANDLE;
  VkDescriptorPool descriptors = VK_NULL_HANDLE;

  struct Image {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet set = VK_NULL_HANDLE;
    TextureHandle texture;
  };
  std::unordered_map<uint32_t, Image> images;
  uint32_t nextImage = 1;

  bool Ok(VkResult r, const char* what) {
    if (r == VK_SUCCESS) return true;
    LogError("vulkan: {} failed ({})", what, (int)r);
    if (r == VK_ERROR_DEVICE_LOST) lost = true;
    return false;
  }
  bool InitInstance(std::string& why);
  bool InitDevice(std::string& why);
  bool InitObjects(std::string& why);
  bool Share(VkSemaphore& semaphore, SemaphoreHandle& gl);
  uint32_t MemoryType(uint32_t bits) const;
  VkCommandBuffer Begin();
  bool Submit(VkCommandBuffer c, bool shared);
  bool Create(Image& image, int32_t w, int32_t h);
  void Destroy(Image& image);
  ~Impl();
};

namespace {
VKAPI_ATTR VkBool32 VKAPI_CALL OnMessage(VkDebugUtilsMessageSeverityFlagBitsEXT, VkDebugUtilsMessageTypeFlagsEXT,
                                         const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
  ++*static_cast<std::atomic<int>*>(user);
  LogWarn("vulkan validation: {}", data->pMessage);
  return VK_FALSE;
}
} // namespace

bool VulkanRT::Impl::InitInstance(std::string& why) {
  dll = LoadLibraryW(L"vulkan-1.dll");
  if (!dll) return why = "no vulkan-1.dll", false;
  vkGetInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(reinterpret_cast<void*>(GetProcAddress(dll, "vkGetInstanceProcAddr")));
  if (!vkGetInstanceProcAddr) return why = "vulkan-1.dll without vkGetInstanceProcAddr", false;
  const auto createInstance = reinterpret_cast<PFN_vkCreateInstance>(vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkCreateInstance"));
  const auto layers = reinterpret_cast<PFN_vkEnumerateInstanceLayerProperties>(vkGetInstanceProcAddr(VK_NULL_HANDLE, "vkEnumerateInstanceLayerProperties"));
  if (!createInstance || !layers) return why = "no Vulkan loader", false;
  const char* validationLayer = "VK_LAYER_KHRONOS_validation";
  if (const char* v = std::getenv("BDG_VK_VALIDATE"); v && *v == '1') {
    uint32_t n = 0;
    layers(&n, nullptr);
    std::vector<VkLayerProperties> have(n);
    layers(&n, have.data());
    for (const auto& l : have) validating = validating || !std::strcmp(l.layerName, validationLayer);
  }
  VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
  app.pEngineName = "Bidulgi";
  app.apiVersion = VK_API_VERSION_1_2;
  VkInstanceCreateInfo info{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
  info.pApplicationInfo = &app;
  const char* debugUtils = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
  if (validating) {
    info.enabledLayerCount = 1;
    info.ppEnabledLayerNames = &validationLayer;
    info.enabledExtensionCount = 1;
    info.ppEnabledExtensionNames = &debugUtils;
  }
  if (createInstance(&info, nullptr, &instance) != VK_SUCCESS) return why = "no Vulkan 1.2 instance", false;
#define BDG_VK_LOAD(n) n = reinterpret_cast<PFN_##n>(vkGetInstanceProcAddr(instance, #n));
  BDG_VK_INSTANCE(BDG_VK_LOAD)
#undef BDG_VK_LOAD
  if (validating) {
    const auto create = reinterpret_cast<PFN_vkCreateDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT"));
    vkDestroyDebugUtilsMessengerEXT = reinterpret_cast<PFN_vkDestroyDebugUtilsMessengerEXT>(vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT"));
    VkDebugUtilsMessengerCreateInfoEXT m{VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT};
    m.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    m.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT;
    m.pfnUserCallback = OnMessage;
    m.pUserData = &messages;
    if (create) create(instance, &m, nullptr, &messenger);
  }
  return true;
}

bool VulkanRT::Impl::InitDevice(std::string& why) {
  uint8_t glUuid[16];
  if (!rhi->DeviceUUID(glUuid)) return why = "OpenGL does not say which GPU it runs on", false;
  uint32_t n = 0;
  vkEnumeratePhysicalDevices(instance, &n, nullptr);
  std::vector<VkPhysicalDevice> all(n);
  vkEnumeratePhysicalDevices(instance, &n, all.data());
  for (VkPhysicalDevice d : all) { // the very GPU of the GL context: only it can share memory with it
    VkPhysicalDeviceIDProperties id{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ID_PROPERTIES};
    VkPhysicalDeviceProperties2 props{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, &id};
    vkGetPhysicalDeviceProperties2(d, &props);
    if (std::memcmp(id.deviceUUID, glUuid, 16) != 0) continue;
    physical = d;
    name = props.properties.deviceName;
    if (props.properties.apiVersion < VK_API_VERSION_1_2) return why = name + ": older than Vulkan 1.2", false;
  }
  if (!physical) return why = "no Vulkan device for the GPU OpenGL runs on", false;

  const char* wanted[] = {VK_KHR_EXTERNAL_MEMORY_WIN32_EXTENSION_NAME, VK_KHR_EXTERNAL_SEMAPHORE_WIN32_EXTENSION_NAME,
                          VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME, VK_KHR_RAY_QUERY_EXTENSION_NAME,
                          VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME};
  uint32_t count = 0;
  vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, nullptr);
  std::vector<VkExtensionProperties> have(count);
  vkEnumerateDeviceExtensionProperties(physical, nullptr, &count, have.data());
  for (const char* w : wanted) {
    bool found = false;
    for (const auto& e : have) found = found || !std::strcmp(e.extensionName, w);
    if (!found) return why = name + ": no " + w, false;
  }
  VkPhysicalDeviceRayQueryFeaturesKHR query{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR};
  VkPhysicalDeviceAccelerationStructureFeaturesKHR accel{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &query};
  VkPhysicalDeviceVulkan12Features v12{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &accel};
  VkPhysicalDeviceFeatures2 features{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, &v12};
  vkGetPhysicalDeviceFeatures2(physical, &features);
  if (!query.rayQuery || !accel.accelerationStructure || !v12.bufferDeviceAddress) return why = name + ": no ray queries", false;

  vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, nullptr);
  std::vector<VkQueueFamilyProperties> families(count);
  vkGetPhysicalDeviceQueueFamilyProperties(physical, &count, families.data());
  family = count;
  for (uint32_t i = 0; i < count && family == count; ++i)
    if (families[i].queueFlags & VK_QUEUE_COMPUTE_BIT) family = i;
  if (family == count) return why = name + ": no compute queue", false;

  const float priority = 1.f;
  VkDeviceQueueCreateInfo q{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
  q.queueFamilyIndex = family;
  q.queueCount = 1;
  q.pQueuePriorities = &priority;
  // only what is used is switched on
  query.pNext = nullptr;
  accel = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR, &query};
  accel.accelerationStructure = VK_TRUE;
  v12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES, &accel};
  v12.bufferDeviceAddress = VK_TRUE;
  VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, &v12};
  info.queueCreateInfoCount = 1;
  info.pQueueCreateInfos = &q;
  info.enabledExtensionCount = (uint32_t)std::size(wanted);
  info.ppEnabledExtensionNames = wanted;
  if (vkCreateDevice(physical, &info, nullptr, &device) != VK_SUCCESS) return why = name + ": the device could not be created", false;
#define BDG_VK_LOAD(n) n = reinterpret_cast<PFN_##n>(vkGetDeviceProcAddr(device, #n));
  BDG_VK_DEVICE(BDG_VK_LOAD)
#undef BDG_VK_LOAD
  vkGetDeviceQueue(device, family, 0, &queue);
  return true;
}

bool VulkanRT::Impl::Share(VkSemaphore& semaphore, SemaphoreHandle& gl) {
  VkExportSemaphoreCreateInfo exported{VK_STRUCTURE_TYPE_EXPORT_SEMAPHORE_CREATE_INFO};
  exported.handleTypes = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
  VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &exported};
  if (!Ok(vkCreateSemaphore(device, &info, nullptr, &semaphore), "semaphore")) return false;
  VkSemaphoreGetWin32HandleInfoKHR get{VK_STRUCTURE_TYPE_SEMAPHORE_GET_WIN32_HANDLE_INFO_KHR};
  get.semaphore = semaphore;
  get.handleType = VK_EXTERNAL_SEMAPHORE_HANDLE_TYPE_OPAQUE_WIN32_BIT;
  HANDLE handle = nullptr;
  if (!Ok(vkGetSemaphoreWin32HandleKHR(device, &get, &handle), "semaphore handle")) return false;
  gl = rhi->ImportSemaphore(handle);
  CloseHandle(handle);
  return gl.Valid();
}

bool VulkanRT::Impl::InitObjects(std::string& why) {
  why = name + ": setting up the sharing failed";
  VkCommandPoolCreateInfo pi{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
  pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
  pi.queueFamilyIndex = family;
  if (!Ok(vkCreateCommandPool(device, &pi, nullptr, &pool), "command pool")) return false;
  VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
  ai.commandPool = pool;
  ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
  ai.commandBufferCount = kFrames;
  if (!Ok(vkAllocateCommandBuffers(device, &ai, cmd), "command buffers")) return false;
  VkFenceCreateInfo fi{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
  fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
  for (VkFence& f : fence)
    if (!Ok(vkCreateFence(device, &fi, nullptr, &f), "fence")) return false;
  if (!Share(glDone, glDoneGL) || !Share(vkDone, vkDoneGL)) return false;

  VkDescriptorSetLayoutBinding binding{0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
  VkDescriptorSetLayoutCreateInfo si{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
  si.bindingCount = 1;
  si.pBindings = &binding;
  if (!Ok(vkCreateDescriptorSetLayout(device, &si, nullptr, &setLayout), "set layout")) return false;
  const VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(uint32_t)};
  VkPipelineLayoutCreateInfo li{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
  li.setLayoutCount = 1;
  li.pSetLayouts = &setLayout;
  li.pushConstantRangeCount = 1;
  li.pPushConstantRanges = &push;
  if (!Ok(vkCreatePipelineLayout(device, &li, nullptr, &layout), "pipeline layout")) return false;
  VkShaderModuleCreateInfo mi{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
  mi.codeSize = sizeof(kSpirv_pattern);
  mi.pCode = kSpirv_pattern;
  VkShaderModule module = VK_NULL_HANDLE;
  if (!Ok(vkCreateShaderModule(device, &mi, nullptr, &module), "shader")) return false;
  VkComputePipelineCreateInfo ci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
  ci.stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, module, "main", nullptr};
  ci.layout = layout;
  const bool made = Ok(vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &ci, nullptr, &pattern), "pipeline");
  vkDestroyShaderModule(device, module, nullptr);
  if (!made) return false;
  const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 64};
  VkDescriptorPoolCreateInfo di{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
  di.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
  di.maxSets = 64;
  di.poolSizeCount = 1;
  di.pPoolSizes = &size;
  if (!Ok(vkCreateDescriptorPool(device, &di, nullptr, &descriptors), "descriptor pool")) return false;
  why.clear();
  return true;
}

uint32_t VulkanRT::Impl::MemoryType(uint32_t bits) const {
  VkPhysicalDeviceMemoryProperties m;
  vkGetPhysicalDeviceMemoryProperties(physical, &m);
  for (uint32_t i = 0; i < m.memoryTypeCount; ++i)
    if ((bits & (1u << i)) && (m.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) return i;
  return 0;
}

// The next command buffer, once the GPU has finished with it.
VkCommandBuffer VulkanRT::Impl::Begin() {
  if (lost) return VK_NULL_HANDLE;
  slot = (slot + 1) % kFrames;
  if (!Ok(vkWaitForFences(device, 1, &fence[slot], VK_TRUE, 2'000'000'000ull), "fence wait")) {
    lost = true;
    return VK_NULL_HANDLE;
  }
  VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
  begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  return Ok(vkBeginCommandBuffer(cmd[slot], &begin), "begin") ? cmd[slot] : VK_NULL_HANDLE;
}

// shared: after OpenGL's signal, and signalling OpenGL back.
bool VulkanRT::Impl::Submit(VkCommandBuffer c, bool shared) {
  if (!Ok(vkEndCommandBuffer(c), "end")) return false;
  const VkPipelineStageFlags stage = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
  VkSubmitInfo s{VK_STRUCTURE_TYPE_SUBMIT_INFO};
  s.commandBufferCount = 1;
  s.pCommandBuffers = &c;
  if (shared) {
    s.waitSemaphoreCount = 1;
    s.pWaitSemaphores = &glDone;
    s.pWaitDstStageMask = &stage;
    s.signalSemaphoreCount = 1;
    s.pSignalSemaphores = &vkDone;
  }
  vkResetFences(device, 1, &fence[slot]);
  if (Ok(vkQueueSubmit(queue, 1, &s, fence[slot]), "submit")) return true;
  lost = true; // the semaphores are out of step: nothing more is submitted
  return false;
}

bool VulkanRT::Impl::Create(Image& im, int32_t w, int32_t h) {
  VkExternalMemoryImageCreateInfo external{VK_STRUCTURE_TYPE_EXTERNAL_MEMORY_IMAGE_CREATE_INFO};
  external.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
  VkImageCreateInfo ii{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, &external};
  ii.imageType = VK_IMAGE_TYPE_2D;
  ii.format = VK_FORMAT_R16G16B16A16_SFLOAT;
  ii.extent = {(uint32_t)w, (uint32_t)h, 1};
  ii.mipLevels = ii.arrayLayers = 1;
  ii.samples = VK_SAMPLE_COUNT_1_BIT;
  ii.tiling = VK_IMAGE_TILING_OPTIMAL;
  ii.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
             VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  if (!Ok(vkCreateImage(device, &ii, nullptr, &im.image), "image")) return false;
  VkMemoryRequirements need;
  vkGetImageMemoryRequirements(device, im.image, &need);
  VkMemoryDedicatedAllocateInfo dedicated{VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO};
  dedicated.image = im.image;
  VkExportMemoryAllocateInfo exported{VK_STRUCTURE_TYPE_EXPORT_MEMORY_ALLOCATE_INFO, &dedicated};
  exported.handleTypes = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
  VkMemoryAllocateInfo mi{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, &exported};
  mi.allocationSize = need.size;
  mi.memoryTypeIndex = MemoryType(need.memoryTypeBits);
  if (!Ok(vkAllocateMemory(device, &mi, nullptr, &im.memory), "image memory")) return false;
  if (!Ok(vkBindImageMemory(device, im.image, im.memory, 0), "bind")) return false;
  VkMemoryGetWin32HandleInfoKHR get{VK_STRUCTURE_TYPE_MEMORY_GET_WIN32_HANDLE_INFO_KHR};
  get.memory = im.memory;
  get.handleType = VK_EXTERNAL_MEMORY_HANDLE_TYPE_OPAQUE_WIN32_BIT;
  HANDLE handle = nullptr;
  if (!Ok(vkGetMemoryWin32HandleKHR(device, &get, &handle), "memory handle")) return false;
  im.texture = rhi->ImportTexture(handle, need.size, w, h, TextureFormat::RGBA16F);
  CloseHandle(handle);
  if (!im.texture.Valid()) return false;
  VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
  vi.image = im.image;
  vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
  vi.format = ii.format;
  vi.subresourceRange = kColor;
  if (!Ok(vkCreateImageView(device, &vi, nullptr, &im.view), "view")) return false;
  VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
  ai.descriptorPool = descriptors;
  ai.descriptorSetCount = 1;
  ai.pSetLayouts = &setLayout;
  if (!Ok(vkAllocateDescriptorSets(device, &ai, &im.set), "descriptor set")) return false;
  const VkDescriptorImageInfo info{VK_NULL_HANDLE, im.view, VK_IMAGE_LAYOUT_GENERAL};
  VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
  write.dstSet = im.set;
  write.descriptorCount = 1;
  write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
  write.pImageInfo = &info;
  vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
  // into the general layout once, before OpenGL ever sees it
  VkCommandBuffer c = Begin();
  if (!c) return false;
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
  b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
  b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
  b.image = im.image;
  b.subresourceRange = kColor;
  vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
  return Submit(c, false) && Ok(vkDeviceWaitIdle(device), "idle");
}

void VulkanRT::Impl::Destroy(Image& im) {
  if (im.texture.Valid()) rhi->DestroyTexture(im.texture);
  if (im.set) vkFreeDescriptorSets(device, descriptors, 1, &im.set);
  if (im.view) vkDestroyImageView(device, im.view, nullptr);
  if (im.image) vkDestroyImage(device, im.image, nullptr);
  if (im.memory) vkFreeMemory(device, im.memory, nullptr);
  im = {};
}

VulkanRT::Impl::~Impl() {
  if (device) {
    vkDeviceWaitIdle(device);
    for (auto& [id, im] : images) Destroy(im);
    rhi->DestroySemaphore(glDoneGL);
    rhi->DestroySemaphore(vkDoneGL);
    if (glDone) vkDestroySemaphore(device, glDone, nullptr);
    if (vkDone) vkDestroySemaphore(device, vkDone, nullptr);
    if (descriptors) vkDestroyDescriptorPool(device, descriptors, nullptr);
    if (pattern) vkDestroyPipeline(device, pattern, nullptr);
    if (layout) vkDestroyPipelineLayout(device, layout, nullptr);
    if (setLayout) vkDestroyDescriptorSetLayout(device, setLayout, nullptr);
    for (VkFence f : fence)
      if (f) vkDestroyFence(device, f, nullptr);
    if (pool) vkDestroyCommandPool(device, pool, nullptr);
    vkDestroyDevice(device, nullptr);
  }
  if (messenger && vkDestroyDebugUtilsMessengerEXT) vkDestroyDebugUtilsMessengerEXT(instance, messenger, nullptr);
  if (instance) vkDestroyInstance(instance, nullptr);
  if (dll) FreeLibrary(dll);
}

VulkanRT::VulkanRT(std::unique_ptr<Impl> impl) : p_(std::move(impl)) {}
VulkanRT::~VulkanRT() = default;

std::unique_ptr<VulkanRT> VulkanRT::Create(RHI& rhi, std::string& why) {
  if (const char* off = std::getenv("BDG_NO_VULKAN"); off && *off == '1') return why = "switched off (BDG_NO_VULKAN)", nullptr;
  if (!rhi.ExternalSharing()) return why = "OpenGL cannot share memory (GL_EXT_memory_object_win32, GL_EXT_semaphore_win32)", nullptr;
  auto p = std::make_unique<Impl>();
  p->rhi = &rhi;
  if (!p->InitInstance(why) || !p->InitDevice(why) || !p->InitObjects(why)) return nullptr;
  LogInfo("vulkan: ray tracing on {}", p->name);
  return std::unique_ptr<VulkanRT>(new VulkanRT(std::move(p)));
}

const std::string& VulkanRT::DeviceName() const { return p_->name; }
bool VulkanRT::Lost() const { return p_->lost; }
void VulkanRT::DebugLoseDevice() { p_->lost = true; }
bool VulkanRT::Validating() const { return p_->validating; }
int VulkanRT::ValidationMessages() const { return p_->messages.load(); }

SharedImage VulkanRT::CreateImage(int32_t w, int32_t h) {
  Impl::Image im;
  if (p_->lost || w < 1 || h < 1) return {};
  if (!p_->Create(im, w, h)) {
    p_->Destroy(im);
    return {};
  }
  const uint32_t id = p_->nextImage++;
  p_->images[id] = im;
  return {im.texture, w, h, id};
}

void VulkanRT::DestroyImage(SharedImage& image) {
  if (auto it = p_->images.find(image.id); it != p_->images.end()) {
    p_->vkDeviceWaitIdle(p_->device);
    p_->Destroy(it->second);
    p_->images.erase(it);
  }
  image = {};
}

bool VulkanRT::DispatchPattern(const SharedImage& image, uint32_t frame) {
  Impl& p = *p_;
  const auto it = p.images.find(image.id);
  if (it == p.images.end()) return false;
  VkCommandBuffer c = p.Begin();
  if (!c) return false;
  // taken over from OpenGL, written, and given back (the layout stays general)
  VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
  b.oldLayout = b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
  b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
  b.dstQueueFamilyIndex = p.family;
  b.image = it->second.image;
  b.subresourceRange = kColor;
  b.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  p.vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
  p.vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.pattern);
  p.vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, p.layout, 0, 1, &it->second.set, 0, nullptr);
  p.vkCmdPushConstants(c, p.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(frame), &frame);
  p.vkCmdDispatch(c, (uint32_t)(image.w + 7) / 8, (uint32_t)(image.h + 7) / 8, 1);
  b.srcQueueFamilyIndex = p.family;
  b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_EXTERNAL;
  b.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
  b.dstAccessMask = 0;
  p.vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
  p.rhi->SignalSemaphore(p.glDoneGL, &image.texture, 1);
  if (!p.Submit(c, true)) return false;
  p.rhi->WaitSemaphore(p.vkDoneGL, &image.texture, 1);
  return true;
}

} // namespace bdg::rt

#else // no sharing path on this platform yet

namespace bdg::rt {
struct VulkanRT::Impl {
  std::string name;
};
VulkanRT::VulkanRT(std::unique_ptr<Impl> impl) : p_(std::move(impl)) {}
VulkanRT::~VulkanRT() = default;
std::unique_ptr<VulkanRT> VulkanRT::Create(RHI&, std::string& why) { return why = "Windows only for now", nullptr; }
const std::string& VulkanRT::DeviceName() const { return p_->name; }
SharedImage VulkanRT::CreateImage(int32_t, int32_t) { return {}; }
void VulkanRT::DestroyImage(SharedImage&) {}
bool VulkanRT::DispatchPattern(const SharedImage&, uint32_t) { return false; }
bool VulkanRT::Lost() const { return true; }
void VulkanRT::DebugLoseDevice() {}
bool VulkanRT::Validating() const { return false; }
int VulkanRT::ValidationMessages() const { return 0; }
} // namespace bdg::rt

#endif

#pragma once
// VulkanRT's insides, shared by its two source files (VulkanRT.cpp: device and sharing; VulkanRTScene.cpp:
// acceleration structures and ray queries).
#include "RT/VulkanRT.h"
#include "Core/Log.h"

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_WIN32_KHR
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <vulkan/vulkan.h>

#include <atomic>
#include <unordered_map>
#include <vector>

namespace bdg::rt {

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
  X(vkCmdBindPipeline) X(vkCmdBindDescriptorSets) X(vkCmdPushConstants) X(vkCmdDispatch)                               \
  X(vkCreateBuffer) X(vkDestroyBuffer) X(vkGetBufferMemoryRequirements) X(vkBindBufferMemory) X(vkMapMemory)           \
  X(vkGetBufferDeviceAddress) X(vkCreateAccelerationStructureKHR) X(vkDestroyAccelerationStructureKHR)                  \
  X(vkGetAccelerationStructureBuildSizesKHR) X(vkGetAccelerationStructureDeviceAddressKHR)                              \
  X(vkCmdBuildAccelerationStructuresKHR) X(vkCmdWriteAccelerationStructuresPropertiesKHR)                               \
  X(vkCmdCopyAccelerationStructureKHR) X(vkCreateQueryPool) X(vkDestroyQueryPool) X(vkGetQueryPoolResults)              \
  X(vkCmdResetQueryPool) X(vkCmdWriteTimestamp) X(vkCmdCopyBuffer)         \
  X(vkCmdClearColorImage)
#define BDG_VK_DECLARE(name) PFN_##name name = nullptr;

inline constexpr uint32_t kFrames = 8; // command buffers in flight
inline constexpr uint32_t kTlas = 3;   // top-level structures in turn: one may still be read while the next is built
inline constexpr VkImageSubresourceRange kColor{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};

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

  // Acceleration structures and ray queries (VulkanRTScene.cpp)
  struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkDeviceSize size = 0;
    VkDeviceAddress address = 0;
    void* mapped = nullptr;
  };
  struct Block { Buffer buffer; VkDeviceSize used = 0; int live = 0; }; // bottom-level structures share big buffers
  struct Place3 { uint32_t block = 0; VkDeviceSize offset = 0; };
  struct Arena { std::vector<Block> blocks; VkBufferUsageFlags usage = 0; };
  // one surface as the shader reads it (trace.comp, std430)
  struct Surface {
    VkDeviceAddress attrs = 0, indices = 0;
    float albedo[3] = {}, alphaCutoff = 0;
    float emissive[3] = {}, roughness = 0;
    uint32_t alphaOffset = 0, alphaSize = 0;
    float metallic = 0;
    uint32_t stride = 5; // floats a vertex in attrs
  };
  struct Alpha { uint32_t offset = 0, size = 0; };
  struct Blas {
    Place3 data; // normals, texture coordinates and indices, in `vertexData`
    VkDeviceSize indexOffset = 0;
    std::shared_ptr<const MeshData> mesh;
    VkAccelerationStructureKHR as = VK_NULL_HANDLE;
    VkDeviceAddress address = 0;
    uint32_t block = 0;
    uint64_t lastUsed = 0;
  };
  struct Tlas {
    Buffer storage, instances, scratch, surfaces;
    VkAccelerationStructureKHR as = VK_NULL_HANDLE;
    uint32_t capacity = 0;
    VkQueryPool query = VK_NULL_HANDLE;
    bool timed = false;
  };
  std::unordered_map<const MeshData*, Blas> blas;
  Arena structures{{}, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR};
  Arena vertexData{{}, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
  std::unordered_map<uint32_t, glm::vec3> means; // texture -> mean linear colour
  std::unordered_map<uint32_t, Alpha> alphaOf;   // texture -> its coverage grid
  std::vector<uint32_t> alphaBytes{0xFFFFFFFFu}; // every grid, a byte per texel
  Buffer alpha;
  size_t alphaUploaded = 0;
  // A skinned target: its posed vertices are copied by OpenGL into a buffer both see, and its structure follows them.
  struct Skinned {
    Buffer vertices, indices, storage, scratch;
    BufferHandle gl; // `vertices`, as OpenGL knows it
    VkAccelerationStructureKHR as = VK_NULL_HANDLE;
    VkDeviceAddress address = 0;
    std::shared_ptr<const MeshData> mesh;
    uint64_t pose = 0, lastUsed = 0;
    bool built = false;
  };
  std::unordered_map<uint32_t, Skinned> skinned; // by OpenGL's buffer
  bool CreateSkinned(Skinned& s, const std::shared_ptr<const MeshData>& mesh);
  void Release(Skinned& s);
  Tlas tlas[kTlas];
  uint32_t tlasNow = 0;
  bool hasScene = false;
  uint64_t sceneSerial = 0;
  RtStats stats;
  VkDeviceSize scratchAlign = 256;
  float nsPerTick = 1;
  VkDescriptorSetLayout traceSetLayout = VK_NULL_HANDLE;
  VkPipelineLayout traceLayout = VK_NULL_HANDLE;
  VkPipeline tracePipeline = VK_NULL_HANDLE;
  VkDescriptorPool traceDescriptors = VK_NULL_HANDLE;
  VkDescriptorSet traceSet = VK_NULL_HANDLE;
  Buffer rays, hits;

  // Reflections (VulkanRTReflect.cpp): one set of buffers per command buffer in flight
  struct Mirror {
    Buffer params, sh, vis;
    uint64_t probes = ~0ull;
    VkDescriptorSet set = VK_NULL_HANDLE;
    VkQueryPool query = VK_NULL_HANDLE;
    bool timed = false;
  };
  Mirror mirror[kFrames];
  VkDescriptorSetLayout reflectSetLayout = VK_NULL_HANDLE;
  VkPipelineLayout reflectLayout = VK_NULL_HANDLE;
  VkPipeline reflectPipeline = VK_NULL_HANDLE, shadowPipeline = VK_NULL_HANDLE, giPipeline = VK_NULL_HANDLE; // one layout for all
  VkDescriptorPool reflectDescriptors = VK_NULL_HANDLE;
  bool InitReflect();
  bool Reflect(const SharedImage& image, const RtReflectFrame& frame);
  void DestroyReflect();

  bool CreateBuffer(Buffer& b, VkDeviceSize size, VkBufferUsageFlags usage, bool host);
  void Destroy(Buffer& b);
  bool Place(Arena& arena, VkDeviceSize size, uint32_t& block, VkDeviceSize& offset);
  void Free(Arena& arena, uint32_t block);
  glm::vec3 Mean(TextureHandle t);
  Alpha Coverage(TextureHandle t);
  void Release(Blas& b);
  bool BuildBlas(const std::vector<std::shared_ptr<const MeshData>>& meshes);
  bool SetScene(const std::vector<RtInstance>& instances, double budgetMs);
  bool InitTrace();
  bool Trace(const std::vector<RtRay>& in, std::vector<RtHit>& out);
  void DestroyScene();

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
  bool Submit(VkCommandBuffer c, bool shared, bool afterGL = false);
  bool Create(Image& image, int32_t w, int32_t h);
  void Destroy(Image& image);
  ~Impl();
};

} // namespace bdg::rt

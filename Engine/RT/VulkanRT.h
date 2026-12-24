#pragma once
// Ray tracing runs in Vulkan beside the OpenGL renderer (GFX-9): the two share textures and semaphores, drawing
// stays in OpenGL. vulkan-1.dll is loaded at run time; without it, without a driver for the GPU OpenGL runs on, or
// without ray queries, Create returns nothing and the feature is off. Not built for the web.
#include "RHI/RHI.h"
#include "Render3D/MeshGen.h"

#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

namespace bdg::rt {

// An RGBA16F image both APIs see: Vulkan writes it (general layout), OpenGL samples `texture`.
struct SharedImage {
  TextureHandle texture;
  int32_t w = 0, h = 0;
  uint32_t id = 0;
  bool Valid() const { return id != 0 && texture.Valid(); }
};

// What a ray finds out about a surface. Textures are taken as their mean colour (read once); an alpha-masked base map
// also gives a small coverage grid, so rays pass through its holes. Normal maps and material graphs are not read.
struct RtMaterial {
  glm::vec3 baseColor{0.8f}, emissive{0}; // linear
  float metallic = 0, roughness = 0.5f, alphaCutoff = 0.5f;
  TextureHandle baseMap, emissiveMap;
  bool masked = false; // alpha-tested: rays must ask before stopping here
};
// One placed mesh of the traced scene. The mesh's CPU copy is its identity: its bottom-level structure is built the
// first time it is seen and kept while it is used. Meshes without a CPU copy (skinned targets) are not traced yet.
struct RtInstance {
  std::shared_ptr<const MeshData> mesh;
  glm::mat4 model{1.f};
  RtMaterial material;
};
struct RtRay {
  glm::vec3 origin{0};
  float tMax = 1e4f;
  glm::vec3 dir{0, 0, -1}; // normalised
  float unused = 0;
};
struct RtHit {
  float t = -1;          // distance; negative = nothing
  uint32_t instance = 0; // index in the list given to SetScene
  uint32_t triangle = 0; // of that instance's mesh
  uint32_t backface = 0;
  glm::vec3 normal{0}; // the mesh's smooth normal, world space, outward (not turned toward the ray)
  float unused0 = 0;
  glm::vec3 albedo{0};
  float unused1 = 0;
  glm::vec3 emissive{0};
  float unused2 = 0;
};
struct RtStats {
  uint32_t instances = 0, meshes = 0, built = 0; // built: bottom-level structures made by the last SetScene
  uint64_t blasBytes = 0;                        // video memory of the bottom-level structures (compacted)
  double cpuMs = 0;                              // the last SetScene on the CPU
  double tlasMs = -1;                            // the GPU time of a recent top-level build; -1 = not measured yet
};

class VulkanRT {
public:
  // nullptr when this machine cannot (why says what is missing). The RHI must outlive the object.
  static std::unique_ptr<VulkanRT> Create(RHI& rhi, std::string& why);
  ~VulkanRT();
  VulkanRT(const VulkanRT&) = delete;
  VulkanRT& operator=(const VulkanRT&) = delete;

  const std::string& DeviceName() const;
  SharedImage CreateImage(int32_t w, int32_t h); // invalid on failure
  void DestroyImage(SharedImage& image);
  // Hands the image to Vulkan, writes the test pattern of `frame` into it and hands it back: the GPU orders the two,
  // the CPU does not wait. false once the device is lost (the image then holds what it last held).
  bool DispatchPattern(const SharedImage& image, uint32_t frame);
  // The traced scene: builds what is new and rebuilds the top level. The instance index is the position in the list;
  // entries without a mesh stay in place as holes.
  bool SetScene(const std::vector<RtInstance>& instances);
  // Traces the rays and waits for the answers (tests and tools; effects trace on the GPU).
  bool Trace(const std::vector<RtRay>& rays, std::vector<RtHit>& hits);
  const RtStats& Stats() const;
  bool Lost() const;
  void DebugLoseDevice(); // test hook: behaves from now on as after VK_ERROR_DEVICE_LOST
  // The Khronos validation layer, when it is installed (BDG_VK_VALIDATE=1): errors and warnings it reported.
  bool Validating() const;
  int ValidationMessages() const;

private:
  struct Impl;
  explicit VulkanRT(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> p_;
};

} // namespace bdg::rt

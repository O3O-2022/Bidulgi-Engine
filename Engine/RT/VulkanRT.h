#pragma once
// Ray tracing runs in Vulkan beside the OpenGL renderer (GFX-9): the two share textures and semaphores, drawing
// stays in OpenGL. vulkan-1.dll is loaded at run time; without it, without a driver for the GPU OpenGL runs on, or
// without ray queries, Create returns nothing and the feature is off. Not built for the web.
#include "RHI/RHI.h"

#include <memory>
#include <string>

namespace bdg::rt {

// An RGBA16F image both APIs see: Vulkan writes it (general layout), OpenGL samples `texture`.
struct SharedImage {
  TextureHandle texture;
  int32_t w = 0, h = 0;
  uint32_t id = 0;
  bool Valid() const { return id != 0 && texture.Valid(); }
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

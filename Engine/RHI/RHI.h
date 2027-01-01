#pragma once
#include "Core/Math.h"
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <string>
#include <utility>
#include <vector>

namespace bdg {
class Window;

// RHI: engine code never calls a graphics API directly. First backend: OpenGL 4.5 (DSA).

struct BufferHandle   { uint32_t id = 0; bool Valid() const { return id != 0; } };
struct PipelineHandle { uint32_t id = 0; bool Valid() const { return id != 0; } };

struct TextureHandle  { uint32_t id = 0; bool Valid() const { return id != 0; } };
struct RenderTargetHandle { uint32_t id = 0; bool Valid() const { return id != 0; } };
struct SemaphoreHandle { uint32_t id = 0; bool Valid() const { return id != 0; } };

enum class BufferUsage { Vertex, Index, Uniform, Storage };
// SRGBA8: 8-bit sRGB-encoded colour, decoded to linear when sampled (albedo textures, colour pictures).
// BCn: 4x4 blocks (cooked textures). RGBA16F: half floats on the GPU, uploaded from 32-bit float RGBA (lightmaps).
enum class TextureFormat { R8, RGBA8, SRGBA8, BC7, BC7_SRGB, BC5, BC4, RGBA16F, BC1, BC1_SRGB, BC2, BC2_SRGB, BC3, BC3_SRGB };
enum class CullMode { None, Back };

struct TextureDesc {
  int32_t w = 1, h = 1;
  TextureFormat format = TextureFormat::RGBA8;
  bool mipmaps = false; // full chain generated from level 0 (trilinear sampling)
  bool repeat = false;  // wrap UVs (model textures); otherwise clamp to edge
  bool nearest = false; // nearest magnification (minification stays filtered)
};

struct VertexAttr {
  uint32_t location;
  uint32_t components; // float components (1-4)
  uint32_t offset;     // bytes
  uint32_t binding = 0; // 0 = per vertex, 1 = per instance (PipelineDesc::instanceStride)
};

struct PipelineDesc {
  const char* vertexSource = nullptr;   // GLSL 450 for now; later one shader language cross-compiled
  const char* fragmentSource = nullptr;
  VertexAttr  attrs[8] = {};
  uint32_t    attrCount = 0;
  uint32_t    stride = 0;               // bytes per vertex
  uint32_t    instanceStride = 0;       // bytes per instance of the binding-1 stream (0 = none)
  bool        alphaBlend = false;
  bool        additive = false;         // ONE + ONE (bloom upsampling); wins over alphaBlend
  bool        wireframe = false;        // triangle edges only (debug overlay)
  bool        depthTest = false;        // less-or-equal test (3D); 2D pipelines leave it off
  bool        depthWrite = true;        // with depthTest: false for blended surfaces
  CullMode    cull = CullMode::None;    // front faces wind counter-clockwise (Core/Space.h)
  float       depthBiasConstant = 0, depthBiasSlope = 0; // polygon offset (shadow map passes)
  const char* debugName = "pipeline";
};

class RHI {
public:
  bool Init(Window& window);
  void Shutdown();
  void BeginFrame(int32_t width, int32_t height, Color clear);
  void EndFrame();

  BufferHandle CreateBuffer(BufferUsage usage, const void* data, size_t size, bool dynamic = false);
  void         UpdateBuffer(BufferHandle buffer, const void* data, size_t size, size_t offset = 0);
  void         CopyBuffer(BufferHandle from, BufferHandle to, size_t size);
  void         DestroyBuffer(BufferHandle buffer);
  void         BindUniformBuffer(uint32_t slot, BufferHandle buffer); // GLSL: layout(std140, binding = slot)
  void         BindUniformBufferRange(uint32_t slot, BufferHandle buffer, size_t offset, size_t size);
  void         BindStorageBuffer(uint32_t slot, BufferHandle buffer);  // GLSL: layout(std430, binding = slot) buffer
  size_t       UniformAlignment() const { return uboAlign_; } // offsets for BindUniformBufferRange are multiples

  TextureHandle CreateTexture2D(int32_t w, int32_t h, TextureFormat format, const void* pixels = nullptr);
  TextureHandle CreateTexture(const TextureDesc& desc, const void* pixels); // pixels: level 0, top row first
  // Every mip level given (level 0 first, top row first); block formats take ceil(w/4) x ceil(h/4) blocks.
  TextureHandle CreateTextureMips(const TextureDesc& desc, const std::vector<const void*>& levels, const std::vector<size_t>& sizes);
  // The driver samples this format (block formats: BC1-3 need S3TC, BC4/5 RGTC, BC7 BPTC). BDG_NO_BLOCK_TEXTURES=1
  // answers false for block formats (tests of the decode path).
  bool          SupportsTextureFormat(TextureFormat f);
  // Cubemaps (image-based lighting, GI Tier 0): RGBA16F, trilinear, faces in GL order +X -X +Y -Y +Z -Z.
  // layers > 0 makes a cube map array (GLSL samplerCubeArray) with that many cubes.
  TextureHandle CreateCubemap(int32_t size, int32_t levels, int32_t layers = 0);
  // Renders into one face (layer = face + 6 * cube for arrays) of one mip level; viewport = that level's size.
  void          BeginTextureTarget(TextureHandle t, int32_t level, int32_t layer);
  void          EndTextureTarget();
  void          CopyToCubeFace(TextureHandle src2D, int32_t size, TextureHandle cube, int32_t layer, int32_t level = 0);
  void          GenerateMips(TextureHandle t);
  // A whole mip level as RGBA floats (cubemaps: the 6 faces one after another).
  bool          ReadTextureLevel(TextureHandle t, int32_t level, std::vector<float>& rgba);
  // Mean colour of a 2D texture from its smallest stored mip level (at most 256 x 256 texels read), as stored (sRGB
  // textures: still sRGB-encoded, *srgb set). False when it cannot (no such texture, only big levels).
  bool          ReadTextureMean(TextureHandle t, float rgba[4], bool* srgb = nullptr);
  // Writes `faces` faces (arrays: face + 6 * cube) of one mip level from RGBA floats (cached bakes).
  void          UploadCubeFaces(TextureHandle t, int32_t level, int32_t firstFace, int32_t faces, const float* rgba);
  // Anisotropic filtering (3-5b): up to MaxAnisotropy() (1 when the driver has none). Cached: cheap to repeat.
  void          SetTextureAnisotropy(TextureHandle t, float level);
  float         TextureAnisotropy(TextureHandle t) const;
  float         MaxAnisotropy() const { return maxAniso_; }
  // size^3 RGBA8 volume, trilinear, clamped (colour grading tables).
  TextureHandle CreateTexture3D(int32_t size, const uint8_t* rgba);
  void          UpdateTexture2D(TextureHandle t, int32_t x, int32_t y, int32_t w, int32_t h, TextureFormat format, const void* pixels);
  void          DestroyTexture(TextureHandle t);
  void          BindTexture(uint32_t slot, TextureHandle t); // GLSL: layout(binding = slot) uniform sampler2D

  // Offscreen colour (RGBA8, already display-encoded) + depth. samples > 1 renders with MSAA and resolves into
  // the colour texture at EndRenderTarget. The texture is bottom-up (OpenGL): draw it with v flipped.
  RenderTargetHandle CreateRenderTarget(int32_t w, int32_t h, int32_t samples = 1);
  // hdr: RGBA16F colour (linear light before tone mapping); depth: false for post-processing targets.
  // sampledDepth (one sample only): the depth is a texture too, read with RenderTargetDepth.
  RenderTargetHandle CreateRenderTargetEx(int32_t w, int32_t h, int32_t samples, bool hdr, bool depth, bool sampledDepth = false);
  // Copies the scene depth of `from` (resolving MSAA) into `to`, which must be the bound target; overlays drawn
  // after post-processing (editor grid) then still hide behind objects.
  void CopyDepth(RenderTargetHandle from, RenderTargetHandle to);
  void          DestroyRenderTarget(RenderTargetHandle rt);
  // Depth only (shadow maps): a 32-bit float depth texture sampled with comparison (GLSL sampler2DShadow),
  // outside the map reads as lit. BeginRenderTarget clears it to the far plane.
  RenderTargetHandle CreateDepthTarget(int32_t size);
  RenderTargetHandle CreateDepthTarget(int32_t w, int32_t h); // cascaded shadow atlas (one tile per cascade)
  TextureHandle RenderTargetDepth(RenderTargetHandle rt) const;
  TextureHandle RenderTargetColor(RenderTargetHandle rt) const;
  void          BeginRenderTarget(RenderTargetHandle rt, Color clear); // viewport = the whole target
  void          BeginRenderTargetKeep(RenderTargetHandle rt);           // same, keeping what is there
  void          ClearDepthRect(int32_t x, int32_t y, int32_t w, int32_t h); // depth to the far plane inside a rectangle of the current target
  void          SetViewport(int32_t x, int32_t y, int32_t w, int32_t h); // part of the current target (atlas tiles)
  void          EndRenderTarget();                                     // resolve, back to the window
  void          ReadRenderTarget(RenderTargetHandle rt, int32_t& w, int32_t& h, std::vector<uint8_t>& rgba); // bottom-up rows

  PipelineHandle CreatePipeline(const PipelineDesc& desc);
  void           DestroyPipeline(PipelineHandle pipeline);
  // Compute (7-1, GPU skinning): a GLSL 450 compute shader; its buffers are bound with BindStorageBuffer (any buffer,
  // vertex buffers included). ComputeBarrier makes the writes visible to later vertex fetches and storage reads.
  PipelineHandle CreateComputePipeline(const char* source, const char* debugName);
  void           Dispatch(PipelineHandle pipeline, uint32_t groupsX, uint32_t groupsY = 1, uint32_t groupsZ = 1);
  void           ComputeBarrier();
  bool           SupportsCompute() const {
#ifdef BDG_GLES
    return false; // ES 3.0 / WebGL2
#else
    return true;
#endif
  }

  void Draw(PipelineHandle pipeline, BufferHandle vertices, uint32_t vertexCount, uint32_t firstVertex = 0);
  void DrawIndexed(PipelineHandle pipeline, BufferHandle vertices, BufferHandle indices, uint32_t indexCount);
  // `instances` copies; the binding-1 stream starts at element firstInstance (one draw call for many objects).
  void DrawIndexedInstanced(PipelineHandle pipeline, BufferHandle vertices, BufferHandle indices, uint32_t indexCount,
                            uint32_t instances, uint32_t firstInstance, BufferHandle instanceData);

  // Indirect (GFX-15, desktop GL 4.3): the counts come from element `index` of `commands` (5 uints: indexCount, instanceCount, firstIndex,
  // baseVertex, baseInstance), written by a compute shader; the binding-1 stream is `instanceData` as above. Nothing without compute.
  void DrawIndexedIndirect(PipelineHandle pipeline, BufferHandle vertices, BufferHandle indices, BufferHandle instanceData, BufferHandle commands, uint32_t index);

  // Video memory this RHI has allocated (exact byte counts of its own objects; drivers add their overhead).
  struct MemoryStats { uint64_t textures = 0, buffers = 0, targets = 0; uint64_t Total() const { return textures + buffers + targets; } };
  const MemoryStats& Memory() const { return mem_; }
  // The driver's own numbers (NVIDIA GL_NVX_gpu_memory_info), KiB. false when the driver does not say.
  bool VideoMemoryKB(int64_t& total, int64_t& available) const;

  // GPU timestamps (render pass timings): Timestamp() records when the GPU reaches this point; the result is
  // read later without waiting (false while the GPU has not got there yet).
  uint32_t CreateQuery();
  void     DestroyQuery(uint32_t q);
  void     Timestamp(uint32_t q);
  bool     QueryNs(uint32_t q, uint64_t& ns);

  // A render target's colour read back as RGBA floats without stalling: Start now, Fetch when the data has arrived (a frame or two later).
  uint32_t CreateReadback();
  void     DestroyReadback(uint32_t slot);
  bool     StartReadback(uint32_t slot, RenderTargetHandle rt); // false: the slot is still busy
  bool     FetchReadback(uint32_t slot, std::vector<float>& rgba, int32_t& w, int32_t& h);
  // The same for a buffer's first `bytes` (GFX-15: the counts the GPU culling wrote): desktop only, false elsewhere.
  bool     ReadBufferBlocking(BufferHandle buffer, size_t bytes, std::vector<uint32_t>& words); // test hook: waits for the GPU (desktop only)
  uint32_t CreateBufferReadback();
  void     DestroyBufferReadback(uint32_t slot);
  bool     StartBufferReadback(uint32_t slot, BufferHandle buffer, size_t bytes); // false: the slot is still busy
  bool     FetchBufferReadback(uint32_t slot, std::vector<uint32_t>& words);
  Color ReadPixel(int32_t x, int32_t y); // test hook (slow): reads the back buffer
  void  ReadPixels(int32_t w, int32_t h, std::vector<uint8_t>& rgba); // whole back buffer, bottom-up rows
  // Frames go to an offscreen framebuffer instead of the window's (a hidden window: automated test runs that
  // must not pop up or take the focus). Screenshots and pixel reads see the same picture either way.
  void  SetOffscreenFrame(bool on) { offscreenFrame_ = on; }
  bool  OffscreenFrame() const { return offscreenFrame_; }
  void  DebugTriggerError();             // test hook: issues an invalid GL call to verify debug output
  uint32_t DrawCallsThisFrame() const { return drawCalls_; }
  std::string glVersion, gpuName; // filled by Init (bug reports, logs)

  // Sharing with another graphics API (GFX-9, Windows: GL_EXT_memory_object_win32 and GL_EXT_semaphore_win32). The
  // other side owns the Win32 handles it passes in (the import keeps its own reference). All false / invalid on GLES.
  bool ExternalSharing() const;                // the driver has the extensions
  bool DeviceUUID(uint8_t uuid[16]) const;     // of the GPU the GL context runs on
  TextureHandle   ImportTexture(void* win32Handle, uint64_t memorySize, int32_t w, int32_t h, TextureFormat format); // one level; DestroyTexture frees it
  SemaphoreHandle ImportSemaphore(void* win32Handle);
  void            DestroySemaphore(SemaphoreHandle s);
  // Hands the textures to the other API (signal) or takes them back (wait); they stay in the "general" layout.
  void SignalSemaphore(SemaphoreHandle s, const TextureHandle* textures, uint32_t count, const BufferHandle* buffers = nullptr, uint32_t bufferCount = 0);
  BufferHandle ImportBuffer(void* win32Handle, uint64_t size); // memory of the other API as a buffer; DestroyBuffer frees it
  void WaitSemaphore(SemaphoreHandle s, const TextureHandle* textures, uint32_t count);
  void Flush(); // hands the commands so far to the GPU now (another API waits on them)
  void CopyTexture(TextureHandle from, TextureHandle to, int32_t w, int32_t h); // level 0, same format and size
  bool ReadTexture(TextureHandle t, int32_t w, int32_t h, std::vector<float>& rgba, int32_t level = 0); // one level of a 2D texture
  bool TextureSize(TextureHandle t, int32_t& w, int32_t& h, int32_t level = 0) const; // false for a level it does not have                  // of level 0

private:
  struct PipelineGL { uint32_t program = 0, vao = 0, stride = 0; bool alphaBlend = false, additive = false, wireframe = false, depthTest = false, depthWrite = true; CullMode cull = CullMode::None; float biasC = 0, biasS = 0; uint32_t instanceStride = 0;
#ifdef BDG_GLES
    std::vector<std::pair<int, int>> storage; // (storage slot, texture unit) of the data textures this program reads
#endif
  };
  struct TargetGL { uint32_t fbo = 0, color = 0, depth = 0, msFbo = 0, msColor = 0, depthTex = 0; int32_t w = 0, h = 0, samples = 1; uint64_t bytes = 0; };
  MemoryStats mem_;
  std::unordered_map<uint32_t, uint64_t> bufferBytes_, textureBytes_;
  struct TexInfo { int32_t size = 0, layers = 0; bool cube = false; };
  std::unordered_map<uint32_t, TexInfo> texInfo_; // cubemaps (render-to-face sizes)
  uint32_t texFbo_ = 0;
  struct ReadbackGL { uint32_t pbo = 0; void* fence = nullptr; int32_t w = 0, h = 0; bool busy = false, used = false; };
  std::vector<ReadbackGL> readbacks_;
  struct BufReadGL { uint32_t buf = 0; void* fence = nullptr; size_t bytes = 0, capacity = 0; bool busy = false, used = false; };
  std::vector<BufReadGL> bufReads_;
  uint32_t boundPipe_ = 0; // the pipeline whose program and fixed state (blend, depth, cull ...) the GL context has now: Bind skips what is already so (0: unknown)
  bool nvxMemory_ = false;
  bool offscreenFrame_ = false;
  uint32_t mainFbo_ = 0, mainColor_ = 0, mainDepth_ = 0; // offscreen frame (0 = the window)
  void* frameFences_[2] = {};  // GLsync of the last two frames (EndFrame waits for the older one)
  uint32_t frameIndex_ = 0;
  int32_t mainW_ = 0, mainH_ = 0;
  float maxAniso_ = 1;
  std::unordered_map<uint32_t, float> texAniso_;
  std::unordered_map<uint32_t, uint32_t> imported_; // texture -> the GL memory object behind it
  void ReleaseImported(uint32_t texture);
  std::unordered_map<uint32_t, uint32_t> importedBuffers_;
  void ReleaseImportedBuffer(uint32_t buffer);
  std::vector<TargetGL> targets_ = std::vector<TargetGL>(1);
  uint32_t currentTarget_ = 0;
  int32_t frameW_ = 0, frameH_ = 0;
  size_t uboAlign_ = 256;
  std::vector<PipelineGL> pipelines_ = std::vector<PipelineGL>(1); // index 0 = invalid
  uint32_t drawCalls_ = 0;
  const PipelineGL* Bind(PipelineHandle p, BufferHandle vertices);
#ifdef BDG_GLES
  // ES 3.0 has no storage buffers: a Storage buffer keeps a CPU copy and a RGBA32UI data texture (16 bytes per texel, GlslEs reads it with
  // texelFetch). Changed ranges go to the texture when a pipeline that reads the slot is bound.
  struct StorageGL { std::vector<uint8_t> cpu; uint32_t tex = 0; int32_t rows = 0; size_t dirtyLo = SIZE_MAX, dirtyHi = 0; };
  std::unordered_map<uint32_t, StorageGL> storage_;
  uint32_t storageBound_[16] = {};
  void SyncStorage(uint32_t buffer, uint32_t unit);
#endif
};
}

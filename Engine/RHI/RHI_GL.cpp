#include "RHI/RHI.h"
#include "Platform/Window.h"
#include "Core/Log.h"
#ifdef BDG_GLES
#include "RHI/GlEsCompat.h" // OpenGL ES 3.0 / WebGL2 (Emscripten): same RHI, direct state access emulated, shaders translated (GlslEs)
#include "RHI/GlslEs.h"
#else
#include <glad/gl.h>
#include "RHI/GlslEs.h"
#endif
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace bdg {
namespace {
// features the web build leaves out (their storage arrays read as zero): light probe volumes; parallax height maps and screen-space reflections (texture units: WebGL2 has 16)
const std::vector<std::string> kEsOff = {"uVolSH", "uVolVis", "uHeightMap", "uGeoSSR", "uPrevColor", "uRtRefl", "uRtGi"};
#ifndef BDG_GLES
GLADapiproc LoadProc(const char* name) { return (GLADapiproc)Window::GetGLProcAddress(name); }

void GLAD_API_PTR OnGLDebug(GLenum, GLenum type, GLuint id, GLenum severity, GLsizei, const GLchar* msg, const void*) {
  if (severity == GL_DEBUG_SEVERITY_NOTIFICATION) return;
  if (type == GL_DEBUG_TYPE_ERROR || severity == GL_DEBUG_SEVERITY_HIGH)
    LogError("gl [{}]: {}", id, msg);
  else
    LogWarn("gl [{}]: {}", id, msg);
}
#endif

GLuint CompileStage(GLenum stage, const char* src, const char* name) {
  GLuint s = glCreateShader(stage);
  glShaderSource(s, 1, &src, nullptr);
  glCompileShader(s);
  GLint ok = 0;
  glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
  if (!ok) {
    char log[2048];
    glGetShaderInfoLog(s, sizeof(log), nullptr, log);
    LogError("shader '{}' ({}) compile failed: {}", name, stage == GL_VERTEX_SHADER ? "vs" : "fs", log);
    if (const char* d = std::getenv("BDG_DUMP_FAILED_SHADER")) { if (FILE* fp = std::fopen(d, "wb")) { std::fwrite(src, 1, std::strlen(src), fp); std::fclose(fp); } }
    glDeleteShader(s);
    return 0;
  }
  return s;
}
}

bool RHI::Init(Window&) {
#ifdef BDG_GLES
  glVersion = (const char*)glGetString(GL_VERSION);
  gpuName = (const char*)glGetString(GL_RENDERER);
  LogInfo("rhi: {} | {}", glVersion, gpuName);
  GLint extensions = 0;
  glGetIntegerv(GL_NUM_EXTENSIONS, &extensions);
  for (GLint i = 0; i < extensions; ++i)
    if (const char* x = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i)) {
      const std::string_view name(x);
      if (name == "GL_EXT_texture_filter_anisotropic") {
        GLfloat most = 1;
        glGetFloatv(0x84FF /* GL_MAX_TEXTURE_MAX_ANISOTROPY */, &most);
        maxAniso_ = std::max(most, 1.f);
      }
    }
  GLint align = 256, units = 16;
  glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &align);
  glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, &units);
  uboAlign_ = (size_t)std::max(align, 16);
  bdgesc::gScratchUnit = (GLuint)std::max(units - 1, 0); // texture edits (the DSA emulation) use the last unit
  return true;
#else
  int version = gladLoadGL(LoadProc);
  if (!version) { LogError("failed to load OpenGL functions (glad)"); return false; }
  if (GLAD_VERSION_MAJOR(version) * 10 + GLAD_VERSION_MINOR(version) < 45) {
    LogError("OpenGL 4.5 required, got {}.{}", GLAD_VERSION_MAJOR(version), GLAD_VERSION_MINOR(version));
    return false;
  }
  glVersion = (const char*)glGetString(GL_VERSION);
  gpuName = (const char*)glGetString(GL_RENDERER);
  LogInfo("rhi: OpenGL {} | {}", glVersion, gpuName);
  GLint extensions = 0;
  glGetIntegerv(GL_NUM_EXTENSIONS, &extensions);
  for (GLint i = 0; i < extensions; ++i)
    if (const char* x = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)i)) {
      const std::string_view name(x);
      if (name == "GL_NVX_gpu_memory_info") nvxMemory_ = true;
      if (name == "GL_ARB_texture_filter_anisotropic" || name == "GL_EXT_texture_filter_anisotropic") { // core in GL 4.6
        GLfloat most = 1;
        glGetFloatv(0x84FF /* GL_MAX_TEXTURE_MAX_ANISOTROPY */, &most);
        maxAniso_ = std::max(most, 1.f);
      }
    }
  GLint align = 256;
  glGetIntegerv(GL_UNIFORM_BUFFER_OFFSET_ALIGNMENT, &align);
  uboAlign_ = (size_t)std::max(align, 16);

  GLint flags = 0;
  glGetIntegerv(GL_CONTEXT_FLAGS, &flags);
  if (flags & GL_CONTEXT_FLAG_DEBUG_BIT) {
    glEnable(GL_DEBUG_OUTPUT);
    glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
    glDebugMessageCallback(OnGLDebug, nullptr);
    LogInfo("rhi: GL debug output on");
  }
  return true;
#endif
}

void RHI::Shutdown() {
  for (void*& f : frameFences_) {
    if (f) glDeleteSync(static_cast<GLsync>(f));
    f = nullptr;
  }
  for (uint32_t i = 1; i < pipelines_.size(); ++i) DestroyPipeline({i});
  for (uint32_t i = 1; i < targets_.size(); ++i) DestroyRenderTarget({i});
  if (texFbo_) glDeleteFramebuffers(1, &texFbo_);
  texFbo_ = 0;
  if (mainFbo_) {
    glDeleteFramebuffers(1, &mainFbo_);
    glDeleteRenderbuffers(1, &mainColor_);
    glDeleteRenderbuffers(1, &mainDepth_);
  }
  mainFbo_ = mainColor_ = mainDepth_ = 0;
}

void RHI::BeginFrame(int32_t w, int32_t h, Color c) {
  drawCalls_ = 0;
  frameW_ = w;
  frameH_ = h;
  if (offscreenFrame_ && (!mainFbo_ || mainW_ != w || mainH_ != h)) { // the frame's own colour + depth (hidden window)
    if (mainFbo_) {
      glDeleteFramebuffers(1, &mainFbo_);
      glDeleteRenderbuffers(1, &mainColor_);
      glDeleteRenderbuffers(1, &mainDepth_);
    }
    glCreateRenderbuffers(1, &mainColor_);
    glNamedRenderbufferStorage(mainColor_, GL_RGBA8, std::max(w, 1), std::max(h, 1));
    glCreateRenderbuffers(1, &mainDepth_);
    glNamedRenderbufferStorage(mainDepth_, GL_DEPTH24_STENCIL8, std::max(w, 1), std::max(h, 1));
    glCreateFramebuffers(1, &mainFbo_);
    glNamedFramebufferRenderbuffer(mainFbo_, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, mainColor_);
    glNamedFramebufferRenderbuffer(mainFbo_, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, mainDepth_);
    if (glCheckNamedFramebufferStatus(mainFbo_, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) LogError("rhi: offscreen frame is incomplete");
    mainW_ = w;
    mainH_ = h;
  }
  glBindFramebuffer(GL_FRAMEBUFFER, mainFbo_);
  glViewport(0, 0, w, h);
  boundPipe_ = 0;
  glDepthMask(GL_TRUE); // glClear honours the depth write mask
  glClearColor(c.r, c.g, c.b, c.a);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

// At most two frames wait in the driver. Without vsync (scripted runs, a hidden window) a slow GPU or software OpenGL
// falls behind by thousands of frames, and the next texture upload (a new glyph) then waits for all of them.
void RHI::EndFrame() {
#ifdef BDG_GLES
  return; // the browser paces frames; WebGL2 has no blocking client wait
#endif
  void*& slot = frameFences_[frameIndex_++ % 2];
  if (GLsync old = static_cast<GLsync>(slot)) {
    glClientWaitSync(old, GL_SYNC_FLUSH_COMMANDS_BIT, 2'000'000'000); // 2 s: a lost context must not hang the editor
    glDeleteSync(old);
  }
  slot = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
}

// ---- Buffers (DSA) ----
BufferHandle RHI::CreateBuffer(BufferUsage usage, const void* data, size_t size, bool dynamic) {
  GLuint b = 0;
  glCreateBuffers(1, &b);
#ifdef BDG_GLES
  bdgesc::BufTargets()[b] = usage == BufferUsage::Index ? GL_ELEMENT_ARRAY_BUFFER : usage == BufferUsage::Uniform ? GL_UNIFORM_BUFFER : GL_ARRAY_BUFFER;
  if (usage == BufferUsage::Storage) { // CPU copy; the data texture follows when a pipeline reads it
    StorageGL& sg = storage_[b];
    sg.cpu.assign(size, 0);
    if (data) std::memcpy(sg.cpu.data(), data, size);
    sg.dirtyLo = 0;
    sg.dirtyHi = size;
  }
#else
  (void)usage;
#endif
  glNamedBufferStorage(b, (GLsizeiptr)size, data, dynamic ? GL_DYNAMIC_STORAGE_BIT : 0);
  bufferBytes_[b] = size;
  mem_.buffers += size;
  return {b};
}

void RHI::UpdateBuffer(BufferHandle b, const void* data, size_t size, size_t offset) {
#ifdef BDG_GLES
  if (auto it = storage_.find(b.id); it != storage_.end()) {
    StorageGL& sg = it->second;
    if (sg.cpu.size() < offset + size) sg.cpu.resize(offset + size, 0);
    std::memcpy(sg.cpu.data() + offset, data, size);
    sg.dirtyLo = std::min(sg.dirtyLo, offset);
    sg.dirtyHi = std::max(sg.dirtyHi, offset + size);
    return;
  }
#endif
  glNamedBufferSubData(b.id, (GLintptr)offset, (GLsizeiptr)size, data);
}

void RHI::CopyBuffer(BufferHandle from, BufferHandle to, size_t size) {
  glCopyNamedBufferSubData(from.id, to.id, 0, 0, (GLsizeiptr)size);
}

void RHI::DestroyBuffer(BufferHandle b) {
  if (!b.Valid()) return;
  if (auto it = bufferBytes_.find(b.id); it != bufferBytes_.end()) { mem_.buffers -= it->second; bufferBytes_.erase(it); }
  ReleaseImportedBuffer(b.id);
#ifdef BDG_GLES
  if (auto it = storage_.find(b.id); it != storage_.end()) {
    if (it->second.tex) glDeleteTextures(1, &it->second.tex);
    storage_.erase(it);
    for (uint32_t& s : storageBound_) if (s == b.id) s = 0;
  }
#endif
  glDeleteBuffers(1, &b.id);
}

void RHI::BindUniformBuffer(uint32_t slot, BufferHandle b) {
  glBindBufferBase(GL_UNIFORM_BUFFER, slot, b.id);
}

#ifdef BDG_GLES
void RHI::BindStorageBuffer(uint32_t slot, BufferHandle b) { if (slot < 16) storageBound_[slot] = b.id; } // read when a pipeline is bound (Bind)

void RHI::SyncStorage(uint32_t buffer, uint32_t unit) {
  auto it = storage_.find(buffer);
  if (it == storage_.end()) return;
  StorageGL& sg = it->second;
  const size_t texels = std::max<size_t>((sg.cpu.size() + 15) / 16, 1);
  const int32_t rows = (int32_t)((texels + kStorageTexWidth - 1) / kStorageTexWidth);
  const size_t rowBytes = (size_t)kStorageTexWidth * 16;
  if (!sg.tex || rows > sg.rows) { // first use or grown: a new texture, everything uploaded
    if (sg.tex) glDeleteTextures(1, &sg.tex);
    glCreateTextures(GL_TEXTURE_2D, 1, &sg.tex);
    glTextureStorage2D(sg.tex, 1, GL_RGBA32UI, kStorageTexWidth, rows);
    glTextureParameteri(sg.tex, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(sg.tex, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTextureParameteri(sg.tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(sg.tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    sg.rows = rows;
    sg.dirtyLo = 0;
    sg.dirtyHi = sg.cpu.size();
    mem_.buffers += (uint64_t)rows * rowBytes;
  }
  if (sg.dirtyLo < sg.dirtyHi) {
    sg.cpu.resize((size_t)sg.rows * rowBytes, 0); // whole rows go up
    const int32_t r0 = (int32_t)(sg.dirtyLo / rowBytes), r1 = (int32_t)std::min<size_t>((sg.dirtyHi + rowBytes - 1) / rowBytes, (size_t)sg.rows);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTextureSubImage2D(sg.tex, 0, 0, r0, kStorageTexWidth, r1 - r0, GL_RGBA_INTEGER, GL_UNSIGNED_INT, sg.cpu.data() + (size_t)r0 * rowBytes);
    sg.dirtyLo = SIZE_MAX;
    sg.dirtyHi = 0;
  }
  glBindTextureUnit(unit, sg.tex);
}
#else
void RHI::BindStorageBuffer(uint32_t slot, BufferHandle b) { glBindBufferBase(GL_SHADER_STORAGE_BUFFER, slot, b.id); }
#endif

void RHI::BindUniformBufferRange(uint32_t slot, BufferHandle b, size_t offset, size_t size) {
  glBindBufferRange(GL_UNIFORM_BUFFER, slot, b.id, (GLintptr)offset, (GLsizeiptr)size);
}

// ---- Textures (DSA) ----
TextureHandle RHI::CreateTexture(const TextureDesc& d, const void* pixels) {
  int32_t levels = 1;
  if (d.mipmaps)
    for (int32_t s = std::max(d.w, d.h); s > 1; s >>= 1) ++levels;
  GLuint t = 0;
  glCreateTextures(GL_TEXTURE_2D, 1, &t);
  GLenum internal = d.format == TextureFormat::R8 ? GL_R8 : d.format == TextureFormat::SRGBA8 ? GL_SRGB8_ALPHA8
                  : d.format == TextureFormat::RGBA16F ? GL_RGBA16F : GL_RGBA8;
  glTextureStorage2D(t, levels, internal, d.w, d.h);
  glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
  glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, d.nearest ? GL_NEAREST : GL_LINEAR);
  GLint wrap = d.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
  glTextureParameteri(t, GL_TEXTURE_WRAP_S, wrap);
  glTextureParameteri(t, GL_TEXTURE_WRAP_T, wrap);
  if (pixels) {
    UpdateTexture2D({t}, 0, 0, d.w, d.h, d.format, pixels);
    if (levels > 1) glGenerateTextureMipmap(t);
  }
  uint64_t bytes = (uint64_t)d.w * d.h * (d.format == TextureFormat::R8 ? 1 : d.format == TextureFormat::RGBA16F ? 8 : 4);
  bytes = levels > 1 ? bytes * 4 / 3 : bytes;
  textureBytes_[t] = bytes;
  mem_.textures += bytes;
  return {t};
}

namespace {
// S3TC (EXT_texture_compression_s3tc / EXT_texture_sRGB) enums; glad's core profile header leaves them out.
constexpr GLenum kDXT1 = 0x83F1, kDXT3 = 0x83F2, kDXT5 = 0x83F3, kSrgbDXT1 = 0x8C4D, kSrgbDXT3 = 0x8C4E, kSrgbDXT5 = 0x8C4F;
bool IsBlockTexture(TextureFormat f) {
  switch (f) {
    case TextureFormat::BC7: case TextureFormat::BC7_SRGB: case TextureFormat::BC5: case TextureFormat::BC4:
    case TextureFormat::BC1: case TextureFormat::BC1_SRGB: case TextureFormat::BC2: case TextureFormat::BC2_SRGB:
    case TextureFormat::BC3: case TextureFormat::BC3_SRGB: return true;
    default: return false;
  }
}
GLenum InternalOf(TextureFormat f) {
  switch (f) {
    case TextureFormat::BC7: return GL_COMPRESSED_RGBA_BPTC_UNORM;
    case TextureFormat::BC7_SRGB: return GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM;
    case TextureFormat::BC5: return GL_COMPRESSED_RG_RGTC2;
    case TextureFormat::BC4: return GL_COMPRESSED_RED_RGTC1;
    case TextureFormat::BC1: return kDXT1;
    case TextureFormat::BC1_SRGB: return kSrgbDXT1;
    case TextureFormat::BC2: return kDXT3;
    case TextureFormat::BC2_SRGB: return kSrgbDXT3;
    case TextureFormat::BC3: return kDXT5;
    case TextureFormat::BC3_SRGB: return kSrgbDXT5;
    case TextureFormat::SRGBA8: return GL_SRGB8_ALPHA8;
    case TextureFormat::R8: return GL_R8;
    case TextureFormat::RGBA16F: return GL_RGBA16F;
    case TextureFormat::RGBA8: return GL_RGBA8;
  }
  return GL_RGBA8;
}
}

bool RHI::SupportsTextureFormat(TextureFormat f) {
  if (!IsBlockTexture(f)) return true;
  if (const char* no = std::getenv("BDG_NO_BLOCK_TEXTURES"); no && *no == '1') return false;
#ifdef BDG_GLES
  return false; // block formats need browser extensions; the decode path (BDG_NO_BLOCK_TEXTURES) is used
#else
  GLint ok = 0;
  glGetInternalformativ(GL_TEXTURE_2D, InternalOf(f), GL_INTERNALFORMAT_SUPPORTED, 1, &ok);
  while (glGetError() != GL_NO_ERROR) {} // a driver that does not know the enum reports an error: not supported
  return ok == GL_TRUE;
#endif
}

TextureHandle RHI::CreateTextureMips(const TextureDesc& d, const std::vector<const void*>& levels, const std::vector<size_t>& sizes) {
  if (levels.empty() || levels.size() != sizes.size()) return {};
  GLenum internal = InternalOf(d.format);
  switch (d.format) {
    case TextureFormat::BC7: internal = GL_COMPRESSED_RGBA_BPTC_UNORM; break;
    case TextureFormat::BC7_SRGB: internal = GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM; break;
    case TextureFormat::BC5: internal = GL_COMPRESSED_RG_RGTC2; break;
    case TextureFormat::BC4: internal = GL_COMPRESSED_RED_RGTC1; break;
    case TextureFormat::SRGBA8: internal = GL_SRGB8_ALPHA8; break;
    case TextureFormat::RGBA8: internal = GL_RGBA8; break;
    case TextureFormat::R8: internal = GL_R8; break;
    default: break; // the others keep InternalOf()
  }
  const bool block = IsBlockTexture(d.format);
  GLuint t = 0;
  glCreateTextures(GL_TEXTURE_2D, 1, &t);
  glTextureStorage2D(t, (GLsizei)levels.size(), internal, d.w, d.h);
  glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, levels.size() > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
  glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, d.nearest ? GL_NEAREST : GL_LINEAR);
  GLint wrap = d.repeat ? GL_REPEAT : GL_CLAMP_TO_EDGE;
  glTextureParameteri(t, GL_TEXTURE_WRAP_S, wrap);
  glTextureParameteri(t, GL_TEXTURE_WRAP_T, wrap);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  uint64_t bytes = 0;
  for (size_t sz : sizes) bytes += sz;
  textureBytes_[t] = bytes;
  mem_.textures += bytes;
  for (size_t m = 0; m < levels.size(); ++m) {
    GLsizei w = std::max(1, d.w >> m), h = std::max(1, d.h >> m);
    if (block)
      glCompressedTextureSubImage2D(t, (GLint)m, 0, 0, w, h, internal, (GLsizei)sizes[m], levels[m]);
    else
      glTextureSubImage2D(t, (GLint)m, 0, 0, w, h, d.format == TextureFormat::R8 ? GL_RED : GL_RGBA, GL_UNSIGNED_BYTE, levels[m]);
  }
  return {t};
}

TextureHandle RHI::CreateTexture2D(int32_t w, int32_t h, TextureFormat f, const void* pixels) {
  GLuint t = 0;
  glCreateTextures(GL_TEXTURE_2D, 1, &t);
  glTextureStorage2D(t, 1, f == TextureFormat::R8 ? GL_R8 : f == TextureFormat::SRGBA8 ? GL_SRGB8_ALPHA8 : GL_RGBA8, w, h);
  glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTextureParameteri(t, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTextureParameteri(t, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  if (pixels) UpdateTexture2D({t}, 0, 0, w, h, f, pixels);
  uint64_t bytes = (uint64_t)w * h * (f == TextureFormat::R8 ? 1 : 4);
  textureBytes_[t] = bytes;
  mem_.textures += bytes;
  return {t};
}

void RHI::UpdateTexture2D(TextureHandle t, int32_t x, int32_t y, int32_t w, int32_t h, TextureFormat f, const void* pixels) {
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  glTextureSubImage2D(t.id, 0, x, y, w, h, f == TextureFormat::R8 ? GL_RED : GL_RGBA, f == TextureFormat::RGBA16F ? GL_FLOAT : GL_UNSIGNED_BYTE,
                      pixels);
}

TextureHandle RHI::CreateCubemap(int32_t size, int32_t levels, int32_t layers) {
  GLuint t = 0;
#ifdef BDG_GLES
  // no cubemap arrays in ES 3.0: one cube stands in (the sky probe = layer 0; other layers are written to nowhere and read as black)
  glCreateTextures(GL_TEXTURE_CUBE_MAP, 1, &t);
  glTextureStorage2D(t, levels, GL_RGBA16F, size, size);
#else
  glCreateTextures(layers > 0 ? GL_TEXTURE_CUBE_MAP_ARRAY : GL_TEXTURE_CUBE_MAP, 1, &t);
  if (layers > 0) glTextureStorage3D(t, levels, GL_RGBA16F, size, size, 6 * layers);
  else glTextureStorage2D(t, levels, GL_RGBA16F, size, size);
#endif
  glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, levels > 1 ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
  glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  for (GLenum w : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) glTextureParameteri(t, w, GL_CLAMP_TO_EDGE);
#ifndef BDG_GLES
  glEnable(GL_TEXTURE_CUBE_MAP_SEAMLESS); // ES cubemaps are always seamless
#endif
  uint64_t bytes = (uint64_t)size * size * 8 * 6 * std::max(layers, 1) * (levels > 1 ? 4 : 3) / 3;
  textureBytes_[t] = bytes;
  mem_.textures += bytes;
  texInfo_[t] = {size, layers, true};
  return {t};
}

void RHI::BeginTextureTarget(TextureHandle t, int32_t level, int32_t layer) {
  auto it = texInfo_.find(t.id);
  if (!t.Valid() || it == texInfo_.end()) return;
  if (!texFbo_) glCreateFramebuffers(1, &texFbo_);
#ifdef BDG_GLES
  if (layer >= 6) { // a probe the one-cube stand-in does not have: draw into a 1 x 1 scrap texture
    static GLuint scrap = 0;
    if (!scrap) {
      glCreateTextures(GL_TEXTURE_2D, 1, &scrap);
      glTextureStorage2D(scrap, 1, GL_RGBA16F, 1, 1);
    }
    glNamedFramebufferTextureLayer(texFbo_, GL_COLOR_ATTACHMENT0, scrap, 0, 0);
  } else
#endif
  glNamedFramebufferTextureLayer(texFbo_, GL_COLOR_ATTACHMENT0, t.id, level, layer);
  glBindFramebuffer(GL_FRAMEBUFFER, texFbo_);
  int32_t s = std::max(it->second.size >> level, 1);
  glViewport(0, 0, s, s);
}

void RHI::EndTextureTarget() {
  glBindFramebuffer(GL_FRAMEBUFFER, mainFbo_);
  glViewport(0, 0, frameW_, frameH_);
}

void RHI::CopyToCubeFace(TextureHandle src, int32_t size, TextureHandle cube, int32_t layer, int32_t level) {
#ifdef BDG_GLES
  (void)src; (void)size; (void)cube; (void)layer; (void)level; // glCopyImageSubData is not in ES 3.0
#else
  auto it = texInfo_.find(cube.id);
  if (it == texInfo_.end()) return;
  GLenum target = it->second.layers > 0 ? GL_TEXTURE_CUBE_MAP_ARRAY : GL_TEXTURE_CUBE_MAP;
  glCopyImageSubData(src.id, GL_TEXTURE_2D, 0, 0, 0, 0, cube.id, target, level, 0, 0, layer, size, size, 1);
#endif
}

void RHI::GenerateMips(TextureHandle t) { if (t.Valid()) glGenerateTextureMipmap(t.id); }

#ifdef BDG_GLES
bool RHI::ReadTextureLevel(TextureHandle t, int32_t level, std::vector<float>& rgba) { // glGetTextureImage is not in ES: read each face through a framebuffer
  auto it = texInfo_.find(t.id);
  if (!t.Valid() || it == texInfo_.end()) return false;
  const int32_t s = std::max(it->second.size >> level, 1), faces = 6 * std::max(it->second.layers, 1);
  rgba.assign((size_t)s * s * faces * 4, 0.f); // the stand-in cube has only the first 6 faces; the rest stay black
  if (!texFbo_) glCreateFramebuffers(1, &texFbo_);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  for (int f = 0; f < 6; ++f) {
    glNamedFramebufferTextureLayer(texFbo_, GL_COLOR_ATTACHMENT0, t.id, level, f);
    glBindFramebuffer(GL_FRAMEBUFFER, texFbo_);
    glReadPixels(0, 0, s, s, GL_RGBA, GL_FLOAT, rgba.data() + (size_t)f * s * s * 4);
  }
  glBindFramebuffer(GL_FRAMEBUFFER, mainFbo_);
  return glGetError() == GL_NO_ERROR;
}
bool RHI::ReadTextureMean(TextureHandle, float[4], bool*) { return false; }
void RHI::UploadCubeFaces(TextureHandle, int32_t, int32_t, int32_t, const float*) {}      // 3D sub-image on a cube map: not in ES
#else
bool RHI::ReadTextureLevel(TextureHandle t, int32_t level, std::vector<float>& rgba) {
  auto it = texInfo_.find(t.id);
  if (!t.Valid() || it == texInfo_.end()) return false;
  int32_t s = std::max(it->second.size >> level, 1), faces = 6 * std::max(it->second.layers, 1);
  rgba.resize((size_t)s * s * faces * 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  glGetTextureImage(t.id, level, GL_RGBA, GL_FLOAT, (GLsizei)(rgba.size() * sizeof(float)), rgba.data());
  return true;
}

bool RHI::ReadTextureMean(TextureHandle t, float rgba[4], bool* srgb) {
  if (!t.Valid() || texInfo_.count(t.id)) return false; // cubemaps keep their own sizes
  GLint levels = 0, w = 0, h = 0, internal = 0;
  glGetTextureParameteriv(t.id, GL_TEXTURE_IMMUTABLE_LEVELS, &levels);
  const GLint level = std::max(levels, 1) - 1;
  glGetTextureLevelParameteriv(t.id, level, GL_TEXTURE_WIDTH, &w);
  glGetTextureLevelParameteriv(t.id, level, GL_TEXTURE_HEIGHT, &h);
  glGetTextureLevelParameteriv(t.id, level, GL_TEXTURE_INTERNAL_FORMAT, &internal);
  if (w <= 0 || h <= 0 || (size_t)w * h > 65536) return false;
  std::vector<float> px((size_t)w * h * 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  glGetTextureImage(t.id, level, GL_RGBA, GL_FLOAT, (GLsizei)(px.size() * sizeof(float)), px.data());
  double sum[4] = {};
  for (size_t i = 0; i < px.size(); i += 4)
    for (int c = 0; c < 4; ++c) sum[c] += px[i + c];
  for (int c = 0; c < 4; ++c) rgba[c] = (float)(sum[c] / ((double)w * h));
  if (srgb) *srgb = internal == GL_SRGB8_ALPHA8 || internal == GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM;
  return true;
}

void RHI::UploadCubeFaces(TextureHandle t, int32_t level, int32_t firstFace, int32_t faces, const float* rgba) {
  auto it = texInfo_.find(t.id);
  if (!t.Valid() || it == texInfo_.end() || faces <= 0) return;
  int32_t s = std::max(it->second.size >> level, 1);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
  glTextureSubImage3D(t.id, level, 0, 0, firstFace, s, s, faces, GL_RGBA, GL_FLOAT, rgba);
}

#endif

void RHI::SetTextureAnisotropy(TextureHandle t, float level) {
  if (!t.Valid()) return;
  level = std::clamp(level, 1.f, maxAniso_);
  auto it = texAniso_.find(t.id);
  if (it != texAniso_.end() ? it->second == level : level == 1.f) return;
  if (maxAniso_ > 1) glTextureParameterf(t.id, 0x84FE /* GL_TEXTURE_MAX_ANISOTROPY */, level);
  texAniso_[t.id] = level;
}

float RHI::TextureAnisotropy(TextureHandle t) const {
  if (!t.Valid() || maxAniso_ <= 1) return 1;
  GLfloat v = 1;
  glGetTextureParameterfv(t.id, 0x84FE, &v);
  return v;
}

TextureHandle RHI::CreateTexture3D(int32_t size, const uint8_t* rgba) {
  GLuint t = 0;
  glCreateTextures(GL_TEXTURE_3D, 1, &t);
  glTextureStorage3D(t, 1, GL_RGBA8, size, size, size);
  for (GLenum w : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T, GL_TEXTURE_WRAP_R}) glTextureParameteri(t, w, GL_CLAMP_TO_EDGE);
  glTextureParameteri(t, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTextureParameteri(t, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
  if (rgba) glTextureSubImage3D(t, 0, 0, 0, 0, size, size, size, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
  const uint64_t bytes = (uint64_t)size * size * size * 4;
  textureBytes_[t] = bytes;
  mem_.textures += bytes;
  return {t};
}

void RHI::DestroyTexture(TextureHandle t) {
  if (!t.Valid()) return;
  if (auto it = textureBytes_.find(t.id); it != textureBytes_.end()) { mem_.textures -= it->second; textureBytes_.erase(it); }
  texInfo_.erase(t.id);
  texAniso_.erase(t.id);
  glDeleteTextures(1, &t.id);
  ReleaseImported(t.id);
}

void RHI::BindTexture(uint32_t slot, TextureHandle t) { glBindTextureUnit(slot, t.id); }

void RHI::ReadPixels(int32_t w, int32_t h, std::vector<uint8_t>& rgba) {
  rgba.resize((size_t)w * h * 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  if (mainFbo_) { // offscreen frame
    glNamedFramebufferReadBuffer(mainFbo_, GL_COLOR_ATTACHMENT0);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, mainFbo_);
  } else {
    glReadBuffer(GL_BACK);
  }
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
}

// ---- Render targets ----
RenderTargetHandle RHI::CreateRenderTarget(int32_t w, int32_t h, int32_t samples) { return CreateRenderTargetEx(w, h, samples, false, true); }

void RHI::CopyDepth(RenderTargetHandle from, RenderTargetHandle to) {
  if (!from.Valid() || !to.Valid() || from.id >= targets_.size() || to.id >= targets_.size()) return;
  const TargetGL& s = targets_[from.id];
  const TargetGL& d = targets_[to.id];
  if (!(s.depth || s.depthTex) || !(d.depth || d.depthTex) || s.w != d.w || s.h != d.h) return;
  glBlitNamedFramebuffer(s.samples > 1 ? s.msFbo : s.fbo, d.samples > 1 ? d.msFbo : d.fbo, 0, 0, s.w, s.h, 0, 0, d.w, d.h,
                         GL_DEPTH_BUFFER_BIT, GL_NEAREST);
}

RenderTargetHandle RHI::CreateRenderTargetEx(int32_t w, int32_t h, int32_t samples, bool hdr, bool withDepth, bool sampledDepth) {
  const GLenum colorFormat = hdr ? GL_RGBA16F : GL_RGBA8;
  TargetGL t;
  t.w = std::max(w, 1);
  t.h = std::max(h, 1);
  t.samples = std::max(samples, 1);
  glCreateTextures(GL_TEXTURE_2D, 1, &t.color);
  glTextureStorage2D(t.color, 1, colorFormat, t.w, t.h);
  glTextureParameteri(t.color, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTextureParameteri(t.color, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTextureParameteri(t.color, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTextureParameteri(t.color, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  glCreateFramebuffers(1, &t.fbo);
  glNamedFramebufferTexture(t.fbo, GL_COLOR_ATTACHMENT0, t.color, 0);
  sampledDepth = sampledDepth && withDepth && t.samples <= 1;
  if (withDepth && !sampledDepth) glCreateRenderbuffers(1, &t.depth);
  if (t.samples > 1) { // draw into multisampled buffers, resolve into the texture
    glCreateRenderbuffers(1, &t.msColor);
    glNamedRenderbufferStorageMultisample(t.msColor, t.samples, colorFormat, t.w, t.h);
    glCreateFramebuffers(1, &t.msFbo);
    glNamedFramebufferRenderbuffer(t.msFbo, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, t.msColor);
    if (withDepth) {
      glNamedRenderbufferStorageMultisample(t.depth, t.samples, GL_DEPTH_COMPONENT24, t.w, t.h);
      glNamedFramebufferRenderbuffer(t.msFbo, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.depth);
    }
  } else if (sampledDepth) {
    glCreateTextures(GL_TEXTURE_2D, 1, &t.depthTex);
    glTextureStorage2D(t.depthTex, 1, GL_DEPTH_COMPONENT24, t.w, t.h); // the format of the other targets: depth can be copied over
    glTextureParameteri(t.depthTex, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTextureParameteri(t.depthTex, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTextureParameteri(t.depthTex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTextureParameteri(t.depthTex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glNamedFramebufferTexture(t.fbo, GL_DEPTH_ATTACHMENT, t.depthTex, 0);
  } else if (withDepth) {
    glNamedRenderbufferStorage(t.depth, GL_DEPTH_COMPONENT24, t.w, t.h);
    glNamedFramebufferRenderbuffer(t.fbo, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, t.depth);
  }
  t.bytes = (uint64_t)t.w * t.h * ((hdr ? 8 : 4) * (t.samples > 1 ? 1 + t.samples : 1) + (withDepth ? 4 * t.samples : 0));
  mem_.targets += t.bytes;
  GLuint drawFbo = t.samples > 1 ? t.msFbo : t.fbo;
  if (glCheckNamedFramebufferStatus(drawFbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE ||
      glCheckNamedFramebufferStatus(t.fbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
    LogError("rhi: render target {}x{} (x{}) is incomplete", t.w, t.h, t.samples);
  }
  for (uint32_t i = 1; i < targets_.size(); ++i)
    if (!targets_[i].fbo) { targets_[i] = t; return {i}; }
  targets_.push_back(t);
  return {(uint32_t)targets_.size() - 1};
}

RenderTargetHandle RHI::CreateDepthTarget(int32_t size) { return CreateDepthTarget(size, size); }

void RHI::SetViewport(int32_t x, int32_t y, int32_t w, int32_t h) { glViewport(x, y, w, h); }

RenderTargetHandle RHI::CreateDepthTarget(int32_t w, int32_t h) {
  TargetGL t;
  t.w = std::max(w, 1);
  t.h = std::max(h, 1);
  glCreateTextures(GL_TEXTURE_2D, 1, &t.depthTex);
  glTextureStorage2D(t.depthTex, 1, GL_DEPTH_COMPONENT32F, t.w, t.h);
  glTextureParameteri(t.depthTex, GL_TEXTURE_MIN_FILTER, GL_LINEAR); // linear + compare = 2x2 PCF per tap
  glTextureParameteri(t.depthTex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTextureParameteri(t.depthTex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
  glTextureParameteri(t.depthTex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
  const float border[4] = {1, 1, 1, 1}; // outside the map: nothing in front, lit
  glTextureParameterfv(t.depthTex, GL_TEXTURE_BORDER_COLOR, border);
  glTextureParameteri(t.depthTex, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_REF_TO_TEXTURE);
  glTextureParameteri(t.depthTex, GL_TEXTURE_COMPARE_FUNC, GL_LEQUAL);
  glCreateFramebuffers(1, &t.fbo);
  glNamedFramebufferTexture(t.fbo, GL_DEPTH_ATTACHMENT, t.depthTex, 0);
  glNamedFramebufferDrawBuffer(t.fbo, GL_NONE);
  glNamedFramebufferReadBuffer(t.fbo, GL_NONE);
  if (glCheckNamedFramebufferStatus(t.fbo, GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) LogError("rhi: depth target {} is incomplete", t.w);
  t.bytes = (uint64_t)t.w * t.h * 4;
  mem_.targets += t.bytes;
  for (uint32_t i = 1; i < targets_.size(); ++i)
    if (!targets_[i].fbo) { targets_[i] = t; return {i}; }
  targets_.push_back(t);
  return {(uint32_t)targets_.size() - 1};
}

TextureHandle RHI::RenderTargetDepth(RenderTargetHandle rt) const {
  return rt.Valid() && rt.id < targets_.size() ? TextureHandle{targets_[rt.id].depthTex} : TextureHandle{};
}

void RHI::DestroyRenderTarget(RenderTargetHandle rt) {
  if (!rt.Valid() || rt.id >= targets_.size()) return;
  TargetGL& t = targets_[rt.id];
  mem_.targets -= std::min(mem_.targets, t.bytes);
  if (t.fbo) glDeleteFramebuffers(1, &t.fbo);
  if (t.msFbo) glDeleteFramebuffers(1, &t.msFbo);
  if (t.color) glDeleteTextures(1, &t.color);
  if (t.depth) glDeleteRenderbuffers(1, &t.depth);
  if (t.msColor) glDeleteRenderbuffers(1, &t.msColor);
  if (t.depthTex) glDeleteTextures(1, &t.depthTex);
  t = {};
}

TextureHandle RHI::RenderTargetColor(RenderTargetHandle rt) const {
  return rt.Valid() && rt.id < targets_.size() ? TextureHandle{targets_[rt.id].color} : TextureHandle{};
}

void RHI::BeginRenderTarget(RenderTargetHandle rt, Color c) {
  if (!rt.Valid() || rt.id >= targets_.size() || !targets_[rt.id].fbo) return;
  const TargetGL& t = targets_[rt.id];
  currentTarget_ = rt.id;
  glBindFramebuffer(GL_FRAMEBUFFER, t.samples > 1 ? t.msFbo : t.fbo);
  glViewport(0, 0, t.w, t.h);
  boundPipe_ = 0; // (the depth mask is set for the clear)
  glDepthMask(GL_TRUE);
  if (t.depthTex && !t.color) { glClear(GL_DEPTH_BUFFER_BIT); return; } // depth only
  glClearColor(c.r, c.g, c.b, c.a);
  glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void RHI::BeginRenderTargetKeep(RenderTargetHandle rt) {
  if (!rt.Valid() || rt.id >= targets_.size() || !targets_[rt.id].fbo) return;
  const TargetGL& t = targets_[rt.id];
  currentTarget_ = rt.id;
  glBindFramebuffer(GL_FRAMEBUFFER, t.samples > 1 ? t.msFbo : t.fbo);
  glViewport(0, 0, t.w, t.h);
}

void RHI::ClearDepthRect(int32_t x, int32_t y, int32_t w, int32_t h) {
  boundPipe_ = 0;
  glDepthMask(GL_TRUE);
  glEnable(GL_SCISSOR_TEST);
  glScissor(x, y, w, h);
  glClear(GL_DEPTH_BUFFER_BIT);
  glDisable(GL_SCISSOR_TEST);
}

uint32_t RHI::CreateReadback() {
  for (size_t i = 0; i < readbacks_.size(); ++i)
    if (!readbacks_[i].used) { readbacks_[i] = {}; readbacks_[i].used = true; return (uint32_t)i + 1; }
  readbacks_.push_back({});
  readbacks_.back().used = true;
  return (uint32_t)readbacks_.size();
}

void RHI::DestroyReadback(uint32_t slot) {
  if (slot == 0 || slot > readbacks_.size()) return;
  ReadbackGL& r = readbacks_[slot - 1];
  if (r.fence) glDeleteSync(static_cast<GLsync>(r.fence));
  if (r.pbo) glDeleteBuffers(1, &r.pbo);
  r = {};
}

bool RHI::StartReadback(uint32_t slot, RenderTargetHandle rt) {
  if (slot == 0 || slot > readbacks_.size() || !rt.Valid() || rt.id >= targets_.size() || !targets_[rt.id].fbo) return false;
  ReadbackGL& r = readbacks_[slot - 1];
  if (r.busy) return false;
  const TargetGL& t = targets_[rt.id];
  const size_t bytes = (size_t)t.w * t.h * 16;
  if (!r.pbo) glGenBuffers(1, &r.pbo);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, r.pbo);
  glBufferData(GL_PIXEL_PACK_BUFFER, (GLsizeiptr)bytes, nullptr, GL_STREAM_READ);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, t.fbo);
  glReadPixels(0, 0, t.w, t.h, GL_RGBA, GL_FLOAT, nullptr);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, mainFbo_);
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  r.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  r.w = t.w;
  r.h = t.h;
  r.busy = true;
  return true;
}

bool RHI::FetchReadback(uint32_t slot, std::vector<float>& rgba, int32_t& w, int32_t& h) {
  if (slot == 0 || slot > readbacks_.size()) return false;
  ReadbackGL& r = readbacks_[slot - 1];
  if (!r.busy) return false;
  const GLenum st = glClientWaitSync(static_cast<GLsync>(r.fence), 0, 0);
  if (st != GL_ALREADY_SIGNALED && st != GL_CONDITION_SATISFIED) return false; // not there yet: ask again next frame
  glDeleteSync(static_cast<GLsync>(r.fence));
  r.fence = nullptr;
  r.busy = false;
  glBindBuffer(GL_PIXEL_PACK_BUFFER, r.pbo);
  const size_t count = (size_t)r.w * r.h * 4;
#ifdef BDG_GLES // no buffer mapping in ES 3.0 / WebGL2: no picture comes back, so the occlusion culling (which needs one) culls nothing there
  (void)count;
  const bool got = false;
#else
  const void* p = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, (GLsizeiptr)(count * sizeof(float)), GL_MAP_READ_BIT);
  if (p) {
    rgba.assign(static_cast<const float*>(p), static_cast<const float*>(p) + count);
    glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
  }
  const bool got = p != nullptr;
#endif
  glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
  w = r.w;
  h = r.h;
  return got;
}

bool RHI::ReadBufferBlocking(BufferHandle buffer, size_t bytes, std::vector<uint32_t>& words) {
#ifndef BDG_GLES
  if (!buffer.Valid() || bytes == 0) return false;
  glMemoryBarrier(GL_BUFFER_UPDATE_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT);
  words.resize((bytes + 3) / 4);
  glGetNamedBufferSubData(buffer.id, 0, (GLsizeiptr)bytes, words.data());
  return true;
#else
  (void)buffer; (void)bytes; (void)words;
  return false;
#endif
}
uint32_t RHI::CreateBufferReadback() {
  for (size_t i = 0; i < bufReads_.size(); ++i)
    if (!bufReads_[i].used) { bufReads_[i] = {}; bufReads_[i].used = true; return (uint32_t)i + 1; }
  bufReads_.push_back({});
  bufReads_.back().used = true;
  return (uint32_t)bufReads_.size();
}
void RHI::DestroyBufferReadback(uint32_t slot) {
  if (slot == 0 || slot > bufReads_.size()) return;
  BufReadGL& r = bufReads_[slot - 1];
#ifndef BDG_GLES
  if (r.fence) glDeleteSync(static_cast<GLsync>(r.fence));
  if (r.buf) { GLuint b = r.buf; glDeleteBuffers(1, &b); }
#endif
  r = {};
}
bool RHI::StartBufferReadback(uint32_t slot, BufferHandle buffer, size_t bytes) {
#ifndef BDG_GLES
  if (slot == 0 || slot > bufReads_.size() || !buffer.Valid() || bytes == 0) return false;
  BufReadGL& r = bufReads_[slot - 1];
  if (r.busy) return false;
  if (r.capacity < bytes) {
    if (r.buf) { GLuint b = r.buf; glDeleteBuffers(1, &b); }
    GLuint b = 0;
    glCreateBuffers(1, &b);
    glNamedBufferStorage(b, (GLsizeiptr)bytes, nullptr, GL_CLIENT_STORAGE_BIT);
    r.buf = b;
    r.capacity = bytes;
  }
  glCopyNamedBufferSubData(buffer.id, r.buf, 0, 0, (GLsizeiptr)bytes);
  r.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
  r.bytes = bytes;
  r.busy = true;
  return true;
#else
  (void)slot; (void)buffer; (void)bytes;
  return false;
#endif
}
bool RHI::FetchBufferReadback(uint32_t slot, std::vector<uint32_t>& words) {
#ifndef BDG_GLES
  if (slot == 0 || slot > bufReads_.size()) return false;
  BufReadGL& r = bufReads_[slot - 1];
  if (!r.busy) return false;
  const GLenum st = glClientWaitSync(static_cast<GLsync>(r.fence), 0, 0);
  if (st != GL_ALREADY_SIGNALED && st != GL_CONDITION_SATISFIED) return false;
  glDeleteSync(static_cast<GLsync>(r.fence));
  r.fence = nullptr;
  r.busy = false;
  words.resize(r.bytes / 4);
  glGetNamedBufferSubData(r.buf, 0, (GLsizeiptr)r.bytes, words.data());
  return true;
#else
  (void)slot; (void)words;
  return false;
#endif
}

void RHI::EndRenderTarget() {
  if (currentTarget_ && currentTarget_ < targets_.size()) {
    const TargetGL& t = targets_[currentTarget_];
    if (t.samples > 1) glBlitNamedFramebuffer(t.msFbo, t.fbo, 0, 0, t.w, t.h, 0, 0, t.w, t.h, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  }
  currentTarget_ = 0;
  glBindFramebuffer(GL_FRAMEBUFFER, mainFbo_);
  glViewport(0, 0, frameW_, frameH_);
}

void RHI::ReadRenderTarget(RenderTargetHandle rt, int32_t& w, int32_t& h, std::vector<uint8_t>& rgba) {
  w = h = 0;
  rgba.clear();
  if (!rt.Valid() || rt.id >= targets_.size() || !targets_[rt.id].color) return;
  const TargetGL& t = targets_[rt.id];
  w = t.w;
  h = t.h;
  rgba.resize((size_t)w * h * 4);
  glPixelStorei(GL_PACK_ALIGNMENT, 1);
#ifdef BDG_GLES
  glBindFramebuffer(GL_READ_FRAMEBUFFER, t.fbo);
  glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
  glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
#else
  glGetTextureImage(t.color, 0, GL_RGBA, GL_UNSIGNED_BYTE, (GLsizei)rgba.size(), rgba.data());
#endif
}

// ---- Pipelines: program + vertex layout (VAO) + blend / depth / cull state ----
PipelineHandle RHI::CreatePipeline(const PipelineDesc& d) {
#ifdef BDG_GLES
  EsShader evs = TranslateGlslToEs(d.vertexSource, 0, kEsOff), efs = TranslateGlslToEs(d.fragmentSource, 0, kEsOff);
  if (!evs.ok || !efs.ok) {
    if (std::string_view(d.debugName).starts_with("particles (gpu")) // no compute shaders in WebGL2: such an effect is simulated on the CPU (same look), nothing is wrong
      LogInfo("pipeline '{}': not built here (no compute shaders in WebGL2): the effect runs on the CPU", d.debugName);
    else
      LogError("pipeline '{}': GLSL ES translation failed: {}", d.debugName, evs.ok ? efs.error : evs.error);
    return {};
  }
  GLuint vs = CompileStage(GL_VERTEX_SHADER, evs.source.c_str(), d.debugName);
  GLuint fs = CompileStage(GL_FRAGMENT_SHADER, efs.source.c_str(), d.debugName);
#else
  if (const char* dump = std::getenv("BDG_DUMP_ES")) { // tooling: what the GLES backend would compile for this pipeline (web export work)
    for (int stage = 0; stage < 2; ++stage) {
      const char* src = stage ? d.fragmentSource : d.vertexSource;
      const EsShader e = TranslateGlslToEs(src, 0, kEsOff);
      const std::string base = std::string(dump) + "/" + d.debugName + (stage ? ".fs" : ".vs");
      if (FILE* f = std::fopen((base + (e.ok ? ".es.glsl" : ".err.txt")).c_str(), "wb")) {
        std::fputs((e.ok ? e.source : e.error).c_str(), f);
        std::fclose(f);
      }
    }
  }
  GLuint vs = CompileStage(GL_VERTEX_SHADER, d.vertexSource, d.debugName);
  GLuint fs = CompileStage(GL_FRAGMENT_SHADER, d.fragmentSource, d.debugName);
#endif
  if (!vs || !fs) { glDeleteShader(vs); glDeleteShader(fs); return {}; }
  GLuint prog = glCreateProgram();
  glAttachShader(prog, vs);
  glAttachShader(prog, fs);
  glLinkProgram(prog);
  glDeleteShader(vs);
  glDeleteShader(fs);
  GLint ok = 0;
  glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[2048];
    glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
    LogError("pipeline '{}' link failed: {}", d.debugName, log);
    glDeleteProgram(prog);
    return {};
  }
  glObjectLabel(GL_PROGRAM, prog, -1, d.debugName);
#ifdef BDG_GLES
  boundPipe_ = 0;
  glUseProgram(prog); // layout(binding = N) is not in ES 3.0: the translator reports them, set here
  for (const EsShader* e : {&evs, &efs}) {
    for (const auto& [name, unit] : e->samplers)
      if (GLint loc = glGetUniformLocation(prog, name.c_str()); loc >= 0) glUniform1i(loc, unit);
    for (const auto& [name, binding] : e->blocks)
      if (GLuint idx = glGetUniformBlockIndex(prog, name.c_str()); idx != GL_INVALID_INDEX) glUniformBlockBinding(prog, idx, (GLuint)binding);
  }
  // data textures of the storage buffers get the units the explicit sampler bindings leave free
  std::vector<std::pair<int, int>> storageUnits;
  {
    bool used[32] = {};
    for (const EsShader* e : {&evs, &efs})
      for (const auto& sp : e->samplers) if (sp.second >= 0 && sp.second < 32) used[sp.second] = true;
    GLint maxUnits = 16;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &maxUnits);
    int next = std::min<int>(maxUnits, 32) - 1; // from the top: explicit bindings are low, and other programs expect their textures to stay bound
    for (const EsShader* e : {&evs, &efs})
      for (const EsStorage& st : e->storage) {
        bool have = false;
        for (const auto& su : storageUnits) have |= su.first == st.slot;
        if (have) continue;
        while (next >= 0 && used[next]) --next;
        if (next < 0) { LogError("pipeline '{}': needs more than {} texture units (storage slot {})", d.debugName, maxUnits, st.slot); continue; }
        used[next] = true;
        storageUnits.push_back({st.slot, next});
        if (GLint loc = glGetUniformLocation(prog, st.sampler.c_str()); loc >= 0) glUniform1i(loc, next);
        --next;
      }
  }
  glUseProgram(0);
#endif

  GLuint vao = 0;
  glCreateVertexArrays(1, &vao);
  for (uint32_t i = 0; i < d.attrCount; ++i) {
    const VertexAttr& a = d.attrs[i];
    glEnableVertexArrayAttrib(vao, a.location);
    glVertexArrayAttribFormat(vao, a.location, (GLint)a.components, GL_FLOAT, GL_FALSE, a.offset);
    glVertexArrayAttribBinding(vao, a.location, a.binding);
  }
  if (d.instanceStride) glVertexArrayBindingDivisor(vao, 1, 1); // binding 1 advances once per instance
  pipelines_.push_back({prog, vao, d.stride, d.alphaBlend, d.additive, d.wireframe, d.depthTest, d.depthWrite, d.cull, d.depthBiasConstant,
                        d.depthBiasSlope, d.instanceStride});
#ifdef BDG_GLES
  pipelines_.back().storage = std::move(storageUnits);
#endif
  return {(uint32_t)pipelines_.size() - 1};
}

#ifdef BDG_GLES
PipelineHandle RHI::CreateComputePipeline(const char*, const char*) { return {}; } // no compute in ES 3.0: callers use their CPU path
void RHI::Dispatch(PipelineHandle, uint32_t, uint32_t, uint32_t) {}
void RHI::ComputeBarrier() {}
#else
PipelineHandle RHI::CreateComputePipeline(const char* source, const char* debugName) {
  GLuint cs = CompileStage(GL_COMPUTE_SHADER, source, debugName);
  if (!cs) return {};
  GLuint prog = glCreateProgram();
  glAttachShader(prog, cs);
  glLinkProgram(prog);
  glDeleteShader(cs);
  GLint ok = 0;
  glGetProgramiv(prog, GL_LINK_STATUS, &ok);
  if (!ok) {
    char log[2048];
    glGetProgramInfoLog(prog, sizeof(log), nullptr, log);
    LogError("compute pipeline '{}' link failed: {}", debugName, log);
    glDeleteProgram(prog);
    return {};
  }
  glObjectLabel(GL_PROGRAM, prog, -1, debugName);
  PipelineGL g;
  g.program = prog;
  pipelines_.push_back(g);
  return {(uint32_t)pipelines_.size() - 1};
}

void RHI::Dispatch(PipelineHandle p, uint32_t x, uint32_t y, uint32_t z) {
  if (!p.Valid() || p.id >= pipelines_.size() || !pipelines_[p.id].program || !x || !y || !z) return;
  boundPipe_ = 0;
  glUseProgram(pipelines_[p.id].program);
  glDispatchCompute(x, y, z);
}

void RHI::ComputeBarrier() { glMemoryBarrier(GL_VERTEX_ATTRIB_ARRAY_BARRIER_BIT | GL_SHADER_STORAGE_BARRIER_BIT | GL_ELEMENT_ARRAY_BARRIER_BIT | GL_BUFFER_UPDATE_BARRIER_BIT | GL_COMMAND_BARRIER_BIT); }
#endif

void RHI::DestroyPipeline(PipelineHandle p) {
  if (!p.Valid() || p.id >= pipelines_.size()) return;
  boundPipe_ = 0;
  PipelineGL& g = pipelines_[p.id];
  if (g.program) glDeleteProgram(g.program);
  if (g.vao) glDeleteVertexArrays(1, &g.vao);
  g = {};
}

const RHI::PipelineGL* RHI::Bind(PipelineHandle p, BufferHandle vertices) {
  if (!p.Valid() || p.id >= pipelines_.size() || !pipelines_[p.id].program) return nullptr;
  const PipelineGL& g = pipelines_[p.id];
#ifdef BDG_GLES
  glUseProgram(g.program);
  for (const auto& [slot, unit] : g.storage) SyncStorage(slot < 16 ? storageBound_[slot] : 0, (uint32_t)unit);
#endif
  glVertexArrayVertexBuffer(g.vao, 0, vertices.id, 0, (GLsizei)g.stride);
  if (boundPipe_ == p.id) return &g; // the same pipeline as the last draw: program, vertex array and fixed state are already set (a run of objects with alike pipelines)
  boundPipe_ = p.id;
#ifndef BDG_GLES
  glUseProgram(g.program);
#endif
  glBindVertexArray(g.vao);
  if (g.additive) { glEnable(GL_BLEND); glBlendFunc(GL_ONE, GL_ONE); }
  else if (g.alphaBlend) { glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA); }
  else glDisable(GL_BLEND);
  if (g.depthTest) { glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL); glDepthMask(g.depthWrite ? GL_TRUE : GL_FALSE); }
  else { glDisable(GL_DEPTH_TEST); glDepthMask(GL_FALSE); }
  glPolygonMode(GL_FRONT_AND_BACK, g.wireframe ? GL_LINE : GL_FILL);
  if (g.biasC != 0 || g.biasS != 0) {
    glEnable(g.wireframe ? GL_POLYGON_OFFSET_LINE : GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(g.biasS, g.biasC);
  } else {
    glDisable(GL_POLYGON_OFFSET_FILL);
    glDisable(GL_POLYGON_OFFSET_LINE);
  }
  if (g.cull == CullMode::Back) { glEnable(GL_CULL_FACE); glCullFace(GL_BACK); glFrontFace(GL_CCW); }
  else glDisable(GL_CULL_FACE);
  return &g;
}

void RHI::Draw(PipelineHandle p, BufferHandle vertices, uint32_t count, uint32_t first) {
  if (!Bind(p, vertices)) return;
  glDrawArrays(GL_TRIANGLES, (GLint)first, (GLsizei)count);
  ++drawCalls_;
}

void RHI::DrawIndexed(PipelineHandle p, BufferHandle vertices, BufferHandle indices, uint32_t count) {
  const PipelineGL* g = Bind(p, vertices);
  if (!g) return;
  glVertexArrayElementBuffer(g->vao, indices.id);
  glDrawElements(GL_TRIANGLES, (GLsizei)count, GL_UNSIGNED_INT, nullptr);
  ++drawCalls_;
}

#ifdef BDG_GLES
uint32_t RHI::CreateQuery() { return 0; } // no GPU timestamps in WebGL2
void RHI::DestroyQuery(uint32_t) {}
void RHI::Timestamp(uint32_t) {}
bool RHI::QueryNs(uint32_t, uint64_t&) { return false; }
#else
uint32_t RHI::CreateQuery() {
  GLuint q = 0;
  glCreateQueries(GL_TIMESTAMP, 1, &q);
  return q;
}

void RHI::DestroyQuery(uint32_t q) {
  if (q) glDeleteQueries(1, &q);
}

void RHI::Timestamp(uint32_t q) { glQueryCounter(q, GL_TIMESTAMP); }

bool RHI::QueryNs(uint32_t q, uint64_t& ns) {
  GLint ready = 0;
  glGetQueryObjectiv(q, GL_QUERY_RESULT_AVAILABLE, &ready);
  if (!ready) return false;
  GLuint64 v = 0;
  glGetQueryObjectui64v(q, GL_QUERY_RESULT, &v);
  ns = v;
  return true;
}
#endif

void RHI::DrawIndexedInstanced(PipelineHandle p, BufferHandle vertices, BufferHandle indices, uint32_t count, uint32_t instances,
                               uint32_t firstInstance, BufferHandle instanceData) {
  const PipelineGL* g = Bind(p, vertices);
  if (!g || instances == 0) return;
#ifdef BDG_GLES
  // No base instance in ES 3.0: the instance stream starts firstInstance elements into the buffer instead.
  if (g->instanceStride && instanceData.Valid())
    glVertexArrayVertexBufferOffset(g->vao, 1, instanceData.id, (GLintptr)firstInstance * (GLintptr)g->instanceStride, (GLsizei)g->instanceStride);
  glVertexArrayElementBuffer(g->vao, indices.id);
  glDrawElementsInstanced(GL_TRIANGLES, (GLsizei)count, GL_UNSIGNED_INT, nullptr, (GLsizei)instances);
#else
  if (g->instanceStride && instanceData.Valid()) glVertexArrayVertexBuffer(g->vao, 1, instanceData.id, 0, (GLsizei)g->instanceStride);
  glVertexArrayElementBuffer(g->vao, indices.id);
  glDrawElementsInstancedBaseInstance(GL_TRIANGLES, (GLsizei)count, GL_UNSIGNED_INT, nullptr, (GLsizei)instances, firstInstance);
#endif
  ++drawCalls_;
}

void RHI::DrawIndexedIndirect(PipelineHandle p, BufferHandle vertices, BufferHandle indices, BufferHandle instanceData, BufferHandle commands, uint32_t index) {
#ifndef BDG_GLES
  const PipelineGL* g = Bind(p, vertices);
  if (!g || !commands.Valid()) return;
  if (g->instanceStride && instanceData.Valid()) glVertexArrayVertexBuffer(g->vao, 1, instanceData.id, 0, (GLsizei)g->instanceStride);
  glVertexArrayElementBuffer(g->vao, indices.id);
  glBindBuffer(GL_DRAW_INDIRECT_BUFFER, commands.id);
  glDrawElementsIndirect(GL_TRIANGLES, GL_UNSIGNED_INT, (const void*)((size_t)index * 20));
  ++drawCalls_;
#else
  (void)p; (void)vertices; (void)indices; (void)instanceData; (void)commands; (void)index;
#endif
}

bool RHI::VideoMemoryKB(int64_t& total, int64_t& available) const {
  if (!nvxMemory_) return false;
  GLint t = 0, a = 0;
  glGetIntegerv(0x9047, &t); // GPU_MEMORY_INFO_DEDICATED_VIDMEM_NVX
  glGetIntegerv(0x9049, &a); // GPU_MEMORY_INFO_CURRENT_AVAILABLE_VIDMEM_NVX
  total = t;
  available = a;
  return t > 0;
}

Color RHI::ReadPixel(int32_t x, int32_t y) {
  float px[4] = {};
  glReadBuffer(GL_BACK);
#ifdef BDG_GLES
  uint8_t b[4] = {};
  glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, b);
  for (int i = 0; i < 4; ++i) px[i] = b[i] / 255.f;
#else
  glReadPixels(x, y, 1, 1, GL_RGBA, GL_FLOAT, px);
#endif
  return {px[0], px[1], px[2], px[3]};
}

void RHI::DebugTriggerError() { glEnable(0xFFFF); } // invalid enum on purpose
}

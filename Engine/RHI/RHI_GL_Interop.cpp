// Sharing textures and semaphores with another graphics API (GFX-9): GL_EXT_memory_object(_win32) and
// GL_EXT_semaphore(_win32). The entry points are loaded here: the GL loader was generated without extensions.
#include "RHI/RHI.h"
#if defined(_WIN32) && !defined(BDG_GLES)
#include "Platform/Window.h"
#include <glad/gl.h>
#include <cstring>
#include <vector>
#endif

namespace bdg {
#if defined(_WIN32) && !defined(BDG_GLES)
namespace {
constexpr GLenum kDeviceUUID = 0x9597, kNumDeviceUUIDs = 0x9596, kDedicated = 0x9581, kHandleOpaqueWin32 = 0x9587, kLayoutGeneral = 0x958D;
struct Interop {
  void(GLAD_API_PTR* createMemory)(GLsizei, GLuint*) = nullptr;
  void(GLAD_API_PTR* deleteMemory)(GLsizei, const GLuint*) = nullptr;
  void(GLAD_API_PTR* memoryParameter)(GLuint, GLenum, const GLint*) = nullptr;
  void(GLAD_API_PTR* importMemory)(GLuint, GLuint64, GLenum, void*) = nullptr;
  void(GLAD_API_PTR* bufferStorage)(GLuint, GLsizeiptr, GLuint, GLuint64) = nullptr;
  void(GLAD_API_PTR* textureStorage)(GLuint, GLsizei, GLenum, GLsizei, GLsizei, GLuint, GLuint64) = nullptr;
  void(GLAD_API_PTR* genSemaphores)(GLsizei, GLuint*) = nullptr;
  void(GLAD_API_PTR* deleteSemaphores)(GLsizei, const GLuint*) = nullptr;
  void(GLAD_API_PTR* importSemaphore)(GLuint, GLenum, void*) = nullptr;
  void(GLAD_API_PTR* signal)(GLuint, GLuint, const GLuint*, GLuint, const GLuint*, const GLenum*) = nullptr;
  void(GLAD_API_PTR* wait)(GLuint, GLuint, const GLuint*, GLuint, const GLuint*, const GLenum*) = nullptr;
  void(GLAD_API_PTR* bytesIndexed)(GLenum, GLuint, GLubyte*) = nullptr;
  bool ok = false;
};
const Interop& Gl() {
  static const Interop gl = [] {
    Interop i;
    int found = 0;
    GLint n = 0;
    glGetIntegerv(GL_NUM_EXTENSIONS, &n);
    for (GLint k = 0; k < n; ++k)
      if (const char* x = (const char*)glGetStringi(GL_EXTENSIONS, (GLuint)k))
        found += !std::strcmp(x, "GL_EXT_memory_object") || !std::strcmp(x, "GL_EXT_memory_object_win32") ||
                 !std::strcmp(x, "GL_EXT_semaphore") || !std::strcmp(x, "GL_EXT_semaphore_win32");
    bool all = found == 4;
    auto load = [&](auto& fn, const char* name) {
      fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(Window::GetGLProcAddress(name));
      all = all && fn;
    };
    load(i.createMemory, "glCreateMemoryObjectsEXT");
    load(i.deleteMemory, "glDeleteMemoryObjectsEXT");
    load(i.memoryParameter, "glMemoryObjectParameterivEXT");
    load(i.importMemory, "glImportMemoryWin32HandleEXT");
    load(i.textureStorage, "glTextureStorageMem2DEXT");
    load(i.bufferStorage, "glNamedBufferStorageMemEXT");
    load(i.genSemaphores, "glGenSemaphoresEXT");
    load(i.deleteSemaphores, "glDeleteSemaphoresEXT");
    load(i.importSemaphore, "glImportSemaphoreWin32HandleEXT");
    load(i.signal, "glSignalSemaphoreEXT");
    load(i.wait, "glWaitSemaphoreEXT");
    load(i.bytesIndexed, "glGetUnsignedBytei_vEXT");
    i.ok = all;
    return i;
  }();
  return gl;
}
} // namespace

bool RHI::ExternalSharing() const { return Gl().ok; }

bool RHI::DeviceUUID(uint8_t uuid[16]) const {
  if (!Gl().ok) return false;
  GLint n = 0;
  glGetIntegerv(kNumDeviceUUIDs, &n);
  if (n < 1) return false;
  Gl().bytesIndexed(kDeviceUUID, 0, uuid);
  return true;
}

TextureHandle RHI::ImportTexture(void* handle, uint64_t memorySize, int32_t w, int32_t h, TextureFormat format) {
  const GLenum internal = format == TextureFormat::RGBA16F ? GL_RGBA16F : format == TextureFormat::RGBA8 ? GL_RGBA8 : GL_NONE;
  if (!Gl().ok || !handle || internal == GL_NONE) return {};
  while (glGetError() != GL_NO_ERROR) {}
  GLuint memory = 0, tex = 0;
  Gl().createMemory(1, &memory);
  const GLint dedicated = GL_TRUE;
  Gl().memoryParameter(memory, kDedicated, &dedicated);
  Gl().importMemory(memory, memorySize, kHandleOpaqueWin32, handle);
  glCreateTextures(GL_TEXTURE_2D, 1, &tex);
  Gl().textureStorage(tex, 1, internal, w, h, memory, 0);
  glTextureParameteri(tex, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
  glTextureParameteri(tex, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
  glTextureParameteri(tex, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
  glTextureParameteri(tex, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
  if (glGetError() != GL_NO_ERROR) {
    glDeleteTextures(1, &tex);
    Gl().deleteMemory(1, &memory);
    return {};
  }
  imported_[tex] = memory;
  const uint64_t bytes = (uint64_t)w * h * (format == TextureFormat::RGBA16F ? 8 : 4);
  textureBytes_[tex] = bytes;
  mem_.textures += bytes;
  return {tex};
}

void RHI::ReleaseImported(uint32_t texture) {
  if (auto it = imported_.find(texture); it != imported_.end()) {
    Gl().deleteMemory(1, &it->second);
    imported_.erase(it);
  }
}

SemaphoreHandle RHI::ImportSemaphore(void* handle) {
  if (!Gl().ok || !handle) return {};
  while (glGetError() != GL_NO_ERROR) {}
  GLuint s = 0;
  Gl().genSemaphores(1, &s);
  Gl().importSemaphore(s, kHandleOpaqueWin32, handle);
  if (glGetError() != GL_NO_ERROR) {
    Gl().deleteSemaphores(1, &s);
    return {};
  }
  return {s};
}

void RHI::DestroySemaphore(SemaphoreHandle s) {
  if (s.Valid() && Gl().ok) Gl().deleteSemaphores(1, &s.id);
}

BufferHandle RHI::ImportBuffer(void* handle, uint64_t size) {
  if (!Gl().ok || !handle || !size) return {};
  while (glGetError() != GL_NO_ERROR) {}
  GLuint memory = 0, buffer = 0;
  Gl().createMemory(1, &memory);
  const GLint dedicated = GL_TRUE;
  Gl().memoryParameter(memory, kDedicated, &dedicated);
  Gl().importMemory(memory, size, kHandleOpaqueWin32, handle);
  glCreateBuffers(1, &buffer);
  Gl().bufferStorage(buffer, (GLsizeiptr)size, memory, 0);
  if (glGetError() != GL_NO_ERROR) {
    glDeleteBuffers(1, &buffer);
    Gl().deleteMemory(1, &memory);
    return {};
  }
  importedBuffers_[buffer] = memory;
  return {buffer};
}

void RHI::ReleaseImportedBuffer(uint32_t id) {
  if (auto it = importedBuffers_.find(id); it != importedBuffers_.end()) {
    Gl().deleteMemory(1, &it->second);
    importedBuffers_.erase(it);
  }
}

void RHI::SignalSemaphore(SemaphoreHandle s, const TextureHandle* textures, uint32_t count, const BufferHandle* buffers, uint32_t bufferCount) {
  if (!s.Valid() || !Gl().ok || count > 16) return;
  std::vector<GLuint> held(bufferCount);
  for (uint32_t i = 0; i < bufferCount; ++i) held[i] = buffers[i].id;
  GLuint ids[16];
  GLenum layouts[16];
  for (uint32_t i = 0; i < count; ++i) ids[i] = textures[i].id, layouts[i] = kLayoutGeneral;
  Gl().signal(s.id, bufferCount, held.data(), count, ids, layouts);
  glFlush(); // the other API waits for it: it must reach the GPU
}

void RHI::Flush() { glFlush(); }
void RHI::CopyTexture(TextureHandle from, TextureHandle to, int32_t w, int32_t h) {
  if (from.Valid() && to.Valid()) glCopyImageSubData(from.id, GL_TEXTURE_2D, 0, 0, 0, 0, to.id, GL_TEXTURE_2D, 0, 0, 0, 0, w, h, 1);
}
void RHI::WaitSemaphore(SemaphoreHandle s, const TextureHandle* textures, uint32_t count) {
  if (!s.Valid() || !Gl().ok || count > 16) return;
  GLuint ids[16];
  GLenum layouts[16];
  for (uint32_t i = 0; i < count; ++i) ids[i] = textures[i].id, layouts[i] = kLayoutGeneral;
  Gl().wait(s.id, 0, nullptr, count, ids, layouts);
}

bool RHI::ReadTexture(TextureHandle t, int32_t w, int32_t h, std::vector<float>& rgba, int32_t level) {
  if (!t.Valid() || w < 1 || h < 1) return false;
  while (glGetError() != GL_NO_ERROR) {}
  rgba.assign((size_t)w * h * 4, 0.f);
  glPixelStorei(GL_PACK_ALIGNMENT, 4);
  glGetTextureImage(t.id, level, GL_RGBA, GL_FLOAT, (GLsizei)(rgba.size() * sizeof(float)), rgba.data());
  return glGetError() == GL_NO_ERROR;
}

bool RHI::TextureSize(TextureHandle t, int32_t& w, int32_t& h, int32_t level) const {
  w = h = 0;
  if (!t.Valid()) return false;
  while (glGetError() != GL_NO_ERROR) {}
  glGetTextureLevelParameteriv(t.id, level, GL_TEXTURE_WIDTH, &w);
  glGetTextureLevelParameteriv(t.id, level, GL_TEXTURE_HEIGHT, &h);
  while (glGetError() != GL_NO_ERROR) {}
  return w > 0 && h > 0;
}
#else
bool RHI::ExternalSharing() const { return false; }
bool RHI::DeviceUUID(uint8_t[16]) const { return false; }
TextureHandle RHI::ImportTexture(void*, uint64_t, int32_t, int32_t, TextureFormat) { return {}; }
void RHI::ReleaseImported(uint32_t) {}
SemaphoreHandle RHI::ImportSemaphore(void*) { return {}; }
void RHI::DestroySemaphore(SemaphoreHandle) {}
void RHI::SignalSemaphore(SemaphoreHandle, const TextureHandle*, uint32_t, const BufferHandle*, uint32_t) {}
BufferHandle RHI::ImportBuffer(void*, uint64_t) { return {}; }
void RHI::ReleaseImportedBuffer(uint32_t) {}
void RHI::WaitSemaphore(SemaphoreHandle, const TextureHandle*, uint32_t) {}
void RHI::Flush() {}
void RHI::CopyTexture(TextureHandle, TextureHandle, int32_t, int32_t) {}
bool RHI::ReadTexture(TextureHandle, int32_t, int32_t, std::vector<float>&, int32_t) { return false; }
bool RHI::TextureSize(TextureHandle, int32_t&, int32_t&, int32_t) const { return false; }
#endif
} // namespace bdg

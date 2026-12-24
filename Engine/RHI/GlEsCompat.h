#pragma once
// OpenGL ES 3.0 / WebGL2 for RHI_GL.cpp (BDG_GLES): the RHI is written against GL 4.5 direct state access; this header gives ES the same
// function names by binding, editing and restoring what was bound (the state the RHI relies on is tracked here: the draw framebuffer,
// the vertex array, the active texture unit). Things ES 3.0 does not have are no-ops or constants that make the calling code a no-op;
// RHI_GL.cpp has #ifdef BDG_GLES at the few places where the behaviour must differ (shaders, instancing, storage buffers).
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <cstring>
#include <unordered_map>
#include <vector>

#ifndef GL_COMPRESSED_RGBA_BPTC_UNORM
#define GL_COMPRESSED_RGBA_BPTC_UNORM 0x8E8C
#define GL_COMPRESSED_SRGB_ALPHA_BPTC_UNORM 0x8E8D
#define GL_COMPRESSED_RED_RGTC1 0x8DBB
#define GL_COMPRESSED_RG_RGTC2 0x8DBD
#endif
#define GL_CLAMP_TO_BORDER GL_CLAMP_TO_EDGE
#define GL_TEXTURE_BORDER_COLOR 0
#define GL_POLYGON_OFFSET_LINE GL_POLYGON_OFFSET_FILL
#define GL_TEXTURE_CUBE_MAP_ARRAY 0x9009
#define GL_TEXTURE_CUBE_MAP_SEAMLESS 0xFFF0
#define GL_BACK_LEFT GL_BACK
#define GL_DEPTH_STENCIL_ATTACHMENT_ES GL_DEPTH_STENCIL_ATTACHMENT
#define GL_TEXTURE_IMMUTABLE_LEVELS_ES GL_TEXTURE_IMMUTABLE_LEVELS
#define GL_PROGRAM 0x82E2
#define GL_COMPUTE_SHADER 0x91B9
#define GL_SHADER_STORAGE_BUFFER 0x90D2
#define GL_TIMESTAMP 0x8E28
#define GL_QUERY_RESULT_AVAILABLE_ES GL_QUERY_RESULT_AVAILABLE

namespace bdgesc {
struct Tex { GLenum target = GL_TEXTURE_2D; };
struct Vao {
  struct Attr { GLuint loc = 0; GLint comps = 4; GLuint offset = 0; GLuint binding = 0; bool on = false; };
  struct Bind { GLuint buffer = 0; GLintptr offset = 0; GLsizei stride = 0; GLuint divisor = 0; };
  std::vector<Attr> attrs;
  Bind binds[4];
};
inline std::unordered_map<GLuint, Tex>& Texs() { static std::unordered_map<GLuint, Tex> m; return m; }
inline std::unordered_map<GLuint, Vao>& Vaos() { static std::unordered_map<GLuint, Vao> m; return m; }
inline GLuint gDrawFbo = 0, gVao = 0;
inline GLuint gScratchUnit = 15; // set by the RHI at Init (the last texture unit)
struct Bound { GLenum target = 0; GLuint id = 0; };
inline Bound gBound[32]; // what the RHI bound to each unit (BindTextureUnit): the edit unit is given back as it was
inline GLenum TargetOf(GLuint t) { auto it = Texs().find(t); return it == Texs().end() ? GL_TEXTURE_2D : it->second.target; }
// binds `t` on the scratch unit for an edit, restores the unit afterwards
struct TexEdit {
  GLenum target;
  explicit TexEdit(GLuint t) : target(TargetOf(t)) { glActiveTexture(GL_TEXTURE0 + gScratchUnit); glBindTexture(target, t); }
  ~TexEdit() {
    const Bound& b = gBound[gScratchUnit];
    if (b.target != target) glBindTexture(target, 0);
    if (b.id) glBindTexture(b.target, b.id);
    else glBindTexture(target, 0);
    glActiveTexture(GL_TEXTURE0);
  }
};
struct FboEdit { // the draw framebuffer, temporarily
  GLuint prev;
  explicit FboEdit(GLuint f) : prev(gDrawFbo) { glBindFramebuffer(GL_DRAW_FRAMEBUFFER, f); }
  ~FboEdit() { glBindFramebuffer(GL_DRAW_FRAMEBUFFER, prev); }
};
inline void ApplyBinding(GLuint vao, GLuint binding) {
  Vao& v = Vaos()[vao];
  const Vao::Bind& b = v.binds[binding];
  glBindBuffer(GL_ARRAY_BUFFER, b.buffer);
  for (const Vao::Attr& a : v.attrs)
    if (a.on && a.binding == binding) {
      glEnableVertexAttribArray(a.loc);
      glVertexAttribPointer(a.loc, a.comps, GL_FLOAT, GL_FALSE, b.stride, (const void*)(b.offset + a.offset));
      glVertexAttribDivisor(a.loc, b.divisor);
    }
}
} // namespace bdgesc

// ---- tracked binds ----
inline void bdgBindFramebuffer(GLenum target, GLuint f) {
  if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER) bdgesc::gDrawFbo = f;
  glBindFramebuffer(target, f);
}
#define glBindFramebuffer(t, f) bdgBindFramebuffer(t, f)
inline void bdgBindVertexArray(GLuint v) { bdgesc::gVao = v; glBindVertexArray(v); }
#define glBindVertexArray(v) bdgBindVertexArray(v)

// ---- creation ----
inline void glCreateBuffers(GLsizei n, GLuint* out) { glGenBuffers(n, out); }
inline void glCreateTextures(GLenum target, GLsizei n, GLuint* out) {
  glGenTextures(n, out);
  for (GLsizei i = 0; i < n; ++i) bdgesc::Texs()[out[i]].target = target;
}
inline void glCreateFramebuffers(GLsizei n, GLuint* out) { glGenFramebuffers(n, out); }
inline void glCreateRenderbuffers(GLsizei n, GLuint* out) { glGenRenderbuffers(n, out); }
inline void glCreateVertexArrays(GLsizei n, GLuint* out) { glGenVertexArrays(n, out); for (GLsizei i = 0; i < n; ++i) bdgesc::Vaos()[out[i]]; }
// WebGL2 fixes a buffer's kind at its first bind (an index buffer may never be bound to another target): the RHI records it at creation.
namespace bdgesc { inline std::unordered_map<GLuint, GLenum>& BufTargets() { static std::unordered_map<GLuint, GLenum> m; return m; } }
struct bdgBufEdit { // binds `b` on its own target for an edit; index buffers on the default VAO so no real VAO loses its index buffer
  GLenum target; GLuint prevVao;
  explicit bdgBufEdit(GLuint b) : prevVao(bdgesc::gVao) {
    auto it = bdgesc::BufTargets().find(b);
    target = it == bdgesc::BufTargets().end() ? GL_COPY_WRITE_BUFFER : it->second;
    if (target == GL_ELEMENT_ARRAY_BUFFER) bdgBindVertexArray(0);
    glBindBuffer(target, b);
  }
  ~bdgBufEdit() { if (target == GL_ELEMENT_ARRAY_BUFFER) { glBindBuffer(target, 0); bdgBindVertexArray(prevVao); } }
};
inline void glNamedBufferStorage(GLuint b, GLsizeiptr size, const void* data, GLbitfield flags) {
  bdgBufEdit e(b);
  glBufferData(e.target, size, data, (flags & 0x100 /* DYNAMIC_STORAGE */) ? GL_DYNAMIC_DRAW : GL_STATIC_DRAW);
}
inline void glNamedBufferSubData(GLuint b, GLintptr off, GLsizeiptr size, const void* data) {
  bdgBufEdit e(b);
  glBufferSubData(e.target, off, size, data);
}
inline void glCopyNamedBufferSubData(GLuint from, GLuint to, GLintptr readOff, GLintptr writeOff, GLsizeiptr size) {
  glBindBuffer(GL_COPY_READ_BUFFER, from);
  glBindBuffer(GL_COPY_WRITE_BUFFER, to);
  glCopyBufferSubData(GL_COPY_READ_BUFFER, GL_COPY_WRITE_BUFFER, readOff, writeOff, size);
}
#define GL_DYNAMIC_STORAGE_BIT 0x100

// ---- textures ----
inline void glTextureParameteri(GLuint t, GLenum p, GLint v) { if (!p) return; bdgesc::TexEdit e(t); glTexParameteri(e.target, p, v); }
inline void glTextureParameterf(GLuint t, GLenum p, GLfloat v) { bdgesc::TexEdit e(t); glTexParameterf(e.target, p, v); }
inline void glTextureParameterfv(GLuint, GLenum, const GLfloat*) {} // no border colour in ES 3.0
inline void glTextureStorage2D(GLuint t, GLsizei levels, GLenum internal, GLsizei w, GLsizei h) { bdgesc::TexEdit e(t); glTexStorage2D(e.target, levels, internal, w, h); }
inline void glTextureStorage3D(GLuint t, GLsizei levels, GLenum internal, GLsizei w, GLsizei h, GLsizei d) { bdgesc::TexEdit e(t); glTexStorage3D(e.target, levels, internal, w, h, d); }
inline void glTextureSubImage2D(GLuint t, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void* px) {
  bdgesc::TexEdit e(t);
  glTexSubImage2D(e.target, level, x, y, w, h, format, type, px);
}
inline void glTextureSubImage3D(GLuint t, GLint level, GLint x, GLint y, GLint z, GLsizei w, GLsizei h, GLsizei d, GLenum format, GLenum type, const void* px) {
  bdgesc::TexEdit e(t);
  glTexSubImage3D(e.target, level, x, y, z, w, h, d, format, type, px);
}
inline void glCompressedTextureSubImage2D(GLuint t, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLsizei size, const void* px) {
  bdgesc::TexEdit e(t);
  glCompressedTexSubImage2D(e.target, level, x, y, w, h, format, size, px);
}
inline void glGenerateTextureMipmap(GLuint t) { bdgesc::TexEdit e(t); glGenerateMipmap(e.target); }
inline void glBindTextureUnit(GLuint unit, GLuint t) {
  const GLenum target = bdgesc::TargetOf(t);
  if (unit < 32) bdgesc::gBound[unit] = {target, t};
  glActiveTexture(GL_TEXTURE0 + unit);
  glBindTexture(target, t);
  glActiveTexture(GL_TEXTURE0);
}
inline void glGetTextureParameterfv(GLuint t, GLenum p, GLfloat* v) { bdgesc::TexEdit e(t); glGetTexParameterfv(e.target, p, v); }
inline void glGetTextureParameteriv(GLuint t, GLenum p, GLint* v) { bdgesc::TexEdit e(t); glGetTexParameteriv(e.target, p, v); }
inline void glGetTextureLevelParameteriv(GLuint, GLint, GLenum, GLint* v) { *v = 0; } // not in ES: callers treat 0 as "unknown"

// ---- framebuffers ----
inline void glNamedFramebufferTexture(GLuint f, GLenum attach, GLuint t, GLint level) { bdgesc::FboEdit e(f); glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, attach, GL_TEXTURE_2D, t, level); }
inline void glNamedFramebufferTextureLayer(GLuint f, GLenum attach, GLuint t, GLint level, GLint layer) {
  bdgesc::FboEdit e(f);
  if (bdgesc::TargetOf(t) == GL_TEXTURE_CUBE_MAP) glFramebufferTexture2D(GL_DRAW_FRAMEBUFFER, attach, GL_TEXTURE_CUBE_MAP_POSITIVE_X + (GLenum)layer, t, level);
  else glFramebufferTextureLayer(GL_DRAW_FRAMEBUFFER, attach, t, level, layer);
}
inline void glNamedFramebufferRenderbuffer(GLuint f, GLenum attach, GLenum rbt, GLuint rb) { bdgesc::FboEdit e(f); glFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, attach, rbt, rb); }
inline void glNamedFramebufferDrawBuffer(GLuint f, GLenum buf) { bdgesc::FboEdit e(f); glDrawBuffers(1, &buf); }
inline void glNamedFramebufferReadBuffer(GLuint f, GLenum buf) { bdgesc::FboEdit e(f); glBindFramebuffer(GL_READ_FRAMEBUFFER, f); glReadBuffer(buf); }
inline GLenum glCheckNamedFramebufferStatus(GLuint f, GLenum) { bdgesc::FboEdit e(f); return glCheckFramebufferStatus(GL_DRAW_FRAMEBUFFER); }
inline void glNamedRenderbufferStorage(GLuint rb, GLenum fmt, GLsizei w, GLsizei h) { glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorage(GL_RENDERBUFFER, fmt, w, h); }
inline void glNamedRenderbufferStorageMultisample(GLuint rb, GLsizei s, GLenum fmt, GLsizei w, GLsizei h) { glBindRenderbuffer(GL_RENDERBUFFER, rb); glRenderbufferStorageMultisample(GL_RENDERBUFFER, s, fmt, w, h); }
inline void glBlitNamedFramebuffer(GLuint src, GLuint dst, GLint sx0, GLint sy0, GLint sx1, GLint sy1, GLint dx0, GLint dy0, GLint dx1, GLint dy1, GLbitfield mask, GLenum filter) {
  glBindFramebuffer(GL_READ_FRAMEBUFFER, src);
  bdgesc::FboEdit e(dst);
  glBlitFramebuffer(sx0, sy0, sx1, sy1, dx0, dy0, dx1, dy1, mask, filter);
}

// ---- vertex arrays (state kept here, applied to the real VAO as it is given) ----
inline void glEnableVertexArrayAttrib(GLuint v, GLuint loc) {
  auto& a = bdgesc::Vaos()[v].attrs;
  for (auto& x : a) if (x.loc == loc) { x.on = true; return; }
  bdgesc::Vao::Attr n; n.loc = loc; n.on = true; a.push_back(n);
}
inline void glVertexArrayAttribFormat(GLuint v, GLuint loc, GLint comps, GLenum, GLboolean, GLuint offset) {
  for (auto& x : bdgesc::Vaos()[v].attrs) if (x.loc == loc) { x.comps = comps; x.offset = offset; }
}
inline void glVertexArrayAttribBinding(GLuint v, GLuint loc, GLuint binding) { for (auto& x : bdgesc::Vaos()[v].attrs) if (x.loc == loc) x.binding = binding; }
inline void glVertexArrayBindingDivisor(GLuint v, GLuint binding, GLuint div) { bdgesc::Vaos()[v].binds[binding].divisor = div; }
// offset: bytes into the buffer where element 0 of this binding starts (instancing without base instance: firstInstance * stride)
inline void glVertexArrayVertexBufferOffset(GLuint v, GLuint binding, GLuint buffer, GLintptr offset, GLsizei stride) {
  bdgesc::Vao::Bind& b = bdgesc::Vaos()[v].binds[binding];
  b.buffer = buffer; b.offset = offset; b.stride = stride;
  const GLuint prev = bdgesc::gVao;
  glBindVertexArray(v);
  bdgesc::ApplyBinding(v, binding);
  glBindVertexArray(prev);
}
inline void glVertexArrayVertexBuffer(GLuint v, GLuint binding, GLuint buffer, GLintptr offset, GLsizei stride) { glVertexArrayVertexBufferOffset(v, binding, buffer, offset, stride); }
inline void glVertexArrayElementBuffer(GLuint v, GLuint buffer) {
  const GLuint prev = bdgesc::gVao;
  glBindVertexArray(v);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buffer);
  glBindVertexArray(prev);
}

// ---- not in ES 3.0: no-ops (the RHI guards the places that must behave differently) ----
inline void glObjectLabel(GLenum, GLuint, GLsizei, const char*) {}
inline void glPolygonMode(GLenum, GLenum) {}
#define GL_FRONT_AND_BACK 0x0408
#define GL_LINE 0x1B01
#define GL_FILL 0x1B02
inline void glReadBufferES(GLenum b) { glReadBuffer(b); }

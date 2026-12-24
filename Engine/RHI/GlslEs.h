#pragma once
// GLSL 4.50 -> GLSL ES 3.00 (WebGL2) for the GLES RHI backend (3-9b / web export). The engine's shaders keep their one source text;
// this turns it into something an ES 3.0 driver takes:
//  - "#version 450 core" -> "#version 300 es" with default precisions;
//  - layout(binding = N) on samplers and uniform blocks is not in ES 3.0: it is removed and the binding is reported, so the backend sets
//    glUniform1i / glUniformBlockBinding after linking;
//  - a read-only std430 storage block with one unsized array (vec4, mat4, uint, int, float, or a struct of those) becomes a data
//    texture (RGBA32UI, 16 bytes per texel, kStorageTexWidth texels per row) read with texelFetch; uses "name[expr]" become
//    "name_Get(expr)". The backend keeps a texture per bound storage buffer on unit `storageUnitBase + slot`.
//  - compute shaders and writable storage buffers cannot be translated: `ok` is false and `error` says why (the feature switches off).
#include <string>
#include <utility>
#include <vector>

namespace bdg {
constexpr int kStorageTexWidth = 2048; // texels per row of a storage data texture (a power of two: the shader uses & and >>)

struct EsStorage { int slot = 0; std::string name, sampler; };
struct EsShader {
  bool ok = true;
  std::string error;
  std::string source;
  std::vector<std::pair<std::string, int>> samplers; // uniform name -> texture unit (from layout(binding = N))
  std::vector<std::pair<std::string, int>> blocks;   // uniform block name -> binding point
  std::vector<std::string> zeroed;                   // storage blocks switched off by the caller (reads give zeros)
  std::vector<EsStorage> storage;                    // data textures: slot, array name, sampler uniform name (unit = storageUnitBase + slot)
};
EsShader TranslateGlslToEs(const std::string& glsl450, int storageUnitBase);
// zeroStorage: names of storage arrays (e.g. light probe volumes) the web build leaves out: no data texture, every read is zero.
// samplerCubeArray declarations are removed and their reads give vec4(0).
EsShader TranslateGlslToEs(const std::string& glsl450, int storageUnitBase, const std::vector<std::string>& zeroStorage);
} // namespace bdg

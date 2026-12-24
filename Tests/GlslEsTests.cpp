// GLSL 4.50 -> ES 3.00 translation (the web / GLES backend): bindings are reported, storage blocks become data textures.
#include "RHI/GlslEs.h"
#include "bdg_test.h"

using namespace bdg;

TEST_CASE("glsl es: version, samplers and uniform blocks") {
  const EsShader r = TranslateGlslToEs(
      "#version 450 core\nlayout(binding = 3) uniform sampler2D uTex;\nlayout(binding = 5) uniform sampler2DShadow uShadow;\n"
      "layout(std140, binding = 2) uniform Frame { mat4 uVP; };\nout vec4 o;\nvoid main() { o = texture(uTex, vec2(0.0)); }\n", 24);
  CHECK(r.ok);
  CHECK(r.source.rfind("#version 300 es", 0) == 0);
  CHECK(r.source.find("layout(binding") == std::string::npos);
  CHECK(r.source.find("uniform sampler2D uTex;") != std::string::npos);
  CHECK(r.source.find("layout(std140) uniform Frame {") != std::string::npos);
  CHECK(r.samplers.size() == 2 && r.blocks.size() == 1);
  if (r.samplers.size() < 2 || r.blocks.empty()) return;
  CHECK(r.samplers[0].first == "uTex" && r.samplers[0].second == 3 && r.samplers[1].second == 5);
  CHECK(r.blocks[0].first == "Frame" && r.blocks[0].second == 2);
}

TEST_CASE("glsl es: storage blocks become data textures") {
  const EsShader r = TranslateGlslToEs(
      "#version 450 core\nstruct Object3D { mat4 model; vec4 baseColor; vec4 params; };\n"
      "layout(std430, binding = 0) readonly buffer Objects3D { Object3D uObjects[]; };\n"
      "layout(std430, binding = 3) readonly buffer Clusters3D { uint uCl[]; };\n"
      "layout(std430, binding = 7) readonly buffer Vis { vec4 uVis[]; };\n"
      "#define uModel uObjects[int(aObject + 0.5)].model\n"
      "void main() { vec4 c = uObjects[vObject].baseColor; uint w = uCl[c0 * 2 + 1]; float f = uVis[p * 36 + (t >> 1)][(b >> 5) & 3]; }\n", 24);
  CHECK(r.ok);
  CHECK(r.source.find("buffer ") == std::string::npos);
  CHECK(r.source.find("uObjects_Get(vObject).baseColor") != std::string::npos);
  CHECK(r.source.find("#define uModel uObjects_Get(int(aObject + 0.5)).model") != std::string::npos);
  CHECK(r.source.find("uCl_Get(c0 * 2 + 1)") != std::string::npos);
  CHECK(r.source.find("uVis_Get(p * 36 + (t >> 1))[(b >> 5) & 3]") != std::string::npos);
  CHECK(r.source.find("Object3D uObjects_Get(int i) { int b = i * 6;") != std::string::npos); // mat4 (4) + 2 vec4 = 6 texels
  CHECK(r.storage.size() == 3);
}

TEST_CASE("glsl es: what has no ES form says so") {
  CHECK(!TranslateGlslToEs("#version 450 core\nlayout(local_size_x = 64) in;\nvoid main() {}\n", 24).ok);
  CHECK(!TranslateGlslToEs("#version 450 core\nlayout(std430, binding = 1) writeonly buffer D { float dst[]; };\nvoid main() {}\n", 24).ok);
  CHECK(!TranslateGlslToEs("#version 460\nvoid main() {}\n", 24).ok);
}

TEST_CASE("glsl es: cubemap arrays become one cube, switched-off storage reads as zero") {
  const EsShader r = TranslateGlslToEs(
      "#version 450 core\n"
      "layout(binding = 5) uniform samplerCubeArray uEnv;\n"
      "layout(binding = 2) uniform sampler2D uTex;\n"
      "layout(std430, binding = 1) readonly buffer VolSH { vec4 uVolSH[]; };\n"
      "layout(std430, binding = 3) readonly buffer Keep { vec4 uKeep[]; };\n"
      "vec3 Probe(vec3 d, int p, float r) { return textureLod(uEnv, vec4(d, float(p)), r * (1.0 + float(p))).rgb + uVolSH[p].rgb + uKeep[p].rgb; }\n"
      "void main() {}\n",
      0, {"uVolSH"});
  CHECK(r.ok);
  CHECK(r.source.find("samplerCubeArray") == std::string::npos);
  CHECK(r.source.find("uniform samplerCube uEnv;") != std::string::npos);
  CHECK(r.source.find("textureLod(uEnv, d, r * (1.0 + float(p))).rgb + uVolSH_Get(p).rgb + uKeep_Get(p).rgb") != std::string::npos);
  CHECK(r.source.find("vec4 uVolSH_Get(int) { return vec4(0.0); }") != std::string::npos);
  CHECK(r.source.find("uSB1") == std::string::npos);                 // switched off: no data texture
  CHECK(r.source.find("uniform highp usampler2D uSB3;") != std::string::npos);
  CHECK(r.storage.size() == 1 && r.storage[0].slot == 3);
  CHECK(r.samplers.size() == 2); // uEnv (now a plain cube) and uTex
}

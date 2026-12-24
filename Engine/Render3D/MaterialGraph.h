#pragma once
// Material graph (QUEUE 5-2b, Docs/features/materials-and-textures.md §2): the nodes of a .material file compiled to the GLSL
// `Surface EvalSurface()` the scene shader reads (Renderer3D::FragmentSource, the surface hook). Lights, shadows, GI and the rest of
// the shader are untouched. The compile is pure text -> text: the same graph gives the same GLSL (and the same hash, the cache key),
// an error lands on its node and the caller keeps its last good shader.
//
// Lines of the .material file (JSONL, next to the existing "material" / "param" lines):
//   {"id":"t1","node":"TextureSample","in":{"tex":"Albedo","uv":"uv * 2"}}      "uv" is the mesh's UV, a node id, "id.rgb" a swizzle of it,
//   {"id":"c1","node":"Multiply","in":{"a":"t1.rgb","b":"BaseTint"}}              a parameter's name, a number, "#rrggbb" or [r,g,b(,a)]
//   {"out":"BaseColor","from":"c1"}                                               BaseColor Metallic Roughness Normal Emissive Opacity AO
// Parameters are the existing {"param":...} lines (float / color / texture): they read from a per-material block, so an instance
// changes values without a new shader.
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace bdg {
enum class MatType { Float = 1, Vec2 = 2, Vec3 = 3, Vec4 = 4, Texture = 5 };

struct MatNodeSpec {
  std::string name, korean, description, category;
  struct In { std::string pin; MatType type; std::string def; }; // def: the text used when the input is not wired
  std::vector<In> in;
  char out = 'f';        // f 2 3 4: that type; s: the widest of the inputs; t: texture
};
const std::vector<MatNodeSpec>& MaterialNodeLibrary();
const MatNodeSpec* FindMaterialNode(const std::string& name);

struct MatGraphNode {
  std::string id, node;
  std::map<std::string, std::string> in; // pin -> text
};
struct MatGraphParam {
  std::string name, type; // float | color | texture | vector
  std::string value;      // the text as written (a number, "#rrggbb", an asset path)
};
struct MatGraph {
  std::vector<MatGraphNode> nodes;
  std::vector<MatGraphParam> params;
  std::map<std::string, std::string> outs; // output name -> text ("c1", "c1.rgb", "0.5")
  bool Empty() const { return outs.empty(); }
};
// Reads the node lines and the parameters of a .material text; other lines are ignored (MaterialFile.cpp reads those).
bool ParseMatGraph(std::string_view text, MatGraph& out, std::string* error = nullptr);

struct MatCompileError {
  std::string node; // the node id ("" = the graph: an output)
  std::string message;
};
struct MatCompiled {
  bool ok = false;
  std::string surfaceFn;                                  // GLSL for Renderer3D::FragmentSource: samplers, helpers, `Surface EvalSurface()`
  uint64_t hash = 0;                                      // of surfaceFn: the shader cache key
  std::vector<MatCompileError> errors;
  std::vector<std::string> textures;                      // parameter names in sampler order (uMatTex0 at binding 12, ...)
  std::vector<std::string> floats;                        // parameters in uMatP order (each 1 vec4 slot): name
  int instructions = 0, textureSamples = 0;               // what `bdg mat stats` reports
};
MatCompiled CompileMatGraph(const MatGraph& g);
uint64_t HashText(std::string_view text);
} // namespace bdg

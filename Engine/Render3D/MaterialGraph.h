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
//   {"out":"WorldOffset","from":"w1"}  vertex movement (MAT-1): a vec3 in metres added to the world position in every pass that draws
//   {"out":"MaxOffset","from":"0.5"}   the object (scene, depth, shadow); MaxOffset (a number) is the largest length it moves, for bounds
// Parameters are the existing {"param":...} lines (float / color / texture): they read from a per-material block, so an instance
// changes values without a new shader.
#include <map>
#include <set>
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
  // MAT-1: the vertex movement. Empty for a graph without a WorldOffset output (its surface, hash and cost are then unchanged).
  std::string vertexFn;                                   // GLSL for the vertex shader: the helpers and `vec3 EvalWorldOffset(vec3 wpos, vec3 wnrm, vec2 uv)`
  float maxOffset = 0;                                    // metres the vertices move at most (MaxOffset); 0 with a vertexFn = not declared
  std::vector<std::string> warnings;                      // e.g. a WorldOffset without MaxOffset: the object's bounds do not follow the movement
};
MatCompiled CompileMatGraph(const MatGraph& g);
uint64_t HashText(std::string_view text);

// Another host of the same nodes (particle custom modules, 6-VFX P-5): its own output names and built-in values, the
// same checks, errors on their nodes. CompileMatGraph is not affected.
struct MatTarget {
  struct Input { std::string glsl; int width = 1; };
  std::map<std::string, int> outs;      // output name -> width
  std::map<std::string, Input> inputs;  // built-in names usable as an input ("age"); "uv" and "time" only if listed
  std::set<std::string> nodes;          // node kinds allowed
};
// One input of a step (or an output), resolved: an earlier step, a built-in value or a constant; then an optional
// swizzle; `width` components, converted to `as` (the same rules as the GLSL: a scalar repeats, extra ones are cut,
// missing ones are 0, a fourth from three is 1).
struct MatArg {
  int step = -1;
  std::string input;
  float value[4] = {0, 0, 0, 0};
  std::string swizzle;
  int width = 1, as = 1;
};
struct MatStep { // one node, in evaluation order: what a CPU evaluator runs
  std::string id, node;
  int width = 1;
  std::vector<MatArg> args; // in the node library's pin order
};
struct MatBody {
  bool ok = false;
  std::string code;                        // GLSL statements, one per step ("  vec3 n_a = ...;")
  std::map<std::string, std::string> outs; // output name -> GLSL expression of the target's width
  std::map<std::string, MatArg> outArgs;
  std::vector<MatStep> steps;
  std::vector<MatCompileError> errors;
};
MatBody CompileMatBody(const MatGraph& g, const MatTarget& target);
// GLSL of the helper functions the generated code may call (MatHash, MatNoise, MatRotate).
std::string MatMathPrelude();
} // namespace bdg

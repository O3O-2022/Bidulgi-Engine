#pragma once
// Custom particle modules (6-VFX P-5): a small node graph in a "Custom" module of a .vfx line. The nodes, the checks
// and the errors are the material graph's (CompileMatBody); here each allowed node also has a CPU evaluator, so the
// module gives the same result on the CPU path and in the compute shader.
//
//   inputs   age life age01 seed time dt size : float; position velocity : vec3; color : vec4
//   outputs  Position Velocity : vec3; Color : vec4; Size : float (each replaces the particle's value this step)
#include "Render3D/MaterialGraph.h"
#include "VFX/VfxAsset.h"
#include <glm/glm.hpp>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace bdg::vfx {
struct ParticleValues {
  glm::vec3 position{0}, velocity{0};
  glm::vec4 color{1};
  float size = 0, age = 0, life = 1, seed = 0, time = 0, dt = 0;
  const glm::vec4* params = nullptr; // the instance's values, in the effect's order
};

struct CustomProgram {
  MatBody body;
  std::vector<std::string> params; // the effect's parameter names (inputs of the graph; "uParam[i]" in the shader)
  void Run(ParticleValues& p) const;               // the CPU path
  std::string GlslFunction(const std::string& name) const; // "void name(inout vec3 pos, inout vec3 vel, inout vec4 color, inout float size, float age, float life, float seed, float time, float dt)"
};

const std::set<std::string>& CustomNodes(); // the node kinds a Custom module may use

// graphLines: the graph as .material graph lines (one node or out per line). nullptr and the errors (each on its node)
// when it cannot run.
std::shared_ptr<const CustomProgram> CompileCustom(const std::string& graphLines, std::vector<MatCompileError>& errors,
                                                   const std::vector<Param>& params = {});
bool IsReservedInput(const std::string& name); // a built-in input of a Custom module
} // namespace bdg::vfx

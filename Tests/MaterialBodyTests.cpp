// The hook other hosts of the material nodes use (MaterialGraph.h: CompileMatBody): the same checks, their own outputs
// and built-in values, and the steps a CPU evaluator runs.
#include "Render3D/MaterialGraph.h"
#include "bdg_test.h"

using namespace bdg;

namespace {
MatTarget Target() {
  MatTarget t;
  t.outs = {{"Velocity", 3}, {"Size", 1}};
  t.inputs = {{"age", {"ptAge", 1}}, {"velocity", {"ptVelocity", 3}}};
  t.nodes = {"Multiply", "Add", "Sin"};
  return t;
}
MatGraph Graph(std::vector<MatGraphNode> nodes, std::map<std::string, std::string> outs) {
  MatGraph g;
  g.nodes = std::move(nodes);
  g.outs = std::move(outs);
  return g;
}
} // namespace

TEST_CASE("material graph body: own outputs and built-ins, typed steps (6-VFX P-5 hook)") {
  const MatBody b = CompileMatBody(Graph({{"s", "Sin", {{"x", "age"}}}, {"m", "Multiply", {{"a", "velocity"}, {"b", "s"}}}},
                                         {{"Velocity", "m"}, {"Size", "velocity.y"}}),
                                   Target());
  CHECK(b.ok);
  CHECK(b.errors.empty());
  CHECK(b.code.find("float n_s = sin(ptAge);") != std::string::npos);
  CHECK(b.code.find("vec3 n_m = ptVelocity * vec3(n_s);") != std::string::npos);
  CHECK(b.outs.at("Velocity") == "n_m");
  CHECK(b.outs.at("Size") == "(ptVelocity).y");
  CHECK(b.steps.size() == 2);
  CHECK(b.steps[0].node == "Sin" && b.steps[0].args[0].input == "age");
  CHECK(b.steps[1].width == 3 && b.steps[1].args[1].step == 0 && b.steps[1].args[1].width == 1 && b.steps[1].args[1].as == 3);
  CHECK(b.outArgs.at("Size").input == "velocity" && b.outArgs.at("Size").swizzle == "y");
}

TEST_CASE("material graph body: a node or name the host has not is an error on that node") {
  const MatBody b = CompileMatBody(Graph({{"t", "TexCoord", {}}, {"a", "Add", {{"a", "uv"}}}}, {{"Velocity", "t"}, {"Size", "a"}}), Target());
  CHECK(!b.ok);
  CHECK(b.code.empty() && b.steps.empty());
  bool onT = false, onA = false;
  for (const MatCompileError& e : b.errors) onT = onT || e.node == "t", onA = onA || e.node == "a";
  CHECK(onT && onA);
  CHECK(!CompileMatBody(Graph({}, {{"BaseColor", "1"}}), Target()).ok);
  CHECK(MatMathPrelude().find("float MatNoise") != std::string::npos);
  CHECK(MatMathPrelude().find("uCamPos") == std::string::npos);
}

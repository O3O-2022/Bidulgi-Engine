// Material graph (QUEUE 5-2b): the text format, the GLSL it compiles to, errors on their nodes, the cache key. That the generated GLSL
// really compiles on the GPU driver is checked by the editor check BDG_MATGRAPH_TEST (needs a GL context).
#include "Render3D/MaterialGraph.h"
#include "Render3D/Renderer3D.h"
#include "bdg_test.h"
#include <algorithm>

using namespace bdg;

namespace {
const char* kRock =
    "{\"material\":\"M_Rock\",\"domain\":\"surface\",\"shading\":\"lit\"}\n"
    "{\"param\":\"BaseTint\",\"type\":\"color\",\"value\":\"#b8b2a6\"}\n"
    "{\"param\":\"Rough\",\"type\":\"float\",\"value\":0.8}\n"
    "{\"param\":\"Albedo\",\"type\":\"texture\",\"value\":\"Textures/Rock.png\"}\n"
    "{\"id\":\"t1\",\"node\":\"TextureSample\",\"in\":{\"tex\":\"Albedo\",\"uv\":\"uv\"}}\n"
    "{\"id\":\"c1\",\"node\":\"Multiply\",\"in\":{\"a\":\"t1.rgb\",\"b\":\"BaseTint\"}}\n"
    "{\"out\":\"BaseColor\",\"from\":\"c1\"}\n"
    "{\"out\":\"Roughness\",\"from\":\"Rough\"}\n";

MatCompiled Compile(const char* text) {
  MatGraph g;
  std::string err;
  CHECK(ParseMatGraph(text, g, &err));
  return CompileMatGraph(g);
}
int Count(const std::string& s, const std::string& what) {
  int n = 0;
  for (size_t at = s.find(what); at != std::string::npos; at = s.find(what, at + what.size())) ++n;
  return n;
}
} // namespace

TEST_CASE("material graph: the example compiles, parameters read from the block, the same graph gives the same shader") {
  const MatCompiled a = Compile(kRock), b = Compile(kRock);
  CHECK(a.ok);
  CHECK(a.errors.empty());
  CHECK(a.surfaceFn.find("Surface EvalSurface()") != std::string::npos);
  CHECK(a.surfaceFn.find("uMatTex0") != std::string::npos);                 // the texture parameter has a sampler
  CHECK(a.surfaceFn.find("MatParam(0)") != std::string::npos);               // BaseTint: slot 0, Rough: slot 1
  CHECK(a.surfaceFn.find("MatParam(1).x") != std::string::npos);
  CHECK(a.textures.size() == 1 && a.floats.size() == 2 && a.textureSamples == 1);
  CHECK(a.hash == b.hash && a.surfaceFn == b.surfaceFn);                    // cache key
  // another parameter value does not change the shader (instances do not compile)
  std::string other = kRock;
  other.replace(other.find("#b8b2a6"), 7, "#101010");
  CHECK(Compile(other.c_str()).hash == a.hash);
  // another graph does
  std::string changed = kRock;
  changed.replace(changed.find("\"Multiply\""), 10, "\"Add\"");
  CHECK(Compile(changed.c_str()).hash != a.hash);
  // the surface hook takes it: the whole fragment shader holds it once and keeps main()
  const std::string fs = Renderer3D::FragmentSource(a.surfaceFn);
  CHECK(Count(fs, "Surface EvalSurface()") == 1 && fs.find("void main()") != std::string::npos);
  CHECK(Renderer3D::FragmentSource().find("Surface EvalSurface()") != std::string::npos);
}

TEST_CASE("material graph: every node of the library compiles on its own, with its defaults and with wired inputs") {
  int made = 0;
  for (const MatNodeSpec& spec : MaterialNodeLibrary()) {
    // a graph with the node alone: the inputs take their defaults (a texture input needs a texture parameter)
    std::string text = "{\"param\":\"Tex\",\"type\":\"texture\",\"value\":\"a.png\"}\n{\"id\":\"n\",\"node\":\"" + spec.name + "\"";
    std::string in;
    for (const MatNodeSpec::In& i : spec.in)
      if (i.type == MatType::Texture) in += std::string(in.empty() ? "" : ",") + "\"" + i.pin + "\":\"Tex\"";
    if (!in.empty()) text += ",\"in\":{" + in + "}";
    text += "}\n";
    // the output feeds BaseColor (vec3), Opacity (float) and Normal (vec3): every width converts
    const char* outs[] = {"{\"out\":\"BaseColor\",\"from\":\"n\"}\n", "{\"out\":\"Opacity\",\"from\":\"n\"}\n", "{\"out\":\"BaseColor\",\"from\":\"n.x\"}\n"};
    for (const char* o : outs) {
      const MatCompiled c = Compile((text + o).c_str());
      if (!c.ok) {
        std::printf("  %s: %s\n", spec.name.c_str(), c.errors.empty() ? "?" : c.errors[0].message.c_str());
        CHECK(c.ok);
      }
      // every name the code uses is declared before: n_<id> appears as a declaration first
      const size_t decl = c.surfaceFn.find("n_n =");
      CHECK(decl != std::string::npos);
      CHECK(c.surfaceFn.find("n_n", decl + 5) != std::string::npos || spec.name.empty());
      // balanced braces and parentheses
      int br = 0, pa = 0;
      for (char ch : c.surfaceFn) { br += ch == '{'; br -= ch == '}'; pa += ch == '('; pa -= ch == ')'; }
      CHECK(br == 0 && pa == 0);
    }
    ++made;
  }
  CHECK(made == (int)MaterialNodeLibrary().size() && made > 25);
  // wired: a value node into each input of a maths node
  const MatCompiled w = Compile(
      "{\"id\":\"u\",\"node\":\"TexCoord\"}\n{\"id\":\"s\",\"node\":\"Sin\",\"in\":{\"x\":\"u\"}}\n{\"id\":\"l\",\"node\":\"Lerp\",\"in\":{\"a\":\"s\",\"b\":\"u.x\",\"t\":0.25}}\n"
      "{\"id\":\"f\",\"node\":\"Fresnel\",\"in\":{\"exponent\":3}}\n{\"id\":\"m\",\"node\":\"Multiply\",\"in\":{\"a\":\"l\",\"b\":\"f\"}}\n"
      "{\"out\":\"BaseColor\",\"from\":\"m\"}\n{\"out\":\"Roughness\",\"from\":\"f\"}\n");
  CHECK(w.ok);
  CHECK(w.surfaceFn.find("vec2 n_u = vUV;") != std::string::npos);
  CHECK(w.surfaceFn.find("mix(") != std::string::npos && w.surfaceFn.find("MatFresnel(3.0, 0.0)") != std::string::npos);
}

TEST_CASE("material graph: an error lands on its node, nothing half-compiled is offered") {
  auto firstError = [&](const char* text) {
    const MatCompiled c = Compile(text);
    CHECK(!c.ok);
    CHECK(!c.errors.empty());
    return c.errors.empty() ? MatCompileError{} : c.errors[0];
  };
  const char* out = "{\"out\":\"BaseColor\",\"from\":\"a\"}\n";
  MatCompileError e = firstError((std::string("{\"id\":\"a\",\"node\":\"Nonsense\"}\n") + out).c_str());
  CHECK(e.node == "a" && e.message.find("Nonsense") != std::string::npos);
  e = firstError((std::string("{\"id\":\"a\",\"node\":\"Add\",\"in\":{\"a\":\"b\"}}\n{\"id\":\"b\",\"node\":\"Add\",\"in\":{\"a\":\"a\"}}\n") + out).c_str()); // a circle
  CHECK(e.message.find("순환") != std::string::npos);
  e = firstError((std::string("{\"id\":\"a\",\"node\":\"Add\",\"in\":{\"q\":1}}\n") + out).c_str());
  CHECK(e.node == "a" && e.message.find("q") != std::string::npos);
  e = firstError((std::string("{\"id\":\"a\",\"node\":\"Add\",\"in\":{\"a\":\"ghost\"}}\n") + out).c_str());
  CHECK(e.node == "a" && e.message.find("ghost") != std::string::npos);
  e = firstError((std::string("{\"id\":\"a\",\"node\":\"TextureSample\"}\n") + out).c_str()); // no texture
  CHECK(e.node == "a");
  e = firstError("{\"id\":\"a\",\"node\":\"Add\"}\n{\"id\":\"a\",\"node\":\"Add\"}\n{\"out\":\"BaseColor\",\"from\":\"a\"}\n");
  CHECK(e.message.find("id") != std::string::npos);
  e = firstError("{\"id\":\"a\",\"node\":\"Add\",\"in\":{\"a\":\"uv.z\"}}\n{\"out\":\"BaseColor\",\"from\":\"a\"}\n"); // uv has no z
  CHECK(e.node == "a");
  CHECK(!Compile("{\"id\":\"a\",\"node\":\"Add\"}\n").ok); // no outputs: not a graph
  MatGraph g;
  std::string err;
  CHECK(!ParseMatGraph("{\"id\":\"a\",\"node\":\"Add\"\n", g, &err) && !err.empty());
  // an unreadable graph never turns into shader text: surfaceFn is empty when it failed
  CHECK(Compile((std::string("{\"id\":\"a\",\"node\":\"Nonsense\"}\n") + out).c_str()).surfaceFn.empty());
}

TEST_CASE("material graph: expressions in inputs become nodes") {
  auto compile = [](const char* text) {
    MatGraph g;
    std::string err;
    CHECK(ParseMatGraph(text, g, &err));
    return CompileMatGraph(g);
  };
  const MatCompiled a = compile("{\"material\":\"M\"}\n{\"param\":\"T\",\"type\":\"texture\",\"value\":\"x.png\"}\n"
                                "{\"id\":\"t\",\"node\":\"TextureSample\",\"in\":{\"tex\":\"T\",\"uv\":\"uv * 2\"}}\n{\"out\":\"BaseColor\",\"from\":\"t\"}\n");
  CHECK(a.ok);
  // the same picture as the nodes written out
  const MatCompiled b = compile("{\"material\":\"M\"}\n{\"param\":\"T\",\"type\":\"texture\",\"value\":\"x.png\"}\n"
                                "{\"id\":\"s\",\"node\":\"Multiply\",\"in\":{\"a\":\"uv\",\"b\":2}}\n"
                                "{\"id\":\"t\",\"node\":\"TextureSample\",\"in\":{\"tex\":\"T\",\"uv\":\"s\"}}\n{\"out\":\"BaseColor\",\"from\":\"t\"}\n");
  CHECK(b.ok);
  CHECK(a.surfaceFn.find("* 2.0") != std::string::npos || a.surfaceFn.find("*2.0") != std::string::npos || a.surfaceFn.find("2.0") != std::string::npos);
  // precedence, parentheses, calls, unary minus, a swizzle
  CHECK(compile("{\"material\":\"M\"}\n{\"out\":\"Roughness\",\"from\":\"saturate((1 - 0.25) * 2 + -0.5 / 4)\"}\n").ok);
  CHECK(compile("{\"material\":\"M\"}\n{\"id\":\"f\",\"node\":\"Fresnel\"}\n{\"out\":\"BaseColor\",\"from\":\"lerp([1,0,0], #00ff00, f * 0.5)\"}\n").ok);
  CHECK(compile("{\"material\":\"M\"}\n{\"out\":\"Metallic\",\"from\":\"time * 0.1\"}\n").ok);
  // errors name the node that holds the expression
  const MatCompiled bad = compile("{\"material\":\"M\"}\n{\"id\":\"n\",\"node\":\"Add\",\"in\":{\"a\":\"uv * (2\"}}\n{\"out\":\"BaseColor\",\"from\":\"n\"}\n");
  CHECK(!bad.ok);
  if (bad.errors.empty()) return;
  CHECK(bad.errors[0].node == "n");
  const MatCompiled unknown = compile("{\"material\":\"M\"}\n{\"id\":\"n\",\"node\":\"Add\",\"in\":{\"a\":\"ghost * 2\"}}\n{\"out\":\"BaseColor\",\"from\":\"n\"}\n");
  CHECK(!unknown.ok);
  if (unknown.errors.empty()) return;
  CHECK(unknown.errors[0].node == "n");
  CHECK(!compile("{\"material\":\"M\"}\n{\"out\":\"BaseColor\",\"from\":\"foo(1)\"}\n").ok);
}

TEST_CASE("material graph: the material kinds are written only when wired, so other graphs keep their shader (GFX-3)") {
  const MatCompiled plain = Compile(kRock);
  CHECK(plain.ok && Count(plain.surfaceFn, "gKind") == 0);
  CHECK(plain.surfaceFn.ends_with("  s.occlusion = 1.0;\n  return s;\n}\n"));
  const std::string car = std::string(kRock) + "{\"out\":\"ClearCoat\",\"from\":\"1\"}\n{\"out\":\"SheenColor\",\"from\":\"t1\"}\n"
                                               "{\"out\":\"AnisotropyAngle\",\"from\":\"90\"}\n";
  const MatCompiled c = Compile(car.c_str());
  CHECK(c.ok && c.hash != plain.hash);
  CHECK(Count(c.surfaceFn, "gKind.coat = 1.0;") == 1 && Count(c.surfaceFn, "gKind.sheenColor = ") == 1);
  CHECK(Count(c.surfaceFn, "gKind.anisoAngle = radians(") == 1 && Count(c.surfaceFn, "gKind.skin") == 0);
}

// MAT-1: the WorldOffset output moves vertices (grass in the wind). A graph without it keeps its shader, hash and cost.
TEST_CASE("material graph: WorldOffset becomes a vertex function, the surface and the hash of a graph without one stay") {
  const MatCompiled plain = Compile(kRock);
  CHECK(plain.vertexFn.empty() && plain.maxOffset == 0 && plain.warnings.empty());
  CHECK(Renderer3D::VertexSource().find("EvalWorldOffset") == std::string::npos); // the scene vertex shader is the old text
  const std::string wind =
      "{\"id\":\"tm\",\"node\":\"Time\"}\n"
      "{\"id\":\"sw\",\"node\":\"Sin\",\"in\":{\"x\":\"tm\"}}\n"
      "{\"id\":\"w1\",\"node\":\"Multiply\",\"in\":{\"a\":[1,0,0],\"b\":\"sw\"}}\n"
      "{\"out\":\"WorldOffset\",\"from\":\"w1\"}\n";
  const MatCompiled moving = Compile((std::string(kRock) + wind).c_str());
  CHECK(moving.ok);
  CHECK(moving.surfaceFn == plain.surfaceFn);                                   // the pixel side is untouched
  CHECK(moving.hash != plain.hash && moving.hash != 0);                         // the shader cache key covers the movement
  CHECK(moving.vertexFn.find("vec3 EvalWorldOffset(vec3 vtxPos, vec3 vtxNormal, vec2 vtxUV)") != std::string::npos);
  CHECK(moving.vertexFn.find("MatTime()") != std::string::npos);
  CHECK(moving.warnings.size() == 1 && moving.warnings[0].find("MaxOffset") != std::string::npos); // no MaxOffset: the bounds would not follow
  const std::string vs = Renderer3D::VertexSource(moving.vertexFn);
  CHECK(Count(vs, "EvalWorldOffset(") == 2 && vs.find("w.xyz += EvalWorldOffset(w.xyz") != std::string::npos); // defined once, called once
  const MatCompiled declared = Compile((std::string(kRock) + wind + "{\"out\":\"MaxOffset\",\"from\":\"0.5\"}\n").c_str());
  CHECK(declared.ok && declared.maxOffset == 0.5f && declared.warnings.empty());
  CHECK(declared.hash != moving.hash || declared.vertexFn == moving.vertexFn); // (the bound is not part of the shader)
  // a node that needs the pixel (a texture) cannot move vertices: the error is on that node
  const std::string bad = "{\"id\":\"tx\",\"node\":\"TextureSample\",\"in\":{\"tex\":\"Albedo\",\"uv\":\"uv\"}}\n{\"out\":\"WorldOffset\",\"from\":\"tx.rgb\"}\n";
  const MatCompiled refused = Compile((std::string(kRock) + bad).c_str());
  CHECK(!refused.ok && refused.vertexFn.empty());
  CHECK(std::any_of(refused.errors.begin(), refused.errors.end(), [](const MatCompileError& e) { return e.node == "tx"; }));
  const MatCompiled negative = Compile((std::string(kRock) + wind + "{\"out\":\"MaxOffset\",\"from\":\"w1\"}\n").c_str());
  CHECK(!negative.ok); // MaxOffset is a number
}

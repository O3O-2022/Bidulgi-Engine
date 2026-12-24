#include "VFX/VfxGraph.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <format>

namespace bdg::vfx {
namespace {
const MatTarget& Target() {
  static const MatTarget target = [] {
    MatTarget t;
    t.outs = {{"Position", 3}, {"Velocity", 3}, {"Color", 4}, {"Size", 1}};
    t.inputs = {{"age", {"ptAge", 1}},           {"life", {"ptLife", 1}},         {"age01", {"ptAge01", 1}},
                {"seed", {"ptSeed", 1}},         {"time", {"ptTime", 1}},         {"dt", {"ptDt", 1}},
                {"position", {"ptPosition", 3}}, {"velocity", {"ptVelocity", 3}}, {"color", {"ptColor", 4}},
                {"size", {"ptSize", 1}}};
    // each of these has a CPU evaluator below; textures, UVs, screen values and hashed noise (which the CPU cannot
    // reproduce bit for bit) do not
    t.nodes = {"Constant", "Add", "Subtract", "Multiply", "Divide", "Lerp", "Clamp", "Saturate", "Power", "OneMinus", "Abs",
               "Sin",      "Cos", "Min",      "Max",      "Floor",  "Fract", "Smoothstep", "Dot", "Normalize", "Time"};
    return t;
  }();
  return target;
}

using V = std::array<float, 4>;

V Input(const std::string& name, const ParticleValues& p, const std::vector<std::string>& params) {
  for (size_t i = 0; i < params.size() && p.params; ++i)
    if (params[i] == name) return {p.params[i].x, p.params[i].y, p.params[i].z, p.params[i].w};
  auto one = [](float x) { return V{x, 0, 0, 0}; };
  if (name == "age") return one(p.age);
  if (name == "life") return one(p.life);
  if (name == "age01") return one(p.age / p.life);
  if (name == "seed") return one(p.seed);
  if (name == "time") return one(p.time);
  if (name == "dt") return one(p.dt);
  if (name == "size") return one(p.size);
  if (name == "position") return {p.position.x, p.position.y, p.position.z, 0};
  if (name == "velocity") return {p.velocity.x, p.velocity.y, p.velocity.z, 0};
  return {p.color.r, p.color.g, p.color.b, p.color.a};
}

// The argument as the shader code sees it: source, swizzle, then the same widening / cutting as the GLSL.
V Fetch(const MatArg& a, const std::vector<V>& steps, const ParticleValues& p, const std::vector<std::string>& params) {
  V v = a.step >= 0 ? steps[(size_t)a.step] : !a.input.empty() ? Input(a.input, p, params) : V{a.value[0], a.value[1], a.value[2], a.value[3]};
  if (!a.swizzle.empty()) {
    static const std::string names = "xyzwrgba";
    V s{0, 0, 0, 0};
    for (size_t i = 0; i < a.swizzle.size() && i < 4; ++i) s[i] = v[names.find(a.swizzle[i]) % 4];
    v = s;
  }
  if (a.width == a.as) return v;
  if (a.width == 1) return {v[0], v[0], v[0], v[0]};
  if (a.as > a.width) {
    V w = v;
    for (int i = a.width; i < 4; ++i) w[i] = i == 3 && a.width >= 2 ? 1.f : 0.f;
    return w;
  }
  return v;
}
} // namespace

} // namespace bdg::vfx
namespace bdg::vfx {
const std::set<std::string>& CustomNodes() { return Target().nodes; }

void CustomProgram::Run(ParticleValues& p) const {
  thread_local std::vector<V> regs;
  regs.assign(body.steps.size(), V{0, 0, 0, 0});
  for (size_t s = 0; s < body.steps.size(); ++s) {
    const MatStep& st = body.steps[s];
    V a[3]{};
    for (size_t i = 0; i < st.args.size() && i < 3; ++i) a[i] = Fetch(st.args[i], regs, p, params);
    V r{0, 0, 0, 0};
    const std::string& n = st.node;
    if (n == "Time") r[0] = p.time;
    else if (n == "Dot") r[0] = a[0][0] * a[1][0] + a[0][1] * a[1][1] + a[0][2] * a[1][2];
    else if (n == "Normalize") {
      const float len = std::sqrt(a[0][0] * a[0][0] + a[0][1] * a[0][1] + a[0][2] * a[0][2]);
      for (int i = 0; i < 3; ++i) r[i] = len > 0 ? a[0][i] / len : 0;
    } else {
      auto each = [&](auto f) {
        for (int i = 0; i < st.width; ++i) r[i] = f(i);
      };
      const float t = a[2][0], lo = a[1][0], hi = a[2][0]; // Lerp's t; Clamp's and Smoothstep's bounds
      if (n == "Constant") r = a[0];
      else if (n == "Add") each([&](int i) { return a[0][i] + a[1][i]; });
      else if (n == "Subtract") each([&](int i) { return a[0][i] - a[1][i]; });
      else if (n == "Multiply") each([&](int i) { return a[0][i] * a[1][i]; });
      else if (n == "Divide") each([&](int i) { return a[0][i] / std::max(a[1][i], 1e-6f); });
      else if (n == "Lerp") each([&](int i) { return a[0][i] * (1 - t) + a[1][i] * t; });
      else if (n == "Clamp") each([&](int i) { return std::min(std::max(a[0][i], lo), hi); });
      else if (n == "Saturate") each([&](int i) { return std::min(std::max(a[0][i], 0.f), 1.f); });
      else if (n == "Power") each([&](int i) { return std::pow(std::max(a[0][i], 0.f), a[1][0]); });
      else if (n == "OneMinus") each([&](int i) { return 1 - a[0][i]; });
      else if (n == "Abs") each([&](int i) { return std::fabs(a[0][i]); });
      else if (n == "Sin") each([&](int i) { return std::sin(a[0][i]); });
      else if (n == "Cos") each([&](int i) { return std::cos(a[0][i]); });
      else if (n == "Min") each([&](int i) { return std::min(a[0][i], a[1][i]); });
      else if (n == "Max") each([&](int i) { return std::max(a[0][i], a[1][i]); });
      else if (n == "Floor") each([&](int i) { return std::floor(a[0][i]); });
      else if (n == "Fract") each([&](int i) { return a[0][i] - std::floor(a[0][i]); });
      else if (n == "Smoothstep") each([&](int i) {
        const float x = std::min(std::max((a[0][i] - lo) / std::max(hi - lo, 1e-6f), 0.f), 1.f);
        return x * x * (3 - 2 * x);
      });
    }
    regs[s] = r;
  }
  ParticleValues out = p; // every output reads the values the module started with
  for (const auto& [name, arg] : body.outArgs) {
    const V v = Fetch(arg, regs, p, params);
    if (name == "Position") out.position = {v[0], v[1], v[2]};
    else if (name == "Velocity") out.velocity = {v[0], v[1], v[2]};
    else if (name == "Color") out.color = {v[0], v[1], v[2], v[3]};
    else out.size = v[0];
  }
  p = out;
}

std::string CustomProgram::GlslFunction(const std::string& name) const {
  std::string s = "void " + name +
                  "(inout vec3 pos, inout vec3 vel, inout vec4 color, inout float size, float age, float life, float seed, float time, float dt) {\n"
                  "  float ptAge = age, ptLife = life, ptAge01 = age / life, ptSeed = seed, ptTime = time, ptDt = dt, ptSize = size;\n"
                  "  vec3 ptPosition = pos, ptVelocity = vel;\n  vec4 ptColor = color;\n";
  s += body.code;
  for (const auto& [out, expr] : body.outs) // the expressions name only copies and step values, so the order is free
    s += std::format("  {} = {};\n", out == "Position" ? "pos" : out == "Velocity" ? "vel" : out == "Color" ? "color" : "size", expr);
  return s + "}\n";
}

bool IsReservedInput(const std::string& name) { return Target().inputs.count(name) > 0 || name == "uv"; }

std::shared_ptr<const CustomProgram> CompileCustom(const std::string& graphLines, std::vector<MatCompileError>& errors, const std::vector<Param>& params) {
  MatGraph graph;
  std::string error;
  if (!ParseMatGraph(graphLines, graph, &error)) {
    errors.push_back({"", error});
    return nullptr;
  }
  for (const MatGraphNode& n : graph.nodes) { // an id becomes a shader name
    const bool ok = std::all_of(n.id.begin(), n.id.end(), [](unsigned char c) { return std::isalnum(c) || c == '_'; }) && n.id.find("__") == std::string::npos &&
                    n.id.front() != '_';
    if (!ok) errors.push_back({n.id, "id는 영문, 숫자, _만 쓸 수 있습니다"});
  }
  if (!errors.empty()) return nullptr;
  auto program = std::make_shared<CustomProgram>();
  MatTarget target = Target();
  for (size_t i = 0; i < params.size(); ++i) {
    static const char* const kSwizzle[] = {"", ".x", ".xy", ".xyz", ""};
    target.inputs[params[i].name] = {std::format("uParam[{}]{}", i, kSwizzle[std::clamp(params[i].width, 1, 4)]), std::clamp(params[i].width, 1, 4)};
    program->params.push_back(params[i].name);
  }
  program->body = CompileMatBody(graph, target);
  if (!program->body.ok) {
    errors = program->body.errors;
    return nullptr;
  }
  return program;
}
} // namespace bdg::vfx

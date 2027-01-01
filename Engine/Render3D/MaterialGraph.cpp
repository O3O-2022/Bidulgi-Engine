#include "Render3D/MaterialGraph.h"
#include <yyjson.h>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <cstdlib>
#include <format>
#include <set>

namespace bdg {
namespace {
using In = MatNodeSpec::In;
MatNodeSpec N(const char* name, const char* ko, const char* desc, const char* cat, std::vector<In> in, char out) {
  return {name, ko, desc, cat, std::move(in), out};
}
constexpr MatType F = MatType::Float, V2 = MatType::Vec2, V3 = MatType::Vec3, V4 = MatType::Vec4, T = MatType::Texture;
std::vector<MatNodeSpec> BuildLibrary() {
  return {
      N("Constant", "상수", "값 하나 (숫자, 색, 벡터)", "값", {{"v", V4, "0"}}, 's'),
      N("TexCoord", "UV", "메시의 UV 좌표", "UV", {}, '2'),
      N("Tiling", "타일링", "UV를 반복 횟수만큼 늘림", "UV", {{"uv", V2, "uv"}, {"tile", V2, "1"}}, '2'),
      N("Panner", "패닝", "UV를 시간에 따라 흘림", "UV", {{"uv", V2, "uv"}, {"speed", V2, "0"}, {"time", F, "time"}}, '2'),
      N("Rotator", "UV 회전", "UV를 중심 둘레로 돌림 (라디안)", "UV", {{"uv", V2, "uv"}, {"angle", F, "0"}, {"center", V2, "0.5"}}, '2'),
      N("TextureSample", "텍스처 샘플", "텍스처를 읽음 (rgba)", "텍스처", {{"tex", T, ""}, {"uv", V2, "uv"}}, '4'),
      N("NormalMap", "노멀 맵", "텍스처를 탭젠트 공간 법선으로", "텍스처", {{"tex", T, ""}, {"uv", V2, "uv"}, {"strength", F, "1"}}, '3'),
      N("Add", "더하기", "a + b", "수학", {{"a", V4, "0"}, {"b", V4, "0"}}, 's'),
      N("Subtract", "빼기", "a - b", "수학", {{"a", V4, "0"}, {"b", V4, "0"}}, 's'),
      N("Multiply", "곱하기", "a × b", "수학", {{"a", V4, "1"}, {"b", V4, "1"}}, 's'),
      N("Divide", "나누기", "a ÷ b", "수학", {{"a", V4, "1"}, {"b", V4, "1"}}, 's'),
      N("Lerp", "섞기", "a와 b를 t만큼 섞음", "수학", {{"a", V4, "0"}, {"b", V4, "1"}, {"t", F, "0.5"}}, 's'),
      N("Clamp", "범위 제한", "x를 lo와 hi 사이로", "수학", {{"x", V4, "0"}, {"lo", F, "0"}, {"hi", F, "1"}}, 's'),
      N("Saturate", "0~1로", "x를 0과 1 사이로", "수학", {{"x", V4, "0"}}, 's'),
      N("Power", "거듭제곱", "x의 e제곱", "수학", {{"x", V4, "1"}, {"e", F, "2"}}, 's'),
      N("OneMinus", "1 빼기", "1 - x", "수학", {{"x", V4, "0"}}, 's'),
      N("Abs", "절댓값", "|x|", "수학", {{"x", V4, "0"}}, 's'),
      N("Sin", "사인", "sin(x)", "수학", {{"x", V4, "0"}}, 's'),
      N("Cos", "코사인", "cos(x)", "수학", {{"x", V4, "0"}}, 's'),
      N("Min", "작은 쪽", "min(a, b)", "수학", {{"a", V4, "0"}, {"b", V4, "0"}}, 's'),
      N("Max", "큰 쪽", "max(a, b)", "수학", {{"a", V4, "0"}, {"b", V4, "0"}}, 's'),
      N("Floor", "내림", "floor(x)", "수학", {{"x", V4, "0"}}, 's'),
      N("Fract", "소수 부분", "fract(x)", "수학", {{"x", V4, "0"}}, 's'),
      N("Smoothstep", "부드러운 단계", "lo~hi 사이를 0에서 1로 부드럽게", "수학", {{"x", V4, "0"}, {"lo", F, "0"}, {"hi", F, "1"}}, 's'),
      N("Dot", "내적", "a · b", "수학", {{"a", V3, "0"}, {"b", V3, "0"}}, 'f'),
      N("Normalize", "정규화", "길이를 1로", "수학", {{"x", V3, "0"}}, '3'),
      N("Time", "시간", "게임 시간 (초)", "값", {}, 'f'),
      N("Fresnel", "프레넬", "가장자리일수록 큼 (보는 각도)", "값", {{"exponent", F, "5"}, {"base", F, "0"}}, 'f'),
      N("Noise", "노이즈", "값 노이즈 (uv × scale)", "값", {{"uv", V2, "uv"}, {"scale", F, "4"}}, 'f'),
      N("VertexColor", "정점 색", "메시의 정점 색 (지금 메시에는 없어 흰색)", "값", {}, '4'),
      N("WorldPosition", "월드 좌표", "픽셀의 월드 위치", "값", {}, '3'),
  };
}
int Width(MatType t) { return t == MatType::Texture ? 0 : (int)t; }
const char* GlslType(int w) { return w == 1 ? "float" : w == 2 ? "vec2" : w == 3 ? "vec3" : "vec4"; }

struct Value { std::string expr; int width = 1; bool texture = false; MatArg arg = {}; };

// "#rrggbb" (sRGB) -> linear
bool Hex(const std::string& s, float rgb[3]) {
  if (s.size() != 7 && s.size() != 9) return false;
  if (s[0] != '#') return false;
  for (int i = 0; i < 3; ++i) {
    char* e = nullptr;
    const long v = std::strtol(s.substr(1 + i * 2, 2).c_str(), &e, 16);
    if (!e || *e) return false;
    const float c = (float)v / 255.f;
    rgb[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
  }
  return true;
}
std::string Num(double v) {
  std::string s = std::format("{:.6g}", v);
  if (s.find_first_of(".eEn") == std::string::npos) s += ".0";
  return s;
}
// the value as `width` components
std::string Convert(const Value& v, int width) {
  if (v.width == width) return v.expr;
  if (v.width == 1) return std::format("{}({})", GlslType(width), v.expr);
  if (width == 1) return std::format("({}).x", v.expr);
  if (width < v.width) return std::format("({}).{}", v.expr, std::string("xyzw").substr(0, (size_t)width));
  std::string pad = width == 4 && v.width == 3 ? ", 1.0" : width == 4 && v.width == 2 ? ", 0.0, 1.0" : ", 0.0";
  return std::format("vec{}({}{})", width, v.expr, pad);
}

class Compiler {
public:
  explicit Compiler(const MatGraph& g, const MatTarget* target = nullptr) : g_(g), target_(target) {
    for (const MatGraphNode& n : g.nodes) byId_[n.id] = &n;
    int tex = 0, fl = 0;
    for (const MatGraphParam& p : g.params) {
      if (p.type == "texture") texIndex_[p.name] = tex++, out_.textures.push_back(p.name);
      else floatIndex_[p.name] = fl++, out_.floats.push_back(p.name);
    }
  }
  MatCompiled Run() {
    // the last nine are the material kinds (GFX-3): written only when wired, so other graphs keep their shader
    const std::pair<const char*, const char*> kinds[] = {
        {"ClearCoat", "coat"}, {"ClearCoatRoughness", "coatRough"}, {"Subsurface", "skin"}, {"SubsurfaceColor", "skinColor"}, {"Sheen", "sheen"},
        {"SheenColor", "sheenColor"}, {"SheenRoughness", "sheenRough"}, {"Anisotropy", "aniso"}, {"AnisotropyAngle", "anisoAngle"}};
    const char* names[] = {"BaseColor", "Metallic", "Roughness", "Normal", "Emissive", "Opacity", "AO", "ClearCoat", "ClearCoatRoughness",
                           "Subsurface", "SubsurfaceColor", "Sheen", "SheenColor", "SheenRoughness", "Anisotropy", "AnisotropyAngle"};
    std::map<std::string, std::string> res;
    for (const auto& [o, text] : g_.outs) {
      if (std::find(std::begin(names), std::end(names), o) == std::end(names)) { Err("", "알 수 없는 출력: " + o); continue; }
      Value v;
      if (Ref(text, "", v, 0) && v.texture) Err("", o + "에 텍스처를 바로 연결할 수 없습니다 (TextureSample을 거치세요)");
      else if (!v.expr.empty())
        res[o] = Convert(v, o == "BaseColor" || o == "Emissive" || o == "Normal" || o == "SubsurfaceColor" || o == "SheenColor" ? 3 : 1);
    }
    std::string body = "Surface EvalSurface() {\n" + code_;
    auto out = [&](const char* name, const char* def) { return res.count(name) ? res[name] : std::string(def); };
    body += "  Surface s;\n";
    body += std::format("  s.base = vec4({}, {});\n", out("BaseColor", "vec3(0.8)"), out("Opacity", "1.0"));
    body += std::format("  s.metallic = {};\n  s.rough = {};\n", out("Metallic", "0.0"), out("Roughness", "0.5"));
    body += std::format("  s.emissive = {};\n", out("Emissive", "vec3(0.0)"));
    body += res.count("Normal") ? std::format("  s.hasNormal = true;\n  s.normalTS = normalize({});\n", res["Normal"]) : "  s.hasNormal = false;\n  s.normalTS = vec3(0.0, 0.0, 1.0);\n";
    body += std::format("  s.occlusion = {};\n", out("AO", "1.0"));
    for (const auto& [o, field] : kinds)
      if (res.count(o)) // the angle is written in degrees, like the material value
        body += std::format("  gKind.{} = {};\n", field, std::string_view(o) == "AnisotropyAngle" ? "radians(" + res[o] + ")" : res[o]);
    body += "  return s;\n}\n";
    std::string pre = std::string(kPrelude);
    for (size_t i = 0; i < out_.textures.size(); ++i) pre += std::format("layout(binding = {}) uniform sampler2D uMatTex{};\n", 12 + i, i);
    out_.surfaceFn = pre + body;
    out_.hash = HashText(out_.surfaceFn);
    out_.ok = out_.errors.empty();
    if (!out_.ok) out_.surfaceFn.clear(), out_.hash = 0; // nothing half-compiled is offered: the caller keeps its last good shader
    return std::move(out_);
  }

  MatBody RunBody() {
    MatBody body;
    for (const auto& [o, text] : g_.outs) {
      const auto want = target_->outs.find(o);
      if (want == target_->outs.end()) { Err("", "알 수 없는 출력: " + o); continue; }
      Value v;
      if (Ref(text, "", v, 0) && v.texture) Err("", o + "에 텍스처를 연결할 수 없습니다");
      else if (!v.expr.empty()) {
        body.outs[o] = Convert(v, want->second);
        v.arg.width = v.width, v.arg.as = want->second;
        body.outArgs[o] = v.arg;
      }
    }
    body.ok = out_.errors.empty();
    body.errors = std::move(out_.errors);
    if (body.ok) body.code = std::move(code_), body.steps = std::move(steps_);
    else body.outs.clear(), body.outArgs.clear();
    return body;
  }
  static std::string Helpers() { // the parts of the prelude that need nothing of the scene shader
    const std::string p = kPrelude;
    const size_t noise = p.find("float MatHash"), fresnel = p.find("float MatFresnel"), rotate = p.find("vec2 MatRotate");
    return p.substr(noise, fresnel - noise) + p.substr(rotate);
  }

private:
  static constexpr const char* kPrelude = R"(// material graph helpers (the per-material block: uMatP, one vec4 slot per parameter, MAT_PARAM_BASE = this material's first slot: slot 0 holds the time, the parameters follow)
#define MAT_PARAM_BASE int(uObjects[vObject].lightmap.z + 0.5) // each object carries where its material's block starts
layout(std430, binding = 12) readonly buffer MatParams3D { vec4 uMatP[]; };
vec4 MatParam(int i) { return uMatP[MAT_PARAM_BASE + 1 + i]; }
float MatTime() { return uMatP[MAT_PARAM_BASE].x; } // slot 0 of the block: the game time (the renderer writes it with the block)
float MatHash(vec2 p) { return fract(sin(dot(p, vec2(127.1, 311.7))) * 43758.5453); }
float MatNoise(vec2 p) {
  vec2 i = floor(p), f = fract(p), u = f * f * (3.0 - 2.0 * f);
  return mix(mix(MatHash(i), MatHash(i + vec2(1.0, 0.0)), u.x), mix(MatHash(i + vec2(0.0, 1.0)), MatHash(i + vec2(1.0, 1.0)), u.x), u.y);
}
float MatFresnel(float e, float base) {
  vec3 n = normalize(vNormal) * (gl_FrontFacing ? 1.0 : -1.0);
  return mix(pow(1.0 - clamp(dot(n, normalize(uCamPos.xyz - vWorld)), 0.0, 1.0), e), 1.0, base);
}
vec3 MatNormal(vec4 t, float k) {
  vec3 n = vec3(t.xy * 2.0 - 1.0, 0.0);
  n.z = sqrt(max(1.0 - dot(n.xy, n.xy), 0.0));
  n.xy *= k;
  return n;
}
vec2 MatRotate(vec2 uv, float a, vec2 c) { float s = sin(a), co = cos(a); vec2 d = uv - c; return vec2(co * d.x - s * d.y, s * d.x + co * d.y) + c; }
)";
  const MatGraph& g_;
  const MatTarget* target_;
  std::vector<MatStep> steps_;
  std::map<std::string, int> stepOf_;
  std::map<std::string, const MatGraphNode*> byId_;
  std::map<std::string, int> texIndex_, floatIndex_;
  std::map<std::string, Value> done_;
  std::set<std::string> active_;
  std::string code_;
  MatCompiled out_;
  void Err(const std::string& node, std::string msg) { out_.errors.push_back({node, std::move(msg)}); }
  static std::string Id(const std::string& id) { return "n_" + id; }

  // text: a node ("c1", "c1.rgb"), "uv", "time", a parameter, a number, "#rrggbb", [r,g,b]
  bool Ref(const std::string& textIn, const std::string& owner, Value& v, int depth) {
    std::string text = textIn;
    while (!text.empty() && text.front() == ' ') text.erase(0, 1);
    while (!text.empty() && text.back() == ' ') text.pop_back();
    if (text.empty()) { Err(owner, "빈 입력"); return false; }
    if (depth > 64) { Err(owner, "노드가 너무 깊게 이어져 있습니다"); return false; }
    // a number
    {
      char* e = nullptr;
      const double d = std::strtod(text.c_str(), &e);
      if (e && *e == 0 && e != text.c_str()) { v = {Num(d), 1}; v.arg.value[0] = (float)d; return true; }
    }
    float rgb[3];
    if (Hex(text, rgb)) {
      v = {std::format("vec3({}, {}, {})", Num(rgb[0]), Num(rgb[1]), Num(rgb[2])), 3};
      std::copy(rgb, rgb + 3, v.arg.value);
      return true;
    }
    if (text.front() == '[') { // [r,g,b] or [r,g,b,a]: linear
      std::vector<std::string> parts;
      size_t at = 1;
      while (at < text.size() && text[at] != ']') {
        size_t c = text.find_first_of(",]", at);
        parts.push_back(text.substr(at, c - at));
        at = c == std::string::npos ? text.size() : c + 1;
      }
      if (parts.size() < 2 || parts.size() > 4) { Err(owner, "벡터는 [x,y], [r,g,b], [r,g,b,a]: " + text); return false; }
      std::string e = std::format("vec{}(", parts.size());
      MatArg constant;
      for (size_t i = 0; i < parts.size(); ++i) {
        char* en = nullptr;
        const double d = std::strtod(parts[i].c_str(), &en);
        if (!en || en == parts[i].c_str()) { Err(owner, "벡터의 숫자가 아닙니다: " + parts[i]); return false; }
        e += (i ? ", " : "") + Num(d);
        constant.value[i] = (float)d;
      }
      v = {e + ")", (int)parts.size()};
      v.arg = constant;
      return true;
    }
    if (!target_ && text == "uv") { v = {"vUV", 2}; return true; }
    if (!target_ && text == "time") { v = {"MatTime()", 1}; return true; }
    std::string base = text, swizzle;
    if (const size_t dot = text.find('.'); dot != std::string::npos) base = text.substr(0, dot), swizzle = text.substr(dot + 1);
    Value b;
    if (const MatTarget::Input* in = Builtin(base); in && !byId_.count(base)) {
      b = {in->glsl, in->width};
      b.arg.input = base;
    } else if (auto it = byId_.find(base); it != byId_.end()) {
      if (!Node(*it->second, depth + 1)) return false;
      b = done_[base];
    } else if (auto fi = floatIndex_.find(base); fi != floatIndex_.end()) {
      const std::string type = [&] { for (const MatGraphParam& p : g_.params) if (p.name == base) return p.type; return std::string(); }();
      b = type == "color" || type == "vector" ? Value{std::format("MatParam({}).rgb", fi->second), 3} : Value{std::format("MatParam({}).x", fi->second), 1};
      if (type == "vector") b = {std::format("MatParam({})", fi->second), 4};
    } else if (auto ti = texIndex_.find(base); ti != texIndex_.end()) {
      b = {std::format("uMatTex{}", ti->second), 0, true};
    } else {
      Err(owner, "모르는 이름: " + base);
      return false;
    }
    if (!swizzle.empty()) {
      if (b.texture) { Err(owner, "텍스처에는 .을 쓸 수 없습니다: " + text); return false; }
      static const std::string ok = "xyzwrgba";
      bool good = swizzle.size() <= 4;
      for (char c : swizzle) good = good && ok.find(c) != std::string::npos;
      const int maxIdx = b.width;
      for (char c : swizzle) { // x/r = 1 ... w/a = 4
        const int i = (int)(ok.find(c) % 4) + 1;
        good = good && i <= maxIdx;
      }
      if (!good) { Err(owner, std::format("{}에 {} 성분이 없습니다", base, swizzle)); return false; }
      v = {std::format("({}).{}", b.expr, swizzle), (int)swizzle.size()};
      v.arg = b.arg;
      v.arg.swizzle = swizzle;
      return true;
    }
    v = b;
    return true;
  }

  const MatTarget::Input* Builtin(const std::string& name) const {
    if (!target_) return nullptr;
    const auto it = target_->inputs.find(name);
    return it == target_->inputs.end() ? nullptr : &it->second;
  }

  bool Node(const MatGraphNode& n, int depth) {
    if (done_.count(n.id)) return true;
    if (active_.count(n.id)) { Err(n.id, "노드가 자기 자신을 거쳐 돌아옵니다 (순환)"); return false; }
    const MatNodeSpec* spec = FindMaterialNode(n.node);
    if (!spec) { Err(n.id, "알 수 없는 노드: " + n.node); return false; }
    if (target_ && !target_->nodes.count(n.node)) { Err(n.id, "여기서는 쓸 수 없는 노드: " + n.node); return false; }
    if (target_ && n.node == "Time" && !Builtin("time")) { Err(n.id, "여기서는 시간을 쓸 수 없습니다"); return false; }
    for (const auto& [pin, text] : n.in) {
      bool known = false;
      for (const In& i : spec->in) known = known || i.pin == pin;
      if (!known) { Err(n.id, "이 노드에 없는 입력: " + pin); return false; }
    }
    active_.insert(n.id);
    std::vector<Value> args;
    int widest = 1;
    bool ok = true;
    for (const In& i : spec->in) {
      auto it = n.in.find(i.pin);
      Value v;
      if (it == n.in.end() && i.def.empty()) { Err(n.id, "입력이 필요합니다: " + i.pin); ok = false; continue; }
      if (!Ref(it == n.in.end() ? i.def : it->second, n.id, v, depth)) { ok = false; continue; }
      if (i.type == MatType::Texture) {
        if (!v.texture) { Err(n.id, i.pin + "에는 텍스처 파라미터를 연결하세요"); ok = false; }
      } else if (v.texture) { Err(n.id, i.pin + "에 텍스처를 연결할 수 없습니다"); ok = false; }
      else if (i.type == MatType::Vec4 && spec->out == 's') widest = std::max(widest, v.width);
      args.push_back(v);
    }
    active_.erase(n.id);
    if (!ok) return false;
    auto conv = [&](size_t k, int w) {
      args[k].arg.as = w;
      return Convert(args[k], w);
    };
    const std::string name = n.node;
    int ow = spec->out == 'f' ? 1 : spec->out == '2' ? 2 : spec->out == '3' ? 3 : spec->out == '4' ? 4 : widest;
    std::string e;
    const int w = widest;
    if (name == "Constant") e = conv(0, w);
    else if (name == "TexCoord") e = target_ && Builtin("uv") ? Builtin("uv")->glsl : "vUV";
    else if (name == "Tiling") e = conv(0, 2) + " * " + conv(1, 2);
    else if (name == "Panner") e = conv(0, 2) + " + " + conv(1, 2) + " * " + conv(2, 1);
    else if (name == "Rotator") e = std::format("MatRotate({}, {}, {})", conv(0, 2), conv(1, 1), conv(2, 2));
    else if (name == "TextureSample") { e = std::format("texture({}, {}, uCounts.z)", args[0].expr, conv(1, 2)); ++out_.textureSamples; }
    else if (name == "NormalMap") { e = std::format("MatNormal(texture({}, {}, uCounts.z), {})", args[0].expr, conv(1, 2), conv(2, 1)); ++out_.textureSamples; }
    else if (name == "Add") e = conv(0, w) + " + " + conv(1, w);
    else if (name == "Subtract") e = conv(0, w) + " - " + conv(1, w);
    else if (name == "Multiply") e = conv(0, w) + " * " + conv(1, w);
    else if (name == "Divide") e = std::format("{} / max({}, {})", conv(0, w), conv(1, w), GlslType(w) == std::string("float") ? "1e-6" : std::format("{}(1e-6)", GlslType(w)));
    else if (name == "Lerp") e = std::format("mix({}, {}, {})", conv(0, w), conv(1, w), conv(2, 1));
    else if (name == "Clamp") e = std::format("clamp({}, {}, {})", conv(0, w), conv(1, 1), conv(2, 1));
    else if (name == "Saturate") e = std::format("clamp({}, 0.0, 1.0)", conv(0, w));
    else if (name == "Power") e = std::format("pow(max({}, {}(0.0)), {}({}))", conv(0, w), GlslType(w), GlslType(w), conv(1, 1));
    else if (name == "OneMinus") e = std::format("1.0 - {}", conv(0, w));
    else if (name == "Abs") e = std::format("abs({})", conv(0, w));
    else if (name == "Sin") e = std::format("sin({})", conv(0, w));
    else if (name == "Cos") e = std::format("cos({})", conv(0, w));
    else if (name == "Min") e = std::format("min({}, {})", conv(0, w), conv(1, w));
    else if (name == "Max") e = std::format("max({}, {})", conv(0, w), conv(1, w));
    else if (name == "Floor") e = std::format("floor({})", conv(0, w));
    else if (name == "Fract") e = std::format("fract({})", conv(0, w));
    else if (name == "Smoothstep") e = std::format("smoothstep({}, {}, {})", conv(1, 1), conv(2, 1), conv(0, w));
    else if (name == "Dot") e = std::format("dot({}, {})", conv(0, 3), conv(1, 3));
    else if (name == "Normalize") e = std::format("normalize({})", conv(0, 3));
    else if (name == "Time") e = target_ ? Builtin("time")->glsl : "MatTime()";
    else if (name == "Fresnel") e = std::format("MatFresnel({}, {})", conv(0, 1), conv(1, 1));
    else if (name == "Noise") e = std::format("MatNoise({} * {})", conv(0, 2), conv(1, 1));
    else if (name == "VertexColor") e = "vec4(1.0)";
    else if (name == "WorldPosition") e = target_ && Builtin("worldPos") ? Builtin("worldPos")->glsl : "vWorld";
    else { Err(n.id, "이 노드의 코드가 없습니다: " + name); return false; }
    code_ += std::format("  {} {} = {};\n", GlslType(ow), Id(n.id), e);
    ++out_.instructions;
    done_[n.id] = {Id(n.id), ow};
    if (target_) {
      MatStep step{n.id, name, ow, {}};
      for (Value& a : args) a.arg.width = a.width, step.args.push_back(a.arg);
      done_[n.id].arg.step = (int)steps_.size();
      steps_.push_back(std::move(step));
    }
    return true;
  }
};
} // namespace

const std::vector<MatNodeSpec>& MaterialNodeLibrary() {
  static const std::vector<MatNodeSpec> lib = BuildLibrary();
  return lib;
}
const MatNodeSpec* FindMaterialNode(const std::string& name) {
  for (const MatNodeSpec& n : MaterialNodeLibrary())
    if (n.name == name) return &n;
  return nullptr;
}

uint64_t HashText(std::string_view text) {
  uint64_t h = 1469598103934665603ull;
  for (unsigned char c : text) h = (h ^ c) * 1099511628211ull;
  return h;
}

bool ParseMatGraph(std::string_view text, MatGraph& out, std::string* error) {
  out = {};
  size_t at = 0;
  int lineNo = 0;
  while (at < text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string_view::npos) nl = text.size();
    std::string_view line = text.substr(at, nl - at);
    at = nl + 1;
    ++lineNo;
    if (line.find('{') == std::string_view::npos) continue;
    yyjson_doc* d = yyjson_read(line.data(), line.size(), 0);
    if (!d) {
      if (error) *error = std::format("{}번째 줄: JSON이 아닙니다", lineNo);
      return false;
    }
    yyjson_val* r = yyjson_doc_get_root(d);
    auto str = [&](const char* k) { const char* s = yyjson_get_str(yyjson_obj_get(r, k)); return s ? std::string(s) : std::string(); };
    auto textOf = [&](yyjson_val* v) -> std::string { // a string as written, a number or an array as text
      if (!v) return {};
      if (yyjson_is_str(v)) return yyjson_get_str(v);
      char* w = yyjson_val_write(v, 0, nullptr);
      std::string s = w ? w : "";
      std::free(w);
      return s;
    };
    if (!str("node").empty()) {
      MatGraphNode n;
      n.id = str("id");
      n.node = str("node");
      if (yyjson_val* in = yyjson_obj_get(r, "in"); in && yyjson_is_obj(in)) {
        size_t i, m;
        yyjson_val *k, *v;
        yyjson_obj_foreach(in, i, m, k, v) n.in[yyjson_get_str(k)] = textOf(v);
      }
      if (n.id.empty()) {
        if (error) *error = std::format("{}번째 줄: 노드에 id가 없습니다", lineNo);
        yyjson_doc_free(d);
        return false;
      }
      out.nodes.push_back(std::move(n));
    } else if (!str("out").empty()) out.outs[str("out")] = textOf(yyjson_obj_get(r, "from"));
    else if (!str("param").empty()) {
      MatGraphParam p;
      p.name = str("param");
      p.type = str("type");
      p.value = textOf(yyjson_obj_get(r, "value"));
      out.params.push_back(std::move(p));
    }
    yyjson_doc_free(d);
  }
  return true;
}


namespace {
// ---- expressions in inputs ("uv * 2", "saturate(a.r - 0.5)") ------------------------------------------------------------------
// An input text that is more than one value is turned into nodes before compiling (Add / Subtract / Multiply / Divide and the math nodes),
// so every target (the surface shader, lane B's bodies and CPU steps) gets them with no new case. + - * / ( ), unary -, and the calls
// sin cos abs floor fract saturate min max pow lerp clamp smoothstep normalize dot. A name keeps its meaning (a node id, a parameter,
// uv, time, with .xyzw / .rgba); a number, "#rrggbb" and [r,g,b] stay as they are.
class Expander {
public:
  Expander(MatGraph& g, std::vector<MatCompileError>& errors, std::map<std::string, std::string>& owners) : g_(g), errs_(errors), owners_(owners) {}
  void Run() {
    const size_t count = g_.nodes.size();
    for (size_t i = 0; i < count; ++i)
      for (auto& [pin, text] : std::map<std::string, std::string>(g_.nodes[i].in)) {
        std::string r;
        if (Expand(text, g_.nodes[i].id, r)) g_.nodes[i].in[pin] = r;
      }
    for (auto& [name, text] : std::map<std::string, std::string>(g_.outs)) {
      std::string r;
      if (Expand(text, "", r)) g_.outs[name] = r;
    }
  }

private:
  MatGraph& g_;
  std::vector<MatCompileError>& errs_;
  std::map<std::string, std::string>& owners_;
  std::string s_, owner_;
  size_t at_ = 0;
  int counter_ = 0;
  bool failed_ = false;

  static bool IsNumber(const std::string& t) {
    char* e = nullptr;
    std::strtod(t.c_str(), &e);
    return !t.empty() && e && *e == 0 && e != t.c_str();
  }
  bool Expand(const std::string& text, const std::string& owner, std::string& out) {
    std::string t = text;
    while (!t.empty() && t.front() == ' ') t.erase(0, 1);
    while (!t.empty() && t.back() == ' ') t.pop_back();
    if (t.empty() || IsNumber(t) || t.front() == '#' || t.front() == '[') return false;
    if (t.find_first_of("+-*/() ,") == std::string::npos) return false; // one name (maybe with a swizzle)
    s_ = t;
    owner_ = owner;
    at_ = 0;
    failed_ = false;
    std::string r = Sum();
    Skip();
    if (!failed_ && at_ != s_.size()) Fail("식을 읽을 수 없습니다: " + s_.substr(at_));
    if (failed_) return false;
    out = r;
    return true;
  }
  void Fail(const std::string& m) {
    if (failed_) return;
    failed_ = true;
    errs_.push_back({owner_, "식 오류 (" + s_ + "): " + m});
  }
  void Skip() { while (at_ < s_.size() && s_[at_] == ' ') ++at_; }
  bool Eat(char c) { Skip(); if (at_ < s_.size() && s_[at_] == c) { ++at_; return true; } return false; }
  std::string Make(const std::string& node, const std::vector<std::string>& args) {
    const MatNodeSpec* spec = FindMaterialNode(node);
    if (!spec || args.size() > spec->in.size()) { Fail(node + "에 맞지 않는 인수 개수"); return "0"; }
    MatGraphNode n;
    n.id = "xp" + std::to_string(counter_++);
    n.node = node;
    for (size_t i = 0; i < args.size(); ++i) n.in[spec->in[i].pin] = args[i];
    owners_[n.id] = owner_;
    g_.nodes.push_back(n);
    return n.id;
  }
  std::string Sum() {
    std::string l = Product();
    for (;;) {
      if (Eat('+')) l = Make("Add", {l, Product()});
      else if (Eat('-')) l = Make("Subtract", {l, Product()});
      else return l;
      if (failed_) return l;
    }
  }
  std::string Product() {
    std::string l = Unary();
    for (;;) {
      if (Eat('*')) l = Make("Multiply", {l, Unary()});
      else if (Eat('/')) l = Make("Divide", {l, Unary()});
      else return l;
      if (failed_) return l;
    }
  }
  std::string Unary() {
    if (Eat('-')) {
      const std::string v = Unary();
      return IsNumber(v) ? (v.front() == '-' ? v.substr(1) : "-" + v) : Make("Multiply", {v, "-1"});
    }
    return Primary();
  }
  std::string Primary() {
    Skip();
    if (failed_ || at_ >= s_.size()) { Fail("값이 빠졌습니다"); return "0"; }
    if (Eat('(')) {
      std::string v = Sum();
      if (!Eat(')')) Fail("닫는 괄호가 없습니다");
      return v;
    }
    const char c = s_[at_];
    if (c == '[') { // a vector literal, kept whole
      const size_t e = s_.find(']', at_);
      if (e == std::string::npos) { Fail("] 가 없습니다"); return "0"; }
      std::string v = s_.substr(at_, e - at_ + 1);
      at_ = e + 1;
      return v;
    }
    if (c == '#') {
      size_t e = at_ + 1;
      while (e < s_.size() && std::isxdigit((unsigned char)s_[e])) ++e;
      std::string v = s_.substr(at_, e - at_);
      at_ = e;
      return v;
    }
    if (std::isdigit((unsigned char)c) || c == '.') {
      size_t e = at_;
      while (e < s_.size() && (std::isdigit((unsigned char)s_[e]) || s_[e] == '.')) ++e;
      if (e < s_.size() && (s_[e] == 'e' || s_[e] == 'E') && e + 1 < s_.size() && (std::isdigit((unsigned char)s_[e + 1]) || ((s_[e + 1] == '-' || s_[e + 1] == '+') && e + 2 < s_.size() && std::isdigit((unsigned char)s_[e + 2])))) {
        e += 2;
        while (e < s_.size() && std::isdigit((unsigned char)s_[e])) ++e;
      }
      std::string v = s_.substr(at_, e - at_);
      at_ = e;
      return v;
    }
    if (std::isalpha((unsigned char)c) || c == '_') {
      size_t e = at_;
      while (e < s_.size() && (std::isalnum((unsigned char)s_[e]) || s_[e] == '_' || s_[e] == '.')) ++e;
      std::string name = s_.substr(at_, e - at_);
      at_ = e;
      Skip();
      if (at_ < s_.size() && s_[at_] == '(') { // a call
        static const std::map<std::string, std::string> fn = {
            {"sin", "Sin"}, {"cos", "Cos"}, {"abs", "Abs"}, {"floor", "Floor"}, {"fract", "Fract"}, {"saturate", "Saturate"}, {"min", "Min"},
            {"max", "Max"}, {"pow", "Power"}, {"lerp", "Lerp"}, {"mix", "Lerp"}, {"clamp", "Clamp"}, {"smoothstep", "Smoothstep"}, {"normalize", "Normalize"}, {"dot", "Dot"}};
        const auto it = fn.find(name);
        if (it == fn.end()) { Fail("모르는 함수: " + name); return "0"; }
        ++at_;
        std::vector<std::string> args;
        if (!Eat(')')) {
          do args.push_back(Sum()); while (!failed_ && Eat(','));
          if (!Eat(')')) Fail("닫는 괄호가 없습니다");
        }
        return failed_ ? "0" : Make(it->second, args);
      }
      return name;
    }
    Fail(std::string("읽을 수 없는 글자: ") + c);
    ++at_;
    return "0";
  }
};

// Expands the expressions of `g` into nodes. Errors of a node made here are reported on the node that holds the expression.
bool ExpandExpressions(MatGraph& g, std::vector<MatCompileError>& errors, std::map<std::string, std::string>& owners) {
  Expander(g, errors, owners).Run();
  return errors.empty();
}
void RemapErrors(std::vector<MatCompileError>& errors, const std::map<std::string, std::string>& owners) {
  for (MatCompileError& e : errors)
    if (auto it = owners.find(e.node); it != owners.end()) e.node = it->second;
}
} // namespace

namespace {
// The vertex movement of a graph (MAT-1): the WorldOffset output compiled for the vertex shader. Only nodes that need nothing of the
// pixel (no texture, no normal-dependent or pixel-only value) are allowed; an error lands on its node like any other.
bool CompileVertexOffset(const MatGraph& g, MatCompiled& out) {
  static const MatTarget target = [] {
    MatTarget t;
    t.outs = {{"WorldOffset", 3}};
    t.inputs = {{"uv", {"vtxUV", 2}}, {"time", {"MatTime()", 1}}, {"worldPos", {"vtxPos", 3}}, {"worldNormal", {"vtxNormal", 3}}};
    t.nodes = {"Constant", "TexCoord", "Tiling", "Panner", "Rotator", "Add", "Subtract", "Multiply", "Divide", "Lerp", "Clamp", "Saturate", "Power",
               "OneMinus", "Abs", "Sin", "Cos", "Min", "Max", "Floor", "Fract", "Smoothstep", "Dot", "Normalize", "Time", "Noise", "WorldPosition"};
    return t;
  }();
  MatGraph vg = g;
  vg.outs = {{"WorldOffset", g.outs.at("WorldOffset")}};
  const MatBody body = CompileMatBody(vg, target);
  if (!body.ok) {
    for (const MatCompileError& e : body.errors) out.errors.push_back({e.node, "정점 움직임: " + e.message});
    return false;
  }
  std::string fn = "// vertex movement (MAT-1): WorldOffset of the material graph\n";
  fn += "#define MAT_PARAM_BASE int(uObjects[int(aObject + 0.5)].lightmap.z + 0.5)\n";
  fn += "layout(std430, binding = 12) readonly buffer MatParams3D { vec4 uMatP[]; };\n";
  fn += "vec4 MatParam(int i) { return uMatP[MAT_PARAM_BASE + 1 + i]; }\n";
  fn += "float MatTime() { return uMatP[MAT_PARAM_BASE].x; }\n";
  fn += MatMathPrelude();
  fn += "vec3 EvalWorldOffset(vec3 vtxPos, vec3 vtxNormal, vec2 vtxUV) {\n" + body.code + "  return " + body.outs.at("WorldOffset") + ";\n}\n";
  out.vertexFn = std::move(fn);
  return true;
}
} // namespace

MatCompiled CompileMatGraph(const MatGraph& gIn) {
  MatGraph g = gIn;
  std::map<std::string, std::string> owners;
  MatCompiled bad;
  if (!ExpandExpressions(g, bad.errors, owners)) return bad;
  if (g.Empty()) { // no outputs: not a graph material
    bad.errors.push_back({"", "출력이 없습니다 (out 줄)"});
    return bad;
  }
  std::set<std::string> ids;
  for (const MatGraphNode& n : g.nodes)
    if (!ids.insert(n.id).second) bad.errors.push_back({n.id, "같은 id가 둘 이상 있습니다"});
  if (!bad.errors.empty()) return bad;
  // MAT-1: the vertex outputs leave the surface compile, so a graph without them gives the same GLSL and hash as before
  const bool hasOffset = g.outs.count("WorldOffset") > 0;
  const std::string maxText = g.outs.count("MaxOffset") ? g.outs.at("MaxOffset") : std::string();
  MatGraph surf = g;
  surf.outs.erase("WorldOffset");
  surf.outs.erase("MaxOffset");
  if (surf.Empty()) { // only vertex outputs: the standard look
    surf.outs["BaseColor"] = "[0.8,0.8,0.8]";
  }
  MatCompiled r = Compiler(surf).Run();
  RemapErrors(r.errors, owners);
  if (hasOffset || !maxText.empty()) {
    MatCompiled vr;
    if (hasOffset) {
      CompileVertexOffset(g, vr);
      RemapErrors(vr.errors, owners);
    }
    if (!maxText.empty()) {
      char* e = nullptr;
      const double v = std::strtod(maxText.c_str(), &e);
      if (!e || *e || e == maxText.c_str() || v < 0) vr.errors.push_back({"", "MaxOffset은 0 이상의 숫자여야 합니다 (미터)"});
      else r.maxOffset = (float)v;
      if (!hasOffset) r.warnings.push_back("MaxOffset만 있고 WorldOffset이 없습니다");
    }
    for (MatCompileError& e : vr.errors) r.errors.push_back(std::move(e));
    if (!vr.vertexFn.empty()) {
      r.vertexFn = std::move(vr.vertexFn);
      if (r.maxOffset <= 0) r.warnings.push_back("WorldOffset이 있는데 MaxOffset이 없습니다: 물체의 경계가 움직임을 따라가지 않아 가장자리에서 잘릴 수 있습니다");
    }
    if (!r.errors.empty()) r.ok = false, r.surfaceFn.clear(), r.vertexFn.clear(), r.hash = 0;
    else if (!r.vertexFn.empty()) r.hash = HashText(r.surfaceFn + "\n//vertex\n" + r.vertexFn); // the shader cache key covers both
  }
  return r;
}

MatBody CompileMatBody(const MatGraph& gIn, const MatTarget& target) {
  MatGraph g = gIn;
  std::map<std::string, std::string> owners;
  MatBody bad;
  if (!ExpandExpressions(g, bad.errors, owners)) return bad;
  std::set<std::string> ids;
  for (const MatGraphNode& n : g.nodes)
    if (!ids.insert(n.id).second) bad.errors.push_back({n.id, "같은 id가 둘 이상 있습니다"});
  if (g.Empty()) bad.errors.push_back({"", "출력이 없습니다 (out 줄)"});
  if (!bad.errors.empty()) return bad;
  MatBody r = Compiler(g, &target).RunBody();
  RemapErrors(r.errors, owners);
  return r;
}

std::string MatMathPrelude() { return Compiler::Helpers(); }
} // namespace bdg

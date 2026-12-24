#include "RHI/GlslEs.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <format>
#include <map>
#include <regex>

namespace bdg {
namespace {
struct Member { std::string type, name; int texels = 1; };

int TexelsOf(const std::string& t) {
  if (t == "mat4") return 4;
  if (t == "vec4" || t == "uvec4" || t == "ivec4") return 1;
  return 1; // vec2 / vec3 / float / int / uint: not packed tighter, one texel each (the host writes vec4-sized elements for structs)
}

// "struct Name { type a; type b; };" -> members; false when not found or a member type is unknown
bool FindStruct(const std::string& src, const std::string& name, std::vector<Member>& out) {
  const std::regex re("struct\\s+" + name + "\\s*\\{([^}]*)\\}");
  std::smatch m;
  if (!std::regex_search(src, m, re)) return false;
  const std::string body = m[1];
  const std::regex mem("(\\w+)\\s+(\\w+)\\s*;");
  for (auto it = std::sregex_iterator(body.begin(), body.end(), mem); it != std::sregex_iterator(); ++it) {
    Member x{(*it)[1], (*it)[2]};
    if (x.type != "vec4" && x.type != "mat4") return false;
    x.texels = TexelsOf(x.type);
    out.push_back(x);
  }
  return !out.empty();
}

// the text of `src` from `open` (an index of '[') to its matching ']'
size_t MatchBracket(const std::string& src, size_t open) {
  int depth = 0;
  for (size_t i = open; i < src.size(); ++i) {
    if (src[i] == '[') ++depth;
    else if (src[i] == ']' && --depth == 0) return i;
  }
  return std::string::npos;
}

// "name[expr]" -> "name_Get(expr)" everywhere (whole-word name)
void RewriteIndexing(std::string& src, const std::string& name) {
  size_t at = 0;
  while ((at = src.find(name, at)) != std::string::npos) {
    const bool wordStart = at == 0 || !(std::isalnum((unsigned char)src[at - 1]) || src[at - 1] == '_');
    size_t after = at + name.size();
    if (!wordStart || after >= src.size() || src[after] != '[') { at = after; continue; }
    const size_t close = MatchBracket(src, after);
    if (close == std::string::npos) break;
    src.replace(close, 1, ")");
    src.replace(after, 1, "(");
    src.replace(at, name.size(), name + "_Get");
    at = after + 4;
  }
}

std::string FetchFn(int slot) {
  return std::format("uvec4 SBFetch{}(int t) {{ return texelFetch(uSB{}, ivec2(t & {}, t >> 11), 0); }}\n", slot, slot, kStorageTexWidth - 1);
}

// "texture*(name, ...)" calls on a sampler that does not exist in ES -> vec4(0.0)
void ReplaceSamplerCalls(std::string& src, const std::string& name) {
  static const char* fns[] = {"textureLod", "textureGrad", "texelFetch", "textureSize", "texture"};
  for (size_t at = 0; at < src.size();) {
    size_t best = std::string::npos;
    size_t fnLen = 0;
    bool isSize = false;
    for (const char* fn : fns) {
      const std::string head = std::string(fn) + "(";
      for (size_t p = src.find(head, at); p != std::string::npos; p = src.find(head, p + 1)) {
        if (p > 0 && (std::isalnum((unsigned char)src[p - 1]) || src[p - 1] == '_')) continue;
        size_t q = p + head.size();
        while (q < src.size() && std::isspace((unsigned char)src[q])) ++q;
        if (src.compare(q, name.size(), name) == 0 && !(q + name.size() < src.size() && (std::isalnum((unsigned char)src[q + name.size()]) || src[q + name.size()] == '_'))) {
          if (p < best) { best = p; fnLen = head.size(); isSize = std::strcmp(fn, "textureSize") == 0; }
          break;
        }
      }
    }
    if (best == std::string::npos) return;
    int depth = 1;
    size_t e = best + fnLen;
    for (; e < src.size() && depth > 0; ++e) {
      if (src[e] == '(') ++depth;
      else if (src[e] == ')') --depth;
    }
    const char* zero = isSize ? "ivec2(1)" : "vec4(0.0)";
    src.replace(best, e - best, zero);
    at = best + std::strlen(zero);
  }
}
// samplerCubeArray -> samplerCube: "fn(name, vec4(dir, layer), ...)" becomes "fn(name, dir, ...)", the first cube (the sky probe) is all there is
void CubeArrayToCube(std::string& src, const std::string& name) {
  const std::string key = name + ",";
  for (size_t at = 0;;) {
    size_t p = src.find(key, at);
    if (p == std::string::npos) return;
    at = p + key.size();
    if (p > 0 && (std::isalnum((unsigned char)src[p - 1]) || src[p - 1] == '_')) continue;
    size_t q = at;
    while (q < src.size() && std::isspace((unsigned char)src[q])) ++q;
    if (src.compare(q, 5, "vec4(") != 0) continue;
    const size_t open = q + 5;
    int depth = 1;
    size_t comma = std::string::npos, e = open;
    for (; e < src.size() && depth > 0; ++e) {
      if (src[e] == '(') ++depth;
      else if (src[e] == ')') --depth;
      else if (src[e] == ',' && depth == 1 && comma == std::string::npos) comma = e;
    }
    if (comma == std::string::npos) continue;
    src.replace(q, e - q, src.substr(open, comma - open)); // e is one past the closing paren
    at = q;
  }
}
} // namespace

EsShader TranslateGlslToEs(const std::string& in, int storageUnitBase) { return TranslateGlslToEs(in, storageUnitBase, {}); }

EsShader TranslateGlslToEs(const std::string& in, int storageUnitBase, const std::vector<std::string>& zeroStorage) {
  EsShader r;
  std::string src = in;
  if (src.find("local_size_x") != std::string::npos) { r.ok = false; r.error = "compute shaders have no ES 3.0 form"; return r; }
  if (src.find("writeonly") != std::string::npos || (src.find("buffer ") != std::string::npos && src.find("readonly") == std::string::npos &&
                                                      std::regex_search(src, std::regex("layout\\s*\\([^)]*\\)\\s*buffer\\s")))) {
    r.ok = false;
    r.error = "writable storage buffers have no ES 3.0 form";
    return r;
  }
  // version + precisions
  const std::regex version("#version\\s+450(\\s+core)?");
  if (!std::regex_search(src, version)) { r.ok = false; r.error = "not a #version 450 shader"; return r; }
  src = std::regex_replace(src, version,
                           "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp sampler3D;\n"
                           "precision highp samplerCube;\nprecision highp sampler2DShadow;\nprecision highp usampler2D;");
  // samplers: layout(binding = N) uniform <type> name;   (also layout(binding = N, ...))
  {
    const std::regex re("layout\\s*\\(\\s*binding\\s*=\\s*(\\d+)\\s*\\)\\s*uniform\\s+(\\w+)\\s+(\\w+)\\s*;");
    std::string out;
    auto last = src.cbegin();
    for (auto it = std::sregex_iterator(src.begin(), src.end(), re); it != std::sregex_iterator(); ++it) {
      out.append(last, src.cbegin() + it->position());
      out += "uniform " + (*it)[2].str() + " " + (*it)[3].str() + ";";
      r.samplers.push_back({(*it)[3], std::stoi((*it)[1])});
      last = src.cbegin() + it->position() + it->length();
    }
    out.append(last, src.cend());
    src = out;
  }
  // ES 3.0 allows layout(location) only on vertex inputs and fragment outputs: the stage-to-stage variables are matched by name
  {
    const bool vertex = src.find("gl_Position") != std::string::npos;
    src = std::regex_replace(src, std::regex(vertex ? "layout\\s*\\(\\s*location\\s*=\\s*\\d+\\s*\\)\\s*(flat\\s+)?out\\s" : "layout\\s*\\(\\s*location\\s*=\\s*\\d+\\s*\\)\\s*(flat\\s+)?in\\s"),
                             vertex ? "$1out " : "$1in ");
  }
  // cubemap arrays are not in ES 3.0 (GI tier 0 probes): they become one cube, the sky probe
  {
    const std::regex re("uniform\\s+samplerCubeArray\\s+(\\w+)\\s*;");
    std::vector<std::string> names;
    for (auto it = std::sregex_iterator(src.begin(), src.end(), re); it != std::sregex_iterator(); ++it) names.push_back((*it)[1]);
    for (const std::string& n : names) {
      src = std::regex_replace(src, std::regex("uniform\\s+samplerCubeArray\\s+" + n + "\\s*;"), "uniform samplerCube " + n + ";");
      CubeArrayToCube(src, n);
    }
  }
  // 2D samplers the caller switched off (WebGL2 guarantees only 16 texture units per stage): reads give vec4(0.0)
  for (const std::string& n : zeroStorage) {
    const std::regex re("uniform\\s+(?:highp\\s+|mediump\\s+|lowp\\s+)?sampler2D\\s+" + n + "\\s*;[^\\n]*");
    if (!std::regex_search(src, re)) continue;
    src = std::regex_replace(src, re, "");
    ReplaceSamplerCalls(src, n);
    std::erase_if(r.samplers, [&](const auto& p) { return p.first == n; });
  }
  // uniform blocks: layout(std140, binding = N) uniform Name {
  {
    const std::regex re("layout\\s*\\(\\s*(std140|std430|shared|packed)\\s*,\\s*binding\\s*=\\s*(\\d+)\\s*\\)\\s*uniform\\s+(\\w+)\\s*\\{");
    std::string out;
    auto last = src.cbegin();
    for (auto it = std::sregex_iterator(src.begin(), src.end(), re); it != std::sregex_iterator(); ++it) {
      out.append(last, src.cbegin() + it->position());
      out += "layout(std140) uniform " + (*it)[3].str() + " {";
      r.blocks.push_back({(*it)[3], std::stoi((*it)[2])});
      last = src.cbegin() + it->position() + it->length();
    }
    out.append(last, src.cend());
    src = out;
  }
  // read-only storage blocks -> data textures
  {
    const std::regex re("layout\\s*\\(\\s*std430\\s*,\\s*binding\\s*=\\s*(\\d+)\\s*\\)\\s*readonly\\s+buffer\\s+(\\w+)\\s*\\{\\s*(\\w+)\\s+(\\w+)\\s*\\[\\s*\\]\\s*;\\s*\\}\\s*;");
    std::vector<std::smatch> found;
    std::string work = src;
    for (auto it = std::sregex_iterator(src.begin(), src.end(), re); it != std::sregex_iterator(); ++it) found.push_back(*it); // the matches point into src, because work changes below
    // from the back, so earlier positions stay valid
    for (size_t k = found.size(); k-- > 0;) {
      const std::smatch& m = found[k];
      const int slot = std::stoi(m[1]);
      const std::string type = m[3], name = m[4];
      if (std::find(zeroStorage.begin(), zeroStorage.end(), name) != zeroStorage.end()) { // feature off: reads give zeros, no texture
        std::string zero = type == "vec4" ? "vec4(0.0)" : type == "mat4" ? "mat4(0.0)" : type == "uint" ? "0u" : type == "int" ? "0" : type == "float" ? "0.0" : "";
        if (zero.empty()) { r.ok = false; r.error = "storage element type " + type + " cannot be switched off"; return r; }
        work.replace((size_t)m.position(), (size_t)m.length(), std::format("{} {}_Get(int) {{ return {}; }}\n{} {}_Get(uint) {{ return {}; }}\n", type, name, zero, type, name, zero));
        r.zeroed.push_back(name);
        continue;
      }
      std::string getter = std::format("uniform highp usampler2D uSB{};\n", slot) + FetchFn(slot);
      auto f = [&](const std::string& t) { return std::format("uintBitsToFloat(SBFetch{}({}))", slot, t); };
      if (type == "vec4") getter += std::format("vec4 {}_Get(int i) {{ return {}; }}\n", name, f("i"));
      else if (type == "mat4") getter += std::format("mat4 {}_Get(int i) {{ return mat4({}, {}, {}, {}); }}\n", name, f("i * 4"), f("i * 4 + 1"), f("i * 4 + 2"), f("i * 4 + 3"));
      else if (type == "uint") getter += std::format("uint {}_Get(int i) {{ return SBFetch{}(i >> 2)[i & 3]; }}\n", name, slot);
      else if (type == "int") getter += std::format("int {}_Get(int i) {{ return int(SBFetch{}(i >> 2)[i & 3]); }}\n", name, slot);
      else if (type == "float") getter += std::format("float {}_Get(int i) {{ return uintBitsToFloat(SBFetch{}(i >> 2)[i & 3]); }}\n", name, slot);
      else {
        std::vector<Member> members;
        if (!FindStruct(work, type, members)) { r.ok = false; r.error = "storage element type " + type + " is not vec4 / mat4 / uint / int / float / a struct of vec4 and mat4"; return r; }
        int stride = 0;
        for (const Member& x : members) stride += x.texels;
        std::string body, args;
        int at = 0;
        for (const Member& x : members) {
          std::string e = x.type == "mat4" ? std::format("mat4({}, {}, {}, {})", f(std::format("b + {}", at)), f(std::format("b + {}", at + 1)), f(std::format("b + {}", at + 2)), f(std::format("b + {}", at + 3)))
                                           : f(std::format("b + {}", at));
          args += (args.empty() ? "" : ", ") + e;
          at += x.texels;
        }
        getter += std::format("{} {}_Get(int i) {{ int b = i * {}; return {}({}); }}\n", type, name, stride, type, args);
      }
      getter += std::format("{} {}_Get(uint i) {{ return {}_Get(int(i)); }}\n", type, name, name); // GLSL 450 converts uint indices implicitly
      work.replace((size_t)m.position(), (size_t)m.length(), getter);
      r.storage.push_back({slot, name, std::format("uSB{}", slot)});
    }
    src = work;
    for (const EsStorage& s : r.storage) RewriteIndexing(src, s.name);
    for (const std::string& n : r.zeroed) RewriteIndexing(src, n);
  }
  (void)storageUnitBase;
  r.source = src;
  return r;
}
} // namespace bdg

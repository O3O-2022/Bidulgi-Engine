#include "RHI/GlslEs.h"
#include <cctype>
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
} // namespace

EsShader TranslateGlslToEs(const std::string& in, int storageUnitBase) {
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
      work.replace((size_t)m.position(), (size_t)m.length(), getter);
      r.storage.push_back({slot, name, std::format("uSB{}", slot)});
    }
    src = work;
    for (const EsStorage& s : r.storage) RewriteIndexing(src, s.name);
  }
  (void)storageUnitBase;
  r.source = src;
  return r;
}
} // namespace bdg

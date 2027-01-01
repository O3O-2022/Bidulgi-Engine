#include "Render3D/MaterialGraphDoc.h"
#include "Render3D/MaterialGraph.h"
#include <yyjson.h>
#include <algorithm>
#include <cstdlib>
#include <format>

namespace bdg {
namespace {
const std::vector<const char*> kOutputs = {"BaseColor", "Metallic", "Roughness", "Normal", "Emissive", "Opacity", "AO", "ClearCoat", "ClearCoatRoughness", "Subsurface", "SubsurfaceColor",
    "Sheen", "SheenColor", "SheenRoughness", "Anisotropy", "AnisotropyAngle", "WorldOffset", "MaxOffset"};
const std::vector<const char*> kParticleOutputs = {"Position", "Velocity", "Color", "Size"}; // "Mat.Particle" (VFX/VfxGraphDoc)
std::string Quote(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') o += '\\', o += (char)c;
    else if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
    else o += (char)c;
  }
  return o + "\"";
}
// an input text as the file writes it: a number stays a number, an array stays an array, the rest is a string
std::string JsonValue(const std::string& t) {
  char* e = nullptr;
  std::strtod(t.c_str(), &e);
  if (!t.empty() && e && *e == 0 && e != t.c_str()) return t;
  if (!t.empty() && t.front() == '[' && t.back() == ']') return t;
  return Quote(t);
}
} // namespace

bool IsMaterialOp(const std::string& op) { return op.rfind("Mat.", 0) == 0; }

std::shared_ptr<Graph> MaterialTextToGraph(const std::string& text, std::string* preamble) {
  auto g = std::make_shared<Graph>();
  std::string pre;
  GraphNode out;
  out.id = "out";
  out.op = "Mat.Output";
  out.x = 900;
  out.y = 0;
  out.hasPos = true;
  bool outPos = false;
  float nextY = 0;
  size_t at = 0;
  while (at < text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) nl = text.size();
    const std::string line = text.substr(at, nl - at);
    at = nl + 1;
    yyjson_doc* d = line.find('{') == std::string::npos ? nullptr : yyjson_read(line.data(), line.size(), YYJSON_READ_ALLOW_COMMENTS);
    yyjson_val* r = d ? yyjson_doc_get_root(d) : nullptr;
    auto str = [&](const char* k) { const char* s = r ? yyjson_get_str(yyjson_obj_get(r, k)) : nullptr; return s ? std::string(s) : std::string(); };
    auto textOf = [&](yyjson_val* v) -> std::string {
      if (!v) return {};
      if (yyjson_is_str(v)) return yyjson_get_str(v);
      char* w = yyjson_val_write(v, 0, nullptr);
      std::string s = w ? w : "";
      std::free(w);
      return s;
    };
    if (r && !str("node").empty() && !str("id").empty()) {
      GraphNode n;
      n.id = str("id");
      n.op = "Mat." + str("node");
      if (yyjson_val* in = yyjson_obj_get(r, "in"); in && yyjson_is_obj(in)) {
        size_t i, m;
        yyjson_val *k, *v;
        yyjson_obj_foreach(in, i, m, k, v) {
          GraphNodeIn x;
          x.pin = yyjson_get_str(k);
          x.text = textOf(v);
          n.in.push_back(std::move(x));
        }
      }
      if (yyjson_val* p = yyjson_obj_get(r, "pos"); p && yyjson_is_arr(p) && yyjson_arr_size(p) >= 2) {
        n.x = (float)yyjson_get_num(yyjson_arr_get(p, 0));
        n.y = (float)yyjson_get_num(yyjson_arr_get(p, 1));
        n.hasPos = true;
      } else {
        n.x = 40;
        n.y = nextY;
        n.hasPos = true;
        nextY += 130;
      }
      g->nodes.push_back(std::move(n));
    } else if (r && !str("out").empty()) {
      GraphNodeIn x;
      x.pin = str("out");
      x.text = textOf(yyjson_obj_get(r, "from"));
      out.in.push_back(std::move(x));
    } else if (r && yyjson_obj_get(r, "out") && str("out").empty()) { // {"out":"","pos":[x,y]}: where the output node sits (the renderer skips it)
      if (yyjson_val* p = yyjson_obj_get(r, "pos"); p && yyjson_is_arr(p) && yyjson_arr_size(p) >= 2) {
        out.x = (float)yyjson_get_num(yyjson_arr_get(p, 0));
        out.y = (float)yyjson_get_num(yyjson_arr_get(p, 1));
        outPos = true;
      }
    } else if (!line.empty() || at <= text.size()) pre += line + "\n";
    if (d) yyjson_doc_free(d);
  }
  while (pre.size() >= 2 && pre[pre.size() - 1] == '\n' && pre[pre.size() - 2] == '\n') pre.pop_back();
  if (pre == "\n") pre.clear();
  (void)outPos;
  g->nodes.push_back(std::move(out));
  g->Validate();
  if (preamble) *preamble = pre;
  return g;
}

std::string GraphToMaterialText(const Graph& g, const std::string& preamble) {
  std::string o = preamble;
  if (!o.empty() && o.back() != '\n') o += '\n';
  const GraphNode* out = nullptr;
  for (const GraphNode& n : g.nodes) {
    if (n.op == "Mat.Output" || n.op == "Mat.Particle") { out = &n; continue; }
    if (!IsMaterialOp(n.op) || !n.raw.empty()) continue;
    o += std::format("{{\"id\":{},\"node\":{}", Quote(n.id), Quote(n.op.substr(4)));
    if (!n.in.empty()) {
      o += ",\"in\":{";
      for (size_t i = 0; i < n.in.size(); ++i) o += std::format("{}{}:{}", i ? "," : "", Quote(n.in[i].pin), JsonValue(n.in[i].text));
      o += "}";
    }
    if (n.hasPos) o += std::format(",\"pos\":[{},{}]", (int)std::lround(n.x), (int)std::lround(n.y));
    o += "}\n";
  }
  if (out) {
    for (const char* name : out->op == "Mat.Particle" ? kParticleOutputs : kOutputs)
      if (const GraphNodeIn* in = out->Input(name); in && !in->text.empty()) o += std::format("{{\"out\":{},\"from\":{}}}\n", Quote(name), JsonValue(in->text));
    o += std::format("{{\"out\":\"\",\"pos\":[{},{}]}}\n", (int)std::lround(out->x), (int)std::lround(out->y));
  }
  return o;
}

int CheckMaterialGraph(Graph& g, const std::string& preamble) {
  MatGraph mg;
  const std::string text = GraphToMaterialText(g, preamble);
  std::string err;
  if (!ParseMatGraph(text, mg, &err)) return 0;
  const MatCompiled c = CompileMatGraph(mg);
  int n = 0;
  for (const MatCompileError& e : c.errors) {
    GraphNode* node = g.Find(e.node.empty() ? "out" : e.node);
    if (!node) node = g.Find("out");
    if (node && node->error.empty()) {
      node->error = e.message;
      g.problems.push_back(std::format("node {}: {}", node->id, e.message));
    }
    ++n;
  }
  return n;
}
} // namespace bdg

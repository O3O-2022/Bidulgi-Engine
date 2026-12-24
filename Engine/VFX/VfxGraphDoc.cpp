#include "VFX/VfxGraphDoc.h"
#include "Anim/AnimAssets.h"
#include "Render3D/MaterialGraphDoc.h"
#include "VFX/VfxAsset.h"
#include "VFX/VfxGraph.h"
#include <yyjson.h>
#include <algorithm>
#include <cstdlib>
#include <format>
#include <map>
#include <vector>

namespace bdg {
namespace {
std::string Json(yyjson_val* v) {
  char* w = yyjson_val_write(v, 0, nullptr);
  std::string s = w ? w : "null";
  std::free(w);
  return s;
}
using Doc = std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)>;
Doc Read(const std::string& s) { return Doc(yyjson_read(s.data(), s.size(), YYJSON_READ_ALLOW_COMMENTS), yyjson_doc_free); }

bool Split(const std::string& key, std::string& path, int& emitter, int& module) {
  const size_t hash = key.rfind('#'), dot = key.find('.', hash == std::string::npos ? 0 : hash);
  if (hash == std::string::npos || dot == std::string::npos) return false;
  path = key.substr(0, hash);
  emitter = std::atoi(key.c_str() + hash + 1);
  module = std::atoi(key.c_str() + dot + 1);
  return true;
}
bool Load(const std::string& path, vfx::EffectDef& d, std::string* error) {
  std::string text, err;
  if (!AnimAssets::Instance().Read(path, text)) {
    if (error) *error = "cannot read " + path;
    return false;
  }
  vfx::ParseEffect(text, d, nullptr, &err);
  return true;
}
vfx::Module* Find(vfx::EffectDef& d, int emitter, int module, const std::string* graph) {
  vfx::Module* at = nullptr;
  if (emitter >= 0 && emitter < (int)d.emitters.size() && module >= 0 && module < (int)d.emitters[emitter].modules.size() &&
      d.emitters[emitter].modules[module].kind == vfx::Kind::Custom)
    at = &d.emitters[emitter].modules[module];
  if (!graph || (at && at->graph == *graph)) return at;
  for (vfx::EmitterDef& e : d.emitters)
    for (vfx::Module& m : e.modules)
      if (m.kind == vfx::Kind::Custom && m.graph == *graph) return &m;
  return at;
}
// the module's graph as material graph lines; nodes without a position are laid out by how far from the inputs they are
std::string Lines(const std::string& graph) {
  const Doc doc = Read("{" + graph + "}");
  yyjson_val* root = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
  yyjson_val *nodes = root ? yyjson_obj_get(root, "nodes") : nullptr, *outs = root ? yyjson_obj_get(root, "out") : nullptr;
  std::string lines;
  std::map<std::string, int> depth;
  std::map<int, int> rows;
  int deepest = 0;
  size_t i, n;
  yyjson_val* v;
  yyjson_arr_foreach(nodes, i, n, v) {
    std::string line = Json(v);
    int d = 0;
    if (yyjson_val* in = yyjson_obj_get(v, "in")) {
      size_t a, b;
      yyjson_val *k, *x;
      yyjson_obj_foreach(in, a, b, k, x)
        if (const char* s = yyjson_get_str(x))
          if (auto it = depth.find(std::string(s).substr(0, std::string(s).find('.'))); it != depth.end()) d = std::max(d, it->second + 1);
    }
    const char* id = yyjson_get_str(yyjson_obj_get(v, "id"));
    if (id) depth[id] = d;
    deepest = std::max(deepest, d);
    if (!yyjson_obj_get(v, "pos") && !line.empty() && line.back() == '}') line.insert(line.size() - 1, std::format(",\"pos\":[{},{}]", 40 + d * 260, rows[d]++ * 140));
    lines += line + "\n";
  }
  yyjson_val* k;
  yyjson_obj_foreach(outs, i, n, k, v) lines += std::format("{{\"out\":\"{}\",\"from\":{}}}\n", yyjson_get_str(k), Json(v));
  yyjson_val* at = root ? yyjson_obj_get(root, "outPos") : nullptr;
  lines += std::format("{{\"out\":\"\",\"pos\":{}}}\n", at ? Json(at) : std::format("[{},0]", 40 + (deepest + 1) * 260));
  return lines;
}
} // namespace

bool IsVfxGraphKey(const std::string& key) { return key.find(".vfx#") != std::string::npos; }
std::string VfxGraphKey(const std::string& vfxPath, int emitter, int module) { return std::format("{}#{}.{}", vfxPath, emitter, module); }
std::string VfxGraphPath(const std::string& key) { return key.substr(0, key.rfind('#')); }

bool ReadVfxGraph(const std::string& key, std::string& graph, std::string* error) {
  std::string path;
  int e = 0, m = 0;
  vfx::EffectDef d;
  if (!Split(key, path, e, m) || !Load(path, d, error)) return false;
  const vfx::Module* at = Find(d, e, m, nullptr);
  if (!at) {
    if (error) *error = "no Custom module at " + key;
    return false;
  }
  graph = at->graph;
  return true;
}

bool WriteVfxGraph(const std::string& key, const std::string& previous, const std::string& next, std::string* error) {
  std::string path;
  int e = 0, m = 0;
  vfx::EffectDef d;
  if (!Split(key, path, e, m) || !Load(path, d, error)) return false;
  vfx::Module* at = Find(d, e, m, &previous);
  if (!at) {
    if (error) *error = "the Custom module is gone from " + path;
    return false;
  }
  at->graph = next;
  at->raw.clear(); // the rest of the file stays byte for byte
  return AnimAssets::Instance().Write(path, vfx::SaveEffect(d), error);
}

std::shared_ptr<Graph> VfxGraphToNodes(const std::string& graph, const std::string& key) {
  auto g = MaterialTextToGraph(Lines(graph), nullptr);
  if (GraphNode* out = g->Find("out")) out->op = "Mat.Particle";
  CheckVfxGraph(*g, key);
  return g;
}

std::string NodesToVfxGraph(const Graph& g) {
  const std::string lines = GraphToMaterialText(g, "");
  std::string nodes, outs, at;
  size_t start = 0;
  while (start < lines.size()) {
    size_t end = lines.find('\n', start);
    if (end == std::string::npos) end = lines.size();
    const std::string line = lines.substr(start, end - start);
    start = end + 1;
    const Doc doc = Read(line);
    yyjson_val* r = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
    if (!r) continue;
    const char* out = yyjson_get_str(yyjson_obj_get(r, "out"));
    if (out && *out) outs += std::format("{}\"{}\":{}", outs.empty() ? "" : ",", out, Json(yyjson_obj_get(r, "from")));
    else if (out) {
      if (yyjson_val* p = yyjson_obj_get(r, "pos")) at = Json(p);
    } else nodes += (nodes.empty() ? "" : ",") + line;
  }
  return "\"nodes\":[" + nodes + "],\"out\":{" + outs + "}" + (at.empty() ? "" : ",\"outPos\":" + at);
}

int CheckVfxGraph(Graph& g, const std::string& key) {
  std::vector<vfx::Param> params; // the effect's parameters are inputs too
  std::string path;
  int emitter = 0, module = 0;
  if (vfx::EffectDef d; Split(key, path, emitter, module) && Load(path, d, nullptr)) params = d.params;
  std::vector<MatCompileError> errors;
  vfx::CompileCustom(GraphToMaterialText(g, ""), errors, params);
  for (const MatCompileError& e : errors) {
    GraphNode* node = g.Find(e.node.empty() ? "out" : e.node);
    if (!node) node = g.Find("out");
    if (node && node->error.empty()) {
      node->error = e.message;
      g.problems.push_back(std::format("node {}: {}", node->id, e.message));
    }
  }
  return (int)errors.size();
}
} // namespace bdg

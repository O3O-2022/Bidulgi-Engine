#include "Graph/GraphDoc.h"
#include "AI/BtGraphDoc.h"
#include "Render3D/MaterialGraphDoc.h"
#include "VFX/VfxGraphDoc.h"
#include "Core/Utf8Path.h"
#include <algorithm>
#include <filesystem>
#include <format>
#include <yyjson.h>

namespace bdg {
namespace {
// The header and parameter lines of a material may change outside the graph (the Details panel edits parameter values in the file): the document
// takes them from the file again before it checks or writes, so an edit of the graph never puts old values back.
void RefreshMaterialPreamble(GraphDoc& d) {
  std::string text;
  if (d.file.empty() || !ReadTextU8(d.file, text)) return;
  std::string pre;
  MaterialTextToGraph(text, &pre);
  if (!pre.empty()) d.preamble = pre;
}
} // namespace


namespace {
std::string Q(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"') o += "\\\"";
    else if (c == '\\') o += "\\\\";
    else if (c == '\n') o += "\\n";
    else if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
    else o += (char)c;
  }
  return o + "\"";
}

bool ApplyGraphCommand(Scene&, Command& cmd, Command& inv, std::string* error) {
  auto fail = [&](std::string why) {
    if (error) *error = "graph: " + std::move(why);
    return false;
  };
  std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(cmd.args.data(), cmd.args.size(), 0), yyjson_doc_free);
  yyjson_val* a = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
  if (!a) return fail("bad arguments");
  auto str = [&](const char* k) {
    const char* s = yyjson_get_str(yyjson_obj_get(a, k));
    return std::string(s ? s : "");
  };
  GraphDoc* d = GraphDocs::Instance().Get(str("doc"));
  if (!d) return fail("graph \"" + str("doc") + "\" is not open");
  if (yyjson_val* vv = yyjson_obj_get(a, "vars")) { // GX-2: the graph's variables, all at once ({"name":{"type":..,"default":..}})
    if (d->safeMode) return fail("this graph is open in safe mode (its last open crashed): read-only");
    const char* text = yyjson_get_str(vv);
    const std::string json = text && *text ? text : "{}";
    const auto parsed = Graph::Parse("{\"v\":1,\"vars\":" + json + "}\n");
    if (!parsed || !parsed->problems.empty()) return fail("bad vars: " + json);
    const std::string old = GraphDocs::VarsJson(*d->graph);
    d->graph->vars = parsed->vars;
    d->graph->Validate();
    if (d->behavior) CheckBtGraph(*d->graph);
    else if (d->vfx) CheckVfxGraph(*d->graph, d->key);
    else if (d->material) { RefreshMaterialPreamble(*d); CheckMaterialGraph(*d->graph, d->preamble); }
    ++d->rev;
    inv.name = "graph";
    inv.target = cmd.target;
    inv.args = std::format(R"({{"doc":{},"vars":{}}})", Q(str("doc")), Q(old));
    return true;
  }
  if (yyjson_val* fv = yyjson_obj_get(a, "functions")) {
    if (d->safeMode) return fail("this graph is open in safe mode (its last open crashed): read-only");
    const char* text = yyjson_get_str(fv);
    const std::string json = text && *text ? text : "{}";
    const auto parsed = Graph::Parse("{\"v\":1,\"functions\":" + json + "}\n");
    if (!parsed || !parsed->problems.empty()) return fail("bad functions: " + json);
    const std::string old = d->graph->FunctionsJson();
    d->graph->functions = parsed->functions;
    d->graph->Validate();
    ++d->rev;
    inv.name = "graph";
    inv.target = cmd.target;
    inv.args = std::format(R"({{"doc":{},"functions":{}}})", Q(str("doc")), Q(old));
    return true;
  }
  const std::string id = str("id"), line = str("line");
  yyjson_val* iv = yyjson_obj_get(a, "index");
  int index = iv ? (int)yyjson_get_int(iv) : -1;
  if (d->safeMode) return fail("this graph is open in safe mode (its last open crashed): read-only");
  Graph& g = *d->graph;
  auto it = std::find_if(g.nodes.begin(), g.nodes.end(), [&](const GraphNode& n) { return n.id == id; });
  const bool existed = it != g.nodes.end();
  const std::string oldLine = existed ? Graph::NodeLine(*it) : std::string();
  const int oldIndex = existed ? (int)(it - g.nodes.begin()) : -1;
  if (line.empty()) {
    if (!existed) return fail("no node \"" + id + "\"");
    g.nodes.erase(it);
  } else {
    GraphNode n = Graph::ParseNode(line);
    if (n.id != id && n.raw.empty()) return fail("the line's id differs from \"" + id + "\"");
    if (!n.raw.empty()) n.id = id; // a line that is no node: kept as it is, under the id it had
    if (existed) *it = std::move(n);
    else g.nodes.insert(g.nodes.begin() + (index < 0 || index > (int)g.nodes.size() ? (int)g.nodes.size() : index), std::move(n));
  }
  g.Validate();
  if (d->behavior) CheckBtGraph(g);
  else if (d->vfx) CheckVfxGraph(g, d->key);
  else if (d->material) { RefreshMaterialPreamble(*d); CheckMaterialGraph(g, d->preamble); }
  ++d->rev;
  inv.name = "graph";
  inv.target = cmd.target;
  inv.args = std::format(R"({{"doc":{},"id":{},"line":{},"index":{}}})", Q(str("doc")), Q(id), Q(oldLine), oldIndex);
  return true;
}

std::string LabelGraphCommand(const Scene&, const Command& cmd) {
  std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(cmd.args.data(), cmd.args.size(), 0), yyjson_doc_free);
  yyjson_val* a = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
  const char* id = a ? yyjson_get_str(yyjson_obj_get(a, "id")) : nullptr;
  const char* line = a ? yyjson_get_str(yyjson_obj_get(a, "line")) : nullptr;
  if (a && yyjson_obj_get(a, "vars")) return "Graph: variables";
  return std::format("Graph: {} {}", line && *line ? "edit" : "delete", id ? id : "node");
}

struct Registrar {
  Registrar() { CommandBus::RegisterHandler("graph", ApplyGraphCommand, LabelGraphCommand); }
};
} // namespace

GraphDocs& GraphDocs::Instance() {
  static GraphDocs docs;
  static Registrar reg; // the "graph" command exists as soon as there is a document to change
  return docs;
}

GraphDoc* GraphDocs::Open(const std::string& key, const std::string& file, bool create, std::string* error) {
  GraphDoc doc;
  doc.key = key;
  doc.file = file;
  if (IsVfxGraphKey(key)) { // one module of an effect: no file of its own
    if (!ReadVfxGraph(key, doc.preamble, error)) return nullptr;
    doc.material = doc.vfx = true;
    doc.graph = VfxGraphToNodes(doc.preamble, key);
    docs_[key] = std::move(doc);
    return &docs_[key];
  }
  std::string text;
  const bool behavior = key.size() > 6 && key.compare(key.size() - 6, 6, ".btree") == 0; // AI-2
  if (!ReadTextU8(file, text) || text.empty()) {
    if (!create) {
      if (error) *error = "cannot read " + file;
      return nullptr;
    }
    text = behavior ? "{\"v\":1,\"keys\":{\"target\":{\"type\":\"object\"}}}\n{\"id\":\"root\",\"type\":\"Selector\"}\n"
                    : "{\"v\":1}\n{\"id\":\"update\",\"op\":\"Event.Update\"}\n";
  }
  const std::string marker = file + ".opening";
  std::error_code ec;
  const bool crashedBefore = std::filesystem::exists(PathU8(marker), ec);
  if (crashedBefore) {
    std::filesystem::remove(PathU8(marker), ec); // safe mode lasts one open: closing and opening again tries the normal way
    doc.safeMode = true;
    doc.graph = std::make_shared<Graph>(); // every line a node that is shown red and never checked, compiled or run
    size_t pos = 0, lineNo = 0;
    while (pos <= text.size()) {
      size_t end = text.find('\n', pos);
      if (end == std::string::npos) end = text.size();
      std::string line = text.substr(pos, end - pos);
      pos = end + 1;
      ++lineNo;
      if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
      GraphNode n;
      n.id = std::format("line{}", lineNo);
      n.op = "?";
      n.raw = std::move(line);
      n.error = "safe mode: not checked";
      doc.graph->nodes.push_back(std::move(n));
    }
    doc.graph->problems.push_back("the last open of this graph crashed: it is shown read-only, nothing in it is checked or run");
    if (error) *error = "the last open of this graph crashed: read-only";
  } else {
    if (std::FILE* m = OpenU8(marker, "wb")) std::fclose(m); // removed again as soon as the file is read and checked
    if (key.size() > 9 && key.compare(key.size() - 9, 9, ".material") == 0) { // a material: its node lines are the graph
      doc.material = true;
      doc.graph = MaterialTextToGraph(text, &doc.preamble);
      CheckMaterialGraph(*doc.graph, doc.preamble);
    } else if (behavior) {
      doc.behavior = true;
      doc.graph = BtTextToGraph(text, &doc.preamble);
      CheckBtGraph(*doc.graph);
    } else doc.graph = Graph::Parse(text);
    doc.loadProblems = doc.graph->problems.size();
    std::filesystem::remove(PathU8(marker), ec);
  }
  docs_[key] = std::move(doc);
  return &docs_[key];
}

GraphDoc* GraphDocs::Get(const std::string& key) {
  auto it = docs_.find(key);
  return it == docs_.end() ? nullptr : &it->second;
}

bool GraphDocs::Save(const std::string& key, std::string* error) {
  GraphDoc* d = Get(key);
  if (!d) {
    if (error) *error = "graph not open";
    return false;
  }
  if (d->safeMode) {
    if (error) *error = "safe mode: this graph is read-only";
    return false;
  }
  if (d->vfx) {
    const std::string next = NodesToVfxGraph(*d->graph);
    if (!WriteVfxGraph(key, d->preamble, next, error)) return false;
    d->preamble = next;
    d->savedRev = d->rev;
    return true;
  }
  if (d->material) RefreshMaterialPreamble(*d);
  const std::string text = d->behavior ? GraphToBtText(*d->graph, d->preamble)
                           : d->material ? GraphToMaterialText(*d->graph, d->preamble) : d->graph->Write();
  std::error_code ec;
  if (d->loadProblems > 0 && std::filesystem::exists(PathU8(d->file), ec)) { // the file had unreadable or wrong parts: keep what was there
    const std::string bak = d->file + ".bak";
    if (!std::filesystem::exists(PathU8(bak), ec)) std::filesystem::copy_file(PathU8(d->file), PathU8(bak), ec);
  }
  const std::string tmp = d->file + ".tmp"; // written whole first: a failed write never leaves half a graph in place of a good one
  std::FILE* f = OpenU8(tmp, "wb");
  const bool wrote = f && std::fwrite(text.data(), 1, text.size(), f) == text.size();
  if (f && std::fclose(f) != 0) {
    std::filesystem::remove(PathU8(tmp), ec);
    if (error) *error = "cannot write " + d->file;
    return false;
  }
  if (!wrote) {
    std::filesystem::remove(PathU8(tmp), ec);
    if (error) *error = "cannot write " + d->file;
    return false;
  }
  std::filesystem::rename(PathU8(tmp), PathU8(d->file), ec);
  if (ec) {
    std::filesystem::remove(PathU8(tmp), ec);
    if (error) *error = "cannot replace " + d->file;
    return false;
  }
  d->savedRev = d->rev;
  return true;
}

Command GraphDocs::EditFunctions(const std::string& doc, const std::string& functionsJson) {
  Command c;
  c.name = "graph";
  c.args = std::format(R"({{"doc":{},"functions":{}}})", Q(doc), Q(functionsJson));
  c.source = "ui";
  return c;
}

Command GraphDocs::EditVars(const std::string& doc, const std::string& varsJson) {
  Command c;
  c.name = "graph";
  c.args = std::format(R"({{"doc":{},"vars":{}}})", Q(doc), Q(varsJson));
  c.source = "ui";
  return c;
}

std::string GraphDocs::VarsJson(const Graph& g) {
  std::string o = "{";
  for (size_t i = 0; i < g.vars.size(); ++i)
    o += std::format("{}{}:{{\"type\":{},\"default\":{}}}", i ? "," : "", Q(g.vars[i].name), Q(g.vars[i].type), g.vars[i].defaultJson);
  return o + "}";
}

Command GraphDocs::Edit(const std::string& doc, const std::string& id, const std::string& line, int index) {
  Command c;
  c.name = "graph";
  c.args = std::format(R"({{"doc":{},"id":{},"line":{},"index":{}}})", Q(doc), Q(id), Q(line), index);
  c.source = "ui";
  return c;
}

} // namespace bdg

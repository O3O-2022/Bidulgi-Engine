#include "Graph/GraphDoc.h"
#include "Core/Utf8Path.h"
#include <algorithm>
#include <format>
#include <yyjson.h>

namespace bdg {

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
  const std::string id = str("id"), line = str("line");
  yyjson_val* iv = yyjson_obj_get(a, "index");
  int index = iv ? (int)yyjson_get_int(iv) : -1;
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
  std::string text;
  if (!ReadTextU8(file, text) || text.empty()) {
    if (!create) {
      if (error) *error = "cannot read " + file;
      return nullptr;
    }
    text = "{\"v\":1}\n{\"id\":\"update\",\"op\":\"Event.Update\"}\n";
  }
  doc.graph = Graph::Parse(text);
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
  std::FILE* f = OpenU8(d->file, "wb");
  const std::string text = d->graph->Write();
  if (!f || std::fwrite(text.data(), 1, text.size(), f) != text.size()) {
    if (f) std::fclose(f);
    if (error) *error = "cannot write " + d->file;
    return false;
  }
  std::fclose(f);
  d->savedRev = d->rev;
  return true;
}

Command GraphDocs::Edit(const std::string& doc, const std::string& id, const std::string& line, int index) {
  Command c;
  c.name = "graph";
  c.args = std::format(R"({{"doc":{},"id":{},"line":{},"index":{}}})", Q(doc), Q(id), Q(line), index);
  c.source = "ui";
  return c;
}

} // namespace bdg

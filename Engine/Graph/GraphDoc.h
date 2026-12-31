#pragma once
// Open graph documents and the "graph" command (queue 5-2): the graph editor changes a graph only through the command
// bus, so every edit is logged, undoes and redoes like a scene edit, and the History panel lists it.
//
//   {"name":"graph","args":{"doc":"<key>","id":"<node id>","line":"<the node's new JSONL line, \"\" = delete>","index":<where>}}
//   {"name":"graph","args":{"doc":"<key>","vars":"<the header's vars object as JSON text>"}}     (GX-2: the variables)
//
// One command replaces, inserts or deletes one node by its line (a move, a wire, an edited input are all "the node's
// line changed"); several of them in one BeginGroup / EndGroup are one undo step. The inverse is the same command
// with the old line (and index), so undo needs nothing else.
#include "Core/Command.h"
#include "Graph/Graph.h"
#include <map>
#include <memory>
#include <string>

namespace bdg {

struct GraphDoc {
  std::string key;  // what commands name: the asset path
  std::string file; // where it is saved
  std::shared_ptr<Graph> graph;
  uint64_t rev = 0, savedRev = 0; // rev counts changes (commands, undo, redo); equal = saved
  size_t loadProblems = 0;        // what the file had wrong when it was opened: the first save keeps a copy (<file>.bak)
  bool safeMode = false;          // the last open of this file never finished (a crash): shown read-only, nothing is checked or run
  bool Dirty() const { return rev != savedRev; }
  // A document that is not a .graph file (the material graph): how it is written, and what runs after every edit's validation.
  std::string preamble;                                           // lines of the file that are not nodes, written back first
  bool material = false;                                          // a .material file shown as a graph (Render3D/MaterialGraphDoc)
  bool behavior = false;                                          // a .btree shown as a graph (AI/BtGraphDoc)
  bool vfx = false; // with material: a Custom particle module shown the same way (VFX/VfxGraphDoc); preamble = its graph as saved
};

class GraphDocs {
public:
  static GraphDocs& Instance();
  // 5-1b: while a file is being opened, `<file>.opening` exists; one still there at the next open means that open crashed, so the
  // file comes up in safe mode (every line as it is, read-only) once, and the marker is gone for the open after that.
  // Loads `file` (an empty or missing file with create = a new graph with an Update event) and keeps it under `key`.
  GraphDoc* Open(const std::string& key, const std::string& file, bool create, std::string* error = nullptr);
  GraphDoc* Get(const std::string& key);
  bool Save(const std::string& key, std::string* error = nullptr);
  void Close(const std::string& key) { docs_.erase(key); }
  // What the editor sends: a node's new line (id of the node, "" line = delete; index -1 = keep place / append).
  static Command Edit(const std::string& doc, const std::string& id, const std::string& line, int index = -1);
  // GX-2: replaces the graph's variables ({"speed":{"type":"float","default":0}}); the inverse is the old set.
  static Command EditVars(const std::string& doc, const std::string& varsJson);
  static std::string VarsJson(const Graph& g);
  static Command EditFunctions(const std::string& doc, const std::string& functionsJson); // the header's "functions", all at once

private:
  std::map<std::string, GraphDoc> docs_;
};

} // namespace bdg

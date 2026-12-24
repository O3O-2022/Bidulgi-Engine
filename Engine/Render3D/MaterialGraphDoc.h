#pragma once
// A .material file as a document of the graph editor (QUEUE 5-2b, editor screen). The editor edits a `Graph` (nodes with ops and input
// texts, positions, undo through the "graph" command); the material graph is shown as one: every material node is a Graph node with the
// op "Mat.<Node>", the {"out"} lines are the inputs of one node "out" (op "Mat.Output"), and every other line of the file (the
// {"material"} header, the {"param"} lines, comments) is kept as it is and written back first. So reading and saving a material in the
// editor changes only the node and out lines, and positions are kept as {"pos":[x,y]}.
#include "Graph/Graph.h"
#include "Render3D/MaterialGraph.h"
#include <memory>
#include <string>
#include <vector>

namespace bdg {
bool IsMaterialOp(const std::string& op);                                  // "Mat.Multiply", "Mat.Output"
std::shared_ptr<Graph> MaterialTextToGraph(const std::string& text, std::string* preamble);
std::string GraphToMaterialText(const Graph& g, const std::string& preamble);
// Compiles the graph as the renderer would and puts each error on its node (Graph::Validate has already run): the output node for
// problems of an output. Returns the number of errors.
int CheckMaterialGraph(Graph& g, const std::string& preamble);
} // namespace bdg

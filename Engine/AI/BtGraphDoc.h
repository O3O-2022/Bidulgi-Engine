#pragma once
// A .btree file as a document of the graph editor (AI-2), the way a .material is one: every node of the tree is a
// Graph node with the op "Bt.<Type>", a parent is the node's exec wire ("after"), its values are the node's inputs
// ("if" and "services" as their JSON text). Children run from the top of the picture downwards, so the file is
// written parent first, children in the order of their height on the canvas. The header line is kept as it is.
#include "Graph/Graph.h"
#include <memory>
#include <string>
#include <vector>

namespace bdg {
bool IsBtOp(const std::string& op);        // "Bt.Selector", "Bt.MoveTo"
bool IsBtComposite(const std::string& op); // has children
std::shared_ptr<Graph> BtTextToGraph(const std::string& text, std::string* preamble);
std::string GraphToBtText(const Graph& g, const std::string& preamble);
// Puts each problem of the tree on its node; returns how many.
int CheckBtGraph(Graph& g);

// The node types the editor offers: op, Korean name, one line about it, and its inputs with their first values.
struct BtNodeInfo {
  const char* op;
  const char* ko;
  const char* desc;
  std::vector<std::pair<const char*, const char*>> in;
};
const std::vector<BtNodeInfo>& BtNodes();
const BtNodeInfo* FindBtNode(const std::string& op);
} // namespace bdg

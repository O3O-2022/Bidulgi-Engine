#pragma once
// A "Custom" module of a .vfx as a document of the graph editor (6-VFX P-5), the way a .material is one
// (Render3D/MaterialGraphDoc): the module's nodes are Graph nodes "Mat.<Node>" and its outputs the inputs of one node
// "out" (op "Mat.Particle"). The key is "<effect.vfx>#<emitter>.<module>"; reading and writing go through AnimAssets,
// so the VFX editor and its preview see every save.
#include "Graph/Graph.h"
#include <memory>
#include <string>

namespace bdg {
bool IsVfxGraphKey(const std::string& key);
std::string VfxGraphKey(const std::string& vfxPath, int emitter, int module);
std::string VfxGraphPath(const std::string& key); // the .vfx of a key
// The module's graph as written in the file ("\"nodes\":[..],\"out\":{..}"); false: no such Custom module.
bool ReadVfxGraph(const std::string& key, std::string& graph, std::string* error = nullptr);
// Puts `next` where `previous` was (the module of the key, else the Custom module that still has `previous`).
bool WriteVfxGraph(const std::string& key, const std::string& previous, const std::string& next, std::string* error = nullptr);
std::shared_ptr<Graph> VfxGraphToNodes(const std::string& graph, const std::string& key = {});
std::string NodesToVfxGraph(const Graph& g);
// errors on their nodes (the output node for problems of an output); their number. `key`: the effect whose parameters
// are inputs
int CheckVfxGraph(Graph& g, const std::string& key = {});
} // namespace bdg

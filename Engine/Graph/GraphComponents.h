#pragma once
// A Graph on an object (queue 5-1): the component that runs a .graph file in play mode, like a script component.
// Events: Start, Update, FixedUpdate, OnCollisionEnter / Exit, OnTriggerEnter / Exit. Run by Graph/GraphRunner.
#include "Core/Reflection.h"
#include <string>

namespace bdg {

BCLASS(Component)
struct GraphBehaviour {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Runs the events of the graph") bool enabled = true;
  BPROPERTY(Edit, Tooltip = "Graph file (.graph): Assets-relative path or file name") std::string graph;
};

} // namespace bdg

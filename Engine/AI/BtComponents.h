#pragma once
// Behavior tree component (AI-2, Docs/features/behavior-tree.md): runs a .btree on its object while playing. The
// blackboard lives with the run; scripts read and write it with BT.Get / BT.Set and end their tasks with BT.Finish.
#include "Core/Reflection.h"
#include <string>

namespace bdg {

BCLASS(Component)
struct BehaviorTree {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Behavior tree file (.btree): Assets-relative path or file name") std::string tree;
  BPROPERTY(Edit, Tooltip = "Thinks while this is on") bool enabled = true;
  BPROPERTY(ReadOnly, Transient, Header = "While playing", Tooltip = "The running branch, root first") std::string running;
};

} // namespace bdg

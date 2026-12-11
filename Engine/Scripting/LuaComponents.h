#pragma once
// A Lua script on an object (queue 5-3): runs a .lua / .luau asset in play mode. See Scripting/LuaRunner.h.
#include "Core/Reflection.h"
#include <string>

namespace bdg {

BCLASS(Component, Lua)
struct LuaBehaviour {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Runs the script's events") bool enabled = true;
  BPROPERTY(Edit, Tooltip = "Script file (.lua / .luau): Assets-relative path or file name; it returns a Behaviour{} table") std::string script;
};

} // namespace bdg

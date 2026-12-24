#pragma once
// Runtime state debugger (queue 7-3b): while playing, the selected object's components with their live values, the variables of
// its C# / Lua / Graph behaviours, a watch list ("g12.Health.current") and a break condition: an expression over such values
// ("g12.Health.current < 20 && g3.Rigidbody.mass > 1") that pauses the game the moment it becomes true. The panel is
// "실행 중 상태" (Runtime/RuntimeStatePanel); this is the logic under it.
#include "Core/Command.h"
#include "Graph/Graph.h"
#include <string>
#include <vector>

namespace bdg {

struct StateRow {
  std::string name, path, json; // field name, "objectId.Component.field", the value as JSON
};
struct ComponentState {
  std::string name;
  std::vector<StateRow> rows;
};

class RuntimeDebug {
public:
  // The object's components (in order) with every reflected field's current value.
  static std::vector<ComponentState> Components(Scene& scene, const std::string& objectId);
  // "g12.Health.current" or "Hero.Health.current" (an object's name works too) -> the value as JSON.
  static bool Read(Scene& scene, const std::string& path, std::string& json);

  std::vector<std::string> watches;
  bool Watching(const std::string& path) const;
  void ToggleWatch(const std::string& path);

  // The break condition; "" clears it. false + error when it does not parse.
  bool SetCondition(const std::string& expr, std::string* error = nullptr);
  const std::string& Condition() const { return condition_; }
  bool Armed() const { return compiled_.Ok(); }
  // Evaluates the condition now: true on the frame it turns true (not while it stays true). detail: the expression and the
  // values it read ("g12.Health.current < 20  (g12.Health.current = 18)").
  bool Check(Scene& scene, std::string* detail = nullptr);
  void Rearm() { wasTrue_ = false; }
  int Breaks() const { return breaks_; }
  const std::string& LastBreak() const { return lastBreak_; }

private:
  std::string condition_;
  GraphExprPtr compiled_;
  bool wasTrue_ = false;
  int breaks_ = 0;
  std::string lastBreak_;
};

} // namespace bdg

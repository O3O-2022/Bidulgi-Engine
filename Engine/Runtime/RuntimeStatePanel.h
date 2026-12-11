#pragma once
// The "실행 중 상태" panel (queue 7-3b), a tab beside Profiler: while playing, the selected object's components with their live
// values, the variables of its C# / Lua / Graph behaviours, a watch list, and a break condition that pauses the game.
//
//   - 중단 조건 (top): an expression over values, "Hero.Health.current < 20" (object name or id . component . field); Enter or
//     "걸기" arms it, the game pauses on the frame it turns true; "해제" removes it.
//   - 관찰 중: the pinned values, live. A click on one unpins it.
//   - 컴포넌트: every field of the selected object's components, live (also outside Play: the scene's own values). A click on a
//     row pins it (★).
//   - 동작 변수: the fields of the object's behaviours, per language (read-only; Play only).
#include <chrono>
#include <string>
#include <utility>
#include <vector>

namespace bdg {
class EditorModel;
class PlayMode;
class UIContext;
struct Widget;

class RuntimeStatePanel {
public:
  void Install(Widget& dock);                                              // adds the panel to the dock's panels
  void Tick(UIContext& ui, EditorModel& model, PlayMode& play);            // refills the rows when a value changed
  bool Shown() const;

  // Test hooks
  std::vector<std::pair<std::string, std::string>> Rows() const { return rows_; } // (name or path, value text) in order
  std::string Status() const { return status_; }
  bool ApplyCondition(PlayMode& play, const std::string& text);                // what the 걸기 button does

private:
  Widget* panel_ = nullptr;
  Widget* body_ = nullptr;
  std::string signature_, shape_, lastToggle_;
  std::chrono::steady_clock::time_point lastToggleAt_{};
  std::vector<std::pair<std::string, std::string>> rows_;
  std::string status_;
  void Rebuild(UIContext& ui, EditorModel& model, PlayMode& play);
  void Toggle(class RuntimeDebug& dbg, const std::string& path);
};

} // namespace bdg

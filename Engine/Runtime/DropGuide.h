#pragma once
// UX-3: placing a prefab from the asset drawer into the Scene view. While a .prefab tile is dragged over the view
// (or Shift keeps the placing going) a dashed ring marks the drop point and a tooltip says what lands there and how far
// it is from the nearest copy of the same prefab. R turns the instance by 45 degrees, Shift at the drop keeps
// placing: every further click in the view adds another copy, Esc or a right click ends it.
// Docs/planning/ux-upgrades-2026-12.md, section 5.
#include <glm/vec3.hpp>
#include <string>

namespace bdg {
class EditorModel;
class SceneView;
class UIContext;
struct Widget;

class DropGuide {
public:
  float yaw = 0;       // degrees around Y, added to the instance's rotation
  std::string placing; // Shift: the prefab that every click in the view places again

  // The nearest instance of `prefab` (any prefab-root object with the same prefab) to `at`, in metres; -1 when there is none.
  static float NearestSame(const EditorModel& model, const std::string& prefab, const glm::vec3& at, std::string* name = nullptr);
  // One instance at the view point (x, y), turned by `yaw`, as one undo step. Returns the new object id ("" on failure).
  std::string Place(SceneView& view, EditorModel& model, const std::string& prefab, float x, float y);
  // The ring and the tooltip; `prefab` is what is being dragged or placed ("" = nothing to show).
  void Draw(UIContext& ui, SceneView& view, const EditorModel& model, const std::string& prefab);
  bool Active() const { return !placing.empty(); }
  void End() { placing.clear(); yaw = 0; }

  // Text of the tooltip, shared with the check ("Bollard 놓기" / "R 돌리기, Shift 여러 개, 옆과 2.0 m").
  static std::string HintLine(float nearest);
  std::string lastTitle, lastHint; // what the last Draw showed (for the check)
};
} // namespace bdg

#pragma once
// The Scene view's Spline tool (N, queue 6-5c), like Unreal's spline editing:
//  - click: adds a point at the end of the selected spline (before the first point when that one is selected); with no
//    spline selected the first click makes a new "Spline" object there
//  - Alt + drag on the curve: inserts a point there and drags it
//  - drag a point: moves it; drag a handle of the selected point: shapes the curve (the point becomes Bezier)
//  - points land on the surface under the mouse (ground, terrain, meshes) when the Spline's snapToGround is on
//  - a row under the toolbar (overflow in "»"): tangent mode, scatter, loop, roll and scale of the selected point, delete
// Every change is a "set Spline.points" command; one drag is one undo step.
#include "Platform/Window.h"
#include "Render3D/Renderer3D.h"
#include <functional>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class UIContext;
struct Widget;
struct Spline;

class SplineTool {
public:
  using Surface = std::function<bool(float x, float y, const std::string& skip, glm::vec3& hit)>; // surface under a UI point
  using Project = std::function<bool(const glm::vec3& world, float& x, float& y)>;                  // world -> UI point
  // Takes a Scene view mouse event while the tool is active (true: used).
  bool Handle(const InputEvent& e, const Widget& view, const Camera3D& cam, EditorModel& model, const Surface& surface, const Project& project);
  // The curves, points, handles and the point row (it ends before rightEdge: the view's own overlays there).
  void Draw(UIContext& ui, const Widget& view, const EditorModel& model, const Project& project, float rightEdge = 1e9f) const;
  // Curves of the selected splines in any tool (thin, no handles).
  static void DrawSelected(UIContext& ui, const EditorModel& model, const Project& project);

  int selectedPoint = -1; // of the spline being edited
  bool Dragging() const { return drag_ != Drag::None; }
  // test hooks
  int added = 0, inserted = 0, moved = 0;
  bool ChipCenter(const std::string& name, float& x, float& y) const; // a panel button of the last Draw
  bool PanelFits(const Widget& view) const;                           // every row button inside the view

  // Places the SplineScatter copies of a spline object (children under "Scatter", the old ones removed): one undo
  // step. Returns how many were placed (-1: no Spline / SplineScatter).
  static int Scatter(EditorModel& model, const std::string& id);
  // Runs the Scatter buttons pressed in the Inspector (SplineScatter.pending).
  static void RunPendingScatters(EditorModel& model);

private:
  enum class Drag { None, Point, TangentIn, TangentOut };
  struct Chip { std::string name, label, tip; float x, y, w, h; bool on = false; };
  std::vector<Chip> Chips(const UIContext& ui, const Widget& view, const Spline* s, float rightEdge) const;
  bool ChipClick(const std::string& name, EditorModel& model);
  bool SetPoints(EditorModel& model, const std::vector<struct SplinePoint>& points);
  std::string Target(const EditorModel& model) const; // the selected object with a Spline ("" = none)
  Drag drag_ = Drag::None;
  std::string object_;
  float dragHeight_ = 0; // world height of the dragged point when not snapping
  bool group_ = false;
  float mouseX_ = -1, mouseY_ = -1;
  mutable std::vector<Chip> chips_;    // of the last Draw
  mutable std::vector<Chip> overflow_; // the buttons behind "»"
  mutable UIContext* ui_ = nullptr;    // for the "»" menu
};
} // namespace bdg

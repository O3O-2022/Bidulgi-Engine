#pragma once
// The Scene view's Tilemap tool (queue 2D-4): paint tiles of the selected Tilemap object.
//  - brush: click or drag paints the chosen tile; eraser: clears; rectangle: drag fills the box (a preview while dragging)
//  - the chosen tile is a letter of the Tilemap's palette (the "타일" chip opens the list); "+ 이미지" adds the image selected
//    in the Project panel to the palette
//  - with no Tilemap selected the row offers "새 타일맵"
// One stroke (press to release) is one "set Tilemap.chunks" command: one undo step. The picture follows the pointer while
// the stroke runs (the component is edited directly and put back before the command, so undo restores exactly).
#include "Platform/Window.h"
#include "Render3D/Renderer3D.h"
#include "Scene/Components.h"
#include <functional>
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class UIContext;
struct Widget;

class TileTool {
public:
  enum class Mode { Brush, Eraser, Rect };
  using Project = std::function<bool(const glm::vec3& world, float& x, float& y)>; // world -> UI point
  // Takes a Scene view mouse event while the tool is active (true: used).
  bool Handle(const InputEvent& e, const Widget& view, const Camera3D& cam, EditorModel& model);
  void Draw(UIContext& ui, const Widget& view, const Camera3D& cam, const EditorModel& model, const Project& project, float rightEdge = 1e9f) const;

  Mode mode = Mode::Brush;
  char symbol = 0; // the palette letter being painted (0 = the first one)
  bool Dragging() const { return stroke_; }
  // The tile under a UI point of the selected Tilemap (false: none selected or the ray misses its plane).
  bool TileUnder(const Widget& view, const Camera3D& cam, const EditorModel& model, float x, float y, int& tx, int& ty) const;
  // test hooks
  int strokes = 0;
  bool ChipCenter(const std::string& name, float& x, float& y) const;
  bool PanelFits(const Widget& view) const;
  // The whole chunk list as the JSON a "set Tilemap.chunks" command takes, and the palette likewise.
  static std::string ChunksJson(const std::vector<TileChunk>& chunks);
  static std::string PaletteJson(const std::vector<TilePaletteEntry>& palette);

private:
  struct Chip { std::string name, label, tip; float x, y, w, h; bool on = false; };
  std::vector<Chip> Chips(const UIContext& ui, const Widget& view, const Tilemap* map, float rightEdge) const;
  bool ChipClick(const std::string& name, EditorModel& model);
  std::string Target(const EditorModel& model) const; // the selected object with a Tilemap ("" = none)
  void Apply(Tilemap& map, int x0, int y0, int x1, int y1) const; // the current mode's paint from the stroke start / last tile
  char Painted(const Tilemap& map) const; // the letter the current mode paints
  bool stroke_ = false;
  std::string object_;
  std::vector<TileChunk> before_; // the chunks when the stroke began
  int startX_ = 0, startY_ = 0, lastX_ = 0, lastY_ = 0;
  float mouseX_ = -1, mouseY_ = -1;
  mutable std::vector<Chip> chips_;
  mutable UIContext* ui_ = nullptr;
};
} // namespace bdg

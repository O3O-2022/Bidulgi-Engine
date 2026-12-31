#pragma once
// The navigation mesh and the agents' paths in the Scene view (AI-1): while playing from the running world, while
// editing from a bake of its own that follows the edits. Shown when the scene has a NavSurface with showMesh on.
#include "AI/NavWorld.h"
#include <chrono>

namespace bdg {
class Batch2D;
class UIContext;
class EditorModel;
struct Camera3D;

class NavView {
public:
  // pw x ph: the camera's target size; (x, y, w, h): where it is on screen. Returns the line segments drawn.
  int Draw(Batch2D& b, UIContext* ui, const Camera3D& camera, int pw, int ph, float x, float y, float w, float h, const EditorModel& model);
  size_t Quads() const { return quads_; } // of the last Draw (tests)

private:
  NavWorld preview_;
  uint64_t revision_ = ~0ull;
  size_t objects_ = 0;
  std::chrono::steady_clock::time_point baked_{};
  size_t quads_ = 0;
};
}

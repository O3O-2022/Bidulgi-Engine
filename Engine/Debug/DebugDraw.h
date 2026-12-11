#pragma once
// Debug draw (queue 4-4b): lines, rays, boxes, spheres, capsules, arrows and text a script or graph puts into the world for
// a while: Debug.DrawLine(a, b, color, duration) in C#, Lua and Graph (Api.Debug.*). Drawn over the Scene and Game views
// while playing (as an overlay, always on top); a built game draws none unless it is turned on (--debug-draw or
// BDG_DEBUG_DRAW=1), so a shipped game never shows them by accident.
#include "Core/Math.h"
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace bdg {
class Batch2D;
class UIContext;
struct Camera3D;

class DebugDraw {
public:
  static DebugDraw& Instance();
  enum class Kind { Line, Arrow, Box, Sphere, Capsule, Text };
  struct Shape {
    Kind kind = Kind::Line;
    glm::vec3 a{0}, b{0};  // line / arrow ends, capsule axis ends; box / sphere / text: a = centre
    glm::vec3 size{1};     // box full size
    float radius = 0.5f;   // sphere, capsule
    Color color{1, 0.85f, 0.2f, 1};
    float remaining = 0;   // seconds left; 0 = this frame only (it goes at the next Tick)
    std::string text;
    int age = 0;           // Ticks since it was added
  };

  bool enabled = true; // the player turns it off unless asked

  void Add(Shape s);
  void Line(glm::vec3 a, glm::vec3 b, Color c, float duration = 0);
  void Ray(glm::vec3 origin, glm::vec3 dir, float length, Color c, float duration = 0);
  void Arrow(glm::vec3 a, glm::vec3 b, Color c, float duration = 0);
  void Box(glm::vec3 centre, glm::vec3 size, Color c, float duration = 0);
  void Sphere(glm::vec3 centre, float radius, Color c, float duration = 0);
  void Capsule(glm::vec3 a, glm::vec3 b, float radius, Color c, float duration = 0);
  void Text(glm::vec3 at, const std::string& text, Color c, float duration = 0);

  void Tick(double dt); // game time passes: what ran out goes (a one-frame shape stays through the Tick after it was added)
  void Clear();
  size_t Count() const { return shapes_.size(); }
  int LastDrawn() const { return lastDrawn_; } // segments / labels the last Draw put on screen (tests)
  const std::vector<Shape>& Shapes() const { return shapes_; }

  // Draws the shapes over a view: pw x ph is the camera's target size, (vx, vy, vw, vh) where it is on screen.
  // Returns the number of segments drawn (tests).
  // ui: for the text shapes (nullptr = lines only, e.g. the player program).
  int Draw(Batch2D& b, UIContext* ui, const Camera3D& cam, int pw, int ph, float vx, float vy, float vw, float vh) const;

private:
  std::vector<Shape> shapes_;
  mutable int lastDrawn_ = 0;
};

} // namespace bdg

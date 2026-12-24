#pragma once
// Splines (queue 6-5c, Docs/features/spline.md): curves drawn in the Scene view for level design (roads, fences, rails,
// pipes, camera paths, patrol routes). Names follow Unreal's USplineComponent / USplineMeshComponent and Unity's
// Splines package.
//  - Spline: the points (object-local), each with in / out tangents (Auto, Bezier or Linear), roll and scale.
//  - SplineMesh: a road / pipe swept along the spline, or a mesh deformed along it (stretched or repeated), with a
//    static collider while playing.
//  - SplineScatter: prefabs (or a mesh) placed along the spline at a spacing, with random offset and turn.
//  - SplineFollower: moves its object along a spline while playing (speed, once / loop / ping-pong).
// Evaluate / ClosestPoint / Length are the same functions in C#, Lua and Graph; they work in world space when called
// on an object (the "call" command, scripts, Graph) and in the spline's own space otherwise.
#include "Core/Math.h"
#include "Core/Reflection.h"
#include <string>
#include <vector>

namespace bdg {

BENUM()
enum class SplineTangent { Auto, Bezier, Linear };

BSTRUCT()
struct SplinePoint {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Position (object space)") Vec3 position;
  BPROPERTY(Edit, Tooltip = "Incoming handle, relative to the point (Bezier)") Vec3 tangentIn;
  BPROPERTY(Edit, Tooltip = "Outgoing handle, relative to the point (Bezier)") Vec3 tangentOut;
  BPROPERTY(Edit, Tooltip = "Auto: smooth through the neighbours; Bezier: the handles; Linear: straight to the neighbours") SplineTangent mode = SplineTangent::Auto;
  BPROPERTY(Edit, Range = "-180,180", Tooltip = "Twist around the curve (degrees)") float roll = 0.f;
  BPROPERTY(Edit, Tooltip = "Width (x) and height (y) of meshes swept or deformed here") Vec2 scale{1.f, 1.f};
};

BCLASS(Component)
struct Spline {
  GENERATED_BODY()
public:
  // Edited in the Scene view with the Spline tool (N); the Inspector shows the totals.
  BPROPERTY(Tooltip = "The points, in order") std::vector<SplinePoint> points;
  BPROPERTY(Edit, Tooltip = "The last point joins the first (a loop)") bool closed = false;
  BPROPERTY(Edit, Header = "Spline tool (N)", Tooltip = "New and dragged points land on the surface under the mouse (ground, terrain, meshes)") bool snapToGround = true;
  BPROPERTY(Edit, Range = "0,5", Tooltip = "Height above the surface for snapped points (m)") float groundOffset = 0.f;

  // Position at t (0 = start, 1 = end; by distance, so equal steps of t are equal distances).
  BFUNCTION(Pure) Vec3 Evaluate(float t) const;
  // The point on the curve nearest to `position`.
  BFUNCTION(Pure) Vec3 ClosestPoint(Vec3 position) const;
  // t (0..1) of the point on the curve nearest to `position`.
  BFUNCTION(Pure) float ClosestT(Vec3 position) const;
  // Direction of travel at t (unit length).
  BFUNCTION(Pure) Vec3 Direction(float t) const;
  // Curve length (m).
  BFUNCTION(Pure) float Length() const;
  BFUNCTION(Pure) int32_t PointCount() const { return (int32_t)points.size(); }
};

BENUM()
enum class SplineMeshShape { Road, Pipe, Mesh };
BENUM()
enum class SplineMeshFit { Stretch, Repeat };

BCLASS(Component)
struct SplineMesh {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Road: a flat slab; Pipe: a tube; Mesh: the mesh below deformed along the curve (fences, rails)") SplineMeshShape shape = SplineMeshShape::Road;
  BPROPERTY(Edit, ShowIf = "shape == Mesh", Tooltip = "Mesh deformed along the curve; its length runs along +Z") std::string mesh = "bdg:Cube";
  BPROPERTY(Edit, ShowIf = "shape == Mesh", Tooltip = "Stretch: one copy over the whole curve; Repeat: copies end to end") SplineMeshFit fit = SplineMeshFit::Repeat;
  BPROPERTY(Edit, Range = "0.05,100", Tooltip = "Road width / pipe diameter / mesh width (m), times each point's scale") float width = 4.f;
  BPROPERTY(Edit, Range = "0.01,20", Tooltip = "Road thickness / mesh height (m)") float thickness = 0.2f;
  BPROPERTY(Edit, Range = "0.1,10", Tooltip = "Length of one piece along the curve (m): smoothness, and the mesh length when repeating") float segmentLength = 1.f;
  BPROPERTY(Edit, Tooltip = "Material (empty: grey grid)") std::string material;
  BPROPERTY(Edit, Tooltip = "A static collider while playing (characters and bodies stand on it)") bool collider = true;
};

BCLASS(Component)
struct SplineScatter {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Prefab placed along the curve (empty: the mesh below)") std::string prefab;
  BPROPERTY(Edit, Tooltip = "Mesh placed when there is no prefab") std::string mesh = "bdg:Cylinder";
  BPROPERTY(Edit, Range = "0.1,100", Tooltip = "Distance between copies (m)") float spacing = 3.f;
  BPROPERTY(Edit, Range = "0,20", Tooltip = "Copies sit this far to the side of the curve (m; negative: the left)") float sideOffset = 0.f;
  BPROPERTY(Edit, Range = "0,10", Tooltip = "Random shift of each copy (m)") float randomOffset = 0.f;
  BPROPERTY(Edit, Range = "0,180", Tooltip = "Random turn of each copy (degrees)") float randomYaw = 0.f;
  BPROPERTY(Edit, Tooltip = "Copies face along the curve") bool align = true;
  BPROPERTY(Edit, Tooltip = "Scale of each copy") Vec3 scale{1.f, 1.f, 1.f};
  BPROPERTY(Edit, Tooltip = "Same seed, same placement") int32_t seed = 1;
  // Places the copies (children under "Scatter"; the old ones go): one undo step.
  BFUNCTION(Button) void Scatter() { ++pending; }
  int32_t pending = 0; // not saved: the editor runs the placement
};

BENUM()
enum class SplineFollowMode { Once, Loop, PingPong };

BCLASS(Component)
struct SplineFollower {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Object with the Spline (empty: the parent)") std::string spline;
  BPROPERTY(Edit, Range = "0,100", Tooltip = "Metres per second") float speed = 3.f;
  BPROPERTY(Edit, Tooltip = "Once: stop at the end; Loop: start again; PingPong: back and forth") SplineFollowMode mode = SplineFollowMode::Loop;
  BPROPERTY(Edit, Tooltip = "Turn to face along the curve") bool align = true;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "Where to start (0 = start, 1 = end)") float startAt = 0.f;
  BPROPERTY(Edit, Tooltip = "Height above the curve (m)") float heightOffset = 0.f;
  BPROPERTY(Edit, Tooltip = "Move while playing") bool playing = true;
  BPROPERTY(Transient, Tooltip = "Distance travelled along the curve (m; while playing)") float distance = 0.f;
  BFUNCTION(Callable) void Play() { playing = true; }
  BFUNCTION(Callable) void Stop() { playing = false; }
  int32_t direction = 0; // not saved: +1 / -1 (ping-pong), 0 = not started
};

} // namespace bdg

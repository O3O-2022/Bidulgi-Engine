#pragma once
// Spline math (queue 6-5c): cubic Bezier segments between the points, an arc-length table so positions go by distance,
// closest point, moving frames (forward / up / side with roll), mesh sweeping and deforming, scatter placement.
// Everything here is plain math on a SplineCurve built from a Spline's points (optionally moved into world space);
// the Scene view, physics, play mode and the script functions all use it.
#include "Render3D/MeshGen.h"
#include "Spline/SplineComponents.h"
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <string>
#include <vector>

namespace bdg {
class Scene;

// Position and axes at a distance along the curve. side x up = forward; a mesh's (x, y, z) maps to
// (side, up, forward), so meshes keep their handedness.
struct SplineFrame {
  glm::vec3 position{0}, forward{0, 0, 1}, up{0, 1, 0}, side{1, 0, 0};
  glm::vec2 scale{1};
  float roll = 0; // degrees (already applied to up / side)
};

class SplineCurve {
public:
  SplineCurve() = default;
  // toWorld moves the points (object space) into another space (an object's world matrix); identity: object space.
  SplineCurve(const std::vector<SplinePoint>& points, bool closed, const glm::mat4& toWorld = glm::mat4(1.f));
  static SplineCurve Of(const Spline& s, const glm::mat4& toWorld = glm::mat4(1.f)) { return SplineCurve(s.points, s.closed, toWorld); }

  bool Valid() const { return !segs_.empty(); } // two points or more
  int Segments() const { return (int)segs_.size(); }
  bool Closed() const { return closed_; }
  float Length() const { return length_; }

  glm::vec3 AtDistance(float d) const;
  glm::vec3 DirectionAtDistance(float d) const; // unit
  SplineFrame FrameAtDistance(float d) const;
  glm::vec3 Evaluate(float t) const { return AtDistance(t * length_); } // t: 0..1 of the length
  // Distance along the curve of the point nearest to p (and that point).
  float ClosestDistance(const glm::vec3& p, glm::vec3* point = nullptr) const;
  // Distance along the curve where segment `seg` starts (point index seg); Length() for seg == Segments().
  float SegmentStart(int seg) const;
  // The segment and its parameter (0..1) at distance d.
  int SegmentAt(float d, float& u) const;
  // Bezier control points of a segment (for drawing handles): p0, c0, c1, p1.
  void Controls(int seg, glm::vec3& p0, glm::vec3& c0, glm::vec3& c1, glm::vec3& p1) const;
  // Points along the curve every `step` metres or less (and at every point): for drawing and picking.
  std::vector<glm::vec3> Polyline(float step) const;

  glm::vec3 upAxis{0, 1, 0}; // the space's up (world: the object's up)

private:
  struct Seg {
    glm::vec3 p0, c0, c1, p1;
    float roll0 = 0, roll1 = 0;
    glm::vec2 s0{1}, s1{1};
    float start = 0, length = 0;
    std::vector<float> lut; // cumulative length at u = i / (lut.size() - 1)
  };
  glm::vec3 Pos(const Seg& s, float u) const;
  glm::vec3 Deriv(const Seg& s, float u) const;
  float ParamAt(const Seg& s, float local) const;
  std::vector<Seg> segs_;
  float length_ = 0;
  bool closed_ = false;
};

// The tangents a point really uses (Auto and Linear are computed from the neighbours), relative to the point.
void ResolvedTangents(const std::vector<SplinePoint>& points, bool closed, size_t i, glm::vec3& in, glm::vec3& out);

// ---- meshes ----
// Bends `src` along the curve: the mesh's z range runs along the curve (one copy stretched over the whole length, or
// copies `pieceLength` long end to end), x along the side, y up; x and y are multiplied by `size` and each point's
// scale. tileV: texture v follows the distance (v = metres / tileV) instead of the mesh's own.
MeshData DeformAlong(const MeshData& src, const SplineCurve& curve, SplineMeshFit fit, float pieceLength, glm::vec2 size, float tileV = 0);
// The mesh a SplineMesh draws for a curve (object space). source: the mesh for shape Mesh (ignored otherwise).
MeshData BuildSplineMesh(const SplineMesh& sm, const SplineCurve& curve, const MeshData* source);
// Built-in shapes by name ("bdg:Cube", "cube", "bdg:Cylinder", ...): false if it is not one.
bool BuiltinMeshData(const std::string& name, MeshData& out);

// ---- scatter ----
struct SplinePlacement {
  glm::vec3 position{0};
  glm::quat rotation{1, 0, 0, 0}; // faces along the curve (engine forward -Z) when aligned
};
std::vector<SplinePlacement> ScatterAlong(const SplineCurve& curve, const SplineScatter& sc);

// ---- play mode ----
// Moves every SplineFollower's object along its spline. true: something moved.
bool TickSplineFollowers(Scene& scene, float dt);
// Puts an object at a world position (and rotation, if given) whatever its parent.
void SetWorldPose(Scene& scene, const std::string& id, const glm::vec3& position, const glm::quat* rotation);
// The rotation that faces `forward` (engine forward is -Z) with `up` up.
glm::quat FacingRotation(const glm::vec3& forward, const glm::vec3& up);

// The world matrix of the object whose component function is running (set by the "call" command, scripts and
// Graph), or null: Spline functions answer in world space when it is set.
const glm::mat4* CallWorld();
struct CallWorldScope {
  explicit CallWorldScope(const glm::mat4& world);
  ~CallWorldScope();
  CallWorldScope(const CallWorldScope&) = delete;
  CallWorldScope& operator=(const CallWorldScope&) = delete;
  glm::mat4 m;
  const glm::mat4* prev;
};

} // namespace bdg

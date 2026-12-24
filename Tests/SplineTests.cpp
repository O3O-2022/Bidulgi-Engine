// Splines (queue 6-5c): evaluation, arc length, closest point, deforming, scatter, followers, script functions.
#include "Core/Command.h"
#include "Core/Reflection.h"
#include "Scene/Components.h"
#include "Scene/GraphLibrary.h"
#include "Scene/Scene.h"
#include "Sequencer/Sequence.h"
#include "Sequencer/SequencePlayback.h"
#include "Spline/SplineCurve.h"
#include "bdg_test.h"
#include <cmath>
#include <cstdio>
#include <string>
#include <glm/gtc/matrix_transform.hpp>

using namespace bdg;

namespace {
SplinePoint P(float x, float y, float z, SplineTangent mode = SplineTangent::Auto) {
  SplinePoint p;
  p.position = {x, y, z};
  p.mode = mode;
  return p;
}
bool Near(const glm::vec3& a, const glm::vec3& b, float eps = 1e-3f) { return glm::length(a - b) < eps; }
bool Near(float a, float b, float eps = 1e-3f) { return std::abs(a - b) < eps; }
glm::vec3 Json3(const std::string& s) { // "[x,y,z]"
  glm::vec3 v(-999);
  std::sscanf(s.c_str(), "[%f,%f,%f]", &v.x, &v.y, &v.z);
  return v;
}
} // namespace

TEST_CASE("spline: evaluation and arc length (queue 6-5c)") {
  // two points: a straight line, positions by distance
  SplineCurve line({P(0, 0, 0), P(10, 0, 0)}, false);
  CHECK(line.Valid() && line.Segments() == 1);
  CHECK(Near(line.Length(), 10.f));
  CHECK(Near(line.Evaluate(0.f), {0, 0, 0}) && Near(line.Evaluate(1.f), {10, 0, 0}));
  CHECK(Near(line.Evaluate(0.25f), {2.5f, 0, 0}, 0.01f));
  CHECK(Near(line.DirectionAtDistance(5), {1, 0, 0}));
  // linear corners: an L of 4 + 3 m
  SplineCurve ell({P(0, 0, 0, SplineTangent::Linear), P(4, 0, 0, SplineTangent::Linear), P(4, 0, 3, SplineTangent::Linear)}, false);
  CHECK(Near(ell.Length(), 7.f, 0.01f));
  CHECK(Near(ell.AtDistance(4.f), {4, 0, 0}, 0.01f));
  CHECK(Near(ell.AtDistance(5.5f), {4, 0, 1.5f}, 0.02f));
  CHECK(Near(ell.SegmentStart(1), 4.f, 0.01f));
  // closed: a square loop through 4 linear points, 16 m round; distance wraps
  SplineCurve sq({P(0, 0, 0, SplineTangent::Linear), P(4, 0, 0, SplineTangent::Linear), P(4, 0, 4, SplineTangent::Linear), P(0, 0, 4, SplineTangent::Linear)}, true);
  CHECK(sq.Closed() && sq.Segments() == 4);
  CHECK(Near(sq.Length(), 16.f, 0.02f));
  CHECK(Near(sq.AtDistance(17.f), sq.AtDistance(1.f)));
  // Bezier handles: a quarter circle of radius 10 (handle length 0.5523 r), length pi * r / 2
  SplinePoint a = P(10, 0, 0, SplineTangent::Bezier), b = P(0, 0, 10, SplineTangent::Bezier);
  a.tangentOut = {0, 0, 5.523f};
  b.tangentIn = {5.523f, 0, 0};
  SplineCurve arc({a, b}, false);
  CHECK(Near(arc.Length(), 15.708f, 0.02f));
  CHECK(Near(glm::length(arc.Evaluate(0.5f)), 10.f, 0.01f)); // on the circle
  // auto tangents pass through every point
  SplineCurve smooth({P(0, 0, 0), P(5, 0, 5), P(10, 0, 0), P(15, 0, 5)}, false);
  CHECK(Near(smooth.AtDistance(smooth.SegmentStart(2)), {10, 0, 0}, 0.01f));
  // world space: the object's matrix moves the curve
  SplineCurve moved({P(0, 0, 0), P(10, 0, 0)}, false, glm::translate(glm::mat4(1.f), glm::vec3(0, 5, 0)));
  CHECK(Near(moved.Evaluate(1.f), {10, 5, 0}) && Near(moved.Length(), 10.f));
  // frames: up stays up on a flat curve, roll turns it, scale blends
  SplinePoint r0 = P(0, 0, 0), r1 = P(0, 0, 10);
  r1.roll = 90;
  r1.scale = {3, 1};
  SplineCurve rolled({r0, r1}, false);
  SplineFrame f0 = rolled.FrameAtDistance(0), f1 = rolled.FrameAtDistance(10), fm = rolled.FrameAtDistance(5);
  CHECK(Near(f0.forward, {0, 0, 1}) && Near(f0.up, {0, 1, 0}) && Near(f0.side, {1, 0, 0}));
  CHECK(Near(f1.up, {-1, 0, 0}) && Near(f1.roll, 90.f));
  CHECK(Near(fm.scale.x, 2.f, 0.01f));
  CHECK(!SplineCurve({P(1, 2, 3)}, false).Valid()); // one point: no curve
}

TEST_CASE("spline: closest point (queue 6-5c)") {
  SplineCurve line({P(0, 0, 0), P(10, 0, 0)}, false);
  glm::vec3 q;
  CHECK(Near(line.ClosestDistance({3, 4, 0}, &q), 3.f, 0.01f) && Near(q, {3, 0, 0}, 0.01f));
  CHECK(Near(line.ClosestDistance({-5, 0, 0}, &q), 0.f, 0.01f) && Near(q, {0, 0, 0}, 0.01f)); // past the start: the end
  SplinePoint a = P(10, 0, 0, SplineTangent::Bezier), b = P(0, 0, 10, SplineTangent::Bezier);
  a.tangentOut = {0, 0, 5.523f};
  b.tangentIn = {5.523f, 0, 0};
  SplineCurve arc({a, b}, false);
  arc.ClosestDistance({20, 0, 20}, &q); // the circle point towards (1, 0, 1)
  CHECK(Near(q, {7.071f, 0, 7.071f}, 0.03f));
  CHECK(Near(arc.ClosestDistance({20, 0, 20}), arc.Length() * 0.5f, 0.05f));
}

TEST_CASE("spline: deform, road and pipe meshes (queue 6-5c)") {
  SplineCurve line({P(0, 0, 0), P(0, 0, 10)}, false);
  MeshData cube;
  CHECK(BuiltinMeshData("bdg:Cube", cube) && !BuiltinMeshData("bdg:Teapot", cube));
  // stretched: one copy from z 0 to 10, x and y scaled by size
  MeshData s = DeformAlong(cube, line, SplineMeshFit::Stretch, 0, {2, 3});
  CHECK(s.vertices.size() == cube.vertices.size() && s.indices.size() == cube.indices.size());
  glm::vec3 lo(1e9f), hi(-1e9f);
  for (const Vertex3D& v : s.vertices) { lo = glm::min(lo, {v.px, v.py, v.pz}); hi = glm::max(hi, {v.px, v.py, v.pz}); }
  CHECK(Near(lo, {-1, -1.5f, 0}, 0.01f) && Near(hi, {1, 1.5f, 10}, 0.01f));
  // repeated: 1 m pieces -> 10 copies
  MeshData r = DeformAlong(cube, line, SplineMeshFit::Repeat, 1.f, {1, 1});
  CHECK(r.vertices.size() == cube.vertices.size() * 10 && r.indices.size() == cube.indices.size() * 10);
  // bent: every vertex of a deformed thin mesh lies its x offset from the curve (a quarter circle)
  SplinePoint a = P(10, 0, 0, SplineTangent::Bezier), b = P(0, 0, 10, SplineTangent::Bezier);
  a.tangentOut = {0, 0, 5.523f};
  b.tangentIn = {5.523f, 0, 0};
  SplineCurve arc({a, b}, false);
  SplineMesh road;
  road.width = 2;
  road.thickness = 0.2f;
  MeshData m = BuildSplineMesh(road, arc, nullptr);
  CHECK(!m.vertices.empty() && m.indices.size() % 3 == 0);
  float rmin = 1e9f, rmax = 0;
  for (const Vertex3D& v : m.vertices) {
    const float rr = std::sqrt(v.px * v.px + v.pz * v.pz);
    rmin = std::min(rmin, rr);
    rmax = std::max(rmax, rr);
  }
  CHECK(Near(rmin, 9.f, 0.05f) && Near(rmax, 11.f, 0.05f)); // the road is 2 m wide around the 10 m circle
  bool topUp = false; // the top faces up
  for (const Vertex3D& v : m.vertices) topUp = topUp || (v.py > -0.01f && v.ny > 0.99f);
  CHECK(topUp);
  road.shape = SplineMeshShape::Pipe;
  MeshData pipe = BuildSplineMesh(road, line, nullptr);
  bool round = true;
  for (const Vertex3D& v : pipe.vertices) round = round && Near(std::sqrt(v.px * v.px + v.py * v.py), 1.f, 0.01f);
  CHECK(!pipe.vertices.empty() && round);
  road.shape = SplineMeshShape::Mesh;
  CHECK(BuildSplineMesh(road, line, nullptr).vertices.empty()); // no source mesh
  CHECK(!BuildSplineMesh(road, line, &cube).vertices.empty());
}

TEST_CASE("spline: scatter placement (queue 6-5c)") {
  SplineCurve line({P(0, 0, 0), P(10, 0, 0)}, false);
  SplineScatter sc;
  sc.spacing = 2.5f;
  std::vector<SplinePlacement> p = ScatterAlong(line, sc);
  CHECK(p.size() == 5); // 0, 2.5, 5, 7.5, 10
  CHECK(Near(p[2].position, {5, 0, 0}, 0.01f));
  const glm::vec3 facing = p[0].rotation * glm::vec3(0, 0, -1); // aligned: engine forward along the curve
  CHECK(Near(facing, {1, 0, 0}, 0.01f));
  sc.sideOffset = 2;
  CHECK(Near(ScatterAlong(line, sc)[0].position.z, -2.f, 0.01f)); // side = up x forward = -Z here
  sc.randomOffset = 1;
  sc.randomYaw = 45;
  std::vector<SplinePlacement> a = ScatterAlong(line, sc), b = ScatterAlong(line, sc);
  CHECK(a.size() == b.size() && Near(a[3].position, b[3].position)); // the same seed, the same placement
  sc.seed = 2;
  CHECK(!Near(ScatterAlong(line, sc)[3].position, a[3].position, 1e-4f));
}

TEST_CASE("spline: followers and functions (queue 6-5c)") {
  Scene scene;
  std::string err;
  scene.Create("path", "Path");
  CHECK(scene.AddComponent("path", Transform::StaticType(), R"({"position":[0,1,0]})", &err));
  CHECK(scene.AddComponent("path", Spline::StaticType(), R"({"points":[{"position":[0,0,0]},{"position":[10,0,0]}]})", &err));
  scene.Create("cart", "Cart");
  CHECK(scene.AddComponent("cart", Transform::StaticType(), "", &err));
  CHECK(scene.AddComponent("cart", SplineFollower::StaticType(), R"({"spline":"path","speed":4,"mode":"PingPong"})", &err));
  TickSplineFollowers(scene, 0.f); // first frame: the start
  CHECK(Near(glm::vec3(scene.WorldMatrix("cart")[3]), {0, 1, 0}));
  TickSplineFollowers(scene, 1.f);
  CHECK(Near(glm::vec3(scene.WorldMatrix("cart")[3]), {4, 1, 0}, 0.02f));
  const glm::vec3 fwd = glm::vec3(scene.WorldMatrix("cart") * glm::vec4(0, 0, -1, 0));
  CHECK(Near(fwd, {1, 0, 0}, 0.01f)); // faces along the curve
  TickSplineFollowers(scene, 2.f); // 12 m: bounced back from the end to 8
  CHECK(Near(glm::vec3(scene.WorldMatrix("cart")[3]), {8, 1, 0}, 0.02f));
  // the reflected functions: object space, or world space on an object (call / scripts / Graph)
  const Spline& sp = *static_cast<const Spline*>(scene.Find("path")->Find("Spline")->data);
  std::string out;
  CHECK(Registry::Call(const_cast<Spline*>(&sp), Spline::StaticType(), "Length", {}, &out) && Near(std::stof(out), 10.f));
  CHECK(Registry::Call(const_cast<Spline*>(&sp), Spline::StaticType(), "Evaluate", {"0.5"}, &out) && Near(Json3(out), {5, 0, 0}));
  {
    CallWorldScope world(scene.WorldMatrix("path"));
    CHECK(Registry::Call(const_cast<Spline*>(&sp), Spline::StaticType(), "Evaluate", {"0.5"}, &out) && Near(Json3(out), {5, 1, 0}));
    CHECK(Registry::Call(const_cast<Spline*>(&sp), Spline::StaticType(), "ClosestPoint", {"[3,9,0]"}, &out) && Near(Json3(out), {3, 1, 0}, 0.01f));
  }
  CHECK(Registry::Call(const_cast<Spline*>(&sp), Spline::StaticType(), "ClosestT", {"[3,9,0]"}, &out) && Near(std::stof(out), 0.3f, 0.002f));
}

TEST_CASE("spline: Graph nodes and the call command answer in world space (queue 6-5c)") {
  Scene scene;
  CommandBus bus(scene);
  std::string err, out;
  scene.Create("path", "Path");
  CHECK(scene.AddComponent("path", Transform::StaticType(), R"({"position":[0,2,0]})", &err));
  CHECK(scene.AddComponent("path", Spline::StaticType(), R"({"points":[{"position":[0,0,0]},{"position":[0,0,8]}]})", &err));
  const std::vector<GraphNodeDesc> lib = BuildGraphNodeLibrary("Spline");
  const GraphNodeDesc* eval = FindGraphNode(lib, "Spline.Evaluate");
  const GraphNodeDesc* len = FindGraphNode(lib, "Spline.Length");
  const GraphNodeDesc* closest = FindGraphNode(lib, "Spline.ClosestPoint");
  CHECK(eval && len && closest && eval->kind == GraphNodeDesc::Kind::Pure);
  if (!eval || !len || !closest) return;
  CHECK(RunGraphNode(bus, scene, *eval, "path", {"0.25"}, &out, &err) && Near(Json3(out), {0, 2, 2}, 0.01f));
  CHECK(RunGraphNode(bus, scene, *len, "path", {}, &out, &err) && Near(std::stof(out), 8.f));
  CHECK(RunGraphNode(bus, scene, *closest, "path", {"[5,0,3]"}, &out, &err) && Near(Json3(out), {0, 2, 3}, 0.01f));
  Command c;
  c.name = "call";
  c.target = "path";
  c.args = R"({"type":"Spline","function":"Evaluate","args":[1]})";
  CHECK(bus.Execute(c, &err) && Near(Json3(bus.LastResult()), {0, 2, 8}, 0.01f));
}

TEST_CASE("spline: Sequencer path track moves an object along a spline (queue 6-5c)") {
  Scene scene;
  std::string err;
  scene.Create("path", "Path");
  CHECK(scene.AddComponent("path", Transform::StaticType(), R"({"position":[0,1,0]})", &err));
  CHECK(scene.AddComponent("path", Spline::StaticType(), R"({"points":[{"position":[0,0,0]},{"position":[10,0,0]}]})", &err));
  scene.Create("cam", "Cam");
  CHECK(scene.AddComponent("cam", Transform::StaticType(), R"({"position":[0,9,9]})", &err));
  SequenceDef def;
  CHECK(ParseSequence("{\"sequence\":1,\"length\":4}\n{\"track\":\"path\",\"object\":\"cam\",\"sections\":[{\"start\":0,\"end\":2,\"target\":\"path\"}]}\n", def, &err));
  CHECK(def.tracks.size() == 1 && def.tracks[0].kind == SeqTrack::Kind::Path);
  CHECK(WriteSequence(def).find("\"path\"") != std::string::npos);
  std::vector<SeqPathAt> at;
  EvalPaths(def, 1.f, at);
  CHECK(at.size() == 1 && Near(at[0].u, 0.5f));
  at.clear();
  EvalPaths(def, 3.f, at); // after the section: stays at the end
  CHECK(at.size() == 1 && Near(at[0].u, 1.f));
  SequenceApplier ap;
  ap.Apply(scene, def, 0.5f, {});
  CHECK(Near(glm::vec3(scene.WorldMatrix("cam")[3]), {2.5f, 1, 0}, 0.02f));
  CHECK(Near(glm::vec3(scene.WorldMatrix("cam") * glm::vec4(0, 0, -1, 0)), {1, 0, 0}, 0.01f)); // looks along the path
  ap.Restore(scene);
  CHECK(Near(glm::vec3(scene.WorldMatrix("cam")[3]), {0, 9, 9}));
}

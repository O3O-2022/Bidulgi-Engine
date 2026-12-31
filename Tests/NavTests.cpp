// AI-1: navigation mesh baking, path search, agents (Docs/features/navigation.md).
#include "AI/NavCrowd.h"
#include "AI/NavMesh.h"
#include "bdg_test.h"
#include <glm/glm.hpp>
#include <cmath>

using bdg::nav::Agent;
using bdg::nav::Geometry;
using bdg::nav::NavMesh;
using bdg::nav::Obstacle;
using bdg::nav::Settings;
using bdg::nav::Status;

namespace {
void Floor(Geometry& g, float x0, float z0, float x1, float z1, float y = 0) {
  g.AddBox({(x0 + x1) / 2, y - 0.5f, (z0 + z1) / 2}, {(x1 - x0) / 2, 0.5f, (z1 - z0) / 2});
}
void Wall(Geometry& g, float x0, float z0, float x1, float z1, float height = 2.5f) {
  g.AddBox({(x0 + x1) / 2, height / 2, (z0 + z1) / 2}, {(x1 - x0) / 2, height / 2, (z1 - z0) / 2});
}
float Length(const std::vector<glm::vec3>& p) {
  float l = 0;
  for (size_t i = 1; i < p.size(); ++i) l += glm::distance(p[i - 1], p[i]);
  return l;
}
// Every point along the path is walkable (the smoothing never cuts through a wall).
bool Stays(const NavMesh& m, const std::vector<glm::vec3>& p) {
  for (size_t i = 1; i < p.size(); ++i)
    for (int k = 0; k <= 40; ++k)
      if (!m.Walkable(glm::mix(p[i - 1], p[i], k / 40.f))) return false;
  return true;
}
}

TEST_CASE("nav: an open floor gives a straight path") {
  Geometry g;
  Floor(g, -10, -10, 10, 10);
  NavMesh m;
  CHECK(m.Build(g, {}));
  std::vector<glm::vec3> p;
  CHECK(m.FindPath({-8, 0, -8}, {8, 0, 8}, p));
  CHECK_EQ(p.size(), size_t(2));
  CHECK(Length(p) < 22.8f);
  CHECK(std::abs(p.back().x - 8) < 0.2f);
}

TEST_CASE("nav: a path goes around a wall and keeps the agent radius from it") {
  Geometry g;
  Floor(g, -10, -10, 10, 10);
  Wall(g, -0.5f, -10, 0.5f, 6);
  NavMesh m;
  CHECK(m.Build(g, {}));
  std::vector<glm::vec3> p;
  CHECK(m.FindPath({-5, 0, 0}, {5, 0, 0}, p));
  CHECK(Stays(m, p));
  bool past = false;
  for (const glm::vec3& v : p) past = past || v.z > 6.3f;
  CHECK(past);
  CHECK(!m.Walkable({0.6f, 0, 0})); // within the radius of the wall
  CHECK(m.Walkable({1.2f, 0, 0}));
}

TEST_CASE("nav: a maze is solved") {
  Geometry g;
  Floor(g, 0, 0, 20, 20);
  for (int i = 1; i < 5; ++i) Wall(g, 4.f * i - 0.25f, i % 2 ? 0.f : 3.f, 4.f * i + 0.25f, i % 2 ? 17.f : 20.f);
  NavMesh m;
  CHECK(m.Build(g, {}));
  std::vector<glm::vec3> p;
  CHECK(m.FindPath({2, 0, 2}, {18, 0, 2}, p));
  CHECK(Stays(m, p));
  CHECK(Length(p) > 60);
}

TEST_CASE("nav: a sealed goal fails") {
  Geometry g;
  Floor(g, -10, -10, 10, 10);
  Wall(g, 2, 2, 6, 2.5f);
  Wall(g, 2, 5.5f, 6, 6);
  Wall(g, 2, 2, 2.5f, 6);
  Wall(g, 5.5f, 2, 6, 6);
  NavMesh m;
  CHECK(m.Build(g, {}));
  std::vector<glm::vec3> p;
  CHECK(!m.FindPath({-5, 0, -5}, {4, 0, 4}, p));
  CHECK(p.empty());
  CHECK(!m.FindPath({-5, 0, -5}, {50, 0, 50}, p)); // off the mesh
}

TEST_CASE("nav: a gentle ramp is walked up, a steep one is not") {
  for (const float angle : {30.f, 60.f}) {
    Geometry g;
    Floor(g, -10, -5, 0, 5);
    const float a = glm::radians(angle), run = 3.f / std::tan(a);
    const glm::vec3 p0{0, 0, -2}, p1{run, 3, -2}, p2{run, 3, 2}, p3{0, 0, 2};
    g.AddTriangle(p0, p2, p1);
    g.AddTriangle(p0, p3, p2);
    Floor(g, run, -5, run + 8, 5, 3);
    NavMesh m;
    CHECK(m.Build(g, {}));
    std::vector<glm::vec3> p;
    CHECK_EQ(m.FindPath({-5, 0, 0}, {run + 4, 3, 0}, p), angle < 45);
    if (!p.empty()) CHECK(std::abs(p.back().y - 3) < 0.3f);
  }
}

TEST_CASE("nav: stairs within the step height are climbed, a high ledge is not") {
  for (const float rise : {0.25f, 0.8f}) {
    Geometry g;
    Floor(g, -10, -3, 0, 3);
    for (int i = 0; i < 6; ++i) {
      const float h = rise * (i + 1);
      g.AddBox({0.5f + i, h / 2, 0}, {0.5f, h / 2, 3});
    }
    NavMesh m;
    CHECK(m.Build(g, {}));
    std::vector<glm::vec3> p;
    CHECK_EQ(m.FindPath({-5, 0, 0}, {5.2f, rise * 6, 0}, p), rise <= 0.4f);
  }
}

TEST_CASE("nav: a bridge and the ground under it are separate floors") {
  Geometry g;
  Floor(g, -10, -10, 10, 10);
  g.AddBox({0, 2.9f, 0}, {4, 0.1f, 1.5f}); // deck, top at 3
  for (int i = 0; i < 12; ++i) { // stairs up to it from the west
    const float h = 0.25f * (i + 1);
    g.AddBox({-10.f + 0.5f * i + 0.25f, h / 2, 0}, {0.25f, h / 2, 1.5f});
  }
  NavMesh m;
  CHECK(m.Build(g, {}));
  std::vector<glm::vec3> p;
  CHECK(m.FindPath({-9.9f, 0.25f, 0}, {3, 3, 0}, p)); // over the deck
  CHECK(!p.empty() && std::abs(p.back().y - 3) < 0.3f);
  CHECK(m.FindPath({0, 0, -5}, {0, 0, 5}, p)); // under it
  CHECK(Length(p) < 11);
}

TEST_CASE("nav: a low ceiling is not walkable") {
  Geometry g;
  Floor(g, -10, -10, 10, 10);
  g.AddBox({0, 1.6f, 0}, {1, 0.1f, 10}); // 1.5 m clearance
  NavMesh m;
  CHECK(m.Build(g, {}));
  std::vector<glm::vec3> p;
  CHECK(!m.FindPath({-5, 0, 0}, {5, 0, 0}, p));
}

TEST_CASE("nav: an obstacle closes a door and frees it again without a bake") {
  Geometry g;
  Floor(g, -10, -10, 10, 10);
  Wall(g, -0.5f, -10, 0.5f, -1);
  Wall(g, -0.5f, 1, 0.5f, 7);
  NavMesh m;
  CHECK(m.Build(g, {}));
  std::vector<glm::vec3> open, around, p;
  CHECK(m.FindPath({-5, 0, 0}, {5, 0, 0}, open));
  CHECK(Length(open) < 10.5f);
  const uint64_t revision = m.Revision();
  Obstacle door;
  door.center = {0, 1, 0};
  door.halfExtents = {0.2f, 1, 1.2f};
  const int id = m.AddObstacle(door);
  CHECK(m.Revision() != revision);
  CHECK(!m.Walkable({0, 0, 0}));
  CHECK(!m.SegmentClear({-5, 0, 0}, {5, 0, 0}));
  CHECK(m.FindPath({-5, 0, 0}, {5, 0, 0}, around));
  CHECK(Length(around) > 16);
  Obstacle plug = door;
  plug.center = {0, 1, 8.5f};
  plug.halfExtents = {0.2f, 1, 1.8f};
  const int id2 = m.AddObstacle(plug);
  CHECK(!m.FindPath({-5, 0, 0}, {5, 0, 0}, p));
  m.RemoveObstacle(id2);
  door.center = {0, 1, 4}; // slid aside, into the wall
  m.MoveObstacle(id, door);
  CHECK(m.FindPath({-5, 0, 0}, {5, 0, 0}, p));
  CHECK(Length(p) < 10.5f);
}

TEST_CASE("nav: terrain height fields are walkable where not too steep") {
  Geometry g;
  Geometry::Field f;
  f.origin = {0, 0, 0};
  f.samples = 21;
  f.spacing = {1, 1};
  for (int z = 0; z < 21; ++z)
    for (int x = 0; x < 21; ++x) f.heights.push_back(x < 8 ? 0.f : x > 16 ? 8 * 0.5f : (x - 8) * 0.5f);
  g.fields.push_back(f);
  NavMesh m;
  CHECK(m.Build(g, {}));
  std::vector<glm::vec3> p;
  CHECK(m.FindPath({2, 0, 10}, {19, 4, 10}, p));
  float y = 0;
  CHECK(m.Height({12, 2, 10}, y));
  CHECK(std::abs(y - 2) < 0.3f);
}

TEST_CASE("nav: an agent walks its path and arrives") {
  Geometry g;
  Floor(g, -10, -10, 10, 10);
  Wall(g, -0.5f, -10, 0.5f, 6);
  NavMesh m;
  CHECK(m.Build(g, {}));
  Agent a;
  a.position = {-5, 0, 0};
  a.MoveTo({5, 0, 0});
  bool onMesh = true;
  for (int i = 0; i < 1200 && a.status == Status::Moving; ++i) {
    bdg::nav::UpdateAgents(m, {&a}, 1.f / 60);
    onMesh = onMesh && m.Walkable(a.position);
  }
  CHECK(a.status == Status::Arrived);
  CHECK(glm::distance(a.position, glm::vec3(5, 0, 0)) < 0.35f);
  CHECK(onMesh);
}

TEST_CASE("nav: agents meeting head on pass each other") {
  Geometry g;
  Floor(g, -10, -2, 10, 2);
  NavMesh m;
  CHECK(m.Build(g, {}));
  Agent a, b;
  a.position = {-6, 0, 0};
  b.position = {6, 0, 0};
  a.MoveTo({6, 0, 0});
  b.MoveTo({-6, 0, 0});
  float closest = 100;
  for (int i = 0; i < 900; ++i) {
    bdg::nav::UpdateAgents(m, {&a, &b}, 1.f / 60);
    closest = std::min(closest, glm::distance(a.position, b.position));
  }
  CHECK(a.status == Status::Arrived);
  CHECK(b.status == Status::Arrived);
  CHECK(closest > 0.7f); // radii 0.4 + 0.4
}

TEST_CASE("nav: a closed way is reported as failed") {
  Geometry g;
  Floor(g, -10, -2, 10, 2);
  NavMesh m;
  CHECK(m.Build(g, {}));
  Agent a;
  a.position = {-6, 0, 0};
  a.MoveTo({6, 0, 0});
  for (int i = 0; i < 30; ++i) bdg::nav::UpdateAgents(m, {&a}, 1.f / 60);
  CHECK(a.status == Status::Moving);
  Obstacle wall;
  wall.center = {0, 1, 0};
  wall.halfExtents = {0.5f, 1, 3};
  m.AddObstacle(wall);
  for (int i = 0; i < 30; ++i) bdg::nav::UpdateAgents(m, {&a}, 1.f / 60);
  CHECK(a.status == Status::Failed);
  CHECK(glm::length(a.velocity) < 0.01f);
}

TEST_CASE("nav: a goal inside something standing on the floor ends next to it") {
  Geometry g;
  Floor(g, -10, -10, 10, 10);
  g.AddBox({5, 1, 0}, {0.5f, 1, 0.5f}); // a character with a static collider
  NavMesh m;
  CHECK(m.Build(g, {}));
  std::vector<glm::vec3> p;
  CHECK(m.FindPath({-5, 0, 0}, {5, 1, 0}, p));
  CHECK(!p.empty() && glm::distance(glm::vec2(p.back().x, p.back().z), glm::vec2(5, 0)) < 1.5f && p.back().y < 0.5f);
}

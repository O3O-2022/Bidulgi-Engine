#pragma once
// Navigation mesh (AI-1, Docs/features/navigation.md): the walkable surface of the static world, baked into a grid of
// square cells that can hold several floors per cell (a bridge and the ground under it). Own code, no Recast.
// A walkable cell is flat enough (max slope), has room above (agent height) and is at least the agent radius away
// from walls and drops; neighbouring cells connect when their heights differ by no more than the step height.
// Obstacles block and free cells while the game runs, without a new bake. Pure data: no scene, no GPU.
#include <glm/glm.hpp>
#include <cstdint>
#include <map>
#include <vector>

namespace bdg::nav {

struct Settings {
  float cellSize = 0.25f;  // metres
  float agentRadius = 0.4f;
  float agentHeight = 1.8f;
  float maxSlope = 45.f;   // degrees
  float stepHeight = 0.4f;
};

// The world to bake, in world space.
struct Geometry {
  struct Solid { std::vector<glm::vec3> points; std::vector<uint32_t> indices; };
  std::vector<glm::vec3> surface;      // loose triangles (3 points each): level meshes
  std::vector<Solid> solids;           // convex shapes: filled from their lowest to their highest point
  struct Field { glm::vec3 origin{0}; glm::vec2 spacing{1}; int samples = 0; std::vector<float> heights; };
  std::vector<Field> fields;           // height fields (terrain): solid below the height

  void AddTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c); // counter clockwise seen from above = floor
  void AddSolid(std::vector<glm::vec3> points, std::vector<uint32_t> indices);
  void AddBox(const glm::vec3& center, const glm::vec3& halfExtents, float yawDegrees = 0, float pitchDegrees = 0, float rollDegrees = 0);
  bool Empty() const { return surface.empty() && solids.empty() && fields.empty(); }
};

struct Obstacle { // blocks the cells an agent's centre may not enter
  glm::vec3 center{0};
  glm::vec3 halfExtents{0.5f}; // box; a cylinder uses x as its radius
  float yaw = 0;               // degrees
  bool cylinder = false;
};

class NavMesh {
public:
  static constexpr int kMaxCells = 4'000'000; // columns: a 500 m square at 0.25 m

  // False: nothing walkable or too large (then the mesh is empty).
  bool Build(const Geometry& geometry, const Settings& settings);
  void Clear();
  bool Empty() const { return nodes_.empty(); }
  const Settings& Config() const { return settings_; }
  size_t Cells() const { return nodes_.size(); }
  float BuildMs() const { return buildMs_; }

  // The walkable cell nearest to a point (within maxDistance sideways, preferring the floor at the point's height).
  bool Nearest(const glm::vec3& point, float maxDistance, glm::vec3& out) const;
  bool Walkable(const glm::vec3& point) const; // the point's own cell is walkable and not blocked
  // A smoothed path, start and end included. False: no way there (blocked, another island, off the mesh).
  bool FindPath(const glm::vec3& from, const glm::vec3& to, std::vector<glm::vec3>& path) const;
  // A straight walk from a to b stays on walkable cells.
  bool SegmentClear(const glm::vec3& a, const glm::vec3& b) const;
  // The point's height on the floor under (or over) it; false off the mesh.
  bool Height(const glm::vec3& point, float& y) const;

  int AddObstacle(const Obstacle& o);
  void MoveObstacle(int id, const Obstacle& o);
  void RemoveObstacle(int id);
  uint64_t Revision() const { return revision_; } // changes when cells are blocked or freed
  // Recomputes which cells are connected after obstacles changed (a failed search is then instant). Not thread safe:
  // call it before searching from several threads.
  void Refresh();

  // Cells merged into rectangles, for drawing: four corners each.
  struct Quad { glm::vec3 p[4]; bool blocked = false; };
  std::vector<Quad> Quads() const;

private:
  struct Node {
    float y = 0;
    int32_t x = 0, z = 0;
    int32_t next[4] = {-1, -1, -1, -1}; // +x, +z, -x, -z
    uint16_t blocked = 0;               // obstacles covering it
  };
  Settings settings_;
  glm::vec3 origin_{0};
  int nx_ = 0, nz_ = 0;
  std::vector<uint32_t> columns_; // nx*nz + 1: first node of each column
  std::vector<Node> nodes_;
  std::vector<int32_t> region_;   // connected free cells (-1: blocked)
  struct Placed { Obstacle shape; std::vector<uint32_t> cells; };
  std::map<int, Placed> obstacles_;
  int nextObstacle_ = 1;
  uint64_t revision_ = 1;
  float buildMs_ = 0;
  bool dirty_ = false;            // region_ is out of date

  glm::vec3 Center(int node) const;
  int NodeAt(const glm::vec3& p, float heightTolerance) const; // this column only
  int NearestNode(const glm::vec3& p, float maxDistance, int region = -1) const; // region: only cells connected to it
  bool Walk(int from, const glm::vec2& a, const glm::vec2& b, int* end) const; // straight walk in cell units
  int Diagonal(int node, int dx, int dz) const; // -1 unless both ways round connect to the same cell
  void Mark(Placed& p);
  void Unmark(Placed& p);
  void Regions();
};

} // namespace bdg::nav

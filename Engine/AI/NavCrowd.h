#pragma once
// Agents on a navigation mesh (AI-1): each follows its path, keeps out of the others' way (sampled velocity
// obstacles, each side giving half), stays on walkable cells and finds a new path when the way closes.
#include "AI/NavMesh.h"
#include <glm/glm.hpp>
#include <cstdint>
#include <vector>

namespace bdg::nav {

enum class Status { Idle, Moving, Arrived, Failed };

struct Agent {
  // settings
  float radius = 0.4f, speed = 3.5f, acceleration = 12.f, stoppingDistance = 0.2f;
  bool avoidance = true;
  // state
  glm::vec3 position{0}; // on the floor (feet)
  glm::vec3 velocity{0};
  glm::vec3 target{0};
  Status status = Status::Idle;
  std::vector<glm::vec3> path;
  size_t corner = 0;         // next path point
  uint64_t revision = 0;     // mesh revision the path was made on
  bool needsPath = false;
  float stuck = 0;           // seconds without getting closer
  float best = 0;            // closest remaining distance so far

  void MoveTo(const glm::vec3& point); // a new order: path on the next update
  void Stop();
  float Remaining() const;             // metres along the path
};

// Moves every agent by dt. Paths asked for are found first, spread over the job workers (same result in any order).
void UpdateAgents(NavMesh& mesh, const std::vector<Agent*>& agents, float dt);

} // namespace bdg::nav

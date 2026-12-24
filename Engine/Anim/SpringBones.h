#pragma once
// Spring / jiggle bones (7-1b): tails, hair, ears, accessories. A chain is a root joint (kept animated) and the joints
// below it along the first child; every joint after the root is a particle in world space that swings behind the
// motion: pulled back to where the animated pose puts it (stiffness), slowed (damping), pulled down (gravity), kept at
// its bone length and outside the collider capsules. The simulation runs in fixed 1/120 s steps (leftover time carried
// to the next frame), so the same motion comes out at any frame rate. The joints are then turned so each bone points
// at its particle (the pose's local rotations change, like the IK solvers).
#include "Anim/Skeleton.h"
#include <vector>

namespace bdg {

struct SpringChainDef {
  int root = -1;
  int length = 8;          // joints, the root included
  float stiffness = 60.f;  // 1/s^2
  float damping = 5.f;     // 1/s
  float gravity = 0.3f;    // share of 9.81 m/s^2, downwards in world space
  float radius = 0.03f;
};
struct SpringColliderDef {
  int bone = -1;
  float radius = 0.1f, length = 0.f; // capsule from the joint towards its first child; 0 = a sphere
};

struct SpringState {
  struct Chain {
    std::vector<int> joints;            // root first
    std::vector<glm::vec3> pos, prev;   // per joint (world); [0] unused
    std::vector<float> len;
  };
  std::vector<Chain> chains;
  float carry = 0;    // simulated time not yet stepped
  bool ready = false;
  float offset = 0, speed = 0; // last frame: largest distance from the animated place, fastest joint
};

constexpr float kSpringStep = 1.f / 120.f;

// pose / model: the animated pose (changed in place); world: the object's matrix; weight 0..1 blends the result in.
void SolveSprings(const Skeleton& sk, LocalPose& pose, std::vector<glm::mat4>& model, const glm::mat4& world,
                  const std::vector<SpringChainDef>& chains, const std::vector<SpringColliderDef>& colliders, SpringState& state, float dt,
                  float weight = 1.f);

} // namespace bdg

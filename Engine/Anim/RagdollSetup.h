#pragma once
// Ragdoll bodies from a skeleton (7-1b): one capsule per skinned joint, from the joint to its first skinned child (a
// leaf gets a short bone along its parent's direction), joints with swing / twist limits to the nearest simulated
// ancestor, mass shared by bone length. The per-bone setup (Ragdoll::bones: on / off, radius, limits, weight) is
// applied on top; GenerateRagdollSetup fills it with the automatic values so the editor can show and change them.
#include "Anim/Skeleton.h"
#include "Physics/PhysicsWorld.h"
#include <vector>

namespace bdg {
struct Ragdoll;

struct RagdollBuild {
  std::vector<PhysicsWorld::RagdollBone> bones; // for PhysicsWorld::AddRagdoll
  std::vector<int> boneOfJoint;                 // joint -> bone (-1: follows its parent)
  std::vector<int> jointOfBone;                 // bone -> joint
  std::vector<glm::mat4> boneToJoint;           // per bone: body frame -> joint frame
  std::vector<float> weight;                    // per joint: the setup's weight (1 unless set)
};
// model: the pose in model space; world: the object's matrix. limpFrom >= 0: only that joint and the joints under it
// are dynamic, the other bones are kinematic (a hit reaction). Returns false when no joint is skinned.
bool BuildRagdoll(const Skeleton& sk, const std::vector<glm::mat4>& model, const glm::mat4& world, const Ragdoll& rag, int limpFrom,
                  RagdollBuild& out);
// Fills rag.bones with every skinned joint and its automatic values (from the rest pose); returns how many.
size_t GenerateRagdollSetup(const Skeleton& sk, Ragdoll& rag);
// True when joint j is `root` or under it.
bool JointUnder(const Skeleton& sk, int j, int root);
} // namespace bdg

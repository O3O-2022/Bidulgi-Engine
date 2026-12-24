#include "Anim/RagdollSetup.h"
#include "Anim/IK.h"
#include "Scene/Components.h"
#include <algorithm>
#include <cctype>
#include <string>

namespace bdg {
namespace {
bool NameHas(const std::string& name, std::initializer_list<const char*> parts) {
  std::string n = name;
  for (char& c : n) c = (char)std::tolower((unsigned char)c);
  for (const char* p : parts)
    if (n.find(p) != std::string::npos) return true;
  return false;
}
const RagdollBoneSetup* SetupOf(const Ragdoll& rag, const std::string& bone) {
  for (const RagdollBoneSetup& b : rag.bones)
    if (b.bone == bone) return &b;
  return nullptr;
}
int FirstSkinnedChild(const Skeleton& sk, size_t j) {
  for (size_t c = j + 1; c < sk.joints.size(); ++c)
    if (sk.joints[c].parent == (int)j && sk.joints[c].skinned) return (int)c;
  return -1;
}
// The capsule of joint j in world space: start (the joint), end (its child, or a short leaf bone).
void BoneSegment(const Skeleton& sk, const std::vector<glm::mat4>& model, const glm::mat4& world, size_t j, glm::vec3& start, glm::vec3& end) {
  start = glm::vec3(world * model[j][3]);
  const int child = FirstSkinnedChild(sk, j);
  if (child >= 0) {
    end = glm::vec3(world * model[child][3]);
    return;
  }
  const int p = sk.joints[j].parent;
  const glm::vec3 from = p >= 0 ? glm::vec3(world * model[p][3]) : start - glm::vec3(0, 0.1f, 0);
  const glm::vec3 d = start - from;
  end = start + (glm::length(d) > 1e-4f ? glm::normalize(d) : glm::vec3(0, 1, 0)) * std::clamp(glm::length(d) * 0.5f, 0.08f, 0.2f);
}
float AutoRadius(float len, float thickness) { return std::clamp(len * 0.22f * thickness, 0.025f, 0.16f); }
} // namespace

bool JointUnder(const Skeleton& sk, int j, int root) {
  for (int k = j; k >= 0; k = sk.joints[k].parent)
    if (k == root) return true;
  return false;
}

bool BuildRagdoll(const Skeleton& sk, const std::vector<glm::mat4>& model, const glm::mat4& world, const Ragdoll& rag, int limpFrom,
                  RagdollBuild& out) {
  out = {};
  out.boneOfJoint.assign(sk.joints.size(), -1);
  out.weight.assign(sk.joints.size(), 1.f);
  std::vector<float> lens;
  float totalLen = 0;
  for (size_t j = 0; j < sk.joints.size(); ++j) {
    if (!sk.joints[j].skinned) continue;
    const RagdollBoneSetup* set = SetupOf(rag, sk.joints[j].name);
    if (set) out.weight[j] = std::clamp(set->weight, 0.f, 1.f);
    if (set && !set->enabled) continue;
    glm::vec3 start, end;
    BoneSegment(sk, model, world, j, start, end);
    glm::vec3 axis = end - start;
    float len = glm::length(axis);
    if (len < 0.04f) { axis = glm::vec3(0, 0.04f, 0); len = 0.04f; }
    PhysicsWorld::RagdollBone b;
    b.position = (start + end) * 0.5f;
    b.rotation = RotationBetween(glm::vec3(0, 1, 0), axis);
    b.radius = set && set->radius > 0 ? set->radius : AutoRadius(len, rag.thickness);
    b.halfHeight = std::max(len * 0.5f - b.radius, 0.005f);
    b.anchor = start;
    b.twistAxis = axis / len;
    b.swing = set && set->swing >= 0 ? set->swing : rag.swingLimit;
    b.twist = set && set->twist >= 0 ? set->twist : rag.twistLimit;
    b.kinematic = limpFrom >= 0 && !JointUnder(sk, (int)j, limpFrom);
    for (int p = sk.joints[j].parent; p >= 0; p = sk.joints[p].parent)
      if (out.boneOfJoint[p] >= 0) { b.parent = out.boneOfJoint[p]; break; }
    out.boneOfJoint[j] = (int)out.bones.size();
    out.jointOfBone.push_back((int)j);
    const glm::mat4 bodyWorld = glm::translate(glm::mat4(1.f), b.position) * glm::mat4_cast(b.rotation);
    out.boneToJoint.push_back(glm::inverse(bodyWorld) * (world * model[j]));
    out.bones.push_back(b);
    lens.push_back(len);
    totalLen += len;
  }
  for (size_t i = 0; i < out.bones.size(); ++i) out.bones[i].mass = rag.mass * (totalLen > 0 ? lens[i] / totalLen : 1.f / out.bones.size());
  return !out.bones.empty();
}

size_t GenerateRagdollSetup(const Skeleton& sk, Ragdoll& rag) {
  std::vector<glm::mat4> model;
  LocalPose rest;
  RestPose(sk, rest);
  PoseToModel(sk, rest, model);
  rag.bones.clear();
  for (size_t j = 0; j < sk.joints.size(); ++j) {
    if (!sk.joints[j].skinned) continue;
    RagdollBoneSetup b;
    b.bone = sk.joints[j].name;
    glm::vec3 start, end;
    BoneSegment(sk, model, glm::mat4(1.f), j, start, end);
    b.radius = AutoRadius(std::max(glm::length(end - start), 0.04f), rag.thickness);
    if (NameHas(b.bone, {"finger", "thumb", "index", "middle", "ring", "pinky", "toe", "eye", "jaw"})) b.enabled = false; // small parts follow
    if (NameHas(b.bone, {"head", "neck"})) { b.swing = 35; b.twist = 25; }
    else if (NameHas(b.bone, {"spine", "chest", "hips", "pelvis"})) { b.swing = 25; b.twist = 15; }
    else if (NameHas(b.bone, {"knee", "shin", "calf", "lowerleg", "elbow", "forearm", "lowerarm"})) { b.swing = 70; b.twist = 5; }
    else { b.swing = rag.swingLimit; b.twist = rag.twistLimit; }
    rag.bones.push_back(std::move(b));
  }
  return rag.bones.size();
}

} // namespace bdg

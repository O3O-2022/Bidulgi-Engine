// Physics-driven animation (queue 7-1b, second part): IK reach limits, the ragdoll setup from a skeleton, spring
// bones at any frame rate, float curves and the new pose-graph nodes.
#include "bdg_test.h"
#include "Anim/AnimEdit.h"
#include "Anim/AnimGraph.h"
#include "Anim/AnimationSystem.h"
#include "Anim/IK.h"
#include "Anim/RagdollSetup.h"
#include "Anim/SpringBones.h"
#include "Anim/TestRig.h"
#include "Assets/GltfImport.h"
#include "Scene/Components.h"
#include <cmath>
#include <cstdio>
#include <random>

using namespace bdg;

namespace {
std::shared_ptr<SkinnedModelData> Humanoid() {
  static std::shared_ptr<SkinnedModelData> data;
  if (data) return data;
  const std::string text = MakeHumanoidGltf();
  ImportedModel im;
  std::string err;
  if (ImportGltfMemory(text.data(), text.size(), ".", im, &err)) data = im.skinned;
  return data;
}
glm::vec3 P(const glm::mat4& m) { return glm::vec3(m[3]); }
bool Finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }

// The left arm as a spring chain on a body that slides 1 m along +X in the first second, then stands. Returns the hand
// at `probe` seconds and at the end (6 s); maxSpeed: the hand's largest speed over the last half second.
struct SpringRun { glm::vec3 atProbe{0}, atEnd{0}; float endSpeed = 0, peak = 0; bool finite = true; };
SpringRun RunSpring(const Skeleton& sk, std::vector<float> dts, float probe) {
  SpringRun out;
  LocalPose pose;
  std::vector<glm::mat4> model;
  SpringState st;
  SpringChainDef c;
  c.root = sk.Find("LeftUpperArm");
  c.length = 3;
  c.stiffness = 40, c.damping = 4, c.gravity = 0.2f;
  const int hand = sk.Find("LeftHand");
  float t = 0;
  bool probed = false;
  glm::vec3 last{0};
  for (size_t i = 0; t < 6.f; ++i) {
    const float dt = dts[i % dts.size()];
    t += dt;
    const glm::mat4 world = glm::translate(glm::mat4(1.f), glm::vec3(std::min(t, 1.f), 0, 0));
    RestPose(sk, pose);
    PoseToModel(sk, pose, model);
    SolveSprings(sk, pose, model, world, {c}, {}, st, dt);
    const glm::vec3 h = glm::vec3(world * model[hand][3]);
    out.finite = out.finite && Finite(h);
    out.peak = std::max(out.peak, st.offset);
    if (!probed && t >= probe) out.atProbe = h, probed = true;
    if (t > 5.5f) out.endSpeed = std::max(out.endSpeed, glm::length(h - last) / dt);
    last = h;
  }
  out.atEnd = last;
  return out;
}
} // namespace

TEST_CASE("IK reach limits: a target out of reach straightens the limb, bones keep their length (queue 7-1b)") {
  auto data = Humanoid();
  CHECK(data != nullptr);
  if (!data) return;
  const Skeleton& sk = data->skeleton;
  LocalPose pose;
  std::vector<glm::mat4> model;
  RestPose(sk, pose);
  PoseToModel(sk, pose, model);
  const std::vector<int> leg = JointChain(sk, sk.Find("LeftFoot"), 3);
  const float upper = glm::length(P(model[leg[1]]) - P(model[leg[0]])), lower = glm::length(P(model[leg[2]]) - P(model[leg[1]]));
  // far in front and below: the leg points straight at it, as long as it is
  const glm::vec3 far = P(model[leg[0]]) + glm::normalize(glm::vec3(0, -1, 1)) * 3.f;
  TwoBoneIK(sk, pose, model, leg[0], leg[1], leg[2], far, glm::vec3(0, 0, 1));
  const glm::vec3 a = P(model[leg[0]]), b = P(model[leg[1]]), c = P(model[leg[2]]);
  CHECK(std::fabs(glm::length(b - a) - upper) < 0.002f);
  CHECK(std::fabs(glm::length(c - b) - lower) < 0.002f);
  CHECK(std::fabs(glm::length(c - a) - (upper + lower)) < 0.01f);                // straight (clamped at full reach)
  CHECK(glm::dot(glm::normalize(c - a), glm::normalize(far - a)) > 0.999f);       // towards the target
  // closer than the bones can fold: clamped, no NaN
  RestPose(sk, pose);
  PoseToModel(sk, pose, model);
  TwoBoneIK(sk, pose, model, leg[0], leg[1], leg[2], P(model[leg[0]]) + glm::vec3(0, -0.001f, 0.001f), glm::vec3(0, 0, 1));
  CHECK(Finite(P(model[leg[2]])) && Finite(P(model[leg[1]])));
  // FABRIK out of reach: the chain straight towards the target, the error is what it could not reach
  RestPose(sk, pose);
  PoseToModel(sk, pose, model);
  const std::vector<int> arm = JointChain(sk, sk.Find("RightHand"), 3);
  const float len = glm::length(P(model[arm[1]]) - P(model[arm[0]])) + glm::length(P(model[arm[2]]) - P(model[arm[1]]));
  const glm::vec3 goal = P(model[arm[0]]) + glm::vec3(-2, 0, 0);
  const float err = Fabrik(sk, pose, model, arm, goal);
  CHECK(std::fabs(err - (2.f - len)) < 0.01f);
  CHECK(glm::dot(glm::normalize(P(model[arm[2]]) - P(model[arm[0]])), glm::vec3(-1, 0, 0)) > 0.999f);
}

TEST_CASE("ragdoll setup: generated from the skeleton, per-bone overrides, partial (hit reaction) bodies (queue 7-1b)") {
  auto data = Humanoid();
  if (!data) return;
  const Skeleton& sk = data->skeleton;
  size_t skinned = 0;
  for (const Joint& j : sk.joints) skinned += j.skinned ? 1 : 0;
  Ragdoll rag;
  CHECK(GenerateRagdollSetup(sk, rag) == skinned);
  for (const RagdollBoneSetup& b : rag.bones) CHECK(b.radius >= 0.025f && b.radius <= 0.16f && b.swing > 0 && b.twist > 0);
  LocalPose pose;
  std::vector<glm::mat4> model;
  RestPose(sk, pose);
  PoseToModel(sk, pose, model);
  RagdollBuild all;
  CHECK(BuildRagdoll(sk, model, glm::mat4(1.f), rag, -1, all));
  CHECK(all.bones.size() == skinned);
  float mass = 0;
  for (size_t i = 0; i < all.bones.size(); ++i) {
    mass += all.bones[i].mass;
    CHECK(all.bones[i].parent < (int)i);  // parents first, -1 for the root body
    CHECK(!all.bones[i].kinematic);
    CHECK(all.bones[i].halfHeight > 0 && all.bones[i].radius > 0);
  }
  CHECK(std::fabs(mass - rag.mass) < 0.01f);
  // the body frame maps back onto the joint: body * boneToJoint = joint
  const int spine = sk.Find("Spine");
  const int sb = all.boneOfJoint[spine];
  const glm::mat4 body = glm::translate(glm::mat4(1.f), all.bones[sb].position) * glm::mat4_cast(all.bones[sb].rotation);
  CHECK(glm::length(P(body * all.boneToJoint[sb]) - P(model[spine])) < 1e-4f);
  // the hand turned off: it follows the forearm; the head with its own limits and weight
  for (RagdollBoneSetup& b : rag.bones) {
    if (b.bone == "LeftHand") b.enabled = false;
    if (b.bone == "Head") b.swing = 10, b.weight = 0.5f;
  }
  RagdollBuild some;
  CHECK(BuildRagdoll(sk, model, glm::mat4(1.f), rag, -1, some));
  CHECK(some.bones.size() == skinned - 1);
  CHECK(some.boneOfJoint[sk.Find("LeftHand")] < 0);
  CHECK(some.bones[some.boneOfJoint[sk.Find("Head")]].swing == 10.f);
  CHECK(std::fabs(some.weight[sk.Find("Head")] - 0.5f) < 1e-6f);
  // hit reaction from the spine: the spine and everything above it dynamic, hips and legs kinematic
  RagdollBuild hit;
  CHECK(BuildRagdoll(sk, model, glm::mat4(1.f), rag, spine, hit));
  CHECK(!hit.bones[hit.boneOfJoint[spine]].kinematic);
  CHECK(!hit.bones[hit.boneOfJoint[sk.Find("Head")]].kinematic);
  CHECK(hit.bones[hit.boneOfJoint[sk.Find("Hips")]].kinematic);
  CHECK(hit.bones[hit.boneOfJoint[sk.Find("LeftFoot")]].kinematic);
  CHECK(JointUnder(sk, sk.Find("RightHand"), spine) && !JointUnder(sk, sk.Find("RightFoot"), spine));
}

TEST_CASE("spring bones: stable and the same motion at any frame rate, settle, keep bone lengths (queue 7-1b)") {
  auto data = Humanoid();
  if (!data) return;
  const Skeleton& sk = data->skeleton;
  const SpringRun r30 = RunSpring(sk, {1.f / 30}, 1.1f), r60 = RunSpring(sk, {1.f / 60}, 1.1f), r144 = RunSpring(sk, {1.f / 144}, 1.1f);
  std::mt19937 rng(7);
  std::uniform_real_distribution<float> pick(0.002f, 0.07f);
  std::vector<float> varying;
  for (int i = 0; i < 97; ++i) varying.push_back(pick(rng));
  const SpringRun rv = RunSpring(sk, varying, 1.1f);
  const SpringRun hitch = RunSpring(sk, {1.f / 60, 1.f / 60, 0.5f}, 1.1f); // long frames are clamped, not exploded
  CHECK(r30.finite && r60.finite && r144.finite && rv.finite && hitch.finite);
  // the arm swung behind the slide
  CHECK(r60.peak > 0.03f);
  LocalPose pose;
  std::vector<glm::mat4> model;
  RestPose(sk, pose);
  PoseToModel(sk, pose, model);
  const glm::vec3 rest = P(model[sk.Find("LeftHand")]) + glm::vec3(1, 0, 0);
  // the same motion at 30, 60, 144 fps and at random frame times (fixed 1/120 s steps)
  CHECK(glm::length(r30.atProbe - r60.atProbe) < 0.03f);
  CHECK(glm::length(r144.atProbe - r60.atProbe) < 0.03f);
  CHECK(glm::length(rv.atProbe - r60.atProbe) < 0.04f);
  // settled at the end: still, hanging near the pose (gravity bends it a little)
  for (const SpringRun* r : {&r30, &r60, &r144, &rv}) {
    CHECK(r->endSpeed < 0.02f);
    CHECK(glm::length(r->atEnd - rest) < 0.12f);
  }
  CHECK(glm::length(r30.atEnd - r144.atEnd) < 0.005f);
  CHECK(glm::length(hitch.atEnd - rest) < 0.3f); // a hitch drops time (frames over 0.25 s), it does not explode

  // bone lengths kept and a collider pushes the chain out
  SpringState st;
  SpringChainDef c;
  c.root = sk.Find("LeftUpperArm");
  c.length = 3;
  SpringColliderDef col;
  col.bone = sk.Find("LeftLowerArm");
  col.radius = 0.0f;
  RestPose(sk, pose);
  PoseToModel(sk, pose, model);
  const float l1 = glm::length(P(model[sk.Find("LeftHand")]) - P(model[sk.Find("LeftLowerArm")]));
  for (int i = 0; i < 120; ++i) {
    RestPose(sk, pose);
    PoseToModel(sk, pose, model);
    SolveSprings(sk, pose, model, glm::translate(glm::mat4(1.f), glm::vec3(0, 0, std::sin(i * 0.2f))), {c}, {col}, st, 1.f / 60);
  }
  CHECK(std::fabs(glm::length(P(model[sk.Find("LeftHand")]) - P(model[sk.Find("LeftLowerArm")])) - l1) < 0.002f);
}

TEST_CASE("float curves in .animedit and the Fabrik / FootPlacement pose nodes (queue 7-1b)") {
  AnimClipEdit e;
  std::string err;
  CHECK(ParseAnimEdit(R"({"v":1, "model":"Models/Hero.gltf", "clip":"Walk", "layers":[], "notifies":[],
    "curves":[{"name":"FootIK", "keys":[[0.6,0],[0,1],[1,1]]}]})", e, &err));
  const AnimCurve* c = e.Curve("FootIK");
  CHECK(c && c->keys.size() == 3 && c->keys[0].x == 0.f); // sorted by time
  if (c) {
    CHECK(c->Sample(-1) == 1.f && c->Sample(0.3f) == 0.5f && c->Sample(0.6f) == 0.f && c->Sample(0.8f) == 0.5f && c->Sample(9) == 1.f);
  }
  AnimClipEdit back;
  CHECK(ParseAnimEdit(WriteAnimEdit(e), back, &err) && back.curves.size() == 1 && back.curves[0].keys.size() == 3);
  CHECK(AnimCurve{}.Sample(1) == 0.f);

  AnimGraphDef g;
  CHECK(ParseAnimGraph(R"({"v":1, "skeleton":"Models/Hero.gltf", "vars":{"FootIK":"float"},
    "stateMachines":{"M":{"entry":"Idle", "states":{"Idle":{"play":"Idle"}}}},
    "pose":[{"id":"sm", "op":"StateMachine", "machine":"M"},
            {"id":"tail", "op":"Fabrik", "in":"sm", "bone":"LeftHand", "length":3, "target":"ball", "alpha":"curve:Reach"},
            {"id":"feet", "op":"FootPlacement", "in":"tail", "bones":["LeftFoot","RightFoot"], "maxStep":0.3, "alpha":"FootIK"},
            {"id":"out", "op":"Output", "in":"feet"}]})", g, &err));
  const int fab = g.FindPose("tail"), feet = g.FindPose("feet");
  CHECK(fab >= 0 && feet >= 0);
  if (fab >= 0 && feet >= 0) {
    CHECK(g.pose[fab].op == AnimGraphDef::PoseNode::Op::Fabrik && g.pose[fab].chainLength == 3 && g.pose[fab].weightVar == "curve:Reach");
    CHECK(g.pose[feet].op == AnimGraphDef::PoseNode::Op::FootPlacement && g.pose[feet].maxStep == 0.3f && g.pose[feet].maxAngle == 35.f);
    CHECK(g.pose[feet].bones.size() == 2 && g.pose[feet].weightVar == "FootIK");
  }
  AnimGraphDef again;
  CHECK(ParseAnimGraph(WriteAnimGraph(g), again, &err));
  CHECK(again.pose.size() == g.pose.size());
  if (again.FindPose("tail") >= 0) CHECK(again.pose[again.FindPose("tail")].chainLength == 3 && again.pose[again.FindPose("tail")].target == "ball");
}

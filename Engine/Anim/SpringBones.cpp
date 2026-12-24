#include "Anim/SpringBones.h"
#include "Anim/IK.h"
#include <algorithm>
#include <cmath>

namespace bdg {
namespace {
int FirstChild(const Skeleton& sk, int j) {
  for (size_t c = (size_t)j + 1; c < sk.joints.size(); ++c)
    if (sk.joints[c].parent == j) return (int)c;
  return -1;
}
glm::vec3 ClosestOnSegment(const glm::vec3& a, const glm::vec3& b, const glm::vec3& p) {
  const glm::vec3 ab = b - a;
  const float l2 = glm::dot(ab, ab);
  if (l2 < 1e-12f) return a;
  return a + ab * std::clamp(glm::dot(p - a, ab) / l2, 0.f, 1.f);
}
bool Finite(const glm::vec3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
} // namespace

void SolveSprings(const Skeleton& sk, LocalPose& pose, std::vector<glm::mat4>& model, const glm::mat4& world,
                  const std::vector<SpringChainDef>& defs, const std::vector<SpringColliderDef>& colliders, SpringState& st, float dt, float weight) {
  if (defs.empty() || model.size() != sk.joints.size()) return;
  auto wpos = [&](int j) { return glm::vec3(world * model[j][3]); };
  // (re)build the chains when the definition changed
  bool rebuild = !st.ready || st.chains.size() != defs.size();
  for (size_t c = 0; !rebuild && c < defs.size(); ++c)
    rebuild = st.chains[c].joints.empty() || st.chains[c].joints[0] != defs[c].root;
  if (rebuild) {
    st = {};
    for (const SpringChainDef& d : defs) {
      SpringState::Chain ch;
      for (int j = d.root, n = 0; j >= 0 && n < std::max(d.length, 2); j = FirstChild(sk, j), ++n) ch.joints.push_back(j);
      for (int j : ch.joints) ch.pos.push_back(wpos(j));
      ch.prev = ch.pos;
      ch.len.assign(ch.joints.size(), 0.f);
      for (size_t i = 1; i < ch.joints.size(); ++i) ch.len[i] = glm::length(ch.pos[i] - ch.pos[i - 1]);
      st.chains.push_back(std::move(ch));
    }
    st.ready = true;
  }
  // colliders this frame (they do not move within the frame's steps)
  struct Cap { glm::vec3 a, b; float r; };
  std::vector<Cap> caps;
  for (const SpringColliderDef& c : colliders) {
    if (c.bone < 0 || (size_t)c.bone >= model.size()) continue;
    const glm::vec3 a = wpos(c.bone);
    glm::vec3 b = a;
    const int child = FirstChild(sk, c.bone);
    if (c.length > 0 && child >= 0) {
      const glm::vec3 d = wpos(child) - a;
      if (glm::length(d) > 1e-5f) b = a + glm::normalize(d) * c.length;
    }
    caps.push_back({a, b, c.radius});
  }
  dt = std::clamp(dt, 0.f, 0.25f); // a hitch does not explode the chains
  st.carry += dt;
  int steps = (int)std::floor(st.carry / kSpringStep);
  st.carry -= (float)steps * kSpringStep;
  st.offset = st.speed = 0;
  const glm::vec3 g(0, -9.81f, 0);
  for (size_t c = 0; c < defs.size(); ++c) {
    SpringState::Chain& ch = st.chains[c];
    const SpringChainDef& d = defs[c];
    if (ch.joints.size() < 2) continue;
    // where the animated pose puts each joint, relative to its parent joint (world space this frame)
    std::vector<glm::vec3> anim(ch.joints.size());
    for (size_t i = 0; i < ch.joints.size(); ++i) anim[i] = wpos(ch.joints[i]);
    if (glm::length(anim[0] - ch.pos[0]) > 2.f) { // teleported: start again from the pose
      ch.pos = ch.prev = anim;
    }
    const glm::vec3 rootFrom = ch.pos[0];
    const float keep = std::max(0.f, 1.f - d.damping * kSpringStep);
    for (int s = 0; s < steps; ++s) {
      // the root moves with the animation over the frame (linearly between steps)
      const float f = steps > 0 ? (float)(s + 1) / (float)steps : 1.f;
      ch.pos[0] = glm::mix(rootFrom, anim[0], f);
      for (size_t i = 1; i < ch.joints.size(); ++i) {
        const glm::vec3 head = ch.pos[i - 1];
        const glm::vec3 target = head + (anim[i] - anim[i - 1]); // the animated offset from its (simulated) parent
        const glm::vec3 vel = (ch.pos[i] - ch.prev[i]) * keep;
        const glm::vec3 acc = (target - ch.pos[i]) * d.stiffness + g * d.gravity;
        glm::vec3 next = ch.pos[i] + vel + acc * (kSpringStep * kSpringStep);
        for (const Cap& cap : caps) { // outside every capsule
          const glm::vec3 q = ClosestOnSegment(cap.a, cap.b, next);
          const glm::vec3 off = next - q;
          const float dist = glm::length(off), min = cap.r + d.radius;
          if (dist < min) next = q + (dist > 1e-6f ? off / dist : glm::vec3(0, 1, 0)) * min;
        }
        const glm::vec3 dir = next - head; // keep the bone length
        const float dl = glm::length(dir);
        next = head + (dl > 1e-6f ? dir / dl : glm::normalize(anim[i] - anim[i - 1] + glm::vec3(0, 1e-6f, 0))) * ch.len[i];
        if (!Finite(next)) next = target;
        ch.prev[i] = ch.pos[i];
        ch.pos[i] = next;
      }
    }
    if (steps == 0) ch.pos[0] = anim[0];
    // turn the joints so each bone points at its particle (root first: children move with their parents)
    const glm::mat4 inv = glm::inverse(world);
    for (size_t i = 1; i < ch.joints.size(); ++i) {
      const int parent = ch.joints[i - 1], joint = ch.joints[i];
      const glm::vec3 head = glm::vec3(model[parent][3]);
      const glm::vec3 now = glm::vec3(model[joint][3]) - head;
      const glm::vec3 want = glm::vec3(inv * glm::vec4(ch.pos[i], 1.f)) - head;
      if (glm::length(now) < 1e-6f || glm::length(want) < 1e-6f) continue;
      const glm::quat turn = glm::slerp(glm::quat(1, 0, 0, 0), RotationBetween(now, want), std::clamp(weight, 0.f, 1.f));
      SetModelRotation(sk, pose, model, parent, glm::normalize(turn * ModelRotation(model[parent])));
    }
    for (size_t i = 1; i < ch.joints.size(); ++i) {
      st.offset = std::max(st.offset, glm::length(ch.pos[i] - (ch.pos[i - 1] + anim[i] - anim[i - 1])));
      st.speed = std::max(st.speed, glm::length(ch.pos[i] - ch.prev[i]) / kSpringStep);
    }
  }
}

} // namespace bdg

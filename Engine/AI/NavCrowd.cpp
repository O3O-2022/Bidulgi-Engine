#include "AI/NavCrowd.h"
#include "Tasks/Jobs.h"
#include <algorithm>
#include <cmath>

namespace bdg::nav {
namespace {
constexpr size_t kPathsPerUpdate = 16; // the rest wait a frame: a crowd given one order does not stall it
constexpr float kHorizon = 2.f;        // seconds ahead the avoidance looks

glm::vec2 Flat(const glm::vec3& v) { return {v.x, v.z}; }

// Seconds until two discs touch (p: from me to the other, v: my speed relative to it); 1e9 = never.
float TimeToTouch(const glm::vec2& p, const glm::vec2& v, float radius) {
  const float c = glm::dot(p, p) - radius * radius;
  const float b = glm::dot(p, v);
  if (c < 0) return b > 0 ? 0.f : 1e9f; // overlapping: only moving closer is a problem
  const float a = glm::dot(v, v);
  const float disc = b * b - a * c;
  if (a < 1e-8f || b <= 0 || disc <= 0) return 1e9f;
  return (b - std::sqrt(disc)) / a;
}

glm::vec2 Avoid(const NavMesh& mesh, const Agent& self, const std::vector<Agent*>& agents, const std::vector<glm::vec2>& velocities,
                size_t me, const glm::vec2& wanted) {
  struct Other { glm::vec2 p, v; float radius; bool moving; };
  Other near[16];
  int count = 0;
  for (size_t i = 0; i < agents.size() && count < 16; ++i) {
    const Agent& o = *agents[i];
    if (i == me || std::abs(o.position.y - self.position.y) > 1.5f) continue;
    const glm::vec2 p = Flat(o.position - self.position);
    const float reach = self.radius + o.radius + self.speed * kHorizon;
    if (glm::dot(p, p) > reach * reach) continue;
    near[count++] = {p, velocities[i], self.radius + o.radius + 0.05f, o.status == Status::Moving && o.avoidance};
  }
  if (!count) return wanted;
  const float speed = std::max(self.speed, 0.01f);
  const auto penalty = [&](const glm::vec2& v) {
    float cost = glm::length(v - wanted) / speed;
    float soonest = 1e9f;
    for (int i = 0; i < count; ++i) {
      // a moving neighbour takes half of the turn (reciprocal); a standing one takes none
      const glm::vec2 relative = near[i].moving ? v * 2.f - velocities[me] - near[i].v : v - near[i].v;
      soonest = std::min(soonest, TimeToTouch(near[i].p, relative, near[i].radius));
    }
    if (soonest < kHorizon) cost += 1.2f * (kHorizon - soonest) / (soonest + 0.3f);
    if (glm::dot(v, v) > 0.01f && !mesh.Walkable(self.position + glm::vec3(v.x, 0, v.y) * 0.35f)) cost += 1.5f;
    return cost;
  };
  const glm::vec2 base = glm::length(wanted) > 0.01f ? wanted : glm::vec2(speed * 0.5f, 0);
  glm::vec2 best = wanted;
  float bestCost = penalty(wanted);
  if (bestCost <= 0.001f) return wanted;
  // turning one way is a touch cheaper than the other, so two agents head on do not mirror each other
  static constexpr float kAngles[] = {15, -15, 30, -30, 50, -50, 75, -75, 105, -105, 150, -150, 180};
  for (float scale : {1.f, 0.55f})
    for (float degrees : kAngles) {
      const float a = glm::radians(degrees), c = std::cos(a), s = std::sin(a);
      const glm::vec2 v = glm::vec2(c * base.x - s * base.y, s * base.x + c * base.y) * scale;
      const float cost = penalty(v) + (degrees < 0 ? 0.04f : 0.f);
      if (cost < bestCost) bestCost = cost, best = v;
    }
  if (penalty(glm::vec2(0)) < bestCost) best = glm::vec2(0);
  return best;
}
} // namespace

void Agent::MoveTo(const glm::vec3& point) {
  target = point;
  status = Status::Moving;
  needsPath = true;
  path.clear();
  corner = 0;
  stuck = 0;
  best = 1e30f;
}

void Agent::Stop() {
  status = Status::Idle;
  needsPath = false;
  path.clear();
  corner = 0;
  velocity = glm::vec3(0);
}

float Agent::Remaining() const {
  float total = 0;
  glm::vec3 at = position;
  for (size_t i = corner; i < path.size(); ++i) {
    total += glm::distance(Flat(at), Flat(path[i]));
    at = path[i];
  }
  return total;
}

void UpdateAgents(NavMesh& mesh, const std::vector<Agent*>& agents, float dt) {
  if (dt <= 0 || agents.empty()) return;
  mesh.Refresh();
  const auto fail = [](Agent& a) {
    a.Stop();
    a.status = Status::Failed;
  };

  // paths: new orders, and ways that have closed
  std::vector<Agent*> wanted;
  for (Agent* a : agents) {
    if (a->status != Status::Moving) continue;
    if (!a->needsPath && a->revision != mesh.Revision()) {
      a->revision = mesh.Revision();
      glm::vec3 at = a->position;
      for (size_t i = a->corner; i < a->path.size() && !a->needsPath; ++i) {
        a->needsPath = mesh.Walkable(at) && !mesh.SegmentClear(at, a->path[i]);
        at = a->path[i];
      }
    }
    if (a->needsPath && wanted.size() < kPathsPerUpdate) wanted.push_back(a);
  }
  std::vector<uint8_t> found(wanted.size(), 0);
  Jobs::ParallelFor(int(wanted.size()), [&](int i) { found[i] = mesh.FindPath(wanted[i]->position, wanted[i]->target, wanted[i]->path) ? 1 : 0; }, 1);
  for (size_t i = 0; i < wanted.size(); ++i) {
    Agent& a = *wanted[i];
    a.needsPath = false;
    a.revision = mesh.Revision();
    a.corner = 1;
    if (!found[i]) fail(a);
  }

  std::vector<glm::vec2> velocities(agents.size());
  for (size_t i = 0; i < agents.size(); ++i) velocities[i] = Flat(agents[i]->velocity);
  std::vector<glm::vec2> chosen(agents.size(), glm::vec2(0));
  for (size_t i = 0; i < agents.size(); ++i) {
    Agent& a = *agents[i];
    if (a.status != Status::Moving || a.path.empty()) continue;
    while (a.corner + 1 < a.path.size() && glm::distance(Flat(a.position), Flat(a.path[a.corner])) < std::max(0.2f, a.speed * dt * 1.5f)) ++a.corner;
    const float remaining = a.Remaining();
    if (remaining < a.best - 0.05f) a.best = remaining, a.stuck = 0;
    else a.stuck += dt;
    // there, or as near as a crowd around the goal allows
    if (remaining <= std::max(a.stoppingDistance, 0.05f) || (a.stuck > 1.5f && remaining < a.radius * 4)) {
      a.Stop();
      a.status = Status::Arrived;
      velocities[i] = glm::vec2(0);
      continue;
    }
    if (a.stuck > 2.f) a.needsPath = true, a.stuck = 0, a.best = 1e30f;
    const glm::vec2 to = Flat(a.path[std::min(a.corner, a.path.size() - 1)] - a.position);
    const float distance = glm::length(to);
    const float speed = std::min(a.speed, std::sqrt(2 * std::max(a.acceleration, 0.1f) * remaining) + 0.1f);
    const glm::vec2 want = distance > 1e-4f ? to * (speed / distance) : glm::vec2(0);
    chosen[i] = a.avoidance ? Avoid(mesh, a, agents, velocities, i, want) : want;
  }

  for (size_t i = 0; i < agents.size(); ++i) {
    Agent& a = *agents[i];
    if (a.status != Status::Moving) {
      a.velocity = glm::vec3(0);
      continue;
    }
    if (a.path.empty()) continue; // waiting its turn for a path
    glm::vec2 v = Flat(a.velocity);
    const glm::vec2 change = chosen[i] - v;
    const float most = std::max(a.acceleration, 0.1f) * dt, length = glm::length(change);
    v += length > most ? change * (most / length) : change;
    glm::vec3 next = a.position + glm::vec3(v.x, 0, v.y) * dt;
    if (mesh.Walkable(a.position) && !mesh.SegmentClear(a.position, next)) { // slide along the edge
      if (mesh.SegmentClear(a.position, {next.x, a.position.y, a.position.z})) next.z = a.position.z, v.y = 0;
      else if (mesh.SegmentClear(a.position, {a.position.x, a.position.y, next.z})) next.x = a.position.x, v.x = 0;
      else next = a.position, v = glm::vec2(0);
    }
    a.position = next;
    a.velocity = {v.x, 0, v.y};
  }

  // nobody ends up inside another
  for (size_t i = 0; i < agents.size(); ++i)
    for (size_t j = i + 1; j < agents.size(); ++j) {
      Agent &a = *agents[i], &b = *agents[j];
      if (!a.avoidance || !b.avoidance || std::abs(a.position.y - b.position.y) > 1.5f) continue;
      glm::vec2 d = Flat(b.position - a.position);
      const float need = a.radius + b.radius, length = glm::length(d);
      if (length >= need) continue;
      d = length > 1e-4f ? d / length : glm::vec2(1, 0);
      const glm::vec3 push = glm::vec3(d.x, 0, d.y) * ((need - length) * 0.5f);
      const auto shove = [&](Agent& who, const glm::vec3& by) {
        if (mesh.SegmentClear(who.position, who.position + by)) who.position += by;
      };
      shove(a, -push);
      shove(b, push);
    }

  for (Agent* a : agents) {
    float y = 0;
    if (mesh.Height(a->position, y)) a->position.y += (y - a->position.y) * std::min(dt * 20.f, 1.f);
  }
}

} // namespace bdg::nav

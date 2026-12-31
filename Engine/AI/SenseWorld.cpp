#include "AI/SenseWorld.h"
#include "AI/AiComponents.h"
#include "AI/BtWorld.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <format>

namespace bdg {
namespace {
SenseWorld* g_current = nullptr;

void Subtree(Scene& scene, const std::string& id, std::vector<std::string>& out) {
  out.push_back(id);
  if (const SceneObject* o = scene.Find(id))
    for (const std::string& c : o->children) Subtree(scene, c, out);
}
bool Named(const std::string& name, const std::string& list) {
  for (size_t at = 0; at <= list.size();) {
    size_t end = list.find(',', at);
    if (end == std::string::npos) end = list.size();
    size_t a = at, b = end;
    while (a < b && list[a] == ' ') ++a;
    while (b > a && list[b - 1] == ' ') --b;
    if (b > a && name.compare(0, b - a, list, a, b - a) == 0) return true;
    at = end + 1;
  }
  return false;
}
} // namespace

SenseWorld* SenseWorld::Current() { return g_current; }

void SenseWorld::Begin() {
  End();
  g_current = this;
}

void SenseWorld::End() {
  instances_.clear();
  noises_.clear();
  started_ = 0;
  updateMs_ = 0;
  if (g_current == this) g_current = nullptr;
}

void SenseWorld::Noise(const glm::vec3& at, float loudness, const std::string& source) { noises_.push_back({at, loudness, source}); }

bool SenseWorld::Remembers(const std::string& object, const std::string& target, bool& visible) const {
  visible = false;
  const auto it = instances_.find(object);
  if (it == instances_.end()) return false;
  const ai::Memory::Entry* e = it->second.memory.Find(target);
  if (e) visible = e->visible;
  return e != nullptr;
}

void SenseWorld::Update(Scene& scene, float dt, BtWorld* trees) {
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<std::string> watchers, all, stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
    all.push_back(o->id);
    if (o->Find("AIPerception")) watchers.push_back(o->id);
  }
  std::vector<Sound> noises;
  noises.swap(noises_);
  for (auto& [id, in] : instances_) in.seen = false;
  const PhysicsWorld* physics = PhysicsWorld::Current();
  // who matches a "targets" list, once per distinct list
  std::map<std::string, std::vector<std::string>> targetsOf;
  struct Outcome { std::string object; std::vector<ai::Change> changes; };
  std::vector<Outcome> outcomes;

  for (const std::string& id : watchers) {
    SceneObject* o = scene.Find(id);
    AIPerception& c = *static_cast<AIPerception*>(o->Find("AIPerception")->data);
    Instance& in = instances_[id];
    in.seen = true;
    if (in.wait < 0) in.wait = c.interval * float(started_++ % 5) / 5.f; // a crowd does not look all at once
    if (c.forget) {
      c.forget = false;
      in.memory = {};
      in.hasPlace = false;
    }
    const glm::mat4 world = scene.WorldMatrix(id);
    const glm::vec3 origin(world[3]);
    const glm::vec3 ear = origin + glm::vec3(0, c.eyeHeight, 0);
    auto matching = targetsOf.find(c.targets);
    if (matching == targetsOf.end()) {
      matching = targetsOf.emplace(c.targets, std::vector<std::string>()).first;
      for (const std::string& other : all)
        if (Named(scene.Find(other)->name, c.targets)) matching->second.push_back(other);
    }
    std::vector<ai::Change> changes;
    for (const Sound& s : noises) {
      if (s.source == id || !ai::Hears(ear, c.hearingRange, s.at, s.loudness)) continue;
      const bool known = std::find(matching->second.begin(), matching->second.end(), s.source) != matching->second.end();
      in.memory.Heard(known ? s.source : std::string(), s.at, changes);
      in.place = s.at;
      in.hasPlace = true;
      in.placeAge = 0;
    }
    in.wait -= dt;
    in.since += dt;
    in.placeAge += dt;
    if (in.wait <= 0 || !noises.empty()) {
      in.wait = c.interval;
      ai::Eyes eyes;
      eyes.position = ear;
      eyes.forward = glm::length(glm::vec3(world[2])) > 1e-6f ? -glm::normalize(glm::vec3(world[2])) : glm::vec3(0, 0, -1);
      eyes.range = c.sightRange;
      eyes.angle = c.sightAngle;
      eyes.nearRange = c.sightRange > 0 ? c.nearRange : 0;
      std::vector<std::pair<std::string, glm::vec3>> candidates;
      if (c.sightRange > 0)
        for (const std::string& other : matching->second)
          if (other != id) candidates.emplace_back(other, glm::vec3(scene.WorldMatrix(other)[3]) + glm::vec3(0, c.targetHeight, 0));
      const ai::Clear clear = [&](const glm::vec3& from, const glm::vec3& to, const std::string& target) {
        if (!physics) return true;
        std::vector<std::string> ignore;
        Subtree(scene, id, ignore);
        Subtree(scene, target, ignore);
        PhysicsWorld::RayResult hit;
        const glm::vec3 d = to - from;
        const float length = glm::length(d);
        return length < 1e-4f || !physics->Raycast(from, d / length, length, hit, ignore);
      };
      in.memory.Update(in.since, eyes, candidates, clear, c.forgetTime, changes);
      in.since = 0;
      // positions are kept as the eyes' aim: the object itself stands targetHeight lower
      const std::string best = in.memory.Best(origin);
      if (const ai::Memory::Entry* e = in.memory.Find(best)) {
        if (e->visible || e->age < in.placeAge) {
          in.place = e->position - glm::vec3(0, e->visible ? c.targetHeight : 0, 0);
          if (e->visible) in.placeAge = 0;
          in.hasPlace = true;
        }
        c.target = best;
        c.canSee = e->visible;
      } else {
        c.target.clear();
        c.canSee = false;
        if (in.placeAge > c.forgetTime) in.hasPlace = false;
      }
      if (in.hasPlace) c.lastKnown = {in.place.x, in.place.y, in.place.z};
    }
    // the blackboard: written when it changes, so a script may set the keys too
    if (trees) {
      if (c.target != in.wroteTarget && trees->Set(id, "target", bt::Value::Of(c.target))) in.wroteTarget = c.target;
      if (int(c.canSee) != in.wroteSeen && trees->Set(id, "seen", bt::Value::Of(c.canSee))) in.wroteSeen = int(c.canSee);
      if (in.hasPlace) {
        bt::Value held;
        if (trees->Get(id, "lastKnown", held) && (held.type != bt::Value::Type::Vec3 || glm::distance(held.vec, in.place) > 0.05f))
          trees->Set(id, "lastKnown", bt::Value::Of(in.place));
        in.wrotePlace = true;
      } else if (in.wrotePlace && trees->Set(id, "lastKnown", {})) in.wrotePlace = false;
    }
    if (!changes.empty()) outcomes.push_back({id, std::move(changes)});
  }
  for (auto it = instances_.begin(); it != instances_.end();) it = it->second.seen ? std::next(it) : instances_.erase(it);
  updateMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
  // scripts last: what they do (destroy, spawn) does not disturb the loop above
  if (send)
    for (const Outcome& o : outcomes)
      for (const ai::Change& change : o.changes) {
        if (change.kind == ai::Change::Heard)
          send(o.object, "OnNoiseHeard", std::format(R"({{"x":{},"y":{},"z":{},"other":"{}"}})", change.position.x, change.position.y, change.position.z, change.target));
        else
          send(o.object, change.kind == ai::Change::Seen ? "OnTargetSeen" : "OnTargetLost", std::format(R"({{"other":"{}"}})", change.target));
      }
}

} // namespace bdg

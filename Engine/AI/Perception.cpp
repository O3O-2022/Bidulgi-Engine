#include "AI/Perception.h"
#include <algorithm>
#include <cmath>

namespace bdg::ai {

bool Sees(const Eyes& eyes, const glm::vec3& point, const std::string& target, const Clear& clear) {
  const glm::vec3 to = point - eyes.position;
  const float distance = glm::length(to);
  if (distance > eyes.range) return false;
  if (distance > 1e-4f && eyes.angle < 360 && distance > eyes.nearRange) {
    const float cosine = glm::dot(to / distance, glm::normalize(eyes.forward));
    if (cosine < std::cos(glm::radians(std::max(eyes.angle, 0.f) * 0.5f))) return false;
  }
  return !clear || clear(eyes.position, point, target); // the ray last: it is the expensive part
}

bool Hears(const glm::vec3& ear, float range, const glm::vec3& noise, float loudness) {
  return range > 0 && loudness > 0 && glm::distance(ear, noise) <= range * loudness;
}

void Memory::Update(float dt, const Eyes& eyes, const std::vector<std::pair<std::string, glm::vec3>>& candidates, const Clear& clear, float forget,
                    std::vector<Change>& changes) {
  for (auto& [id, e] : entries_) {
    e.age += dt;
    e.visible = false;
  }
  for (const auto& [id, position] : candidates) {
    if (!Sees(eyes, position, id, clear)) continue;
    const bool fresh = !seen_.count(id);
    Entry& e = entries_[id];
    e.position = position;
    e.age = 0;
    e.visible = true;
    if (fresh) changes.push_back({Change::Seen, id, position});
    seen_.insert(id);
  }
  for (auto it = entries_.begin(); it != entries_.end();) {
    if (it->second.age > forget) {
      changes.push_back({Change::Lost, it->first, it->second.position});
      seen_.erase(it->first);
      it = entries_.erase(it);
    } else ++it;
  }
}

void Memory::Heard(const std::string& source, const glm::vec3& at, std::vector<Change>& changes) {
  changes.push_back({Change::Heard, source, at});
  if (source.empty()) return;
  Entry& e = entries_[source];
  if (!e.visible) e.position = at; // eyes know better than ears
  e.age = 0;
}

const Memory::Entry* Memory::Find(const std::string& target) const {
  const auto it = entries_.find(target);
  return it == entries_.end() ? nullptr : &it->second;
}

std::string Memory::Best(const glm::vec3& from) const {
  std::string best;
  bool bestVisible = false;
  float bestDistance = 0;
  for (const auto& [id, e] : entries_) {
    const float d = glm::distance(from, e.position);
    if (best.empty() || (e.visible && !bestVisible) || (e.visible == bestVisible && d < bestDistance))
      best = id, bestVisible = e.visible, bestDistance = d;
  }
  return best;
}

} // namespace bdg::ai

#pragma once
// What an enemy notices (AI-3, Docs/features/perception.md): sight (distance, view angle, walls), hearing (noise
// events) and a memory that forgets. Pure: the caller says where things are and whether a line is free.
#include <glm/glm.hpp>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bdg::ai {

struct Eyes {
  glm::vec3 position{0};
  glm::vec3 forward{0, 0, -1};
  float range = 15;
  float angle = 100; // the whole cone, degrees
  float nearRange = 0; // this close it notices all round
};
// True when nothing solid lies between the two points; the object named is the one looked at (it does not block).
using Clear = std::function<bool(const glm::vec3& from, const glm::vec3& to, const std::string& target)>;

bool Sees(const Eyes& eyes, const glm::vec3& point, const std::string& target, const Clear& clear);
// A noise of loudness 1 carries as far as the listener hears; 2 twice as far.
bool Hears(const glm::vec3& ear, float range, const glm::vec3& noise, float loudness);

struct Change {
  enum Kind { Seen, Lost, Heard };
  Kind kind;
  std::string target; // "" for a noise nobody is known to have made
  glm::vec3 position{0};
};

class Memory {
public:
  struct Entry {
    glm::vec3 position{0}; // where it was last seen or heard
    float age = 0;         // seconds since then
    bool visible = false;
  };
  // Looks at the candidates and ages what it did not see; after `forget` seconds an entry goes (Lost).
  void Update(float dt, const Eyes& eyes, const std::vector<std::pair<std::string, glm::vec3>>& candidates, const Clear& clear, float forget,
              std::vector<Change>& changes);
  void Heard(const std::string& source, const glm::vec3& at, std::vector<Change>& changes);
  const Entry* Find(const std::string& target) const;
  // The one to go after: visible before remembered, then the nearest to `from`. "" = none.
  std::string Best(const glm::vec3& from) const;
  const std::map<std::string, Entry>& All() const { return entries_; }
private:
  std::map<std::string, Entry> entries_;
  std::set<std::string> seen_; // reported as Seen and not forgotten since
};

} // namespace bdg::ai

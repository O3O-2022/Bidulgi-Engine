#pragma once
// The senses of a playing scene (AI-3): looks and listens for every AIPerception component. Noises come from
// scripts (AI.MakeNoise).
#include "AI/Perception.h"
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace bdg {
class Scene;
class BtWorld;

class SenseWorld {
public:
  std::function<void(const std::string& object, const std::string& method, const std::string& json)> send;

  void Begin();
  void Update(Scene& scene, float dt, BtWorld* trees);
  void End();
  // A sound an enemy may hear: at a place, how loud (1 = as far as the listener hears), made by whom ("" = unknown).
  void Noise(const glm::vec3& at, float loudness, const std::string& source);
  bool Remembers(const std::string& object, const std::string& target, bool& visible) const;
  float UpdateMs() const { return updateMs_; }
  static SenseWorld* Current();

private:
  struct Instance {
    ai::Memory memory;
    float wait = -1; // until the next look (-1: not started)
    float since = 0; // seconds since the last one
    bool seen = false;
    std::string wroteTarget;
    int wroteSeen = -1;
    bool wrotePlace = false;
    glm::vec3 place{0}; // what was last noticed
    bool hasPlace = false;
    float placeAge = 0;
  };
  struct Sound { glm::vec3 at; float loudness; std::string source; };
  std::map<std::string, Instance> instances_;
  std::vector<Sound> noises_;
  int started_ = 0;
  float updateMs_ = 0;
};

} // namespace bdg

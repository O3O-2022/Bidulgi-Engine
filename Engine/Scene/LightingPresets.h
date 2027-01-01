#pragma once
// Lighting moods for a whole scene (day, sunset, night): the sun, the sky, the haze, exposure and grading set
// together, as one undo step. Values are ordinary component fields, so they can be changed afterwards.
#include <glm/glm.hpp>
#include <string>
#include <vector>

namespace bdg {

class Scene;
class CommandBus;

struct LightingPreset {
  const char* key;   // "day", "sunset", "night"
  const char* label; // shown in the editor
};
const std::vector<LightingPreset>& LightingPresets();

// Lamp positions from the centres of glowing parts: parts within `radius` of each other are one lamp; at most `cap`.
std::vector<glm::vec3> LampSpots(const std::vector<glm::vec3>& glowing, float radius, size_t cap);

// Sets the scene up with the preset. Uses the first directional light (its compass direction is kept), Sky, World
// Settings, unbound Post Process Volume and Color Grading; what the scene does not have is added. "night" also puts a warm point light at each of `lamps`, under one object
// that every other preset removes again. False: unknown key.
bool ApplyLightingPreset(Scene& scene, CommandBus& bus, const std::string& key, std::string* error = nullptr,
                         const std::vector<glm::vec3>& lamps = {});

} // namespace bdg

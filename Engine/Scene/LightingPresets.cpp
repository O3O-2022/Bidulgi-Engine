#include "Scene/LightingPresets.h"
#include "Core/Command.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include <format>

namespace bdg {
namespace {

struct Mood {
  const char* key;
  float sunPitch; // degrees below the horizon the light points (the compass direction stays)
  const char* sunColor;
  float sunIntensity;
  const char *zenith, *horizon, *ground;
  float skyIntensity;
  const char* haze; // distance fog colour
  float hazeDensity, hazeStart;
  const char* air; // what the volumetric fog scatters
  float airDensity, exposure, bloom, temperature, contrast, saturation;
};

// Tried on the Bistro street against a reference picture.
constexpr Mood kMoods[] = {
    {"day", -48, "[1,0.78,0.52,1]", 7, "[0.4,0.46,0.6,1]", "[0.86,0.72,0.56,1]", "[0.5,0.38,0.27,1]", 1.0f,
     "[0.72,0.6,0.48,1]", 0.004f, 15, "[1,0.82,0.62,1]", 0.01f, 0.0f, 0.5f, 0.2f, 0.93f, 1.0f},
    {"sunset", -28, "[1,0.5,0.18,1]", 11, "[0.16,0.26,0.46,1]", "[0.9,0.52,0.3,1]", "[0.3,0.22,0.16,1]", 1.0f,
     "[0.7,0.45,0.3,1]", 0.0015f, 15, "[1,0.72,0.45,1]", 0.003f, 0.2f, 0.8f, 0.2f, 0.95f, 1.05f},
    {"night", -40, "[0.45,0.56,0.9,1]", 0.6f, "[0.01,0.016,0.04,1]", "[0.03,0.042,0.085,1]", "[0.02,0.02,0.025,1]", 1.0f,
     "[0.015,0.02,0.04,1]", 0.004f, 15, "[0.65,0.65,0.7,1]", 0.004f, 0.9f, 1.2f, 0.0f, 1.1f, 1.0f},
};

constexpr const char* kLamps = "night-lamps";

// The first object in tree order whose component of this type passes `ok`.
template <class Fn> std::string FindObject(const Scene& scene, const char* type, Fn ok) {
  std::vector<std::string> todo(scene.Roots().rbegin(), scene.Roots().rend());
  while (!todo.empty()) {
    const SceneObject* o = scene.Find(todo.back());
    todo.pop_back();
    if (!o) continue;
    todo.insert(todo.end(), o->children.rbegin(), o->children.rend());
    for (const Component& c : o->components)
      if (c.type->name == std::string_view(type) && ok(c.data)) return o->id;
  }
  return {};
}

} // namespace

const std::vector<LightingPreset>& LightingPresets() {
  static const std::vector<LightingPreset> all = {{"day", "낮"}, {"sunset", "노을"}, {"night", "밤"}};
  return all;
}

std::vector<glm::vec3> LampSpots(const std::vector<glm::vec3>& glowing, float radius, size_t cap) {
  std::vector<glm::vec3> sum;
  std::vector<int> count;
  for (const glm::vec3& p : glowing) {
    size_t i = 0;
    while (i < sum.size() && glm::distance(sum[i] / float(count[i]), p) > radius) ++i;
    if (i == sum.size()) sum.push_back(p), count.push_back(1);
    else sum[i] += p, ++count[i];
  }
  for (size_t i = 0; i < sum.size(); ++i) sum[i] /= float(count[i]);
  if (sum.size() > cap) { // thinned evenly, so that one end of a street does not get them all
    std::vector<glm::vec3> some;
    for (size_t i = 0; i < cap; ++i) some.push_back(sum[i * sum.size() / cap]);
    return some;
  }
  return sum;
}

bool ApplyLightingPreset(Scene& scene, CommandBus& bus, const std::string& key, std::string* error,
                         const std::vector<glm::vec3>& lamps) {
  const Mood* mood = nullptr;
  for (const Mood& m : kMoods)
    if (key == m.key) mood = &m;
  if (!mood) {
    if (error) *error = std::format("no lighting preset \"{}\" (day, sunset, night)", key);
    return false;
  }
  std::string err;
  bool ok = true;
  auto run = [&](const char* name, const std::string& target, std::string args) {
    if (!ok) return;
    Command c;
    c.name = name;
    c.target = target;
    c.args = std::move(args);
    ok = bus.Execute(c, &err);
  };
  auto set = [&](const std::string& id, const std::string& path, const std::string& value) {
    run("set", id, std::format(R"({{"path":"{}","value":{}}})", path, value));
  };
  auto num = [](float v) { return std::format("{}", v); };
  auto create = [&](const char* name, const char* type) {
    const std::string id = scene.NewId();
    run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, name));
    run("addcomp", id, std::format(R"({{"type":"{}"}})", type));
    return id;
  };
  auto any = [](const void*) { return true; };

  bus.BeginGroup(std::string("조명: ") + LightingPresets()[size_t(mood - kMoods)].label, "ui");

  // the lamps of an earlier "night" go first, so that they are never doubled or left burning by day
  if (scene.Find(kLamps)) run("del", kLamps, "{}");

  std::string sun = FindObject(scene, "Light", [](const void* d) { return static_cast<const Light*>(d)->type == LightType::Directional; });
  float yaw = -30;
  if (sun.empty()) {
    sun = create("Sun", "Light");
    set(sun, "Light.type", "\"Directional\"");
  } else if (const Component* t = scene.Find(sun)->Find("Transform")) {
    yaw = static_cast<const Transform*>(t->data)->rotation.y;
  }
  set(sun, "Transform.rotation", std::format("[{},{},0]", mood->sunPitch, yaw));
  set(sun, "Light.color", mood->sunColor);
  set(sun, "Light.intensity", num(mood->sunIntensity));
  set(sun, "Light.castShadows", "true");

  std::string sky = FindObject(scene, "Sky", any);
  if (sky.empty()) sky = create("Sky", "Sky");
  set(sky, "Sky.atmosphere", "false"); // the colours below are the sky
  set(sky, "Sky.zenith", mood->zenith);
  set(sky, "Sky.horizon", mood->horizon);
  set(sky, "Sky.ground", mood->ground);
  set(sky, "Sky.intensity", num(mood->skyIntensity));

  std::string world = FindObject(scene, "WorldSettings", any);
  if (world.empty()) world = create("World Settings", "WorldSettings");
  set(world, "WorldSettings.fog", "true");
  set(world, "WorldSettings.fogColor", mood->haze);
  set(world, "WorldSettings.fogDensity", num(mood->hazeDensity));
  set(world, "WorldSettings.fogStart", num(mood->hazeStart));
  set(world, "WorldSettings.exposure", "1");

  std::string post = FindObject(scene, "PostProcessVolume", [](const void* d) { return static_cast<const PostProcessVolume*>(d)->unbound; });
  if (post.empty()) post = create("Post", "PostProcessVolume");
  set(post, "PostProcessVolume.exposureCompensation", num(mood->exposure));
  set(post, "PostProcessVolume.autoExposure", "false");
  set(post, "PostProcessVolume.bloomIntensity", num(mood->bloom));
  set(post, "PostProcessVolume.fogDensity", num(mood->airDensity));
  set(post, "PostProcessVolume.fogAlbedo", mood->air);
  set(post, "PostProcessVolume.fogAnisotropy", "0.55");
  set(post, "PostProcessVolume.fogDistance", "100");
  set(post, "PostProcessVolume.fogHeightFalloff", "0.05");

  std::string grade = FindObject(scene, "ColorGrading", any);
  if (grade.empty()) {
    grade = post;
    run("addcomp", grade, R"({"type":"ColorGrading"})");
  }
  set(grade, "ColorGrading.intensity", "1");
  set(grade, "ColorGrading.temperature", num(mood->temperature));
  set(grade, "ColorGrading.contrast", num(mood->contrast));
  set(grade, "ColorGrading.saturation", num(mood->saturation));

  if (std::string_view(mood->key) == "night" && !lamps.empty()) {
    run("add", "", std::format(R"({{"id":"{}","name":"밤 등 조명"}})", kLamps));
    for (size_t i = 0; i < lamps.size(); ++i) {
      const std::string id = std::format("{}-{}", kLamps, i + 1);
      run("add", "", std::format(R"({{"id":"{}","name":"Lamp {}","parent":"{}"}})", id, i + 1, kLamps));
      run("addcomp", id, R"({"type":"Light"})");
      set(id, "Transform.position", std::format("[{},{},{}]", lamps[i].x, lamps[i].y, lamps[i].z));
      set(id, "Light.color", "[1,0.66,0.34,1]");
      set(id, "Light.intensity", "24");
      set(id, "Light.range", "10");
      set(id, "Light.castShadows", "false"); // dozens of shadowed lamps would not fit a frame
    }
  }

  bus.EndGroup();
  if (!ok) {
    std::string undo;
    bus.Undo(&undo); // nothing half-applied stays
    if (error) *error = err;
  }
  return ok;
}

} // namespace bdg

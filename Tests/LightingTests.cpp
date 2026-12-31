// Lighting presets (day, sunset, night): they set up a whole scene's light as one undo step.
#include "Core/Command.h"
#include "Scene/Components.h"
#include "Scene/LightingPresets.h"
#include "Scene/Scene.h"
#include "bdg_test.h"
#include <cmath>
#include <string>

using namespace bdg;

namespace {
template <class T> T* First(Scene& s) {
  std::vector<std::string> todo(s.Roots().rbegin(), s.Roots().rend());
  while (!todo.empty()) {
    SceneObject* o = s.Find(todo.back());
    todo.pop_back();
    if (!o) continue;
    todo.insert(todo.end(), o->children.rbegin(), o->children.rend());
    if (Component* c = o->Find(T::StaticType().name)) return static_cast<T*>(c->data);
  }
  return nullptr;
}
} // namespace

TEST_CASE("lighting presets: day, sunset and night set up a scene, each as one undo step") {
  Scene scene;
  CommandBus bus(scene);
  scene.Create("sun", "Sun", "");
  scene.AddComponent("sun", Transform::StaticType());
  static_cast<Transform*>(scene.Find("sun")->Find("Transform")->data)->rotation = {-40, 25, 0};
  static_cast<Light*>(scene.AddComponent("sun", Light::StaticType()))->type = LightType::Directional;
  const std::string before = scene.Dump();
  const size_t depth = bus.UndoDepth();

  std::string err;
  CHECK(ApplyLightingPreset(scene, bus, "day", &err));
  CHECK_EQ(bus.UndoDepth(), depth + 1);
  CHECK(First<Sky>(scene) && First<WorldSettings>(scene) && First<PostProcessVolume>(scene) && First<ColorGrading>(scene));
  CHECK(First<Light>(scene) && First<Light>(scene)->color.r > First<Light>(scene)->color.b); // a warm sun
  CHECK(First<PostProcessVolume>(scene) && First<PostProcessVolume>(scene)->fogDensity > 0);
  // the sun keeps the compass direction the scene gave it, only its height changes
  CHECK(std::abs(static_cast<Transform*>(scene.Find("sun")->Find("Transform")->data)->rotation.y - 25) < 0.01f);
  const std::string day = scene.Dump();

  CHECK(ApplyLightingPreset(scene, bus, "night", &err));
  CHECK(First<Light>(scene)->color.b > First<Light>(scene)->color.r); // moonlight
  CHECK(First<Light>(scene)->intensity < 3);
  CHECK(ApplyLightingPreset(scene, bus, "sunset", &err));
  CHECK(ApplyLightingPreset(scene, bus, "day", &err));
  CHECK(scene.Dump() == day); // nothing of the other moods is left behind
  CHECK_EQ(bus.UndoDepth(), depth + 4);

  for (int i = 0; i < 4; ++i) CHECK(bus.Undo(&err));
  CHECK(scene.Dump() == before);
  CHECK(!ApplyLightingPreset(scene, bus, "noon", &err) && !err.empty());
  CHECK_EQ(bus.UndoDepth(), depth);
}

TEST_CASE("lighting presets: night puts warm lamps where the glowing parts are, other moods take them away") {
  Scene scene;
  CommandBus bus(scene);
  const std::string before = scene.Dump();
  std::string err;
  // two glowing parts 0.2 m apart (one lantern) and one far away
  const std::vector<glm::vec3> spots = LampSpots({{1, 3, 0}, {1.2f, 3, 0}, {8, 3, 0}}, 1.0f, 8);
  CHECK_EQ(spots.size(), size_t(2));
  CHECK(std::abs(spots[0].x - 1.1f) < 0.01f);
  CHECK_EQ(LampSpots({{0, 0, 0}, {5, 0, 0}, {10, 0, 0}}, 1.0f, 2).size(), size_t(2)); // no more than asked for

  CHECK(ApplyLightingPreset(scene, bus, "night", &err, spots));
  auto lamps = [&] {
    int n = 0;
    for (const std::string& id : scene.Roots())
      for (const std::string& child : scene.Find(id)->children)
        if (const Component* c = scene.Find(child)->Find("Light"); c && static_cast<const Light*>(c->data)->type == LightType::Point) ++n;
    return n;
  };
  CHECK_EQ(lamps(), 2);
  CHECK(ApplyLightingPreset(scene, bus, "night", &err, spots));
  CHECK_EQ(lamps(), 2); // not twice
  CHECK(ApplyLightingPreset(scene, bus, "day", &err, spots));
  CHECK_EQ(lamps(), 0);
  for (int i = 0; i < 3; ++i) CHECK(bus.Undo(&err));
  CHECK(scene.Dump() == before);
}

// Runtime state debugger: live values, watches, break conditions, behaviour variables (queue 7-3b).
#include "Core/Utf8Path.h"
#include "Runtime/RuntimeDebug.h"
#include "Scene/Components.h"
#include "Scene/SampleComponents.h"
#include "Scripting/LuaComponents.h"
#include "Scripting/LuaRunner.h"
#include "bdg_test.h"

using namespace bdg;

TEST_CASE("runtime debug: components with live values, read by id or name, watches (7-3b)") {
  Scene s;
  s.Create("g1", "Hero", "");
  s.AddComponent("g1", Transform::StaticType());
  Health& h = *static_cast<Health*>(s.AddComponent("g1", Health::StaticType()));
  h.current = 42;
  const auto comps = RuntimeDebug::Components(s, "g1");
  CHECK(comps.size() == 2 && comps[1].name == "Health");
  bool found = false;
  for (const StateRow& r : comps[1].rows) found |= r.name == "current" && r.json == "42" && r.path == "g1.Health.current";
  CHECK(found);
  std::string json;
  CHECK(RuntimeDebug::Read(s, "g1.Health.current", json) && json == "42");
  CHECK(RuntimeDebug::Read(s, "Hero.Health.maxHealth", json) && json == "100"); // by the object's name
  h.current = 7;
  CHECK(RuntimeDebug::Read(s, "Hero.Health.current", json) && json == "7"); // live
  CHECK(!RuntimeDebug::Read(s, "Hero.Nothing.x", json) && RuntimeDebug::Components(s, "nobody").empty());
  RuntimeDebug d;
  d.ToggleWatch("g1.Health.current");
  CHECK(d.Watching("g1.Health.current") && d.watches.size() == 1);
  d.ToggleWatch("g1.Health.current");
  CHECK(!d.Watching("g1.Health.current"));
}

TEST_CASE("runtime debug: a break condition fires on the frame it turns true, not while it stays true (7-3b)") {
  Scene s;
  s.Create("g1", "Hero", "");
  Health& h = *static_cast<Health*>(s.AddComponent("g1", Health::StaticType()));
  RuntimeDebug d;
  std::string err, why;
  CHECK(!d.SetCondition("Hero.Health.current <", &err) && !err.empty() && !d.Armed());
  CHECK(d.SetCondition("Hero.Health.current < 20 && Hero.Health.maxHealth == 100") && d.Armed());
  h.current = 50;
  CHECK(!d.Check(s));
  h.current = 18;
  CHECK(d.Check(s, &why) && why.find("Hero.Health.current = 18") != std::string::npos && d.Breaks() == 1);
  CHECK(!d.Check(s)); // still true: no second break
  h.current = 60;
  CHECK(!d.Check(s));
  h.current = 5;
  CHECK(d.Check(s) && d.Breaks() == 2); // true again: another break
  CHECK(d.SetCondition("") && !d.Armed() && !d.Check(s));
}

TEST_CASE("runtime debug: the variables of a Lua behaviour (7-3b)") {
  Scene s;
  CommandBus bus(s);
  s.Create("g1", "Hero", "");
  s.AddComponent("g1", Transform::StaticType());
  static_cast<LuaBehaviour*>(s.AddComponent("g1", LuaBehaviour::StaticType()))->script = "c.lua";
  LuaRunner lua;
  lua.load = [](const std::string&) { return std::string("return Behaviour { counter = 0, label = 'x', Update = function(self, dt) self.counter = self.counter + 1 end }\n"); };
  lua.Begin(s, bus, nullptr);
  lua.Frame(s, bus, 0.016);
  lua.Frame(s, bus, 0.016);
  const std::string vars = lua.AllFields("g1");
  CHECK(vars.find("\"counter\":2") != std::string::npos && vars.find("\"label\":\"x\"") != std::string::npos);
  CHECK(vars.find("Update") == std::string::npos && vars.find("transform") == std::string::npos);
  CHECK(lua.AllFields("nobody") == "{}");
  lua.End();
}

#include "Runtime/ProfilerStats.h"
#include <filesystem>
TEST_CASE("profiler stats: captures save, list newest first, load and compare (7-3b)") {
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "bdg_profiler_captures";
  std::filesystem::remove_all(dir);
  ProfilerStats& ps = ProfilerStats::Instance();
  ps.memory = {4u << 20, 2u << 20, 1u << 20, 500000, 123456, 64000, 100u << 20};
  ps.topAssets = {{"Models/Big.glb", 3u << 20}, {"Audio/Music.ogg", 1u << 20}};
  ps.FrameEnd(8.0);
  ps.FrameEnd(10.0);
  std::string path, err;
  CHECK(ps.SaveCapture(PathToU8(dir), &path, &err));
  ProfilerStats::Capture a;
  CHECK(ProfilerStats::LoadCapture(path, a) && a.mem.textures == (4u << 20) && a.mem.scripts == 123456 && a.top.size() == 2 && a.top[0].first == "Models/Big.glb");
  CHECK(std::fabs(a.frameMs - 9.0) < 1e-6);
  std::string second;
  CHECK(ps.SaveCapture(PathToU8(dir), &second, &err) && second != path); // two in one second do not overwrite
  CHECK(ProfilerStats::ListCaptures(PathToU8(dir)).size() == 2);
  ps.memory.textures = 6u << 20;
  ps.FrameEnd(14.0);
  const ProfilerStats::Capture b = ps.Take();
  const std::string diff = ProfilerStats::Compare(a, b);
  CHECK(diff.find("텍스처") != std::string::npos && diff.find("+2.0 MB") != std::string::npos && diff.find("프레임") != std::string::npos);
  CHECK(FormatBytes(1536) == "1.5 KB" && FormatBytes(3u << 20) == "3.0 MB");
  ProfilerStats::Capture bad;
  CHECK(!ProfilerStats::Capture::FromJson("{\"format\":\"x\"}", bad) && !ProfilerStats::LoadCapture(PathToU8(dir / "nothing.json"), bad));
  std::filesystem::remove_all(dir);
}

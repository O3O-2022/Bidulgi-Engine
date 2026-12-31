// Player settings: storage round trip, validation, rebinding and conflicts (1.0 game basics).
#include "Input/InputActions.h"
#include "Scripting/GameSettings.h"
#include "Core/Utf8Path.h"
#include "bdg_test.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>

using namespace bdg;

namespace {
struct Dir {
  std::filesystem::path p = std::filesystem::temp_directory_path() / "bdg_settings_test";
  Dir() {
    std::filesystem::remove_all(p);
    _putenv_s("BDG_SETTINGS_DIR", PathToU8(p).c_str());
  }
  ~Dir() {
    _putenv_s("BDG_SETTINGS_DIR", "");
    std::filesystem::remove_all(p);
  }
};
void UseInput() {
  InputContext c;
  c.name = "OnFoot";
  auto bind = [&](const char* action, const char* key) {
    InputBinding b;
    b.action = action;
    b.key = key;
    c.bindings.push_back(b);
  };
  bind("Jump", "Space");
  bind("Jump", "Gamepad.South");
  bind("Sprint", "Shift");
  bind("Fire", "Mouse.Left");
  bind("Move", "WASD");
  InputSystem::Instance().Set({{"Jump", ActionType::Button}, {"Sprint", ActionType::Button}, {"Fire", ActionType::Button}, {"Move", ActionType::Vec2}}, {c});
}
}

TEST_CASE("settings: defaults, validation, save and load round trip (1.0 game basics)") {
  Dir dir;
  GameSettings& s = GameSettings::Instance();
  s.Reset();
  CHECK(s.Num("audio.master") == 1 && s.Str("graphics.quality") == "Auto" && s.Bool("graphics.vsync") && s.Str("language") == "ko");
  std::string err;
  CHECK(s.SetJson("audio.music", "0.4") && s.SetJson("graphics.quality", "\"High\"") && s.SetJson("graphics.vsync", "false") && s.SetJson("access.uiScale", "1.25"));
  CHECK(s.SetJson("audio.voice", "7") && s.Num("audio.voice") == 1);                // clamped into 0..1
  CHECK(!s.SetJson("graphics.quality", "\"Max\"", &err) && err.find("Ultra") != std::string::npos); // an enum takes its choices
  CHECK(s.Str("graphics.rayShadows") == "Default" && s.SetJson("graphics.rayShadows", "\"On\"") && s.Str("graphics.rayShadows") == "On");
  CHECK(!s.SetJson("graphics.rayIndirect", "true", &err) && s.Str("graphics.rayIndirect") == "Default");
  CHECK(s.Supported("graphics.vsync") && !s.Supported("graphics.rayShadows") && !s.Supported("graphics.nothing"));
  s.rayTracing = [] { return true; };
  CHECK(s.Supported("graphics.rayShadows") && s.Supported("graphics.rayIndirect"));
  s.rayTracing = {};
  CHECK(!s.SetJson("graphics.vsync", "1", &err) && !s.SetJson("nothing.here", "1", &err) && err.find("unknown") != std::string::npos);
  CHECK(s.SetJson("graphics.resolution", "\"1920x1080\"") && s.SetJson("language", "\"en\""));
  CHECK(s.Changed() && s.Save(&err));
  CHECK(!s.Changed());
  s.Reset();
  CHECK(s.Num("audio.music") == 1 && s.Str("graphics.quality") == "Auto");
  CHECK(s.Load());
  CHECK(s.Num("audio.music") == 0.4 && s.Str("graphics.quality") == "High" && !s.Bool("graphics.vsync") && s.Num("access.uiScale") == 1.25 &&
        s.Str("graphics.resolution") == "1920x1080" && s.Str("language") == "en" && s.Num("audio.voice") == 1);
  { // a damaged file: the defaults, the editor / game still starts
    std::ofstream f(std::filesystem::path(PathU8(s.Folder() + "/settings.json")), std::ios::binary | std::ios::trunc);
    f << "{ not json";
  }
  CHECK(!s.Load() && s.Num("audio.music") == 1);
  { // a file from a newer game with a key this one does not know, and one bad value: the rest still loads
    std::ofstream f(std::filesystem::path(PathU8(s.Folder() + "/settings.json")), std::ios::binary | std::ios::trunc);
    f << R"({"format":"bidulgi-settings","version":1,"values":{"audio.music":0.3,"future.key":5,"graphics.quality":"Nope","language":"ja"}})";
  }
  CHECK(s.Load() && s.Num("audio.music") == 0.3 && s.Str("graphics.quality") == "Auto" && s.Str("language") == "ja");
  s.Reset();
}

TEST_CASE("settings: rebinding replaces the keys, reports conflicts, resets, and is saved (1.0 game basics)") {
  Dir dir;
  UseInput();
  GameSettings& s = GameSettings::Instance();
  s.Reset();
  InputSystem& in = InputSystem::Instance();
  CHECK(s.Bindings("Jump") == std::vector<std::string>({"Space", "Gamepad.South"}));
  CHECK(s.Conflicts("Jump", "Shift") == std::vector<std::string>({"Sprint"}));
  CHECK(s.Conflicts("Jump", "Z").empty() && s.Conflicts("Jump", "Space").empty()); // its own key is no conflict
  CHECK(s.Conflicts("Jump", "WASD").empty());                                       // only button actions count
  std::string err;
  CHECK(s.SetBindings("Jump", {"Q"}));
  CHECK(in.KeysOf("Jump") == std::vector<std::string>({"Q"}) && in.KeysOf("Sprint") == std::vector<std::string>({"Shift"}));
  CHECK(!s.SetBindings("Move", {"Q"}, &err) && !s.SetBindings("Nothing", {"Q"}, &err) && !s.SetBindings("Jump", {}, &err));
  CHECK(s.Conflicts("Sprint", "Q") == std::vector<std::string>({"Jump"})); // now Q is Jump's
  CHECK(s.Save(&err));
  s.Reset();
  in.Set(in.Actions(), in.Contexts()); // (the project's own bindings; the override is not there yet)
  s.Load();
  s.Apply();
  CHECK(in.KeysOf("Jump") == std::vector<std::string>({"Q"})); // saved per user, applied at start
  s.ResetBindings("Jump");
  CHECK(in.KeysOf("Jump").size() >= 1);
  s.Reset();
  s.Apply();
}

TEST_CASE("settings: the next key, mouse button or pad button can be captured for rebinding; Escape cancels (1.0 game basics)") {
  InputSystem& in = InputSystem::Instance();
  in.BeginCapture();
  CHECK(in.Capturing() && in.Captured().empty());
  InputEvent ev{InputEvent::Type::KeyDown};
  ev.key = Key::J;
  in.Feed(ev);
  CHECK(!in.Capturing() && in.Captured() == "J");
  in.BeginCapture();
  InputEvent m{InputEvent::Type::MouseDown};
  m.button = 3;
  in.Feed(m);
  CHECK(in.Captured() == "Mouse.Right");
  in.BeginCapture();
  ev.key = Key::Escape;
  in.Feed(ev);
  CHECK(!in.Capturing() && in.Captured().empty());
}

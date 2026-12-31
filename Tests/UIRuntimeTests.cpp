// UI screens, bindings, events and navigation (queue 7-3).
#include "Core/Utf8Path.h"
#include "GameUI/UIStyle.h"
#include <filesystem>
#include <fstream>
#include "GameUI/GameUI.h"
#include "GameUI/GameUIComponents.h"
#include "GameUI/UIRuntime.h"
#include "Scripting/GameSettings.h"
#include "Scene/Components.h"
#include "Scene/Prefab.h"
#include "Scene/SampleComponents.h"
#include "Scene/SceneFile.h"
#include "bdg_test.h"
#include <cmath>

using namespace bdg;

namespace {
UIElement& El(Scene& s, const std::string& id) { return *static_cast<UIElement*>(s.Find(id)->Find("UIElement")->data); }
Health& Hp(Scene& s, const std::string& id) { return *static_cast<Health*>(s.Find(id)->Find("Health")->data); }

const char* kHud = R"({"v":1,"scene":"HUD"}
{"id":"hero","name":"Hero","Health":{"maxHealth":200,"current":50}}
{"id":"hud","name":"HUD","UICanvas":{"referenceSize":[1000,500]}}
{"id":"hp","name":"hpText","parent":"hud","UIElement":{"kind":"Text","size":[200,40],"bind":"Hero.Health.current","bindFormat":"HP {}"}}
{"id":"bar","name":"hpBar","parent":"hud","UIElement":{"kind":"ProgressBar","size":[200,20],"bind":"Hero.Health.current","bindMax":"Hero.Health.maxHealth"}}
{"id":"hit","name":"hit","parent":"hud","UIElement":{"kind":"Button","size":[100,40],"onClick":"Hero.Health.Revive"}}
{"id":"go","name":"go","parent":"hud","UIElement":{"kind":"Button","size":[100,40],"onClick":"Hero:OnGoPressed"}}
{"id":"vol","name":"volume","parent":"hud","UIElement":{"kind":"Slider","size":[200,20],"value":0.2,"onChanged":"Hero:OnVolume"}}
)";
} // namespace

TEST_CASE("ui bindings: a text, a bar and a value follow a component field every frame (7-3)") {
  Scene s;
  CHECK(ReadSceneText(s, kHud, nullptr, nullptr, nullptr));
  CommandBus bus(s);
  UIRuntime rt;
  rt.Begin(s, bus);
  rt.Frame(s, bus);
  CHECK(El(s, "hp").text == "HP 50");
  CHECK(std::fabs(El(s, "bar").value - 0.25f) < 1e-4f); // 50 / 200
  Hp(s, "hero").current = 150;
  rt.Frame(s, bus);
  CHECK(El(s, "hp").text == "HP 150" && std::fabs(El(s, "bar").value - 0.75f) < 1e-4f);
  std::string json;
  CHECK(UIRuntime::ReadBinding(s, "Hero.Health.maxHealth", json) && json == "200");
  CHECK(!UIRuntime::ReadBinding(s, "Nobody.Health.current", json) && !UIRuntime::ReadBinding(s, "Hero.Nothing.x", json));
  rt.End();
}

TEST_CASE("ui events: onClick calls a component function, Object:Method sends an event, onChanged passes the value (7-3)") {
  Scene s;
  CHECK(ReadSceneText(s, kHud, nullptr, nullptr, nullptr));
  CommandBus bus(s);
  UIRuntime rt;
  std::vector<std::string> events;
  rt.sendEvent = [&](const std::string& object, const std::string& method, const std::string& json) { events.push_back(object + "|" + method + "|" + json); };
  rt.Begin(s, bus);
  rt.Frame(s, bus);
  CHECK(events.empty() && El(s, "vol").value == 0.2f); // what is there at the start is not an event
  ++El(s, "hit").clicks; // a click (GameUI::Input counts them)
  rt.Frame(s, bus);
  CHECK(Hp(s, "hero").current == 200); // Health.Revive(): the component function ran (through the command bus)
  ++El(s, "go").clicks;
  El(s, "vol").value = 0.6f;
  rt.Frame(s, bus);
  CHECK(events.size() == 2 && events[0] == "hero|OnGoPressed|{}");
  CHECK(events[1].rfind("hero|OnVolume|{\"value\":0.6", 0) == 0);
  rt.Frame(s, bus);
  CHECK(events.size() == 2); // each press / change once
  rt.End();
}

TEST_CASE("ui screens: a .ui asset opens and closes by name; UIScreen opens one on start (7-3)") {
  const char* screen = "{\"v\":1,\"defaults\":\"1.0\",\"prefab\":\"MainMenu\"}\n"
                       "{\"id\":\"root\",\"name\":\"MainMenu\",\"UICanvas\":{\"referenceSize\":[1920,1080]}}\n"
                       "{\"id\":\"play\",\"parent\":\"@root\",\"name\":\"playButton\",\"UIElement\":{\"kind\":\"Button\",\"text\":\"Play\"}}\n";
  SetPrefabLoader([screen](const std::string& ref, std::string& canonical, std::string& text, std::string& path) {
    std::string r = ref;
    for (char& c : r) c = (char)std::tolower((unsigned char)c);
    if (r != "mainmenu" && r != "mainmenu.ui") return false;
    canonical = "guid:MainMenu.ui";
    text = screen;
    path = "UI/MainMenu.ui";
    return true;
  });
  ClearPrefabCache();
  Scene s;
  CommandBus bus(s);
  std::string err;
  CHECK(!UIRuntime::IsOpen(s, "MainMenu"));
  const std::string id = UIRuntime::Open(s, bus, "MainMenu", &err);
  CHECK(!id.empty() && UIRuntime::IsOpen(s, "mainmenu.ui") && s.Find(id)->Find("UICanvas") && s.ObjectCount() == 2);
  CHECK(UIRuntime::Open(s, bus, "MainMenu", &err) == id && s.ObjectCount() == 2); // already open: left as it is
  CHECK(UIRuntime::Close(s, bus, "MainMenu") && !UIRuntime::IsOpen(s, "MainMenu") && s.ObjectCount() == 0);
  CHECK(!UIRuntime::Close(s, bus, "MainMenu"));
  CHECK(UIRuntime::Open(s, bus, "Nope", &err).empty() && !err.empty());
  s.Create("loader", "Loader", "");
  static_cast<UIScreen*>(s.AddComponent("loader", UIScreen::StaticType()))->screen = "MainMenu";
  UIRuntime rt;
  rt.Begin(s, bus); // openOnStart
  CHECK(UIRuntime::IsOpen(s, "MainMenu") && s.ObjectCount() == 3);
  rt.End();
  { // a screen whose element has a way out (UIMotion.disappear) goes after it played
    Scene t;
    CommandBus tbus(t);
    const std::string root = UIRuntime::Open(t, tbus, "MainMenu", &err);
    const std::string button = t.Find(root)->children.at(0);
    auto* m = static_cast<UIMotion*>(t.AddComponent(button, UIMotion::StaticType()));
    m->disappear = UIAnim::Fade;
    m->duration = 0.25f;
    CHECK(UIRuntime::Close(t, tbus, "MainMenu") && !UIRuntime::IsOpen(t, "MainMenu") && t.ObjectCount() == 2);
    UIRuntime run;
    run.Frame(t, tbus, 0.2);
    CHECK(t.ObjectCount() == 2);
    run.Frame(t, tbus, 0.1);
    CHECK(t.ObjectCount() == 0);
    run.End();
  }
  { // the way out may come from a style alone (here the screen's own file): Close waits for it too
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "bdg-uiclose-test";
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "leave.uistyle", std::ios::binary) << R"({ "Button": { "UIMotion": { "disappear": "Fade", "duration": 0.5 } } })";
    UIStyles::SetAssetsDir(PathToU8(dir));
    Scene t;
    CommandBus tbus(t);
    const std::string root = UIRuntime::Open(t, tbus, "MainMenu", &err);
    static_cast<UILook*>(t.AddComponent(root, UILook::StaticType()))->style = "leave";
    CHECK(UIRuntime::Close(t, tbus, "MainMenu") && t.ObjectCount() == 2);
    UIRuntime run;
    run.Frame(t, tbus, 0.4);
    CHECK(t.ObjectCount() == 2);
    run.Frame(t, tbus, 0.2);
    CHECK(t.ObjectCount() == 0);
    run.End();
    UIStyles::SetAssetsDir({});
  }
  SetPrefabLoader(nullptr);
  ClearPrefabCache();
}

TEST_CASE("ui navigation: arrows move the focus to the nearest control, Enter presses, a slider takes left / right (7-3)") {
  const char* text = R"({"v":1,"scene":"Menu"}
{"id":"c","name":"menu","UICanvas":{"referenceSize":[1000,1000]}}
{"id":"a","name":"play","parent":"c","UIElement":{"kind":"Button","anchor":"TopLeft","position":[100,100],"size":[200,60]}}
{"id":"b","name":"options","parent":"c","UIElement":{"kind":"Button","anchor":"TopLeft","position":[100,200],"size":[200,60]}}
{"id":"v","name":"volume","parent":"c","UIElement":{"kind":"Slider","anchor":"TopLeft","position":[100,300],"size":[200,40],"value":0.5}}
{"id":"q","name":"quit","parent":"c","UIElement":{"kind":"Button","anchor":"TopLeft","position":[500,100],"size":[200,60]}}
{"id":"x","name":"off","parent":"c","UIElement":{"kind":"Button","anchor":"TopLeft","position":[100,500],"size":[200,60],"interactable":false}}
)";
  Scene s;
  CHECK(ReadSceneText(s, text, nullptr, nullptr, nullptr));
  GameUI ui;
  ui.navigateAlways = true; // (no screen was opened in this scene)
  const GameUI::Rect view{0, 0, 1000, 1000};
  auto nav = [&](int x, int y, bool act = false) {
    GameUI::Pointer p;
    p.x = p.y = -1;
    p.navX = x;
    p.navY = y;
    p.activate = act;
    ui.Input(s, view, p);
  };
  CHECK(ui.NavFocus().empty());
  nav(0, 1);                      // the first press shows the focus: the first control
  CHECK(ui.NavFocus() == "a");
  nav(0, 1);
  CHECK(ui.NavFocus() == "b");
  nav(0, 1);
  CHECK(ui.NavFocus() == "v");
  nav(0, 1);                      // nothing below it that can be focused (the last one is not interactable)
  CHECK(ui.NavFocus() == "v");
  nav(1, 0);                      // a focused slider takes left / right
  CHECK(ui.NavFocus() == "v" && std::fabs(El(s, "v").value - 0.55f) < 1e-4f);
  nav(0, -1);
  nav(0, -1);
  CHECK(ui.NavFocus() == "a");
  nav(1, 0);                      // right: the nearest control on that side
  CHECK(ui.NavFocus() == "q");
  nav(-1, 0);
  CHECK(ui.NavFocus() == "a");
  nav(0, 0, true);                // Enter
  CHECK(El(s, "a").clicks == 1 && ui.Clicks() == 1);
  // a HUD with no menu up is not taken over: Space / Enter / arrows in play do not press or focus its buttons
  GameUI hud;
  GameUI::Pointer p;
  p.x = p.y = -1;
  p.activate = true;
  p.navY = 1;
  hud.Input(s, view, p);
  CHECK(hud.NavFocus().empty() && hud.Clicks() == 0 && El(s, "a").clicks == 1);
}

TEST_CASE("subtitles: a line for its time, at the player's subtitle size; driven by Show / Hide (game basics)") {
  const char* text = R"({"v":1,"scene":"Sub"}
{"id":"c","name":"hud","UICanvas":{}}
{"id":"s","name":"subtitle","parent":"c","UIElement":{"kind":"Text","size":[800,60]},"SubtitleText":{"baseSize":40}}
)";
  Scene s;
  CHECK(ReadSceneText(s, text, nullptr, nullptr, nullptr));
  CommandBus bus(s);
  UIRuntime rt;
  rt.Begin(s, bus);
  rt.Frame(s, bus, 0.016);
  CHECK(El(s, "s").text.empty() && !El(s, "s").visible); // hidden while there is no line
  UIRuntime::ShowSubtitle(s, "Look out!", 1.0f);
  rt.Frame(s, bus, 0.5);
  CHECK(El(s, "s").text == "Look out!" && El(s, "s").visible && std::fabs(El(s, "s").fontSize - 40.f) < 0.01f);
  rt.Frame(s, bus, 0.6); // the time is over
  CHECK(El(s, "s").text.empty() && !El(s, "s").visible);
  // the component's own Callable (what a sequence's call track or an animation event runs) and the size setting
  GameSettings::Instance().Reset();
  GameSettings::Instance().SetJson("access.subtitleSize", "2");
  static_cast<SubtitleText*>(s.Find("s")->Find("SubtitleText")->data)->Show("Hello", 5);
  rt.Frame(s, bus, 0.1);
  CHECK(El(s, "s").text == "Hello" && std::fabs(El(s, "s").fontSize - 80.f) < 0.01f);
  UIRuntime::HideSubtitle(s);
  rt.Frame(s, bus, 0.1);
  CHECK(El(s, "s").text.empty());
  GameSettings::Instance().Reset();
  rt.End();
}

TEST_CASE("ui settings: a control bound to a setting this PC cannot show is greyed out (ray traced effects)") {
  const auto rays = GameSettings::Instance().rayTracing;
  GameSettings::Instance().rayTracing = [] { return false; };
  Scene s;
  CHECK(ReadSceneText(s, R"({"v":1,"scene":"S"}
{"id":"c","name":"c","UICanvas":{}}
{"id":"ray","name":"ray","parent":"c","UIElement":{"kind":"Selector","options":"Default|On|Off","bind":"settings:graphics.rayShadows"}}
{"id":"sync","name":"sync","parent":"c","UIElement":{"kind":"Toggle","bind":"settings:graphics.vsync"}}
)", nullptr, nullptr, nullptr));
  CommandBus bus(s);
  UIRuntime rt;
  rt.Begin(s, bus);
  rt.Frame(s, bus);
  CHECK(!El(s, "ray").interactable && El(s, "sync").interactable);
  rt.End();
  GameSettings::Instance().rayTracing = rays;
}

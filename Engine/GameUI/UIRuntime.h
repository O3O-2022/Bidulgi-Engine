#pragma once
// Game UI at run time, beyond drawing (queue 7-3): screens, bindings and events.
//
//   Screens: a .ui asset is a UI prefab (a UICanvas object with UIElement children, made in the UI Designer). A UIScreen
//     component opens one when play starts; UI.Open("MainMenu") / UI.Close("MainMenu") do it from C#, Lua and Graph.
//   Bindings: a UIElement's `bind` names a value, "Player.Health.current" (object . component . field): a Text shows it
//     (bindFormat "HP {}" wraps it), a ProgressBar / Slider takes it as 0..1 (bindMax names the value it is divided by),
//     a Toggle its bool, an InputField its text. Updated every frame, so it follows what C#, Lua or Graph change.
//   Events: `onClick` (buttons, and what a toggle / dropdown press does) and `onChanged` (toggle, slider, dropdown, input
//     field changed by the player) name what to run: "Player.Health.Revive" calls that component function (onChanged
//     passes the new value as its argument); "Player:OnStartPressed" sends the event to the object's behaviours in any
//     language (C# method, Lua function, Graph event node "Event.OnStartPressed"; onChanged gives {"value":..}).
#include "Core/Command.h"
#include <functional>
#include <map>
#include <string>

namespace bdg {

class UIRuntime {
public:
  // How an "Object:Method" event reaches the behaviours (PlayMode: C#, Lua and Graph runners).
  std::function<void(const std::string& object, const std::string& method, const std::string& json)> sendEvent;

  void Begin(Scene& scene, CommandBus& bus); // opens the UIScreens that open on start
  void Frame(Scene& scene, CommandBus& bus, double dt = 0); // bindings, subtitles, then events (clicks / changes since the last frame)
  void End();
  int EventsFired() const { return fired_; }

  // Opens the screen `name` (a .ui asset's name, with or without the extension): its objects join the scene.
  // Returns the root object's id; an already open screen is left as it is.
  static std::string Open(Scene& scene, CommandBus& bus, const std::string& name, std::string* error = nullptr);
  static bool Close(Scene& scene, CommandBus& bus, const std::string& name);
  static bool IsOpen(const Scene& scene, const std::string& name);
  static bool AnyOpen(const Scene& scene); // some screen opened by UIScreen / UI.Open is up: a menu is showing
  static bool PausesGame(const Scene& scene); // a visible canvas with pausesGame
  static bool MenuUp(const Scene& scene);     // a visible canvas with closeOnBack: the arrows / pad work in it
  std::function<void()> quit;                 // the "quit" action

  // "Object.Component.field" -> the value as JSON (false: not there). Exposed for tests and tools.
  static bool ReadBinding(Scene& scene, const std::string& path, std::string& json);
  // A line on every SubtitleText (seconds <= 0: 3); Hide clears them.
  static void ShowSubtitle(Scene& scene, const std::string& text, float seconds);
  static void HideSubtitle(Scene& scene);

private:
  struct State { int clicks = 0; float value = 0; std::string text; bool seen = false; bool setting = false; float set = 0; };
  static void BindSetting(struct UIElement& e, const std::string& key, State& st);
  std::string FindByName(Scene& scene, const std::string& name);
  void Dispatch(Scene& scene, CommandBus& bus, const std::string& target, const std::string& valueJson);
  bool Action(Scene& scene, CommandBus& bus, const std::string& action); // "show:X" / "hide:X" / "open:S" / "close:S" / "quit"
  void Show(Scene& scene, CommandBus& bus, const std::string& name, bool on);
  std::map<std::string, State> states_;
  std::map<std::string, std::string> byName_;
  size_t knownObjects_ = 0;
  int fired_ = 0;
};

} // namespace bdg

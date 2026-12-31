#pragma once
// Player settings (queue 1.0 "game basics"): what every shipped game lets its player change, stored per user and game
// next to the saves (%APPDATA%/<company>/<name>/Settings/settings.json; BDG_SETTINGS_DIR replaces the folder) and
// applied at start. A settings menu (.ui, made in the UI designer) reads and writes them by key through
// Settings.Get / Set / Apply / Save (C#, Lua, Graph).
//
//   graphics.quality     "Auto" | "Potato" | "Low" | "Medium" | "High" | "Ultra"
//   graphics.resolution  "1920x1080" ("" = the window as it is)      graphics.windowMode "Windowed" | "Borderless" | "Fullscreen"
//   graphics.vsync       bool                                        graphics.frameLimit  0 (off) .. 500
//   graphics.rayShadows / rayReflections / rayIndirect   "Default" (the project's) | "On" | "Off"; only a ray tracing GPU shows them
//   audio.master / music / effects / voice   0..1 (the audio mixer's groups)
//   controls.sensitivity 0.1..5   controls.invertY bool   controls.bindings {"Jump":["Space","Gamepad.South"], ...}
//   language             "en" | "ko" ...  (the game's own list)
//   access.subtitleSize  0.5..3   access.colorBlind "None"|"Protanopia"|"Deuteranopia"|"Tritanopia"   access.uiScale 0.75..2
//
// Set keeps the value in memory; Apply makes it count (audio volumes, key bindings, the game UI's scale and colour
// filter, and what the player program provides: window mode / size, vsync, frame limit, quality); Save writes the file.
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace bdg {

class GameSettings {
public:
  static GameSettings& Instance();

  std::string Folder() const;  // where settings.json lives
  bool Load();                 // the file over the defaults (a missing or damaged file: the defaults); true when a file was read
  bool Save(std::string* error = nullptr);
  void Reset();                // back to the defaults (not saved)

  std::string GetJson(const std::string& key) const;  // "" = no such key
  // Checks the key and the value (numbers are clamped into their range, enums must be one of the choices).
  bool SetJson(const std::string& key, const std::string& json, std::string* error = nullptr);
  double Num(const std::string& key) const;
  bool Bool(const std::string& key) const;
  std::string Str(const std::string& key) const;
  std::vector<std::string> Keys() const;
  std::vector<std::string> Choices(const std::string& key) const; // an enum key's values (empty: not an enum)
  bool Changed() const { return dirty_; }                         // set since the last Save
  // Can this PC show what the setting turns on? (A settings menu greys out what cannot.) False for an unknown key and
  // for the ray traced effects without a ray tracing GPU; true for everything else.
  bool Supported(const std::string& key) const;
  std::function<bool()> rayTracing; // the host's renderer (none: no ray tracing)

  // Makes the values count. `hooks` (the player program) apply what only it can: window, vsync, frame limit, quality.
  void Apply();
  std::function<void(const GameSettings&)> hooks;

  // Key rebinding (button actions): the new keys of an action, over the project's input files.
  std::vector<std::string> Bindings(const std::string& action) const;               // the keys now (override, else the project's)
  bool SetBindings(const std::string& action, const std::vector<std::string>& keys, std::string* error = nullptr);
  void ResetBindings(const std::string& action);
  // Other button actions that already use `key` (a rebind would take it from them): names, empty = free.
  std::vector<std::string> Conflicts(const std::string& action, const std::string& key) const;

  // Display modes the game can offer ("1920x1080", ...), the current one first.
  static std::vector<std::string> Resolutions();
  static void SetScreenSize(int width, int height); // the host's window now: listed first by Resolutions()

private:
  GameSettings();
  void ApplyBindings();
  std::map<std::string, std::string> values_; // key -> JSON
  bool dirty_ = false;
};

} // namespace bdg

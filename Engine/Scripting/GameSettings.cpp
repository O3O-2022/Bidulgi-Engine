#include "Scripting/GameSettings.h"
#include "Audio/Audio.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Input/InputActions.h"
#include "Scripting/SaveGame.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <yyjson.h>

namespace bdg {

namespace {
struct Def {
  const char* key;
  char kind; // n number, b bool, e enum, s string, j JSON object
  double lo, hi;
  const char* def; // JSON
  std::vector<std::string> choices;
};
const std::vector<Def>& Defs() {
  static const std::vector<Def> d = {
      {"graphics.quality", 'e', 0, 0, "\"Auto\"", {"Auto", "Potato", "Low", "Medium", "High", "Ultra"}},
      {"graphics.resolution", 's', 0, 0, "\"\"", {}},
      {"graphics.windowMode", 'e', 0, 0, "\"Windowed\"", {"Windowed", "Borderless", "Fullscreen"}},
      {"graphics.vsync", 'b', 0, 0, "true", {}},
      {"graphics.frameLimit", 'n', 0, 500, "0", {}},
      {"graphics.rayShadows", 'e', 0, 0, "\"Default\"", {"Default", "On", "Off"}},
      {"graphics.rayReflections", 'e', 0, 0, "\"Default\"", {"Default", "On", "Off"}},
      {"graphics.rayIndirect", 'e', 0, 0, "\"Default\"", {"Default", "On", "Off"}},
      {"audio.master", 'n', 0, 1, "1", {}},
      {"audio.music", 'n', 0, 1, "1", {}},
      {"audio.effects", 'n', 0, 1, "1", {}},
      {"audio.voice", 'n', 0, 1, "1", {}},
      {"controls.sensitivity", 'n', 0.1, 5, "1", {}},
      {"controls.invertY", 'b', 0, 0, "false", {}},
      {"controls.bindings", 'j', 0, 0, "{}", {}},
      {"language", 's', 0, 0, "\"ko\"", {}},
      {"access.subtitleSize", 'n', 0.5, 3, "1", {}},
      {"access.colorBlind", 'e', 0, 0, "\"None\"", {"None", "Protanopia", "Deuteranopia", "Tritanopia"}},
      {"access.uiScale", 'n', 0.75, 2, "1", {}},
  };
  return d;
}
const Def* FindDef(const std::string& key) {
  for (const Def& d : Defs())
    if (key == d.key) return &d;
  return nullptr;
}
std::string Q(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"') o += "\\\"";
    else if (c == '\\') o += "\\\\";
    else if (c < 0x20) o += ' ';
    else o += (char)c;
  }
  return o + "\"";
}
std::string NumText(double v) { return v == std::floor(v) && std::fabs(v) < 1e15 ? std::format("{}", (long long)v) : std::format("{}", v); }
std::string Write(yyjson_val* v) {
  char* w = yyjson_val_write(v, 0, nullptr);
  std::string s = w ? w : "null";
  if (w) std::free(w);
  return s;
}
std::map<std::string, std::vector<std::string>> ParseBindings(const std::string& json) {
  std::map<std::string, std::vector<std::string>> out;
  yyjson_doc* d = yyjson_read(json.data(), json.size(), 0);
  yyjson_val* r = d ? yyjson_doc_get_root(d) : nullptr;
  if (yyjson_is_obj(r)) {
    size_t i, n;
    yyjson_val *k, *v;
    yyjson_obj_foreach(r, i, n, k, v) {
      std::vector<std::string>& keys = out[yyjson_get_str(k)];
      if (yyjson_is_arr(v)) {
        size_t j, m;
        yyjson_val* e;
        yyjson_arr_foreach(v, j, m, e) if (yyjson_is_str(e)) keys.push_back(yyjson_get_str(e));
      }
    }
  }
  if (d) yyjson_doc_free(d);
  return out;
}
std::string BindingsJson(const std::map<std::string, std::vector<std::string>>& m) {
  std::string o = "{";
  bool first = true;
  for (const auto& [action, keys] : m) {
    o += std::format("{}{}:[", first ? "" : ",", Q(action));
    first = false;
    for (size_t i = 0; i < keys.size(); ++i) o += (i ? "," : "") + Q(keys[i]);
    o += "]";
  }
  return o + "}";
}
} // namespace

GameSettings::GameSettings() { Reset(); }

GameSettings& GameSettings::Instance() {
  static GameSettings s;
  return s;
}

std::string GameSettings::Folder() const {
  if (const char* e = std::getenv("BDG_SETTINGS_DIR"); e && *e) return e;
  const std::filesystem::path saves = PathU8(GameSaveFolder());
  return PathToU8(saves.parent_path() / "Settings");
}

void GameSettings::Reset() {
  values_.clear();
  for (const Def& d : Defs()) values_[d.key] = d.def;
  dirty_ = false;
}

std::vector<std::string> GameSettings::Keys() const {
  std::vector<std::string> k;
  for (const Def& d : Defs()) k.push_back(d.key);
  return k;
}

std::vector<std::string> GameSettings::Choices(const std::string& key) const {
  const Def* d = FindDef(key);
  return d ? d->choices : std::vector<std::string>{};
}

std::string GameSettings::GetJson(const std::string& key) const {
  auto it = values_.find(key);
  return it == values_.end() ? std::string() : it->second;
}

bool GameSettings::SetJson(const std::string& key, const std::string& json, std::string* error) {
  auto fail = [&](std::string why) {
    if (error) *error = std::move(why);
    return false;
  };
  const Def* def = FindDef(key);
  if (!def) return fail("unknown setting \"" + key + "\"");
  yyjson_doc* d = yyjson_read(json.data(), json.size(), 0);
  yyjson_val* r = d ? yyjson_doc_get_root(d) : nullptr;
  std::string stored;
  bool ok = false;
  switch (def->kind) {
    case 'n':
      if (yyjson_is_num(r)) { stored = NumText(std::clamp(yyjson_get_num(r), def->lo, def->hi)); ok = true; }
      else if (error) *error = key + " needs a number";
      break;
    case 'b':
      if (yyjson_is_bool(r)) { stored = yyjson_get_bool(r) ? "true" : "false"; ok = true; }
      else if (error) *error = key + " needs true or false";
      break;
    case 'e':
      if (yyjson_is_str(r) && std::find(def->choices.begin(), def->choices.end(), yyjson_get_str(r)) != def->choices.end()) { stored = Q(yyjson_get_str(r)); ok = true; }
      else if (error) *error = key + " must be one of: " + [&] { std::string l; for (const std::string& c : def->choices) l += (l.empty() ? "" : ", ") + c; return l; }();
      break;
    case 's':
      if (yyjson_is_str(r)) { stored = Q(yyjson_get_str(r)); ok = true; }
      else if (error) *error = key + " needs text";
      break;
    case 'j':
      if (yyjson_is_obj(r)) { stored = Write(r); ok = true; }
      else if (error) *error = key + " needs an object";
      break;
  }
  if (d) yyjson_doc_free(d);
  if (!ok) return false;
  if (values_[key] != stored) {
    values_[key] = stored;
    dirty_ = true;
  }
  return true;
}

double GameSettings::Num(const std::string& key) const {
  const std::string j = GetJson(key);
  return j.empty() ? 0 : std::atof(j.c_str());
}
bool GameSettings::Bool(const std::string& key) const { return GetJson(key) == "true"; }
std::string GameSettings::Str(const std::string& key) const {
  const std::string j = GetJson(key);
  yyjson_doc* d = yyjson_read(j.data(), j.size(), 0);
  std::string s = d && yyjson_is_str(yyjson_doc_get_root(d)) ? yyjson_get_str(yyjson_doc_get_root(d)) : "";
  if (d) yyjson_doc_free(d);
  return s;
}

bool GameSettings::Supported(const std::string& key) const {
  if (!FindDef(key)) return false;
  if (key.rfind("graphics.ray", 0) != 0) return true;
  return rayTracing && rayTracing();
}

bool GameSettings::Load() {
  Reset();
  std::string text;
  const std::string path = Folder() + "/settings.json";
  if (!ReadTextU8(path, text) || text.empty()) return false;
  yyjson_doc* d = yyjson_read(text.data(), text.size(), 0);
  yyjson_val* root = d ? yyjson_doc_get_root(d) : nullptr;
  yyjson_val* vals = yyjson_is_obj(root) ? yyjson_obj_get(root, "values") : nullptr;
  if (!yyjson_is_obj(vals)) {
    LogWarn("settings: {} is damaged, using the defaults", path);
    if (d) yyjson_doc_free(d);
    return false;
  }
  size_t i, n;
  yyjson_val *k, *v;
  yyjson_obj_foreach(vals, i, n, k, v) SetJson(yyjson_get_str(k), Write(v)); // unknown keys and bad values are skipped
  yyjson_doc_free(d);
  dirty_ = false;
  return true;
}

bool GameSettings::Save(std::string* error) {
  const std::string folder = Folder();
  std::error_code ec;
  std::filesystem::create_directories(PathU8(folder), ec);
  std::string out = "{\"format\":\"bidulgi-settings\",\"version\":1,\"values\":{";
  bool first = true;
  for (const Def& d : Defs()) {
    out += std::format("{}{}:{}", first ? "" : ",", Q(d.key), values_.at(d.key));
    first = false;
  }
  out += "}}\n";
  const std::string path = folder + "/settings.json", tmp = path + ".tmp";
  std::FILE* f = OpenU8(tmp, "wb");
  if (!f || std::fwrite(out.data(), 1, out.size(), f) != out.size()) {
    if (f) std::fclose(f);
    if (error) *error = "cannot write " + path;
    return false;
  }
  std::fclose(f);
  std::filesystem::rename(PathU8(tmp), PathU8(path), ec);
  if (ec) {
    if (error) *error = "cannot replace " + path + ": " + ec.message();
    return false;
  }
  dirty_ = false;
  return true;
}

// ---------------- applying ----------------
void GameSettings::ApplyBindings() { InputSystem::Instance().SetBindingOverrides(ParseBindings(GetJson("controls.bindings"))); }

void GameSettings::Apply() {
  AudioSystem& a = AudioSystem::Instance();
  a.SetGroupVolume("Master", (float)Num("audio.master"));
  a.SetGroupVolume("Music", (float)Num("audio.music"));
  a.SetGroupVolume("Effects", (float)Num("audio.effects"));
  a.SetGroupVolume("Voice", (float)Num("audio.voice"));
  ApplyBindings();
  if (hooks) hooks(*this); // window, vsync, frame limit, quality: the player program
}

std::vector<std::string> GameSettings::Bindings(const std::string& action) const { return InputSystem::Instance().KeysOf(action); }

bool GameSettings::SetBindings(const std::string& action, const std::vector<std::string>& keys, std::string* error) {
  const auto& defs = InputSystem::Instance().Actions();
  const auto def = std::find_if(defs.begin(), defs.end(), [&](const InputActionDef& a) { return a.name == action; });
  if (def == defs.end() || def->type != ActionType::Button) {
    if (error) *error = "\"" + action + "\" is not a button action";
    return false;
  }
  if (keys.empty()) {
    if (error) *error = "an action needs at least one key";
    return false;
  }
  auto m = ParseBindings(GetJson("controls.bindings"));
  m[action] = keys;
  values_["controls.bindings"] = BindingsJson(m);
  dirty_ = true;
  ApplyBindings();
  return true;
}

void GameSettings::ResetBindings(const std::string& action) {
  auto m = ParseBindings(GetJson("controls.bindings"));
  if (m.erase(action) == 0) return;
  values_["controls.bindings"] = BindingsJson(m);
  dirty_ = true;
  ApplyBindings();
}

std::vector<std::string> GameSettings::Conflicts(const std::string& action, const std::string& key) const {
  return InputSystem::Instance().ActionsUsingKey(key, action);
}

namespace {
std::string screenSize;
}
void GameSettings::SetScreenSize(int width, int height) { screenSize = width > 0 && height > 0 ? std::format("{}x{}", width, height) : std::string(); }
std::vector<std::string> GameSettings::Resolutions() {
  std::vector<std::string> list = {"1280x720", "1600x900", "1920x1080", "2560x1440", "3840x2160"};
  if (!screenSize.empty()) { // a menu with no setting yet shows its first entry: what is on screen now
    std::erase(list, screenSize);
    list.insert(list.begin(), screenSize);
  }
  return list;
}

} // namespace bdg

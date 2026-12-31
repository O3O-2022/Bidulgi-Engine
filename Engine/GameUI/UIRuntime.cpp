#include "GameUI/UIRuntime.h"
#include "Core/Log.h"
#include "Core/Reflection.h"
#include "GameUI/GameUIComponents.h"
#include "GameUI/UIStyle.h"
#include "Scripting/GameSettings.h"
#include "Scene/Prefab.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <yyjson.h>

namespace bdg {

namespace {
std::map<std::string, std::string>& Opened() { // screen name (lower case, no extension) -> root object id
  static std::map<std::string, std::string> m;
  return m;
}
struct Leaving { std::string object; float left; }; // closed screens playing their way out
std::vector<Leaving>& Closing() {
  static std::vector<Leaving> v;
  return v;
}
bool Delete(CommandBus& bus, const std::string& id) {
  Command c;
  c.name = "del";
  c.target = id;
  c.source = "script";
  return bus.Execute(c, nullptr);
}
std::string Key(std::string name) {
  for (char& c : name) c = (char)std::tolower((unsigned char)c);
  if (name.size() > 3 && name.compare(name.size() - 3, 3, ".ui") == 0) name.resize(name.size() - 3);
  return name;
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
// JSON -> text for a Text element: strings bare, whole numbers without a decimal point, others with at most 2 decimals
std::string Display(const std::string& json) {
  yyjson_doc* d = yyjson_read(json.data(), json.size(), 0);
  if (!d) return json;
  yyjson_val* r = yyjson_doc_get_root(d);
  std::string out;
  if (yyjson_is_str(r)) out = yyjson_get_str(r);
  else if (yyjson_is_bool(r)) out = yyjson_get_bool(r) ? "true" : "false";
  else if (yyjson_is_num(r)) {
    const double v = yyjson_get_num(r);
    out = v == std::floor(v) && std::fabs(v) < 1e15 ? std::format("{}", (long long)v) : std::format("{:.2f}", v);
  } else out = json;
  yyjson_doc_free(d);
  return out;
}
bool Number(const std::string& json, double& v) {
  yyjson_doc* d = yyjson_read(json.data(), json.size(), 0);
  if (!d) return false;
  yyjson_val* r = yyjson_doc_get_root(d);
  const bool ok = yyjson_is_num(r) || yyjson_is_bool(r);
  if (ok) v = yyjson_is_bool(r) ? (yyjson_get_bool(r) ? 1 : 0) : yyjson_get_num(r);
  yyjson_doc_free(d);
  return ok;
}
template <class F> void ForEachObject(Scene& scene, F&& f) {
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
    f(*o);
  }
}
} // namespace

// ---------------- screens ----------------
std::string UIRuntime::Open(Scene& scene, CommandBus& bus, const std::string& name, std::string* error) {
  const std::string key = Key(name);
  auto it = Opened().find(key);
  if (it != Opened().end() && scene.Find(it->second)) return it->second;
  Command c;
  const std::string id = scene.NewId(); // the command takes a copy: the id is given, not read back
  c.name = "addprefab";
  c.args = std::format(R"({{"prefab":{},"id":{}}})", Q(name), Q(id));
  c.source = "script";
  if (!bus.Execute(c, error)) return {};
  Opened()[key] = id;
  return id;
}

bool UIRuntime::Close(Scene& scene, CommandBus& bus, const std::string& name) {
  const std::string key = Key(name);
  auto it = Opened().find(key);
  if (it == Opened().end()) return false;
  const std::string id = it->second;
  Opened().erase(it);
  if (!scene.Find(id)) return false;
  // elements that have a way out (UIMotion.disappear) play it; the screen goes when the longest one is done
  float longest = 0;
  static UIStyles styles; // the way out may come from a style (the element's or one above it)
  std::vector<std::pair<std::string, std::string>> stack{{id, {}}};
  while (!stack.empty()) {
    const std::string object = stack.back().first;
    std::string style = stack.back().second;
    stack.pop_back();
    SceneObject* o = scene.Find(object);
    if (!o) continue;
    Component* lc = o->Find("UILook");
    UILook look = lc ? *static_cast<const UILook*>(lc->data) : UILook{};
    const std::string styleClass = look.styleClass;
    if (!look.style.empty()) style = look.style;
    for (const std::string& child : o->children) stack.push_back({child, style});
    Component* e = o->Find("UIElement");
    if (!e) continue;
    UIElement& element = *static_cast<UIElement*>(e->data);
    Component* m = o->Find("UIMotion");
    UIMotion motion = m ? *static_cast<const UIMotion*>(m->data) : UIMotion{};
    if (!style.empty()) {
      UIElement copy = element;
      styles.Apply(style, styleClass, UIStyles::AssetsDir(), copy, look, motion);
    }
    if (motion.disappear == UIAnim::None || motion.duration <= 0 || !element.visible) continue;
    element.visible = false;
    longest = std::max(longest, motion.duration);
  }
  if (longest > 0) {
    Closing().push_back({id, longest});
    return true;
  }
  return Delete(bus, id);
}

bool UIRuntime::IsOpen(const Scene& scene, const std::string& name) {
  auto it = Opened().find(Key(name));
  return it != Opened().end() && scene.Find(it->second) != nullptr;
}

bool UIRuntime::AnyOpen(const Scene& scene) {
  for (const auto& [name, id] : Opened())
    if (scene.Find(id)) return true;
  return false;
}

void UIRuntime::Begin(Scene& scene, CommandBus& bus) {
  End();
  std::vector<std::string> screens;
  ForEachObject(scene, [&](SceneObject& o) {
    if (Component* c = o.Find("UIScreen")) {
      const UIScreen& s = *static_cast<const UIScreen*>(c->data);
      if (s.openOnStart && !s.screen.empty()) screens.push_back(s.screen);
    }
  });
  for (const std::string& s : screens) {
    std::string err;
    if (Open(scene, bus, s, &err).empty()) LogWarn("ui: screen \"{}\": {}", s, err);
  }
}

void UIRuntime::End() {
  Opened().clear();
  Closing().clear();
  states_.clear();
  byName_.clear();
  knownObjects_ = 0;
  fired_ = 0;
}

// ---------------- bindings and events ----------------
std::string UIRuntime::FindByName(Scene& scene, const std::string& name) {
  auto it = byName_.find(name);
  if (it != byName_.end() && scene.Find(it->second)) return it->second;
  byName_.clear();
  ForEachObject(scene, [&](SceneObject& o) { byName_.emplace(o.name, o.id); });
  it = byName_.find(name);
  return it == byName_.end() ? std::string() : it->second;
}

bool UIRuntime::ReadBinding(Scene& scene, const std::string& path, std::string& json) {
  const size_t a = path.find('.'), b = a == std::string::npos ? a : path.find('.', a + 1);
  if (b == std::string::npos) return false;
  const std::string object = path.substr(0, a), comp = path.substr(a + 1, b - a - 1), field = path.substr(b + 1);
  SceneObject* o = scene.Find(object);
  if (!o) {
    ForEachObject(scene, [&](SceneObject& s) { if (!o && s.name == object) o = &s; });
  }
  Component* c = o ? o->Find(comp) : nullptr;
  return c && Registry::Get(c->data, *c->type, field, json);
}

void UIRuntime::Dispatch(Scene& scene, CommandBus& bus, const std::string& target, const std::string& valueJson) {
  if (target.empty()) return;
  ++fired_;
  const size_t colon = target.find(':');
  if (colon != std::string::npos) { // "Object:Method": an event to the object's behaviours
    const std::string id = FindByName(scene, target.substr(0, colon));
    if (id.empty()) { LogWarn("ui: no object \"{}\" for {}", target.substr(0, colon), target); return; }
    if (sendEvent) sendEvent(id, target.substr(colon + 1), valueJson.empty() ? "{}" : std::format(R"({{"value":{}}})", valueJson));
    return;
  }
  const size_t a = target.find('.'), b = a == std::string::npos ? a : target.find('.', a + 1);
  if (b == std::string::npos) { LogWarn("ui: \"{}\" is not Object.Component.Function or Object:Method", target); return; }
  const std::string id = FindByName(scene, target.substr(0, a));
  if (id.empty()) { LogWarn("ui: no object \"{}\" for {}", target.substr(0, a), target); return; }
  Command c;
  c.name = "call";
  c.target = id;
  c.args = std::format(R"({{"type":{},"function":{},"args":[{}]}})", Q(target.substr(a + 1, b - a - 1)), Q(target.substr(b + 1)), valueJson);
  c.source = "script";
  std::string err;
  if (!bus.Execute(c, &err)) LogWarn("ui: {}: {}", target, err);
}

void UIRuntime::ShowSubtitle(Scene& scene, const std::string& text, float seconds) {
  ForEachObject(scene, [&](SceneObject& o) {
    if (Component* c = o.Find("SubtitleText")) static_cast<SubtitleText*>(c->data)->Show(text, seconds);
  });
}
void UIRuntime::HideSubtitle(Scene& scene) {
  ForEachObject(scene, [&](SceneObject& o) {
    if (Component* c = o.Find("SubtitleText")) static_cast<SubtitleText*>(c->data)->Hide();
  });
}

void UIRuntime::Frame(Scene& scene, CommandBus& bus, double dt) {
  for (size_t k = 0; k < Closing().size();) {
    Leaving& l = Closing()[k];
    l.left -= (float)dt;
    if (l.left > 0 && scene.Find(l.object)) {
      ++k;
      continue;
    }
    if (scene.Find(l.object)) Delete(bus, l.object);
    Closing().erase(Closing().begin() + (std::ptrdiff_t)k);
  }
  { // Escape / pad B on a menu (UICanvas.closeOnBack): a screen closes, a canvas of the scene hides
    std::vector<std::string> back;
    ForEachObject(scene, [&](SceneObject& o) {
      if (Component* c = o.Find("UICanvas"); c && static_cast<UICanvas*>(c->data)->backRequested) back.push_back(o.id);
    });
    for (const std::string& id : back) {
      auto* canvas = static_cast<UICanvas*>(scene.Find(id)->Find("UICanvas")->data);
      canvas->backRequested = false;
      std::string screen;
      for (const auto& [name, root] : Opened())
        if (root == id) screen = name;
      if (!screen.empty()) Close(scene, bus, screen);
      else canvas->visible = false;
    }
  }
  struct Ev { std::string target, value; };
  const double subSize = GameSettings::Instance().Num("access.subtitleSize");
  std::vector<Ev> events;
  ForEachObject(scene, [&](SceneObject& o) {
    Component* c = o.Find("UIElement");
    if (!c) return;
    UIElement& e = *static_cast<UIElement*>(c->data);
    if (Component* sc = o.Find("SubtitleText")) { // a line for its time, at the player's subtitle size
      SubtitleText& sub = *static_cast<SubtitleText*>(sc->data);
      if (sub.remaining > 0) {
        sub.remaining -= (float)dt;
        if (sub.remaining <= 0) sub.line.clear();
      }
      if (e.text != sub.line) e.text = sub.line;
      const float size = sub.baseSize * (float)(subSize > 0 ? subSize : 1.0);
      if (e.fontSize != size) e.fontSize = size;
      const bool shown = !sub.line.empty() || !sub.hideWhenEmpty;
      if (e.visible != shown) e.visible = shown;
    }
    State& st = states_[o.id];
    if (!e.bind.empty()) { // value -> element
      std::string json;
      if (ReadBinding(scene, e.bind, json)) {
        switch (e.kind) {
          case UIKind::Text:
          case UIKind::Button: {
            std::string t = Display(json);
            if (!e.bindFormat.empty()) {
              std::string f = e.bindFormat;
              if (const size_t at = f.find("{}"); at != std::string::npos) f.replace(at, 2, t);
              t = f;
            }
            if (e.text != t) e.text = t;
            break;
          }
          case UIKind::InputField: {
            const std::string t = Display(json);
            if (e.text != t && !e.focused) e.text = t;
            break;
          }
          default: { // bar, slider, toggle, dropdown: a number
            double v = 0, mx = 1;
            if (Number(json, v)) {
              std::string mj;
              if (!e.bindMax.empty() && ReadBinding(scene, e.bindMax, mj)) Number(mj, mx);
              const bool index = e.kind == UIKind::Toggle || e.kind == UIKind::Dropdown || e.kind == UIKind::Switcher || e.kind == UIKind::Tabs || e.kind == UIKind::Expander || e.kind == UIKind::RadioGroup || e.kind == UIKind::Selector ||
                                 e.kind == UIKind::SpinBox || e.kind == UIKind::RangeSlider || e.kind == UIKind::ListView ||
                                 e.kind == UIKind::TileView || e.kind == UIKind::TreeView || e.kind == UIKind::Menu; // numbers as they are
              const float nv = index ? (float)v : (float)std::clamp(mx > 0 ? v / mx : 0.0, 0.0, 1.0);
              if (e.value != nv) e.value = nv;
            }
          }
        }
      }
    }
    if (!st.seen) { // first sight: what is there now is not an event
      st = {e.clicks, e.value, e.text, true};
      return;
    }
    if (e.clicks != st.clicks && !e.onClick.empty()) events.push_back({e.onClick, ""});
    const bool changed = e.bind.empty() && ((e.kind != UIKind::InputField && e.value != st.value) || (e.kind == UIKind::InputField && e.text != st.text));
    if (changed && !e.onChanged.empty())
      events.push_back({e.onChanged, e.kind == UIKind::InputField ? Q(e.text) : e.kind == UIKind::Toggle ? (e.value >= 0.5f ? "true" : "false") : std::format("{}", e.value)});
    st = {e.clicks, e.value, e.text, true};
  });
  for (const Ev& v : events) Dispatch(scene, bus, v.target, v.value);
}

} // namespace bdg

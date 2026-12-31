#include "GameUI/UIStyle.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <yyjson.h>

namespace bdg {
namespace {
// The built-in styles: written like a project's own .uistyle, so a copy of one is a start for another.
const char* kClean = R"JSON({
  "*":           { "UILook": { "textShadowColor": [0,0,0,0.35], "textShadowOffset": [0,2] } },
  "Panel":       { "UIElement": { "color": [0.09,0.1,0.13,0.9], "cornerRadius": 16 },
                   "UILook": { "shadowColor": [0,0,0,0.35], "shadowOffset": [0,8], "shadowBlur": 24, "outlineWidth": 1, "outlineColor": [1,1,1,0.1] } },
  "Button":      { "UIElement": { "color": [0.2,0.44,0.94,1], "cornerRadius": 12 },
                   "UILook": { "shadowColor": [0,0,0,0.3], "shadowOffset": [0,4], "shadowBlur": 12 },
                   "UIMotion": { "hoverScale": 1.03, "pressedScale": 0.97 } },
  "ProgressBar": { "UIElement": { "color": [0,0,0,0.55], "fillColor": [0.3,0.68,1,1], "cornerRadius": 9 },
                   "UIMotion": { "valueTime": 0.2 } },
  "Slider":      { "UIElement": { "fillColor": [0.25,0.55,1,1] } },
  "Toggle":      { "UIElement": { "fillColor": [0.25,0.55,1,1] } },
  "InputField":  { "UIElement": { "cornerRadius": 10 } },
  "Dropdown":    { "UIElement": { "color": [0.16,0.18,0.24,1], "cornerRadius": 10 } },
  "Tabs":        { "UIElement": { "fillColor": [0.3,0.62,1,1], "cornerRadius": 12 } },
  "Expander":    { "UIElement": { "color": [0.13,0.15,0.2,0.95], "cornerRadius": 10 } },
  "Spinner":     { "UIElement": { "fillColor": [0.3,0.68,1,1] } },
  "Throbber":    { "UIElement": { "fillColor": [0.3,0.68,1,1] } },
  "Split":       { "UIElement": { "fillColor": [0.3,0.68,1,1] } },
  "RangeSlider": { "UIElement": { "fillColor": [0.3,0.62,1,1] } },
  "RadioGroup":  { "UIElement": { "fillColor": [0.3,0.62,1,1] } },
  "SpinBox":     { "UIElement": { "cornerRadius": 12 }, "UILook": { "outlineWidth": 1, "outlineColor": [1,1,1,0.12] } },
  "Selector":    { "UIElement": { "color": [0.16,0.18,0.25,1], "cornerRadius": 12 }, "UILook": { "outlineWidth": 1, "outlineColor": [1,1,1,0.12] } },
  "KeyBind":     { "UIElement": { "color": [0.16,0.18,0.25,1], "cornerRadius": 12, "fillColor": [0.3,0.62,1,1] }, "UILook": { "outlineWidth": 1, "outlineColor": [1,1,1,0.12] } },
  "Joystick":    { "UILook": { "knobColor": [0.3,0.68,1,0.9] } },
  "ListView": { "UIElement": { "fillColor": [0.3,0.62,1,1], "color": [0.08,0.09,0.13,0.92], "cornerRadius": 12 }, "UILook": { "outlineWidth": 1, "outlineColor": [1,1,1,0.12] } },
  "TileView": { "UIElement": { "fillColor": [0.3,0.62,1,1], "color": [0.08,0.09,0.13,0.92], "cornerRadius": 12 }, "UILook": { "outlineWidth": 1, "outlineColor": [1,1,1,0.12] } },
  "TreeView": { "UIElement": { "fillColor": [0.3,0.62,1,1], "color": [0.08,0.09,0.13,0.92], "cornerRadius": 12 }, "UILook": { "outlineWidth": 1, "outlineColor": [1,1,1,0.12] } },
  "Menu": { "UIElement": { "fillColor": [0.3,0.62,1,1], "color": [0.08,0.09,0.13,0.92], "cornerRadius": 12 }, "UILook": { "outlineWidth": 1, "outlineColor": [1,1,1,0.12] } },
  "Dialog": { "UIElement": { "fillColor": [0.3,0.62,1,1], "cornerRadius": 12 }, "UILook": { "outlineWidth": 1, "outlineColor": [1,1,1,0.12] } },
  "tooltip": { "UIElement": { "color": [0.16,0.18,0.25,0.98], "cornerRadius": 9 }, "UILook": { "outlineWidth": 1, "outlineColor": [1,1,1,0.18] } },
  "title":       { "UIElement": { "fontSize": 64 } },
  "danger":      { "UIElement": { "color": [0.85,0.22,0.25,1], "fillColor": [0.95,0.3,0.3,1] } }
})JSON";
const char* kAction = R"JSON({
  "*":           { "UILook": { "textOutlineColor": [0.14,0.05,0.04,1], "textShadowColor": [0,0,0,0.75], "textShadowOffset": [0,2] } },
  "Panel":       { "UIElement": { "color": [0.08,0.06,0.1,0.88], "cornerRadius": 6 },
                   "UILook": { "gradient": true, "gradientColor": [0.02,0.02,0.04,0.92], "outlineWidth": 3, "outlineColor": [1,0.72,0.25,0.95],
                               "shadowColor": [0,0,0,0.55], "shadowOffset": [0,10], "shadowBlur": 18, "corners": [26,4,26,4] } },
  "Button":      { "UIElement": { "color": [1,0.62,0.14,1], "cornerRadius": 6 },
                   "UILook": { "gradient": true, "gradientColor": [0.82,0.17,0.14,1], "outlineWidth": 3, "outlineColor": [1,0.92,0.68,1],
                               "shadowColor": [0,0,0,0.55], "shadowOffset": [0,8], "shadowBlur": 10, "corners": [22,4,22,4] },
                   "UIMotion": { "hoverScale": 1.08, "selectedScale": 1.08, "pressedScale": 0.94, "stateTime": 0.08 } },
  "ProgressBar": { "UIElement": { "color": [0.07,0.05,0.08,0.92], "fillColor": [0.93,0.16,0.2,1], "cornerRadius": 4 },
                   "UILook": { "outlineWidth": 3, "outlineColor": [1,0.95,0.85,0.95], "shadowColor": [0,0,0,0.55], "shadowOffset": [0,6],
                               "fillGradient": true, "fillGradientColor": [1,0.66,0.12,1], "fillPadding": 5 },
                   "UIMotion": { "ghost": true, "ghostDelay": 0.45, "ghostTime": 0.3, "valueTime": 0.1 } },
  "Slider":      { "UIElement": { "fillColor": [1,0.55,0.12,1] },
                   "UILook": { "knobColor": [1,0.66,0.16,1], "knobCorner": 7, "knobOutlineWidth": 3, "knobOutlineColor": [1,0.93,0.72,1] } },
  "Toggle":      { "UIElement": { "fillColor": [1,0.55,0.12,1] },
                   "UILook": { "knobCorner": 3, "knobOutlineWidth": 3, "knobOutlineColor": [1,0.72,0.25,1] } },
  "Dropdown":    { "UIElement": { "color": [0.2,0.1,0.12,0.95], "cornerRadius": 4 }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "Tabs":        { "UIElement": { "fillColor": [1,0.66,0.16,1], "cornerRadius": 4 } },
  "Expander":    { "UIElement": { "color": [0.14,0.08,0.1,0.95], "cornerRadius": 4 }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "ScrollBar":   { "UILook": { "knobColor": [1,0.66,0.16,1], "knobCorner": 3, "knobOutlineWidth": 2, "knobOutlineColor": [1,0.93,0.72,1] } },
  "Spinner":     { "UIElement": { "fillColor": [1,0.6,0.14,1] } },
  "Throbber":    { "UIElement": { "fillColor": [1,0.6,0.14,1] } },
  "Split":       { "UIElement": { "fillColor": [1,0.66,0.16,1] } },
  "RangeSlider": { "UIElement": { "fillColor": [1,0.6,0.14,1] }, "UILook": { "knobColor": [1,0.66,0.16,1], "knobCorner": 6, "knobOutlineWidth": 3, "knobOutlineColor": [1,0.93,0.72,1] } },
  "RadioGroup": { "UIElement": { "fillColor": [1,0.6,0.14,1] }, "UILook": { "knobOutlineWidth": 3, "knobOutlineColor": [1,0.8,0.4,1] } },
  "SpinBox":     { "UIElement": { "cornerRadius": 4 }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "Selector":    { "UIElement": { "color": [0.2,0.1,0.12,0.95], "cornerRadius": 4 }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "KeyBind":     { "UIElement": { "color": [0.2,0.1,0.12,0.95], "cornerRadius": 4, "fillColor": [1,0.6,0.14,1] }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "Joystick": { "UILook": { "knobColor": [1,0.66,0.16,1], "knobOutlineWidth": 3, "knobOutlineColor": [1,0.72,0.25,0.95] } },
  "TextArea": { "UIElement": { "cornerRadius": 4, "fillColor": [1,0.72,0.25,1] }, "UILook": { "outlineWidth": 3, "outlineColor": [1,0.72,0.25,0.95] } },
  "InputField": { "UIElement": { "cornerRadius": 4, "fillColor": [1,0.72,0.25,1] }, "UILook": { "outlineWidth": 3, "outlineColor": [1,0.72,0.25,0.95] } },
  "ListView": { "UIElement": { "fillColor": [1,0.6,0.14,1], "color": [0.12,0.07,0.09,0.95], "cornerRadius": 4 }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "TileView": { "UIElement": { "fillColor": [1,0.6,0.14,1], "color": [0.12,0.07,0.09,0.95], "cornerRadius": 4 }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "TreeView": { "UIElement": { "fillColor": [1,0.6,0.14,1], "color": [0.12,0.07,0.09,0.95], "cornerRadius": 4 }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "Menu": { "UIElement": { "fillColor": [1,0.6,0.14,1], "color": [0.12,0.07,0.09,0.95], "cornerRadius": 4 }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "Dialog": { "UIElement": { "fillColor": [1,0.6,0.14,1], "cornerRadius": 4 }, "UILook": { "outlineWidth": 2, "outlineColor": [1,0.72,0.25,0.9] } },
  "Hints": { "UILook": { "knobColor": [1,0.72,0.25,1], "knobCorner": 6 } },
  "tooltip": { "UIElement": { "color": [0.16,0.07,0.08,0.98], "cornerRadius": 4 }, "UILook": { "gradient": false, "corners": [10,2,10,2], "outlineWidth": 3, "outlineColor": [1,0.72,0.25,1] } },
  "title":       { "UIElement": { "fontSize": 84 },
                   "UILook": { "textGradient": true, "textGradientColor": [1,0.5,0.08,1], "textWeight": 2.2, "textOutlineWidth": 5, "textShadowOffset": [0,8], "textShadowBlur": 6 } },
  "combo":       { "UIElement": { "fontSize": 110 },
                   "UILook": { "textGradient": true, "textGradientColor": [1,0.3,0.05,1], "textWeight": 3, "textOutlineWidth": 6, "textShadowOffset": [0,8], "textShadowBlur": 8 },
                   "UIMotion": { "appear": "Pop", "duration": 0.18 } },
  "danger":      { "UIElement": { "color": [0.85,0.12,0.16,1] }, "UILook": { "gradientColor": [0.42,0.02,0.1,1] } }
})JSON";
const char* kPixel = R"JSON({
  "*":           { "UILook": { "textShadowColor": [0.05,0.05,0.1,1], "textShadowOffset": [2,2] } },
  "Panel":       { "UIElement": { "color": [0.13,0.14,0.24,1], "cornerRadius": 0 },
                   "UILook": { "outlineWidth": 5, "outlineColor": [0.95,0.95,0.9,1], "shadowColor": [0,0,0,0.55], "shadowOffset": [10,10], "shadowBlur": 0 } },
  "Button":      { "UIElement": { "color": [0.24,0.55,0.34,1], "cornerRadius": 0 },
                   "UILook": { "outlineWidth": 5, "outlineColor": [0.95,0.95,0.9,1], "shadowColor": [0,0,0,0.55], "shadowOffset": [8,8], "shadowBlur": 0 },
                   "UIMotion": { "pressedScale": 0.96, "stateTime": 0 } },
  "ProgressBar": { "UIElement": { "color": [0.1,0.1,0.16,1], "fillColor": [0.9,0.3,0.28,1], "cornerRadius": 0 },
                   "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1], "fillPadding": 7 } },
  "Slider":      { "UIElement": { "fillColor": [0.95,0.75,0.25,1] },
                   "UILook": { "knobColor": [0.95,0.75,0.25,1], "knobCorner": 0, "knobOutlineWidth": 4, "knobOutlineColor": [0.95,0.95,0.9,1] } },
  "Toggle":      { "UIElement": { "fillColor": [0.24,0.55,0.34,1] },
                   "UILook": { "knobCorner": 0, "knobOutlineWidth": 4, "knobOutlineColor": [0.95,0.95,0.9,1] } },
  "InputField": { "UIElement": { "cornerRadius": 0, "fillColor": [0.95,0.75,0.25,1] }, "UILook": { "outlineWidth": 5, "outlineColor": [0.95,0.95,0.9,1] } },
  "TextArea": { "UIElement": { "cornerRadius": 0, "fillColor": [0.95,0.75,0.25,1] }, "UILook": { "outlineWidth": 5, "outlineColor": [0.95,0.95,0.9,1] } },
  "Dropdown":    { "UIElement": { "color": [0.2,0.22,0.36,1], "cornerRadius": 0 }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "Tabs":        { "UIElement": { "fillColor": [0.95,0.75,0.25,1], "cornerRadius": 0 } },
  "Expander":    { "UIElement": { "color": [0.18,0.2,0.32,1], "cornerRadius": 0 }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "ScrollBar":   { "UIElement": { "color": [0.1,0.1,0.16,1] }, "UILook": { "knobColor": [0.95,0.75,0.25,1], "knobCorner": 0, "knobOutlineWidth": 3, "knobOutlineColor": [0.95,0.95,0.9,1] } },
  "Spinner":     { "UIElement": { "fillColor": [0.95,0.75,0.25,1] } },
  "Throbber":    { "UIElement": { "fillColor": [0.95,0.75,0.25,1] }, "UILook": { "knobCorner": 0 } },
  "Split":       { "UIElement": { "fillColor": [0.95,0.75,0.25,1] } },
  "RangeSlider": { "UIElement": { "fillColor": [0.95,0.75,0.25,1] }, "UILook": { "knobColor": [0.95,0.75,0.25,1], "knobCorner": 0, "knobOutlineWidth": 4, "knobOutlineColor": [0.95,0.95,0.9,1] } },
  "RadioGroup": { "UIElement": { "fillColor": [0.95,0.75,0.25,1] }, "UILook": { "knobDiamond": true, "knobOutlineWidth": 4, "knobOutlineColor": [0.95,0.95,0.9,1] } },
  "SpinBox":     { "UIElement": { "cornerRadius": 0 }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "Selector":    { "UIElement": { "color": [0.2,0.22,0.36,1], "cornerRadius": 0 }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "KeyBind":     { "UIElement": { "color": [0.2,0.22,0.36,1], "cornerRadius": 0, "fillColor": [0.95,0.75,0.25,1] }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "Joystick":    { "UILook": { "knobColor": [0.95,0.75,0.25,1], "knobCorner": 0, "knobOutlineWidth": 4, "knobOutlineColor": [0.95,0.95,0.9,1] } },
  "ListView": { "UIElement": { "fillColor": [0.95,0.75,0.25,1], "color": [0.16,0.18,0.3,1], "cornerRadius": 0 }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "TileView": { "UIElement": { "fillColor": [0.95,0.75,0.25,1], "color": [0.16,0.18,0.3,1], "cornerRadius": 0 }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "TreeView": { "UIElement": { "fillColor": [0.95,0.75,0.25,1], "color": [0.16,0.18,0.3,1], "cornerRadius": 0 }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "Menu": { "UIElement": { "fillColor": [0.95,0.75,0.25,1], "color": [0.16,0.18,0.3,1], "cornerRadius": 0 }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "Dialog": { "UIElement": { "fillColor": [0.95,0.75,0.25,1], "cornerRadius": 0 }, "UILook": { "outlineWidth": 4, "outlineColor": [0.95,0.95,0.9,1] } },
  "Hints": { "UILook": { "knobColor": [0.95,0.95,0.9,1], "knobCorner": 0 } },
  "tooltip": { "UIElement": { "color": [0.95,0.95,0.9,1], "cornerRadius": 0, "textColor": [0.08,0.09,0.16,1] }, "UILook": { "textShadowColor": [0,0,0,0], "outlineWidth": 4, "outlineColor": [0.08,0.09,0.16,1], "shadowOffset": [6,6] } },
  "title":       { "UIElement": { "fontSize": 72 }, "UILook": { "textShadowOffset": [5,5] } },
  "danger":      { "UIElement": { "color": [0.75,0.22,0.22,1] } }
})JSON";

// Fields a style does not give: what the element is, says, holds and does.
bool Own(const std::string& field) {
  static const char* const kOwn[] = {"kind", "text", "value", "options", "scroll", "visible", "interactable", "bind", "bindMax",
                                     "bindFormat", "onClick", "onChanged", "clicks", "style", "styleClass"};
  for (const char* f : kOwn)
    if (field == f) return true;
  return false;
}

// Equal / copy by the field's type (styles only give plain values and strings).
bool Same(const void* a, const void* b, const ValueType& v) {
  if (v.type == FieldType::String) return *static_cast<const std::string*>(a) == *static_cast<const std::string*>(b);
  return std::memcmp(a, b, v.size) == 0;
}
void Copy(void* to, const void* from, const ValueType& v) {
  if (v.type == FieldType::String) *static_cast<std::string*>(to) = *static_cast<const std::string*>(from);
  else std::memcpy(to, from, v.size);
}
const TypeInfo& TypeOf(int which) { return which == 0 ? UIElement::StaticType() : which == 1 ? UILook::StaticType() : UIMotion::StaticType(); }
double Now() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
} // namespace

struct UIStyles::Sheet {
  struct Value { int which; const FieldInfo* field; std::shared_ptr<void> from; }; // `from`: an instance holding the value
  std::map<std::string, std::vector<Value>> sections;
  std::map<std::string, std::vector<Value>> merged; // "kind/class" -> what applies to such an element
  std::string path;                                 // the file read ("" = built in or missing)
  std::filesystem::file_time_type stamp{};
  double checked = 0;

  void Parse(const std::string& name, const char* text, size_t size) {
    sections.clear();
    merged.clear();
    yyjson_read_err err{};
    yyjson_doc* d = yyjson_read_opts(const_cast<char*>(text), size, YYJSON_READ_ALLOW_COMMENTS | YYJSON_READ_ALLOW_TRAILING_COMMAS, nullptr, &err);
    if (!d) {
      LogWarn("ui style {}: {} (byte {})", name, err.msg, err.pos);
      return;
    }
    std::shared_ptr<UIElement> element[1];
    yyjson_obj_iter it = yyjson_obj_iter_with(yyjson_doc_get_root(d));
    while (yyjson_val* key = yyjson_obj_iter_next(&it)) {
      const std::string section = yyjson_get_str(key);
      auto& out = sections[section];
      yyjson_val* body = yyjson_obj_iter_get_val(key);
      for (int which = 0; which < 3; ++which) {
        const TypeInfo& type = TypeOf(which);
        yyjson_val* values = yyjson_obj_get(body, type.name.c_str());
        if (!values) continue;
        std::shared_ptr<void> instance(type.create(), type.destroy);
        yyjson_obj_iter v = yyjson_obj_iter_with(values);
        while (yyjson_val* f = yyjson_obj_iter_next(&v)) {
          const std::string field = yyjson_get_str(f);
          const FieldInfo* info = type.FindField(field);
          if (!info || Own(field)) {
            LogWarn("ui style {}: {} has no style field \"{}\"", name, type.name, field);
            continue;
          }
          char* json = yyjson_val_write(yyjson_obj_iter_get_val(f), 0, nullptr);
          std::string why;
          if (json && Registry::FromJson(static_cast<char*>(instance.get()) + info->offset, info->value, json, &why)) out.push_back({which, info, instance});
          else LogWarn("ui style {}: {}.{}: {}", name, type.name, field, why);
          std::free(json);
        }
      }
    }
    yyjson_doc_free(d);
  }

  const std::vector<Value>& For(const std::string& kind, const std::string& styleClass) {
    const std::string key = kind + "/" + styleClass;
    auto found = merged.find(key);
    if (found != merged.end()) return found->second;
    std::vector<Value> all;
    for (const std::string& s : {std::string("*"), kind, styleClass}) {
      auto it = sections.find(s);
      if (s.empty() || it == sections.end()) continue;
      for (const Value& v : it->second) {
        std::erase_if(all, [&](const Value& o) { return o.which == v.which && o.field == v.field; });
        all.push_back(v);
      }
    }
    return merged.emplace(key, std::move(all)).first->second;
  }
};

namespace {
std::string g_assetsDir;
}
void UIStyles::SetAssetsDir(const std::string& dir) { g_assetsDir = dir; }
const std::string& UIStyles::AssetsDir() { return g_assetsDir; }

UIStyles::UIStyles() = default;
UIStyles::~UIStyles() = default;

const char* UIStyles::BuiltIn(const std::string& name) {
  if (name == "clean") return kClean;
  if (name == "action") return kAction;
  if (name == "pixel") return kPixel;
  return nullptr;
}

UIStyles::Sheet* UIStyles::Find(const std::string& style, const std::string& assetsDir) {
  auto it = sheets_.find(style);
  if (it == sheets_.end()) it = sheets_.emplace(style, std::make_unique<Sheet>()).first;
  Sheet& s = *it->second;
  const double now = Now();
  if (s.checked != 0 && now - s.checked < 0.25) return &s; // the file is looked at a few times a second
  const bool first = s.checked == 0;
  s.checked = now;
  std::error_code ec;
  std::filesystem::path file = PathU8(assetsDir) / PathU8(style);
  if (file.extension() != ".uistyle") file += ".uistyle";
  const auto stamp = std::filesystem::last_write_time(file, ec);
  if (!ec) {
    const std::string path = PathToU8(file);
    if (path != s.path || stamp != s.stamp) {
      std::ifstream in(file, std::ios::binary);
      const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
      s.path = path;
      s.stamp = stamp;
      s.Parse(style, text.data(), text.size());
      ++loads_;
    }
  } else if (first || !s.path.empty()) { // no file (any more): a built-in one
    s.path.clear();
    if (const char* text = BuiltIn(style)) {
      s.Parse(style, text, std::strlen(text));
      ++loads_;
    } else {
      s.sections.clear();
      s.merged.clear();
      LogWarn("ui style {} not found under {}", style, assetsDir);
    }
  }
  return &s;
}

int UIStyles::Apply(const std::string& style, const std::string& styleClass, const std::string& assetsDir, UIElement& e, UILook& look,
                    UIMotion& motion) {
  static const UIElement kElement;
  static const UILook kLook;
  static const UIMotion kMotion;
  Sheet* s = Find(style, assetsDir);
  std::string kind;
  if (const EnumInfo* k = Registry::Instance().FindEnum("UIKind")) kind = k->NameOf((int64_t)e.kind);
  char* to[3] = {reinterpret_cast<char*>(&e), reinterpret_cast<char*>(&look), reinterpret_cast<char*>(&motion)};
  const char* def[3] = {reinterpret_cast<const char*>(&kElement), reinterpret_cast<const char*>(&kLook), reinterpret_cast<const char*>(&kMotion)};
  int took = 0;
  for (const Sheet::Value& v : s->For(kind, styleClass)) {
    const size_t at = v.field->offset;
    if (!Same(to[v.which] + at, def[v.which] + at, v.field->value)) continue; // the element says otherwise
    Copy(to[v.which] + at, static_cast<const char*>(v.from.get()) + at, v.field->value);
    took |= 1 << v.which;
  }
  return took;
}

} // namespace bdg

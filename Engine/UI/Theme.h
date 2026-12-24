#pragma once
#include "RHI/RHI.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bdg {
// Text on a coloured fill (labels on bars and state boxes): WCAG contrast of two opaque colours, a translucent fill
// composited on what is under it, and the text colour that stays >= 4.5:1 on that fill (the preferred one when it does,
// else whichever of light/dark reads better).
inline double RelLuminance(const Color& c) {
  auto ch = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
  return 0.2126 * ch(c.r) + 0.7152 * ch(c.g) + 0.0722 * ch(c.b);
}
inline double ContrastRatio(const Color& a, const Color& b) {
  const double la = RelLuminance(a), lb = RelLuminance(b);
  return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
inline Color Composite(const Color& top, const Color& under) {
  return {top.r * top.a + under.r * (1 - top.a), top.g * top.a + under.g * (1 - top.a), top.b * top.a + under.b * (1 - top.a), 1};
}
inline Color ReadableOn(const Color& fill, const Color& under, const Color& preferred, const Color& light, const Color& dark) {
  const Color solid = Composite(fill, under);
  if (ContrastRatio(preferred, solid) >= 4.5) return preferred;
  return ContrastRatio(light, solid) >= ContrastRatio(dark, solid) ? light : dark;
}

// A fill whose label always reads: `fill` as asked when light or dark text reaches 4.5:1 on it, else the same colour made
// more transparent step by step (toward `under`, whose contrast with the text is the highest) until one does. `text` gets the label colour.
inline Color ReadableFill(Color fill, const Color& under, const Color& preferred, const Color& light, const Color& dark, Color* text) {
  for (int i = 0; i < 20; ++i) {
    const Color solid = Composite(fill, under);
    if (ContrastRatio(preferred, solid) >= 4.5) { *text = preferred; return fill; }
    if (ContrastRatio(light, solid) >= 4.5) { *text = light; return fill; }
    if (ContrastRatio(dark, solid) >= 4.5) { *text = dark; return fill; }
    fill.a -= 0.05f;
    if (fill.a < 0.05f) break;
  }
  *text = ReadableOn(fill, under, preferred, light, dark);
  return fill;
}

// Design tokens read from design-system/project/tokens.json (the single source of truth).
// Colors ("#rrggbb", "rgba(r,g,b,a)"), px numbers (spacing, radius, size) and type style font sizes.
// Reload() is cheap; ReloadIfChanged() polls the file time so token edits show up live.
//
// Project theme (queue 2-5c): a project can override color tokens in ProjectSettings/Theme.json
//   {"theme":"Obsidian Dark","colors":{"accent":"#3b82f6","selection":"#1d3a5f"}}
// Overrides sit on top of tokens.json (C() returns the override when there is one), survive a tokens reload and
// are watched like tokens.json, so editing either file by hand shows up live too.
class Theme {
public:
  bool Load(const std::string& path);
  bool ReloadIfChanged(); // tokens.json or the overrides file changed on disk
  bool DumpJSON(const std::string& path) const; // every value as the engine sees it (design parity test)

  Color C(std::string_view name) const;          // missing token -> magenta (easy to spot)
  float N(std::string_view name, float fallback) const;
  float FontSize(std::string_view style, float fallback) const;
  struct Shadow { float x = 0, y = 0, blur = 0; Color color{0, 0, 0, 0}; };
  Shadow S(std::string_view name) const; // CSS box-shadow token "x y blur color"; missing -> no shadow
  size_t TokenCount() const { return colors_.size() + numbers_.size() + fontSizes_.size() + shadows_.size(); }
  const std::string& Path() const { return path_; }
  // Names asked for that tokens.json does not have ("color:x", "number:x", "font:x"), since the last load: a typo
  // in N() / FontSize() falls back silently, so checks read this (UI review B11).
  const std::set<std::string>& Missing() const { return missing_; }

  // Color tokens in tokens.json order, with their usage notes and tokens.json values.
  const std::vector<std::string>& ColorNames() const { return colorOrder_; }
  std::string Usage(std::string_view name) const;
  Color Base(std::string_view name) const;
  const std::string& ThemeName() const { return themeName_; }

  // Project overrides. SetOverride rejects unknown names; setting the base value removes the override.
  bool SetOverride(std::string_view name, Color c);
  void ClearOverride(std::string_view name);
  void ClearOverrides() { overrides_.clear(); }
  bool Overridden(std::string_view name) const { return overrides_.count(std::string(name)) != 0; }
  size_t OverrideCount() const { return overrides_.size(); }
  // path: the overrides file (remembered, watched by ReloadIfChanged). A missing file = no overrides.
  bool LoadOverrides(const std::string& path, std::string* err = nullptr);
  bool SaveOverrides(const std::string& path); // no overrides -> the file is removed
  const std::string& OverridesPath() const { return overridesPath_; }

  static bool ParseColor(std::string_view s, Color& out); // "#rgb", "#rrggbb", "#rrggbbaa", "rgb(...)", "rgba(...)"
  static std::string FormatColor(Color c);                // "#rrggbb", or "#rrggbbaa" when not opaque
  // HSV with h in degrees [0,360), s and v in [0,1]
  static void ToHSV(Color c, float& h, float& s, float& v);
  static Color FromHSV(float h, float s, float v, float a = 1.f);

private:
  std::string path_, overridesPath_, themeName_;
  long long mtime_ = 0, overridesMtime_ = 0;
  std::vector<std::string> colorOrder_;
  std::unordered_map<std::string, std::string> usage_;
  std::unordered_map<std::string, Color> overrides_;
  std::unordered_map<std::string, Color> colors_;
  std::unordered_map<std::string, float> numbers_, fontSizes_;
  std::unordered_map<std::string, Shadow> shadows_;
  mutable std::set<std::string> missing_;
};
}

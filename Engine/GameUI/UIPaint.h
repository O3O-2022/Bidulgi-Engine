#pragma once
// What the game UI draws with (GameUI, and the widgets in UIWidgets.cpp): the element's look applied to boxes, images
// and text, plus the image and font caches.
#include "GameUI/GameUIComponents.h"
#include "RHI/RHI.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>

namespace bdg {
class Batch2D;
class Font;

namespace uistyle {
inline Color Shade(Color c, float k) { // k > 1 lighter, < 1 darker
  return {std::clamp(c.r * k, 0.f, 1.f), std::clamp(c.g * k, 0.f, 1.f), std::clamp(c.b * k, 0.f, 1.f), c.a};
}
inline Color Fade(Color c, float a) { return {c.r, c.g, c.b, c.a * a}; }
// WCAG contrast of two on-screen (sRGB) colours, and the letters for a bright accent: the given colour when it reads
// (4.5 or more), else near black.
inline float Contrast(Color a, Color b) {
  auto lum = [](Color c) {
    auto lin = [](float v) { return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f); };
    return 0.2126f * lin(c.r) + 0.7152f * lin(c.g) + 0.0722f * lin(c.b);
  };
  const float la = lum(a) + 0.05f, lb = lum(b) + 0.05f;
  return la > lb ? la / lb : lb / la;
}
inline Color Readable(Color text, Color background) {
  const Color dark{0.06f, 0.07f, 0.1f, text.a};
  return Contrast(text, background) >= 4.5f || Contrast(dark, background) <= Contrast(text, background) ? text : dark;
}
inline const Color kButtonFill{0.16f, 0.19f, 0.26f, 0.88f};
inline const Color kBarFill{0.08f, 0.09f, 0.12f, 0.75f};
inline const Color kFieldFill{0.05f, 0.06f, 0.08f, 0.85f};
inline const Color kAccent{0.35f, 0.62f, 1.f, 1.f};
}
inline const UILook& PlainLook() { // what an element without a UILook draws with
  static const UILook plain;
  return plain;
}

class UIPaint {
public:
  struct Rect { float x, y, w, h; };
  struct Image { TextureHandle t; int w = 0, h = 0; };
  UIPaint();
  ~UIPaint();
  void Begin(Batch2D& batch, Font* mainFont, RHI& rhi, const std::string& assetsDir); // each Draw
  void Shutdown(RHI& rhi); // the images and fonts it loaded

  static void Radii(const UILook& look, float radius, float scale, float out[4]);
  // A background box with the look: shadow, gradient, corners, outline; `border` is the state's own line (hover, focus)
  // on top. `shade` tints the gradient colour the way the caller tinted the fill (button states).
  void Box(const UILook& look, float scale, const Rect& r, Color fill, float radius, float border = 0.f, Color borderColor = {0, 0, 0, 0},
           float shade = 1.f, bool shadows = true);
  // An image in `r`, 9-sliced when `slice` (image pixels) > 0; false: no such image.
  bool Picture(const std::string& path, const Rect& r, float slice, float scale, Color tint);
  // Lines ('\n') centred vertically in r, with the look's font, outline, shadow and gradient. fontSize: reference pixels.
  void Text(const UILook& look, float scale, float fontSize, const Rect& r, const std::string& text, UITextAlign align, Color color);
  float Width(const UILook& look, float scale, float fontSize, const std::string& text); // of one line
  const Image& ImageFor(const std::string& path);
  Font* FontFor(const std::string& path); // UILook.font; the main one when empty or missing
  uint64_t ImageBytes() const;

  Batch2D* batch = nullptr;
  Font* font = nullptr;

private:
  RHI* rhi_ = nullptr;
  std::string assets_;
  std::map<std::string, Image> images_;
  std::map<std::string, std::unique_ptr<Font>> fonts_; // null: could not be loaded
};

} // namespace bdg

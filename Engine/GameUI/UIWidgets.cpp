// The ready-made widgets past the basic ten (GUI-6): how each draws and what the pointer and the arrows do to it. Places
// and pages are GameUI::Layout's (GameUI.cpp), looks are UIPaint's.
#include "Core/Log.h"
#include "GameUI/GameUI.h"
#include "GameUI/UIPaint.h"
#include "Input/InputActions.h"
#include "Render2D/Batch2D.h"
#include "Text/Font.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace bdg {
namespace {
using uistyle::Fade;
using uistyle::Shade;
bool In(const GameUI::Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
UIPaint::Rect P(const GameUI::Rect& r) { return {r.x, r.y, r.w, r.h}; }
std::vector<std::string> Split(const std::string& s) {
  std::vector<std::string> out;
  for (size_t a = 0; a <= s.size();) {
    size_t n = s.find('|', a);
    if (n == std::string::npos) n = s.size();
    if (n > a) out.push_back(s.substr(a, n - a));
    a = n + 1;
  }
  return out;
}
const UIRange& RangeOr(const UIRange* r) {
  static const UIRange plain;
  return r ? *r : plain;
}
// Letters on a bright accent: dark when white would not read, then without the outline and shadow meant for white.
void AccentText(UIPaint& paint, const UILook& look, float s, float size, const UIPaint::Rect& r, const std::string& text, Color color, Color accent) {
  const Color c = uistyle::Readable(color, accent);
  if (c.r == color.r && c.g == color.g && c.b == color.b) {
    paint.Text(look, s, size, r, text, UITextAlign::Center, c);
    return;
  }
  UILook plain = look;
  plain.textOutlineWidth = 0;
  plain.textShadowColor.a = 0;
  plain.textGradient = false;
  paint.Text(plain, s, size, r, text, UITextAlign::Center, c);
}
// Where a number sits in its range, 0..1, and back; steps snap to min + n * step.
float Unit(const UIRange& r, float v) { return r.max > r.min ? std::clamp((v - r.min) / (r.max - r.min), 0.f, 1.f) : 0.f; }
float Snapped(const UIRange& r, float v) {
  if (r.step > 0) v = r.min + std::round((v - r.min) / r.step) * r.step;
  return std::clamp(v, std::min(r.min, r.max), std::max(r.min, r.max));
}
std::string Number(float v) {
  char text[32];
  std::snprintf(text, sizeof text, "%g", std::round(v * 1000.f) / 1000.f);
  return text;
}
float SpinSide(const GameUI::Rect& r) { return std::min(r.h, r.w * 0.3f); } // the - and + squares
// The scroll bar's thumb inside its track.
GameUI::Rect Thumb(const GameUI::Rect& r, float value, float page) {
  const bool down = r.h > r.w;
  const float length = down ? r.h : r.w, thumb = std::clamp(length * page, std::min(down ? r.w : r.h, length), length);
  const float at = (length - thumb) * std::clamp(value, 0.f, 1.f);
  return down ? GameUI::Rect{r.x, r.y + at, r.w, thumb} : GameUI::Rect{r.x + at, r.y, thumb, r.h};
}
} // namespace

void GameUI::DrawWidget(const Item& i) {
  UIPaint& paint = *paint_;
  Batch2D& b = *paint.batch;
  const UIElement& e = *i.e;
  const UILook& L = *i.look;
  const float s = i.scale, rad = e.cornerRadius * s;
  const Color ink = e.color.a > 0 ? e.color : e.fillColor;
  switch (e.kind) {
    case UIKind::Separator: { // a line along the longer side
      const Color c = e.color.a > 0 ? e.color : Color{1, 1, 1, 0.25f};
      const float t = std::max(2 * s, 1.f);
      if (i.r.w >= i.r.h) b.Rect(i.r.x, i.r.y + (i.r.h - t) * 0.5f, i.r.w, t, c, t * 0.5f);
      else b.Rect(i.r.x + (i.r.w - t) * 0.5f, i.r.y, t, i.r.h, c, t * 0.5f);
      break;
    }
    case UIKind::Spacer: break;
    case UIKind::Throbber: { // three dots pulsing one after another
      const float d = std::min(i.r.h, i.r.w / 4);
      for (int k = 0; k < 3; ++k) {
        const float w = 0.5f + 0.5f * std::sin((float)time_ * 7.f - (float)k * 1.1f), size = d * (0.55f + 0.45f * w);
        const float cx = i.r.x + i.r.w * (0.5f + 0.32f * (float)(k - 1)), cy = i.r.y + i.r.h * 0.5f;
        b.Rect(cx - size * 0.5f, cy - size * 0.5f, size, size, Fade(ink, 0.45f + 0.55f * w), L.knobCorner < 0 ? size * 0.5f : std::min(L.knobCorner * s, size * 0.5f));
      }
      break;
    }
    case UIKind::Spinner: { // a turning three-quarter ring
      const float radius = std::min(i.r.w, i.r.h) * 0.5f, th = std::max(radius * 0.22f, 2.f);
      const float cx = i.r.x + i.r.w * 0.5f, cy = i.r.y + i.r.h * 0.5f;
      b.Arc(cx, cy, radius, th, 0, 6.2831853f, Fade(ink, 0.2f));
      b.Arc(cx, cy, radius, th, (float)std::fmod(time_ * 5.0, 6.2831853), 4.4f, ink, true);
      break;
    }
    case UIKind::Switcher: paint.Box(L, s, P(i.r), e.color, rad); break;
    case UIKind::Tabs: {
      paint.Box(L, s, P(i.r), e.color, rad);
      const std::vector<std::string> names = Split(e.options);
      if (names.empty()) break;
      const int at = (int)std::lround(e.value);
      const float w = i.head.w / (float)names.size();
      for (int k = 0; k < (int)names.size(); ++k) {
        const UIPaint::Rect tab{i.head.x + w * (float)k, i.head.y, w, i.head.h};
        const bool on = k == at;
        b.Rect(tab.x + 1 * s, tab.y, tab.w - 2 * s, tab.h, on ? Color{1, 1, 1, 0.12f} : Color{0, 0, 0, 0.22f}, std::min(rad, 10 * s));
        if (on) b.Rect(tab.x + 6 * s, tab.y + tab.h - 4 * s, tab.w - 12 * s, 4 * s, e.fillColor, 2 * s);
        paint.Text(L, s, e.fontSize, tab, names[(size_t)k], UITextAlign::Center, Fade(e.textColor, on ? 1.f : 0.6f));
      }
      break;
    }
    case UIKind::Expander: {
      paint.Box(L, s, P(i.r), e.color.a > 0 ? e.color : uistyle::kBarFill, rad);
      const bool open = e.value >= 0.5f;
      if (e.hovered) b.Rect(i.head.x, i.head.y, i.head.w, i.head.h, {1, 1, 1, 0.08f}, rad);
      const float cx = i.head.x + 22 * s, cy = i.head.y + i.head.h * 0.5f, a = 7 * s;
      if (open) {
        const float tri[4][2] = {{cx - a, cy - a * 0.5f}, {cx + a, cy - a * 0.5f}, {cx, cy + a * 0.7f}, {cx, cy + a * 0.7f}};
        b.Quad(tri, e.textColor);
      } else {
        const float tri[4][2] = {{cx - a * 0.5f, cy - a}, {cx + a * 0.7f, cy}, {cx - a * 0.5f, cy + a}, {cx - a * 0.5f, cy + a}};
        b.Quad(tri, e.textColor);
      }
      paint.Text(L, s, e.fontSize, {i.head.x + 34 * s, i.head.y, i.head.w - 40 * s, i.head.h}, e.text, UITextAlign::Left, e.textColor);
      break;
    }
    case UIKind::Split: {
      paint.Box(L, s, P(i.r), e.color, rad);
      const float cut = std::clamp(e.value, 0.05f, 0.95f), gap = 10 * s;
      const Color bar = Fade(e.hovered || e.pressed ? e.fillColor : Color{1, 1, 1, 1}, e.hovered || e.pressed ? 0.9f : 0.3f);
      if (e.layout == UILayout::Vertical) b.Rect(i.r.x + i.r.w * 0.4f, i.r.y + (i.r.h - gap) * cut + 3 * s, i.r.w * 0.2f, 4 * s, bar, 2 * s);
      else b.Rect(i.r.x + (i.r.w - gap) * cut + 3 * s, i.r.y + i.r.h * 0.4f, 4 * s, i.r.h * 0.2f, bar, 2 * s);
      break;
    }
    case UIKind::ScrollBar: {
      const float round = L.knobCorner < 0 ? std::min(i.r.w, i.r.h) * 0.5f : L.knobCorner * s;
      paint.Box(L, s, P(i.r), e.color.a > 0 ? e.color : uistyle::kBarFill, round);
      const Rect t = Thumb(i.r, e.value, RangeOr(i.range).page);
      const Color face = L.knobColor.a > 0 ? L.knobColor : Color{1, 1, 1, 0.55f};
      b.Rect(t.x + 2 * s, t.y + 2 * s, t.w - 4 * s, t.h - 4 * s, Shade(face, e.pressed ? 0.8f : e.hovered ? 1.2f : 1.f), round,
             L.knobOutlineWidth > 0 ? L.knobOutlineWidth * s : 0, L.knobOutlineColor);
      break;
    }
    case UIKind::View3D: {
      paint.Box(L, s, P(i.r), e.color, rad);
      const auto it = cameraPictures.find(e.text);
      if (it != cameraPictures.end() && it->second.Valid()) {
        b.Image(i.r.x, i.r.y, i.r.w, i.r.h, it->second, 0, 1, 1, 0);
      } else { // not rendered here (the UI Designer): where it will be
        b.Rect(i.r.x, i.r.y, i.r.w, i.r.h, {0, 0, 0, 0.35f}, rad, 2 * s, {1, 1, 1, 0.25f});
        paint.Text(L, s, e.fontSize, P(i.r), e.text.empty() ? "3D" : "3D: " + e.text, UITextAlign::Center, Fade(e.textColor, 0.6f));
      }
      break;
    }
    case UIKind::RichText:
      paint.Box(L, s, P(i.r), e.color, rad);
      DrawRichText(i);
      break;
    default: DrawInputWidget(i); break;
  }
}

// RichText: <color=#rrggbb> .. </color>, <b> .. </b>, <icon=Assets path>, <br> and line breaks; lines wrap at spaces.
void GameUI::DrawRichText(const Item& i) {
  UIPaint& paint = *paint_;
  Batch2D& b = *paint.batch;
  const UIElement& e = *i.e;
  const float s = i.scale, size = e.fontSize * s, pad = 8 * s;
  struct Piece { std::string text, icon; Color color; bool bold; float w; bool space; };
  std::vector<std::vector<Piece>> lines(1);
  std::vector<float> widths(1, 0.f);
  std::vector<Color> colors{e.textColor};
  int bold = 0;
  const float room = std::max(i.r.w - 2 * pad, 1.f);
  auto wrap = [&] { lines.emplace_back(); widths.push_back(0); };
  auto add = [&](Piece p) {
    if (widths.back() + p.w > room + 0.5f && !lines.back().empty()) {
      wrap();
      if (p.space) return;
    }
    widths.back() += p.w;
    lines.back().push_back(std::move(p));
  };
  std::string word;
  auto flush = [&] {
    if (word.empty()) return;
    add({word, {}, colors.back(), bold > 0, paint.Width(*i.look, s, e.fontSize, word), false});
    word.clear();
  };
  const std::string& t = e.text;
  for (size_t a = 0; a < t.size();) {
    if (t[a] == '<') {
      const size_t end = t.find('>', a);
      if (end != std::string::npos) {
        const std::string tag = t.substr(a + 1, end - a - 1);
        bool known = true;
        flush();
        if (tag == "b") ++bold;
        else if (tag == "/b") bold = std::max(bold - 1, 0);
        else if (tag == "br") wrap();
        else if (tag == "/color") { if (colors.size() > 1) colors.pop_back(); }
        else if (tag.rfind("color=#", 0) == 0 && tag.size() >= 13) {
          const unsigned long rgb = std::strtoul(tag.c_str() + 7, nullptr, 16);
          colors.push_back({(float)((rgb >> 16) & 255) / 255.f, (float)((rgb >> 8) & 255) / 255.f, (float)(rgb & 255) / 255.f, e.textColor.a});
        } else if (tag.rfind("icon=", 0) == 0) add({{}, tag.substr(5), {1, 1, 1, e.textColor.a}, false, size * 1.1f, false});
        else known = false;
        if (known) {
          a = end + 1;
          continue;
        }
      }
    }
    if (t[a] == '\n') { flush(); wrap(); ++a; continue; }
    if (t[a] == ' ') { flush(); add({" ", {}, colors.back(), bold > 0, paint.Width(*i.look, s, e.fontSize, " "), true}); ++a; continue; }
    size_t n = 1; // one UTF-8 character; a word longer than the line is cut between characters
    while (a + n < t.size() && ((unsigned char)t[a + n] & 0xC0) == 0x80) ++n;
    word.append(t, a, n);
    a += n;
    if (paint.Width(*i.look, s, e.fontSize, word) > room - size) flush();
  }
  flush();
  const float lh = size * 1.3f;
  float y = i.r.y + (i.r.h - lh * (float)lines.size()) * 0.5f;
  for (size_t l = 0; l < lines.size(); ++l, y += lh) {
    float x = e.align == UITextAlign::Left ? i.r.x + pad : e.align == UITextAlign::Right ? i.r.x + i.r.w - pad - widths[l] : i.r.x + (i.r.w - widths[l]) * 0.5f;
    for (const Piece& p : lines[l]) {
      if (!p.icon.empty()) {
        const UIPaint::Image& im = paint.ImageFor(p.icon);
        if (im.t.Valid()) b.Image(x, y + (lh - p.w) * 0.5f, p.w, p.w, im.t, 0, 0, 1, 1, p.color);
      } else if (!p.space) {
        const UIPaint::Rect at{x, y, p.w + 1, lh};
        paint.Text(*i.look, s, e.fontSize, at, p.text, UITextAlign::Center, p.color);
        if (p.bold) paint.Text(*i.look, s, e.fontSize, {at.x + std::max(size * 0.04f, 1.f), at.y, at.w, at.h}, p.text, UITextAlign::Center, p.color); // fake bold
      }
      x += p.w;
    }
  }
}

void GameUI::DrawInputWidget(const Item& i) {
  UIPaint& paint = *paint_;
  Batch2D& b = *paint.batch;
  const UIElement& e = *i.e;
  const UILook& L = *i.look;
  const float s = i.scale, rad = e.cornerRadius * s;
  const Color field = e.color.a > 0 ? e.color : uistyle::kFieldFill;
  const Color knob = L.knobColor.a > 0 ? L.knobColor : Color{1, 1, 1, 1};
  const float line = L.knobOutlineWidth > 0 ? L.knobOutlineWidth * s : 0;
  auto corner = [&](float usual) { return L.knobCorner < 0 ? usual : std::min(L.knobCorner * s, usual); };
  switch (e.kind) {
    case UIKind::SpinBox: { // - value +
      paint.Box(L, s, P(i.r), field, rad);
      const float side = SpinSide(i.r);
      for (int k = 0; k < 2; ++k) {
        const Rect z{k ? i.r.x + i.r.w - side : i.r.x, i.r.y, side, i.r.h};
        b.Rect(z.x + 3 * s, z.y + 3 * s, z.w - 6 * s, z.h - 6 * s, Color{1, 1, 1, i.object == held_ ? 0.22f : 0.12f}, corner(8 * s));
        paint.Text(L, s, e.fontSize, P(z), k ? "+" : "-", UITextAlign::Center, e.textColor);
      }
      paint.Text(L, s, e.fontSize, {i.r.x + side, i.r.y, i.r.w - 2 * side, i.r.h}, Number(e.value), UITextAlign::Center, e.textColor);
      break;
    }
    case UIKind::RangeSlider: {
      const UIRange& rg = RangeOr(i.range);
      const float k = std::min(i.r.h, 30 * s), th = std::max(6 * s, i.r.h * 0.18f), ty = i.r.y + (i.r.h - th) * 0.5f, track = corner(th * 0.5f);
      const float lo = i.r.x + k * 0.5f + (i.r.w - k) * Unit(rg, rg.low), hi = i.r.x + k * 0.5f + (i.r.w - k) * Unit(rg, e.value);
      paint.Box(L, s, {i.r.x, ty, i.r.w, th}, e.color.a > 0 ? e.color : uistyle::kBarFill, track);
      b.Rect(lo, ty, std::max(hi - lo, 0.f), th, e.fillColor, track);
      for (int n = 0; n < 2; ++n) {
        const float x = n ? hi : lo;
        const bool active = i.object == navFocus_ && (n == 1) == upperKnob_;
        b.Rect(x - k * 0.5f, i.r.y + (i.r.h - k) * 0.5f, k, k, knob, corner(k * 0.5f), active ? std::max(line, 3 * s) : line,
               active ? uistyle::kAccent : L.knobOutlineColor);
      }
      break;
    }
    case UIKind::TextArea: { // many lines, wrapped; the last ones stay in view
      const bool on = e.focused;
      const bool own = L.outlineWidth > 0 && !on && !e.hovered; // the style's line stands
      paint.Box(L, s, P(i.r), field, rad, own ? 0.f : (on ? 2.f : 1.f) * s, on ? e.fillColor : Color{1, 1, 1, e.hovered ? 0.6f : 0.3f});
      const bool empty = e.text.empty();
      const std::string& t = empty ? e.placeholder : e.text;
      const float pad = 12 * s, room = i.r.w - 2 * pad, lh = e.fontSize * s * 1.3f;
      std::vector<std::string> lines(1);
      for (size_t a = 0; a < t.size();) {
        if (t[a] == '\n') { lines.emplace_back(); ++a; continue; }
        size_t n = 1;
        while (a + n < t.size() && ((unsigned char)t[a + n] & 0xC0) == 0x80) ++n;
        std::string next = lines.back() + t.substr(a, n);
        if (!lines.back().empty() && paint.Width(L, s, e.fontSize, next) > room) {
          const size_t space = lines.back().rfind(' '); // the last word goes down with it
          std::string carry = space != std::string::npos ? lines.back().substr(space + 1) : std::string();
          if (space != std::string::npos) lines.back().resize(space);
          lines.push_back(carry + t.substr(a, n));
        } else {
          lines.back() = std::move(next);
        }
        a += n;
      }
      const int fits = std::max((int)((i.r.h - pad) / lh), 1), from = std::max((int)lines.size() - fits, 0);
      b.PushClip(i.r.x + 2, i.r.y + 2, i.r.w - 4, i.r.h - 4);
      float y = i.r.y + pad * 0.5f;
      for (int k = from; k < (int)lines.size(); ++k, y += lh)
        paint.Text(L, s, e.fontSize, {i.r.x, y, i.r.w, lh}, lines[(size_t)k], UITextAlign::Left, Fade(e.textColor, empty ? 0.45f : 1.f));
      if (on) {
        const float w = empty ? 0.f : paint.Width(L, s, e.fontSize, lines.back());
        b.Rect(i.r.x + std::min(pad, i.r.w * 0.1f) + w + 1 * s, y - lh + lh * 0.15f, 2 * s, lh * 0.7f, e.textColor);
      }
      b.PopClip();
      break;
    }
    case UIKind::RadioGroup: {
      const std::vector<std::string> names = Split(e.options);
      paint.Box(L, s, P(i.r), e.color, rad);
      if (names.empty()) break;
      const int at = (int)std::lround(e.value), n = (int)names.size();
      if (e.layout == UILayout::Horizontal) { // a row of buttons, one of them down
        const float w = i.r.w / (float)n;
        for (int k = 0; k < n; ++k) {
          const UIPaint::Rect c{i.r.x + w * (float)k + 2 * s, i.r.y, w - 4 * s, i.r.h};
          paint.Box(L, s, c, k == at ? e.fillColor : uistyle::kButtonFill, corner(rad));
          if (k == at) AccentText(paint, L, s, e.fontSize, c, names[(size_t)k], e.textColor, e.fillColor);
          else paint.Text(L, s, e.fontSize, c, names[(size_t)k], UITextAlign::Center, Fade(e.textColor, 0.7f));
        }
      } else { // round marks with their names
        const float h = i.r.h / (float)n, d = std::min(h - 6 * s, 30 * s);
        for (int k = 0; k < n; ++k) {
          const float y = i.r.y + h * (float)k + (h - d) * 0.5f;
          const Color edge = line > 0 ? L.knobOutlineColor : Color{1, 1, 1, 0.6f};
          if (L.knobDiamond) {
            const float cx = i.r.x + 4 * s + d * 0.5f, cy = y + d * 0.5f, thick = line > 0 ? line : 2 * s;
            auto diamond = [&](float half, Color c) {
              const float q[4][2] = {{cx, cy - half}, {cx + half, cy}, {cx, cy + half}, {cx - half, cy}};
              b.Quad(q, c);
            };
            diamond(d * 0.62f, edge);
            diamond(d * 0.62f - thick * 1.4f, uistyle::kFieldFill);
            if (k == at) diamond(d * 0.28f, e.fillColor);
          } else {
            b.Rect(i.r.x + 4 * s, y, d, d, uistyle::kFieldFill, corner(d * 0.5f), line > 0 ? line : 2 * s, edge);
            if (k == at) b.Rect(i.r.x + 4 * s + d * 0.25f, y + d * 0.25f, d * 0.5f, d * 0.5f, e.fillColor, corner(d * 0.25f));
          }
          paint.Text(L, s, e.fontSize, {i.r.x + d + 12 * s, i.r.y + h * (float)k, i.r.w - d - 12 * s, h}, names[(size_t)k], UITextAlign::Left, e.textColor);
        }
      }
      break;
    }
    case UIKind::Selector: { // < choice >
      const std::vector<std::string> names = Split(e.options);
      paint.Box(L, s, P(i.r), e.color.a > 0 ? e.color : uistyle::kButtonFill, rad);
      const int at = (int)std::lround(e.value);
      const float cy = i.r.y + i.r.h * 0.5f, a = std::min(i.r.h * 0.2f, 12 * s);
      for (int k = 0; k < 2; ++k) {
        const float cx = k ? i.r.x + i.r.w - 26 * s : i.r.x + 26 * s, d = k ? a : -a;
        const float tri[4][2] = {{cx - d * 0.5f, cy - a}, {cx + d * 0.7f, cy}, {cx - d * 0.5f, cy + a}, {cx - d * 0.5f, cy + a}};
        b.Quad(tri, Fade(e.textColor, (k ? at < (int)names.size() - 1 : at > 0) ? 1.f : 0.3f));
      }
      paint.Text(L, s, e.fontSize, P(i.r), at >= 0 && at < (int)names.size() ? names[(size_t)at] : std::string(), UITextAlign::Center, e.textColor);
      break;
    }
    case UIKind::KeyBind: { // the key bound to the action `text`; a click waits for a new one
      const bool waiting = i.object == capture_;
      paint.Box(L, s, P(i.r), waiting ? e.fillColor : e.color.a > 0 ? e.color : uistyle::kButtonFill, rad, e.hovered ? 2 * s : 0, {1, 1, 1, 0.5f});
      const std::vector<std::string> keys = InputSystem::Instance().KeysOf(e.text);
      std::string shown = waiting ? "..." : keys.empty() ? "-" : keys.front();
      paint.Text(L, s, e.fontSize, P(i.r), shown, UITextAlign::Center, e.textColor);
      break;
    }
    case UIKind::Joystick: {
      const float d = std::min(i.r.w, i.r.h), cx = i.r.x + i.r.w * 0.5f, cy = i.r.y + i.r.h * 0.5f, k = d * 0.42f;
      const float jx = i.object == joystick_ ? joyX_ : 0.f, jy = i.object == joystick_ ? joyY_ : 0.f;
      b.Rect(cx - d * 0.5f, cy - d * 0.5f, d, d, e.color.a > 0 ? e.color : Color{0, 0, 0, 0.35f}, corner(d * 0.5f), line > 0 ? line : 2 * s, line > 0 ? L.knobOutlineColor : Color{1, 1, 1, 0.35f});
      b.Rect(cx + jx * (d - k) * 0.5f - k * 0.5f, cy - jy * (d - k) * 0.5f - k * 0.5f, k, k,
             L.knobColor.a > 0 ? L.knobColor : Color{1, 1, 1, i.object == joystick_ ? 0.9f : 0.6f}, corner(k * 0.5f), line, L.knobOutlineColor);
      break;
    }
    default: break;
  }
}

void GameUI::SpinStep(const Item& i, const Pointer& p) {
  const UIRange& rg = RangeOr(i.range);
  const float side = SpinSide(i.r);
  if (p.x < i.r.x + side) i.e->value = Snapped(rg, i.e->value - rg.step);
  else if (p.x >= i.r.x + i.r.w - side) i.e->value = Snapped(rg, i.e->value + rg.step);
}

bool GameUI::WidgetPress(const Item& i, const Pointer& p) {
  if (i.e->kind == UIKind::RangeSlider) { // the nearer end
    const UIRange& rg = RangeOr(i.range);
    const float at = Unit(rg, rg.min + (rg.max - rg.min) * std::clamp((p.x - i.r.x) / std::max(i.r.w, 1.f), 0.f, 1.f));
    upperKnob_ = std::fabs(at - Unit(rg, i.e->value)) <= std::fabs(at - Unit(rg, rg.low));
    rangeFor_ = i.object;
    WidgetDrag(i, p);
    return true;
  }
  if (i.e->kind == UIKind::Joystick) {
    joystick_ = i.object;
    WidgetDrag(i, p);
    return true;
  }
  if (i.e->kind == UIKind::ScrollBar) {
    WidgetDrag(i, p);
    return true;
  }
  if (i.e->kind == UIKind::Split) { // only the divider drags
    const float cut = std::clamp(i.e->value, 0.05f, 0.95f), gap = 10 * i.scale, slack = 8 * i.scale;
    const bool vertical = i.e->layout == UILayout::Vertical;
    const float at = vertical ? i.r.y + (i.r.h - gap) * cut : i.r.x + (i.r.w - gap) * cut, v = vertical ? p.y : p.x;
    return v >= at - slack && v < at + gap + slack;
  }
  return false;
}

void GameUI::WidgetDrag(const Item& i, const Pointer& p) {
  UIElement& e = *i.e;
  if (e.kind == UIKind::RangeSlider && i.range) { // the lower end lives in UIRange (the component the item points at)
    UIRange& rg = *const_cast<UIRange*>(i.range);
    const float v = Snapped(rg, rg.min + (rg.max - rg.min) * std::clamp((p.x - i.r.x) / std::max(i.r.w, 1.f), 0.f, 1.f));
    if (upperKnob_) e.value = std::max(v, rg.low);
    else rg.low = std::min(v, e.value);
    return;
  }
  if (e.kind == UIKind::Joystick) {
    const float d = std::max(std::min(i.r.w, i.r.h) * 0.5f, 1.f);
    float x = (p.x - i.r.x - i.r.w * 0.5f) / d, y = -(p.y - i.r.y - i.r.h * 0.5f) / d;
    if (const float len = std::sqrt(x * x + y * y); len > 1) x /= len, y /= len;
    joyX_ = x, joyY_ = y;
    InputSystem::Instance().SetVirtualStick(e.options == "right" ? 1 : 0, {x, y});
    return;
  }
  if (e.kind == UIKind::ScrollBar) {
    const bool down = i.r.h > i.r.w;
    const Rect t = Thumb(i.r, 0, RangeOr(i.range).page);
    const float length = down ? i.r.h - t.h : i.r.w - t.w;
    if (length > 0) e.value = std::clamp(((down ? p.y - i.r.y - t.h * 0.5f : p.x - i.r.x - t.w * 0.5f)) / length, 0.f, 1.f);
  } else if (e.kind == UIKind::Split) {
    const float v = i.v->layout == UILayout::Vertical ? (p.y - i.r.y) / std::max(i.r.h, 1.f) : (p.x - i.r.x) / std::max(i.r.w, 1.f);
    e.value = std::clamp(v, 0.05f, 0.95f);
  }
}

void GameUI::WidgetClick(const Item& i, const Pointer& p) {
  UIElement& e = *i.e;
  const int count = (int)Split(e.options).size();
  if (e.kind == UIKind::ListView || e.kind == UIKind::TileView || e.kind == UIKind::TreeView) {
    ClickList(i, p);
    return;
  }
  if (e.kind == UIKind::Dialog) { // one of its buttons answers and closes it
    for (int k = 0; k < count; ++k)
      if (In(DialogButton(i, k), p.x, p.y)) {
        e.value = (float)k;
        e.visible = false;
      }
    return;
  }
  if (e.kind == UIKind::Hints) {
    for (int k = 0; k < count; ++k)
      if (In(HintChip(i, k), p.x, p.y)) e.value = (float)k;
    return;
  }
  if (e.kind == UIKind::RadioGroup && count > 0) {
    const float t = i.v->layout == UILayout::Horizontal ? (p.x - i.r.x) / std::max(i.r.w, 1.f) : (p.y - i.r.y) / std::max(i.r.h, 1.f);
    e.value = std::clamp(std::floor(t * (float)count), 0.f, (float)(count - 1));
  } else if (e.kind == UIKind::Selector && count > 0) {
    const int step = p.x < i.r.x + i.r.w / 3 ? -1 : 1;
    e.value = (float)std::clamp((int)std::lround(e.value) + step, 0, count - 1);
  } else if (e.kind == UIKind::Tabs && In(i.head, p.x, p.y)) {
    const int n = (int)Split(e.options).size();
    if (n > 0) e.value = std::clamp(std::floor((p.x - i.head.x) / (i.head.w / (float)n)), 0.f, (float)(n - 1));
  } else if (e.kind == UIKind::Expander && In(i.head, p.x, p.y)) {
    e.value = e.value >= 0.5f ? 0.f : 1.f;
  }
}

bool GameUI::WidgetNav(const Item& i, const Pointer& p) {
  UIElement& e = *i.e;
  if (e.kind == UIKind::ListView || e.kind == UIKind::TileView || e.kind == UIKind::TreeView) return NavList(i, p);
  if (e.kind == UIKind::Dialog) {
    picked_ = std::clamp(picked_ + p.navX + p.navY, 0, std::max((int)Split(e.options).size() - 1, 0));
    return true;
  }
  if (e.kind == UIKind::SpinBox && p.navX != 0) {
    const UIRange& rg = RangeOr(i.range);
    e.value = Snapped(rg, e.value + rg.step * (float)p.navX);
    return true;
  }
  if (e.kind == UIKind::RangeSlider && p.navX != 0 && i.range) {
    UIRange& rg = *const_cast<UIRange*>(i.range);
    const float by = (rg.step > 0 ? rg.step : (rg.max - rg.min) * 0.05f) * (float)p.navX;
    if (upperKnob_) e.value = std::max(Snapped(rg, e.value + by), rg.low);
    else rg.low = std::min(Snapped(rg, rg.low + by), e.value);
    return true;
  }
  if (e.kind == UIKind::Selector && p.navX != 0) {
    const int n = (int)Split(e.options).size();
    e.value = (float)std::clamp((int)std::lround(e.value) + p.navX, 0, std::max(n - 1, 0));
    return true;
  }
  if (e.kind == UIKind::RadioGroup) { // along its direction; past the ends the focus moves on
    const int way = i.v->layout == UILayout::Horizontal ? p.navX : p.navY, n = (int)Split(e.options).size(), to = (int)std::lround(e.value) + way;
    if (way == 0 || to < 0 || to >= n) return false;
    e.value = (float)to;
    return true;
  }
  if (e.kind == UIKind::Tabs && p.navX != 0) {
    const int n = (int)Split(e.options).size();
    e.value = (float)std::clamp((int)std::lround(e.value) + p.navX, 0, std::max(n - 1, 0));
    return true;
  }
  if (e.kind == UIKind::Split && (i.v->layout == UILayout::Vertical ? p.navY : p.navX) != 0) {
    e.value = std::clamp(e.value + 0.05f * (float)(i.v->layout == UILayout::Vertical ? p.navY : p.navX), 0.05f, 0.95f);
    return true;
  }
  if (e.kind == UIKind::ScrollBar) {
    const int way = i.r.h > i.r.w ? p.navY : p.navX;
    if (way == 0) return false;
    e.value = std::clamp(e.value + (float)way * RangeOr(i.range).page * 0.5f, 0.f, 1.f);
    return true;
  }
  return false;
}

} // namespace bdg

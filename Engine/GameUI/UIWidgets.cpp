// The ready-made widgets past the basic ten (GUI-6): how each draws and what the pointer and the arrows do to it. Places
// and pages are GameUI::Layout's (GameUI.cpp), looks are UIPaint's.
#include "Core/Log.h"
#include "GameUI/GameUI.h"
#include "GameUI/UIPaint.h"
#include "Render2D/Batch2D.h"
#include "Text/Font.h"
#include <algorithm>
#include <cmath>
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
        b.Rect(cx - size * 0.5f, cy - size * 0.5f, size, size, Fade(ink, 0.45f + 0.55f * w), size * 0.5f);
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
    case UIKind::RichText:
      paint.Box(L, s, P(i.r), e.color, rad);
      DrawRichText(i);
      break;
    default: break;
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

bool GameUI::WidgetPress(const Item& i, const Pointer& p) {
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
  if (e.kind == UIKind::Tabs && In(i.head, p.x, p.y)) {
    const int n = (int)Split(e.options).size();
    if (n > 0) e.value = std::clamp(std::floor((p.x - i.head.x) / (i.head.w / (float)n)), 0.f, (float)(n - 1));
  } else if (e.kind == UIKind::Expander && In(i.head, p.x, p.y)) {
    e.value = e.value >= 0.5f ? 0.f : 1.f;
  }
}

bool GameUI::WidgetNav(const Item& i, const Pointer& p) {
  UIElement& e = *i.e;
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

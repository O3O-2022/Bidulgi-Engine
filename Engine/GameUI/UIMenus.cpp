// Lists, trees and tiles that make only the lines in view, dialogs, menus' tooltips and the button hint bar, and the
// blurred backdrop (GUI-6).
#include "Core/Log.h"
#include "GameUI/GameUI.h"
#include "GameUI/UIPaint.h"
#include "GameUI/UIStyle.h"
#include "Render2D/Batch2D.h"
#include <algorithm>
#include <cmath>

namespace bdg {
namespace {
using uistyle::Fade;
using uistyle::Shade;
bool In(const GameUI::Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
UIPaint::Rect P(const GameUI::Rect& r) { return {r.x, r.y, r.w, r.h}; }
std::vector<std::string> Choices(const std::string& s) {
  std::vector<std::string> out;
  for (size_t a = 0; a <= s.size();) {
    size_t n = s.find('|', a);
    if (n == std::string::npos) n = s.size();
    if (n > a) out.push_back(s.substr(a, n - a));
    a = n + 1;
  }
  return out;
}
// The built-in item pictures (shape:name), drawn with the batch's own shapes into a square.
void ShapeIcon(Batch2D& b, const std::string& name, float x, float y, float d, float a) {
  auto c = [&](float r, float g, float bl) { return Color{r, g, bl, a}; };
  auto rect = [&](float rx, float ry, float rw, float rh, Color col, float radius) { b.Rect(x + rx * d, y + ry * d, rw * d, rh * d, col, radius * d); };
  auto quad = [&](float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, Color col) {
    const float q[4][2] = {{x + x0 * d, y + y0 * d}, {x + x1 * d, y + y1 * d}, {x + x2 * d, y + y2 * d}, {x + x3 * d, y + y3 * d}};
    b.Quad(q, col);
  };
  auto line = [&](float x0, float y0, float x1, float y1, float t, Color col) { b.Line(x + x0 * d, y + y0 * d, x + x1 * d, y + y1 * d, t * d, col); };
  if (name == "potion" || name == "mana") {
    const Color liquid = name == "potion" ? c(0.93f, 0.2f, 0.28f) : c(0.22f, 0.55f, 1.f);
    rect(0.4f, 0.08f, 0.2f, 0.26f, c(0.8f, 0.86f, 0.92f), 0.03f);
    rect(0.2f, 0.3f, 0.6f, 0.62f, c(0.8f, 0.86f, 0.92f), 0.3f);
    rect(0.26f, 0.48f, 0.48f, 0.38f, liquid, 0.19f);
    rect(0.34f, 0.04f, 0.32f, 0.08f, c(0.6f, 0.42f, 0.25f), 0.02f);
    rect(0.33f, 0.52f, 0.09f, 0.16f, c(1, 1, 1), 0.045f);
  } else if (name == "bomb") {
    rect(0.16f, 0.28f, 0.62f, 0.62f, c(0.22f, 0.24f, 0.3f), 0.31f);
    rect(0.52f, 0.2f, 0.18f, 0.18f, c(0.4f, 0.43f, 0.5f), 0.04f);
    line(0.65f, 0.24f, 0.82f, 0.08f, 0.05f, c(0.8f, 0.65f, 0.4f));
    rect(0.76f, 0.02f, 0.16f, 0.16f, c(1.f, 0.72f, 0.15f), 0.08f);
    rect(0.28f, 0.4f, 0.14f, 0.14f, c(0.75f, 0.8f, 0.9f), 0.07f);
  } else if (name == "key") {
    const Color gold = c(1.f, 0.78f, 0.2f);
    b.Arc(x + 0.32f * d, y + 0.34f * d, 0.24f * d, 0.1f * d, 0, 6.2831853f, gold);
    line(0.46f, 0.48f, 0.86f, 0.88f, 0.12f, gold);
    line(0.68f, 0.7f, 0.8f, 0.58f, 0.1f, gold);
    line(0.8f, 0.82f, 0.92f, 0.7f, 0.1f, gold);
  } else if (name == "map") {
    quad(0.08f, 0.18f, 0.36f, 0.08f, 0.36f, 0.82f, 0.08f, 0.92f, c(0.93f, 0.84f, 0.6f));
    quad(0.36f, 0.08f, 0.64f, 0.18f, 0.64f, 0.92f, 0.36f, 0.82f, c(0.8f, 0.7f, 0.47f));
    quad(0.64f, 0.18f, 0.92f, 0.08f, 0.92f, 0.82f, 0.64f, 0.92f, c(0.93f, 0.84f, 0.6f));
    line(0.18f, 0.7f, 0.46f, 0.44f, 0.035f, c(0.7f, 0.2f, 0.15f));
    line(0.46f, 0.44f, 0.72f, 0.54f, 0.035f, c(0.7f, 0.2f, 0.15f));
    line(0.7f, 0.3f, 0.82f, 0.42f, 0.05f, c(0.7f, 0.2f, 0.15f));
    line(0.82f, 0.3f, 0.7f, 0.42f, 0.05f, c(0.7f, 0.2f, 0.15f));
  } else if (name == "torch") {
    line(0.5f, 0.45f, 0.5f, 0.94f, 0.13f, c(0.6f, 0.42f, 0.25f));
    rect(0.3f, 0.06f, 0.4f, 0.46f, c(1.f, 0.45f, 0.08f), 0.2f);
    rect(0.39f, 0.2f, 0.22f, 0.28f, c(1.f, 0.85f, 0.25f), 0.11f);
    rect(0.36f, 0.45f, 0.28f, 0.1f, c(0.4f, 0.43f, 0.5f), 0.02f);
  } else if (name == "gem") {
    quad(0.3f, 0.14f, 0.7f, 0.14f, 0.9f, 0.4f, 0.1f, 0.4f, c(0.6f, 0.95f, 0.9f));
    quad(0.1f, 0.4f, 0.9f, 0.4f, 0.5f, 0.9f, 0.5f, 0.9f, c(0.15f, 0.72f, 0.7f));
  } else if (name == "sword") {
    line(0.82f, 0.14f, 0.34f, 0.62f, 0.13f, c(0.82f, 0.87f, 0.94f));
    line(0.22f, 0.5f, 0.48f, 0.76f, 0.09f, c(1.f, 0.78f, 0.2f));
    line(0.32f, 0.66f, 0.14f, 0.84f, 0.11f, c(0.6f, 0.42f, 0.25f));
  } else if (name == "shield") {
    quad(0.16f, 0.14f, 0.84f, 0.14f, 0.84f, 0.5f, 0.16f, 0.5f, c(0.3f, 0.45f, 0.75f));
    quad(0.16f, 0.5f, 0.84f, 0.5f, 0.5f, 0.92f, 0.5f, 0.92f, c(0.3f, 0.45f, 0.75f));
    line(0.5f, 0.2f, 0.5f, 0.72f, 0.09f, c(1.f, 0.8f, 0.3f));
    line(0.28f, 0.38f, 0.72f, 0.38f, 0.09f, c(1.f, 0.8f, 0.3f));
  } else if (name == "coin") {
    rect(0.14f, 0.14f, 0.72f, 0.72f, c(0.9f, 0.62f, 0.08f), 0.36f);
    rect(0.23f, 0.23f, 0.54f, 0.54f, c(1.f, 0.83f, 0.25f), 0.27f);
    rect(0.45f, 0.33f, 0.1f, 0.34f, c(0.9f, 0.62f, 0.08f), 0.02f);
  } else { // unknown name: a plain tile
    rect(0.2f, 0.2f, 0.6f, 0.6f, c(0.6f, 0.65f, 0.75f), 0.1f);
  }
}
struct Entry { std::string name, icon, count; };
Entry Parsed(const std::string& line) {
  Entry e;
  const size_t a = line.find('|'), b = a == std::string::npos ? a : line.find('|', a + 1);
  e.name = line.substr(0, a);
  if (a != std::string::npos) e.icon = line.substr(a + 1, b == std::string::npos ? b : b - a - 1);
  if (b != std::string::npos) e.count = line.substr(b + 1);
  return e;
}
} // namespace

GameUI::ListCache& GameUI::ListFor(const std::string& id, const UIList& list) {
  ListCache& c = lists_[id];
  if (c.source != list.items) {
    c.source = list.items;
    c.lines.clear();
    c.depth.clear();
    c.closed.clear();
    for (size_t a = 0; a < c.source.size();) {
      size_t n = c.source.find('\n', a);
      if (n == std::string::npos) n = c.source.size();
      size_t start = a;
      while (start < n && c.source[start] == '\t') ++start;
      c.lines.emplace_back(start, n - start);
      c.depth.push_back((int)(start - a));
      a = n + 1;
    }
    c.dirty = true;
  }
  if (c.dirty) {
    c.dirty = false;
    c.shown.clear();
    int hidden = 1 << 30; // lines deeper than this are under a folded one
    for (int k = 0; k < (int)c.lines.size(); ++k) {
      if (c.depth[(size_t)k] > hidden) continue;
      hidden = c.closed.count(k) ? c.depth[(size_t)k] : 1 << 30;
      c.shown.push_back(k);
    }
  }
  return c;
}

int GameUI::ListRows(const std::string& id) const {
  auto it = lists_.find(id);
  return it == lists_.end() ? 0 : (int)it->second.shown.size();
}

int GameUI::Columns(const Item& i) const {
  if (i.e->kind != UIKind::TileView || !i.list) return 1;
  return std::max(1, (int)(i.r.w / std::max(i.list->tileWidth * i.scale, 1.f)));
}

void GameUI::DrawList(const Item& i) {
  UIPaint& paint = *paint_;
  Batch2D& b = *paint.batch;
  const UIElement& e = *i.e;
  const UILook& L = *i.look;
  const float s = i.scale, rad = e.cornerRadius * s;
  paint.Box(L, s, P(i.r), e.color.a > 0 ? e.color : uistyle::kBarFill, rad, i.object == navFocus_ ? 2 * s : 0, {1, 1, 1, 0.4f});
  if (!i.list) return;
  const ListCache& c = ListFor(i.object, *i.list);
  const bool tree = e.kind == UIKind::TreeView;
  const int cols = Columns(i), total = (int)c.shown.size();
  const float rowH = std::max(i.list->itemHeight * s, 4.f), w = i.r.w / (float)cols, scroll = e.scroll.y * s;
  const int selected = (int)std::lround(e.value);
  b.PushClip(i.r.x, i.r.y, i.r.w, i.r.h);
  // only the rows that reach into the view
  for (int at = std::max((int)(scroll / rowH), 0) * cols; at < total; ++at) {
    const float y = i.r.y + (float)(at / cols) * rowH - scroll, x = i.r.x + w * (float)(at % cols);
    if (y >= i.r.y + i.r.h) break;
    const int line = c.shown[(size_t)at];
    const Rect row{x + 3 * s, y + 2 * s, w - 6 * s - (cols == 1 ? 8 * s : 0), rowH - 4 * s};
    const bool on = line == selected, over = In(i.r, mouseX_, mouseY_) && In(row, mouseX_, mouseY_);
    const Color back = on ? Fade(e.fillColor, 0.85f) : over ? Color{1, 1, 1, 0.14f} : Color{1, 1, 1, e.kind == UIKind::TileView ? 0.08f : 0.f};
    if (back.a > 0) b.Rect(row.x, row.y, row.w, row.h, back, std::min(rad, 8 * s));
    float left = row.x;
    if (tree) {
      left += (float)c.depth[(size_t)line] * rowH * 0.6f;
      const bool parent = line + 1 < (int)c.lines.size() && c.depth[(size_t)line + 1] > c.depth[(size_t)line];
      if (parent) {
        const float cx = left + rowH * 0.35f, cy = row.y + row.h * 0.5f, a = rowH * 0.13f;
        const bool folded = c.closed.count(line) > 0;
        const float down[4][2] = {{cx - a, cy - a * 0.6f}, {cx + a, cy - a * 0.6f}, {cx, cy + a * 0.7f}, {cx, cy + a * 0.7f}};
        const float right[4][2] = {{cx - a * 0.6f, cy - a}, {cx + a * 0.7f, cy}, {cx - a * 0.6f, cy + a}, {cx - a * 0.6f, cy + a}};
        b.Quad(folded ? right : down, e.textColor);
      }
      left += rowH * 0.7f;
    }
    const auto [from, len] = c.lines[(size_t)line];
    const Color ink = on ? uistyle::Readable(e.textColor, e.fillColor) : e.textColor;
    UILook letters = L;
    if (ink.r != e.textColor.r) letters.textOutlineWidth = 0, letters.textShadowColor.a = 0;
    const Entry item = Parsed(c.source.substr(from, len));
    auto icon = [&](float x, float y, float d) {
      if (item.icon.rfind("shape:", 0) == 0) ShapeIcon(b, item.icon.substr(6), x, y, d, 1.f);
      else if (const UIPaint::Image& im = paint.ImageFor(item.icon); im.t.Valid()) b.Image(x, y, d, d, im.t);
    };
    if (e.kind == UIKind::TileView) {
      if (item.icon.empty()) {
        paint.Text(letters, s, e.fontSize, {left, row.y, row.x + row.w - left, row.h}, item.name, UITextAlign::Center, ink);
      } else { // the picture over the name, the count in the picture's corner
        const float label = e.fontSize * s * 1.35f, d = std::max(std::min(row.h - label - 8 * s, row.w - 16 * s), 1.f);
        const float ix = row.x + (row.w - d) * 0.5f, iy = row.y + (row.h - label - d) * 0.5f;
        icon(ix, iy, d);
        paint.Text(letters, s, e.fontSize, {row.x, row.y + row.h - label - 2 * s, row.w, label}, item.name, UITextAlign::Center, ink);
        if (!item.count.empty()) paint.Text(letters, s, e.fontSize * 0.9f, {row.x, iy + d - label * 0.7f, row.w - 8 * s, label}, item.count, UITextAlign::Right, ink);
      }
    } else {
      if (!item.icon.empty()) {
        const float d = row.h - 6 * s;
        icon(left + 4 * s, row.y + 3 * s, d);
        left += d + 8 * s;
      }
      paint.Text(letters, s, e.fontSize, {left, row.y, row.x + row.w - left, row.h}, item.name, UITextAlign::Left, ink);
      if (!item.count.empty()) paint.Text(letters, s, e.fontSize, {left, row.y, row.x + row.w - left - 8 * s, row.h}, item.count, UITextAlign::Right, ink);
    }
  }
  b.PopClip();
  const float viewH = i.r.h / std::max(s, 1e-6f);
  if (i.contentH > viewH + 0.5f) { // the scroll bar
    const float frac = viewH / i.contentH, bh = std::max(i.r.h * frac, 20 * s);
    const float where = std::clamp(e.scroll.y / std::max(i.contentH - viewH, 1.f), 0.f, 1.f);
    b.Rect(i.r.x + i.r.w - 8 * s, i.r.y + (i.r.h - bh) * where, 5 * s, bh, Color{1, 1, 1, 0.35f}, 2.5f * s);
  }
}

void GameUI::ClickList(const Item& i, const Pointer& p) {
  if (!i.list) return;
  ListCache& c = ListFor(i.object, *i.list);
  const int cols = Columns(i);
  const float rowH = std::max(i.list->itemHeight * i.scale, 4.f);
  const int row = (int)((p.y - i.r.y + i.e->scroll.y * i.scale) / rowH), col = std::min((int)((p.x - i.r.x) / (i.r.w / (float)cols)), cols - 1);
  const int at = row * cols + col;
  if (at < 0 || at >= (int)c.shown.size()) return;
  const int line = c.shown[(size_t)at];
  if (i.e->kind == UIKind::TreeView) { // the triangle folds
    const float left = i.r.x + 3 * i.scale + (float)c.depth[(size_t)line] * rowH * 0.6f;
    const bool parent = line + 1 < (int)c.lines.size() && c.depth[(size_t)line + 1] > c.depth[(size_t)line];
    if (parent && p.x >= left && p.x < left + rowH * 0.7f) {
      if (!c.closed.erase(line)) c.closed.insert(line);
      c.dirty = true;
      return;
    }
  }
  i.e->value = (float)line;
}

bool GameUI::NavList(const Item& i, const Pointer& p) {
  if (!i.list) return false;
  ListCache& c = ListFor(i.object, *i.list);
  const int line = (int)std::lround(i.e->value), cols = Columns(i), n = (int)c.shown.size();
  auto it = std::find(c.shown.begin(), c.shown.end(), line);
  if (i.e->kind == UIKind::TreeView && p.navX != 0 && it != c.shown.end()) { // left folds, right opens
    if (p.navX < 0) c.closed.insert(line);
    else c.closed.erase(line);
    c.dirty = true;
    return true;
  }
  const int step = p.navY * cols + (cols > 1 ? p.navX : 0);
  if (step == 0 || n == 0) return false;
  const int at = it == c.shown.end() ? 0 : (int)(it - c.shown.begin()) + step;
  if (at < 0 || at >= n) return false; // past the end: the focus moves on
  i.e->value = (float)c.shown[(size_t)at];
  const float rowH = i.list->itemHeight, top = (float)(at / cols) * rowH, viewH = i.r.h / std::max(i.scale, 1e-6f);
  i.e->scroll.y = std::clamp(i.e->scroll.y, std::max(top + rowH - viewH, 0.f), top); // keep it in view
  return true;
}

GameUI::Rect GameUI::DialogButton(const Item& i, int index) const {
  const int n = std::max((int)Choices(i.e->options).size(), 1);
  const float s = i.scale, gap = 12 * s, h = std::min(64 * s, i.r.h * 0.3f), w = (i.r.w - gap * (float)(n + 1)) / (float)n;
  return {i.r.x + gap + (w + gap) * (float)index, i.r.y + i.r.h - h - gap, w, h};
}

void GameUI::DrawDialog(const Item& i, const Rect& view) {
  UIPaint& paint = *paint_;
  Batch2D& b = *paint.batch;
  const UIElement& e = *i.e;
  const UILook& L = *i.look;
  const float s = i.scale, rad = e.cornerRadius * s;
  b.Rect(view.x, view.y, view.w, view.h, {0, 0, 0, 0.55f}); // the game and the UI behind, dimmed
  paint.Box(L, s, P(i.r), e.color.a > 0 ? e.color : Color{0.1f, 0.11f, 0.15f, 0.98f}, rad);
  const Rect first = DialogButton(i, 0);
  paint.Text(L, s, e.fontSize, {i.r.x + 16 * s, i.r.y, i.r.w - 32 * s, first.y - i.r.y}, e.text, UITextAlign::Center, e.textColor);
  const std::vector<std::string> names = Choices(e.options);
  for (int k = 0; k < (int)names.size(); ++k) {
    const Rect r = DialogButton(i, k);
    const bool on = (i.object == navFocus_ && k == picked_) || In(r, mouseX_, mouseY_);
    paint.Box(L, s, P(r), on ? e.fillColor : uistyle::kButtonFill, std::min(rad, 12 * s), on ? 2 * s : 0, {1, 1, 1, 0.8f});
    UILook letters = L;
    const Color ink = on ? uistyle::Readable(e.textColor, e.fillColor) : e.textColor;
    if (ink.r != e.textColor.r) letters.textOutlineWidth = 0, letters.textShadowColor.a = 0;
    paint.Text(letters, s, e.fontSize, P(r), names[(size_t)k], UITextAlign::Center, ink);
  }
}

GameUI::Rect GameUI::HintChip(const Item& i, int index) const {
  const std::vector<std::string> names = Choices(i.e->options);
  float x = i.r.x + i.r.w; // from the right end
  const float s = i.scale;
  for (int k = (int)names.size() - 1; k >= 0; --k) {
    const size_t colon = names[(size_t)k].find(':');
    const std::string key = names[(size_t)k].substr(0, colon), label = colon == std::string::npos ? std::string() : names[(size_t)k].substr(colon + 1);
    const float kw = std::max(paint_->Width(*i.look, s, i.e->fontSize, key) + 16 * s, i.r.h * 0.8f);
    const float w = kw + paint_->Width(*i.look, s, i.e->fontSize, label) + 34 * s;
    x -= w;
    if (k == index) return {x, i.r.y, w, i.r.h};
  }
  return {0, 0, 0, 0};
}

void GameUI::DrawHints(const Item& i) {
  UIPaint& paint = *paint_;
  Batch2D& b = *paint.batch;
  const UIElement& e = *i.e;
  const UILook& L = *i.look;
  const float s = i.scale;
  paint.Box(L, s, P(i.r), e.color, e.cornerRadius * s);
  const std::vector<std::string> names = Choices(e.options);
  for (int k = 0; k < (int)names.size(); ++k) {
    const size_t colon = names[(size_t)k].find(':');
    const std::string key = names[(size_t)k].substr(0, colon), label = colon == std::string::npos ? std::string() : names[(size_t)k].substr(colon + 1);
    const Rect r = HintChip(i, k);
    const float h = r.h * 0.8f, kw = std::max(paint.Width(L, s, e.fontSize, key) + 16 * s, h);
    const Rect cap{r.x + 8 * s, r.y + (r.h - h) * 0.5f, kw, h};
    b.Rect(cap.x, cap.y, cap.w, cap.h, L.knobColor.a > 0 ? L.knobColor : Color{1, 1, 1, 0.92f}, L.knobCorner < 0 ? h * 0.5f : std::min(L.knobCorner * s, h * 0.5f));
    UILook plain = L; // dark letters on the light cap
    plain.textOutlineWidth = 0;
    plain.textShadowColor.a = 0;
    paint.Text(plain, s, e.fontSize, P(cap), key, UITextAlign::Center, {0.08f, 0.09f, 0.12f, 1});
    paint.Text(L, s, e.fontSize, {cap.x + cap.w + 8 * s, r.y, r.w - cap.w - 16 * s, r.h}, label, UITextAlign::Left, e.textColor);
  }
}

void GameUI::DrawTooltip(const Rect& view) {
  UIPaint& paint = *paint_;
  for (const Item& i : layout_) {
    if (i.object != hintOn_ || !i.help || i.help->tooltip.empty() || time_ - hintSince_ < i.help->delay) continue;
    UIElement tip;
    tip.kind = UIKind::Panel;
    UILook look;
    UIMotion unused;
    if (i.styleName) styles_->Apply(*i.styleName, "tooltip", assets, tip, look, unused);
    const Color back = tip.color.a > 0 ? tip.color : Color{0.04f, 0.05f, 0.07f, 0.96f};
    if (look.outlineWidth <= 0 && !i.styleName) look.outlineWidth = 1, look.outlineColor = {1, 1, 1, 0.25f};
    const float s = i.scale, size = 24.f, pad = 14 * s;
    const float w = paint.Width(look, s, size, i.help->tooltip) + 2 * pad, h = size * s * 1.9f;
    const bool pointer = In(i.hit, mouseX_, mouseY_);
    float x = pointer ? mouseX_ + 14 * s : i.r.x, y = pointer ? mouseY_ + 20 * s : i.r.y + i.r.h + 6 * s;
    x = std::clamp(x, view.x, std::max(view.x + view.w - w, view.x));
    if (y + h > view.y + view.h) y = i.r.y - h - 6 * s;
    paint.Box(look, s, {x, y, w, h}, back, std::min(tip.cornerRadius, 10.f) * s);
    paint.Text(look, s, size, {x, y, w, h}, i.help->tooltip, UITextAlign::Center, tip.textColor);
  }
}

std::vector<std::string> GameUI::Cut(const Rect& view) const {
  std::vector<std::string> out;
  for (const Item& i : layout_) {
    const UIElement& e = *i.v;
    if (i.clipped || i.alpha <= 0 || i.leaving) continue; // inside a scrolling view: cut on purpose
    if (i.r.x < view.x - 1 || i.r.y < view.y - 1 || i.r.x + i.r.w > view.x + view.w + 1 || i.r.y + i.r.h > view.y + view.h + 1) {
      out.push_back(i.object + " outside");
      continue;
    }
    const bool words = e.kind == UIKind::Text || e.kind == UIKind::Button || e.kind == UIKind::Toggle;
    for (size_t a = 0; words && a < e.text.size();) {
      size_t n = e.text.find('\n', a);
      if (n == std::string::npos) n = e.text.size();
      if (paint_->Width(*i.look, i.scale, e.fontSize, e.text.substr(a, n - a)) > i.r.w + 1) out.push_back(i.object + " text");
      a = n + 1;
    }
  }
  return out;
}

void GameUI::Blur(const Item& i, float radius) {
  if (!backdrop.texture.Valid() || backdrop.area.w <= 0 || backdrop.area.h <= 0) return;
  const Rect& a = backdrop.area;
  float u0 = (i.r.x - a.x) / a.w, u1 = (i.r.x + i.r.w - a.x) / a.w, v0 = (i.r.y - a.y) / a.h, v1 = (i.r.y + i.r.h - a.y) / a.h;
  if (backdrop.flip) v0 = 1 - v0, v1 = 1 - v1;
  const float r = radius * i.scale;
  float rr[4];
  UIPaint::Radii(*i.look, i.e->cornerRadius * i.scale, i.scale, rr);
  paint_->batch->Blurred(i.r.x, i.r.y, i.r.w, i.r.h, backdrop.texture, u0, v0, u1, v1, r / a.w, r / a.h, std::max(rr[0], 0.f));
}

} // namespace bdg

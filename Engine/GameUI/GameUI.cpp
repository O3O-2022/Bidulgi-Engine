#include "GameUI/GameUI.h"
#include "GameUI/GameUIComponents.h"
#include "Input/InputActions.h"
#include "Scripting/GameSettings.h"
#include "GameUI/UIPaint.h"
#include "GameUI/UIRuntime.h"
#include "GameUI/UIStyle.h"
#include "Core/Log.h"
#include "Render2D/Batch2D.h"
#include "Scene/Scene.h"
#include "Text/Font.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <filesystem>
#include <string_view>

namespace bdg {
using uistyle::Shade;
using uistyle::kAccent;
using uistyle::kBarFill;
using uistyle::kButtonFill;
using uistyle::kFieldFill;
namespace {
bool Inside(const GameUI::Rect& r, float x, float y) { return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h; }
bool IsControl(UIKind k) {
  return k == UIKind::Button || k == UIKind::Toggle || k == UIKind::Slider || k == UIKind::InputField || k == UIKind::Dropdown ||
         k == UIKind::Tabs || k == UIKind::Expander || k == UIKind::Split || k == UIKind::ScrollBar || k == UIKind::SpinBox ||
         k == UIKind::RangeSlider || k == UIKind::TextArea || k == UIKind::RadioGroup || k == UIKind::Selector || k == UIKind::KeyBind ||
         k == UIKind::Joystick || k == UIKind::ListView || k == UIKind::TileView || k == UIKind::TreeView || k == UIKind::Menu ||
         k == UIKind::Dialog || k == UIKind::Hints;
}
void PopUtf8(std::string& s) { // removes the last UTF-8 character
  if (s.empty()) return;
  size_t n = s.size() - 1;
  while (n > 0 && ((unsigned char)s[n] & 0xC0) == 0x80) --n;
  s.erase(n);
}
bool Scrolls(UIKind k) { return k == UIKind::ScrollView || k == UIKind::ListView || k == UIKind::TileView || k == UIKind::TreeView; }
float Ease(UIEase e, float x) {
  x = std::clamp(x, 0.f, 1.f);
  switch (e) {
    case UIEase::InOut: return x * x * (3 - 2 * x);
    case UIEase::Back: { // overshoots, then settles
      const float c = 1.70158f, u = x - 1;
      return 1 + (c + 1) * u * u * u + c * u * u;
    }
    case UIEase::Linear: return x;
    default: return 1 - (1 - x) * (1 - x) * (1 - x);
  }
}
GameUI::Rect Scaled(const GameUI::Rect& r, float k) { // about its centre
  return {r.x + r.w * (1 - k) * 0.5f, r.y + r.h * (1 - k) * 0.5f, r.w * k, r.h * k};
}
void Toward(float& v, bool on, float step) { v = on ? std::min(v + step, 1.f) : std::max(v - step, 0.f); }
} // namespace

float GameUI::Anim::Presence(const UIMotion& m) const {
  const float d = std::max(m.duration, 1e-4f);
  if (hiding) return std::clamp(from - out / d, 0.f, 1.f);
  if (m.appear == UIAnim::None) return 1.f;
  return std::clamp((t - m.delay) / d, 0.f, 1.f);
}

// The element's motion state, moved on by this Draw's time. null: hidden and gone.
GameUI::Anim* GameUI::Move(const std::string& id, const UIElement& e, const UIMotion& m) {
  auto it = anims_.find(id);
  if (it != anims_.end() && it->second.seen + 1 < frame_) { // it was not on screen: from the start again
    anims_.erase(it);
    it = anims_.end();
  }
  if (it == anims_.end()) {
    if (!e.visible) return nullptr;
    it = anims_.emplace(id, Anim{}).first;
  }
  Anim& a = it->second;
  const float value = std::clamp(e.value, 0.f, 1.f);
  const size_t words = std::hash<std::string>{}(e.text);
  if (!a.started) {
    a.text = words;
    a.raw = e.value;
    a.started = true;
    a.shown = a.start = a.target = a.ghost = a.ghostFrom = value;
  }
  const bool fresh = a.seen != frame_; // one step per Draw
  const float dt = stepping_ && fresh ? dt_ * (m.unscaledTime ? 1.f : std::max(gameSpeed, 0.f)) : 0.f;
  if (stepping_) a.seen = frame_;
  else if (a.seen == 0) a.seen = frame_ - 1; // first met by Input: still new for the next Draw
  if (!e.visible) {
    if (m.disappear == UIAnim::None) {
      anims_.erase(it);
      return nullptr;
    }
    if (!a.hiding) {
      a.from = a.Presence(m);
      a.hiding = true;
      a.out = 0;
    } else {
      a.out += dt;
    }
    if (a.Presence(m) <= 0) {
      anims_.erase(it);
      return nullptr;
    }
  } else if (a.hiding) { // shown again on the way out: from where it is
    a.t = m.delay + a.Presence(m) * m.duration;
    a.hiding = false;
  } else {
    a.t += dt;
  }
  const float step = m.stateTime > 0 ? dt / m.stateTime : 1.f;
  if (dt > 0 || m.stateTime <= 0) {
    Toward(a.hover, e.hovered, step);
    Toward(a.press, e.pressed, step);
    Toward(a.select, id == navFocus_ || id == focused_ || id == openList_, step);
    Toward(a.off, !e.interactable, step);
  }
  if (value != a.target) { // a new value: the bar heads there; a loss restarts the ghost's wait
    if (value < a.target) {
      a.ghostFrom = a.ghost;
      a.wait = m.ghostDelay;
      a.ghostT = 0;
    }
    a.start = a.shown;
    a.target = value;
    a.valueT = 0;
  }
  if (words != a.text || e.value != a.raw) a.bumpT = 0;
  if (e.value < a.raw) a.shakeT = 0;
  a.text = words;
  a.raw = e.value;
  a.bumpT += dt;
  a.shakeT += dt;
  a.valueT += dt;
  a.shown = m.valueTime > 0 ? a.start + (a.target - a.start) * Ease(UIEase::Out, a.valueT / m.valueTime) : a.target;
  if (!m.ghost || a.target >= a.ghost) {
    a.ghost = a.ghostFrom = a.target;
    a.wait = 0;
  } else {
    float left = dt - a.wait; // the part of this step after the wait ran out
    a.wait = std::max(a.wait - dt, 0.f);
    if (left > 0) a.ghostT += left;
    const float k = m.ghostTime > 0 ? std::clamp(a.ghostT / m.ghostTime, 0.f, 1.f) : (a.wait > 0 ? 0.f : 1.f);
    a.ghost = a.ghostFrom + (a.target - a.ghostFrom) * k;
  }
  return &a;
}

GameUI::GameUI() : styles_(std::make_unique<UIStyles>()), paint_(std::make_unique<UIPaint>()) {}
GameUI::~GameUI() = default;
int GameUI::StyleLoads() const { return styles_->Loads(); }

void GameUI::Layout(Scene& scene, const Rect& view) {
  layout_.clear();
  styled_.clear();
  styledLooks_.clear();
  styledMotions_.clear();
  struct Canvas { std::vector<Item> items; int order; size_t index; };
  std::vector<Canvas> canvases;
  std::string canvasId;
  // children of a canvas (or of an element), placed inside `parent`; inside scroll views they are shifted by its
  // scroll and clipped to it
  struct Fade { float alpha = 1; bool leaving = false; const std::string* style = nullptr; const UIElement* group = nullptr; float clipRadius = 0; bool modal = false; }; // style: the nearest UILook.style above
  auto place = [&](auto&& self, const SceneObject& o, const Rect& parent, float s, bool clipped, const Rect& clip, Fade fade, std::vector<Item>& out) -> float {
    float bottom = 0; // the lowest child edge below the parent's top (reference pixels): a scroll view's content height
    const UIElement* group = fade.group; // the element whose children these are, as styled
    const UILayout layout = group ? group->layout : UILayout::None;
    float cursor = 0; // layout: where the next child goes (reference pixels from the padded edge)
    int slot = 0;     // grid: the next cell
    int nth = -1;     // which element child this is (switcher pages, split sides)
    float wrapY = 0, rowH = 0; // wrap: the row's top and height
    for (const std::string& id : o.children) {
      SceneObject* c = scene.Find(id);
      if (!c) continue;
      Component* comp = c->Find("UIElement");
      if (!comp) { // a plain grouping object: no layout of its own
        Fade plain = fade;
        plain.group = nullptr;
        bottom = std::max(bottom, self(self, *c, parent, s, clipped, clip, plain, out));
        continue;
      }
      auto* e = static_cast<UIElement*>(comp->data);
      const Component* lc = c->Find("UILook");
      const UILook* look = lc ? static_cast<const UILook*>(lc->data) : &PlainLook();
      const Component* mc = c->Find("UIMotion");
      const UIMotion* motion = mc ? static_cast<const UIMotion*>(mc->data) : nullptr;
      UIElement* v = e;
      Fade below = fade;
      if (!look->style.empty()) below.style = &look->style;
      if (below.style) { // a style: copies that take its values where the element says nothing
        UIElement copy = *e;
        UILook l = *look;
        UIMotion m = motion ? *motion : UIMotion{};
        const int took = styles_->Apply(*below.style, look->styleClass, assets, copy, l, m);
        if (took & 1) v = &styled_.emplace_back(std::move(copy));
        if (took & 2) look = &styledLooks_.emplace_back(std::move(l));
        if (took & 4) motion = &styledMotions_.emplace_back(std::move(m));
      }
      if (!animate) motion = nullptr;
      const Anim* anim = motion ? Move(c->id, *e, *motion) : nullptr;
      if (!e->visible && !anim) continue; // hidden with its children
      ++nth;
      const UIKind holder = group ? group->kind : UIKind::Panel;
      if ((holder == UIKind::Switcher || holder == UIKind::Tabs) && nth != (int)std::lround(group->value)) continue; // one page at a time
      if (holder == UIKind::Split && nth > 1) continue;
      Rect r;
      const bool laidOut = layout != UILayout::None;
      if (holder == UIKind::Split) { // two sides, `value` of the space to the first; a gap for the divider
        const float gap = 10 * s, cut = std::clamp(group->value, 0.05f, 0.95f);
        if (layout == UILayout::Vertical) {
          const float top = (parent.h - gap) * cut;
          r = nth == 0 ? Rect{parent.x, parent.y, parent.w, top} : Rect{parent.x, parent.y + top + gap, parent.w, parent.h - top - gap};
        } else {
          const float left = (parent.w - gap) * cut;
          r = nth == 0 ? Rect{parent.x, parent.y, left, parent.h} : Rect{parent.x + left + gap, parent.y, parent.w - left - gap, parent.h};
        }
      } else if (layout == UILayout::Overlay) { // every child over the whole of it
        const float pad = group->padding * s;
        r = {parent.x + pad, parent.y + pad, parent.w - 2 * pad, parent.h - 2 * pad};
      } else if (layout == UILayout::Wrap) { // a row, then the next when it is full
        const float pad = group->padding, gap = group->spacing, inner = parent.w / std::max(s, 1e-6f) - 2 * pad;
        if (cursor > 0 && cursor + v->size.x > inner + 0.5f) {
          wrapY += rowH + gap;
          cursor = rowH = 0;
        }
        r = {parent.x + (pad + cursor) * s, parent.y + (pad + wrapY) * s, v->size.x * s, v->size.y * s};
        cursor += v->size.x + gap;
        rowH = std::max(rowH, v->size.y);
      } else if (laidOut) { // the parent's layout group places it
        const float pad = group->padding, gap = group->spacing;
        if (layout == UILayout::Horizontal) {
          r = {parent.x + (pad + cursor) * s, parent.y + pad * s, v->size.x * s, v->size.y * s};
          cursor += v->size.x + gap;
        } else if (layout == UILayout::Vertical) {
          const float h = v->kind == UIKind::Expander && v->value < 0.5f ? v->fontSize * 1.8f : v->size.y; // shut: its header
          r = {parent.x + pad * s, parent.y + (pad + cursor) * s, v->size.x * s, h * s};
          cursor += h + gap;
        } else { // grid: as many cells across as fit
          const Vec2 cell{std::max(group->cellSize.x, 1.f), std::max(group->cellSize.y, 1.f)};
          const int cols = std::max(1, (int)std::floor((parent.w / std::max(s, 1e-6f) - 2 * pad + gap) / (cell.x + gap)));
          const int col = slot % cols, row = slot / cols;
          r = {parent.x + (pad + col * (cell.x + gap)) * s, parent.y + (pad + row * (cell.y + gap)) * s, cell.x * s, cell.y * s};
          ++slot;
        }
      } else if (v->anchor == UIAnchor::Stretch) {
        r = {parent.x + v->position.x * s, parent.y + v->position.y * s, parent.w - (v->position.x + v->size.x) * s,
             parent.h - (v->position.y + v->size.y) * s};
      } else {
        const int a = (int)v->anchor;
        const float ax = (a % 3) * 0.5f, ay = (a / 3) * 0.5f;
        r.w = v->size.x * s;
        r.h = v->size.y * s;
        r.x = parent.x + ax * parent.w + v->position.x * s - ax * r.w;
        r.y = parent.y + ay * parent.h + v->position.y * s - ay * r.h;
      }
      const Component* fc = c->Find("UIFit");
      const UIFit* fit = fc ? static_cast<const UIFit*>(fc->data) : nullptr;
      const Component* rc = c->Find("UIRange");
      const UIRange* range = rc ? static_cast<const UIRange*>(rc->data) : nullptr;
      const Component* pc = c->Find("UIPress");
      const UIPress* press = pc ? static_cast<const UIPress*>(pc->data) : nullptr;
      const Component* ic = c->Find("UIList");
      const UIList* list = ic ? static_cast<const UIList*>(ic->data) : nullptr;
      const Component* hc = c->Find("UIHint");
      const UIHint* help = hc ? static_cast<const UIHint*>(hc->data) : nullptr;
      if (fit) {
        if (fit->safeArea) {
          const float x0 = std::max(r.x, view.x + safeInset[0]), y0 = std::max(r.y, view.y + safeInset[1]);
          const float x1 = std::min(r.x + r.w, view.x + view.w - safeInset[2]), y1 = std::min(r.y + r.h, view.y + view.h - safeInset[3]);
          r = {x0, y0, std::max(x1 - x0, 0.f), std::max(y1 - y0, 0.f)};
        }
        if (fit->aspect > 0 && r.h > 0) { // the largest of that ratio inside, centred
          const float w = std::min(r.w, r.h * fit->aspect), h = w / fit->aspect;
          r = {r.x + (r.w - w) * 0.5f, r.y + (r.h - h) * 0.5f, w, h};
        }
        float w = r.w, h = r.h;
        if (fit->minSize.x > 0) w = std::max(w, fit->minSize.x * s);
        if (fit->minSize.y > 0) h = std::max(h, fit->minSize.y * s);
        if (fit->maxSize.x > 0) w = std::min(w, fit->maxSize.x * s);
        if (fit->maxSize.y > 0) h = std::min(h, fit->maxSize.y * s);
        r = {r.x + (r.w - w) * 0.5f, r.y + (r.h - h) * 0.5f, w, h};
      }
      bottom = std::max(bottom, (r.y + r.h - parent.y) / std::max(s, 1e-6f));
      Fade mine = below;
      Rect hit = r;
      float k = 1;
      if (anim) {
        const UIMotion& m = *motion;
        const float p = anim->Presence(m);
        if (p < 1) {
          const UIAnim kind = anim->hiding ? m.disappear : m.appear;
          const float at = Ease(m.ease, p), away = (1 - at) * m.distance * s;
          if (kind != UIAnim::None) mine.alpha *= std::clamp(at, 0.f, 1.f);
          if (kind == UIAnim::FromLeft) r.x -= away;
          if (kind == UIAnim::FromRight) r.x += away;
          if (kind == UIAnim::FromTop) r.y -= away;
          if (kind == UIAnim::FromBottom) r.y += away;
          if (kind == UIAnim::Pop) {
            k = 0.6f + 0.4f * Ease(UIEase::Back, p);
            r = Scaled(r, k);
          }
          hit = r;
        }
        if (anim->hiding) mine.leaving = true;
        if (m.shake > 0 && anim->shakeT < 0.3f) { // dies away over 0.3 s
          const float left = 1 - anim->shakeT / 0.3f;
          r.x += std::sin(anim->shakeT * 75.f) * m.shake * s * left;
          r.y += std::sin(anim->shakeT * 57.f) * m.shake * 0.5f * s * left;
        }
        float size = 1 + (m.hoverScale - 1) * anim->hover;
        if (m.bump > 0 && anim->bumpT < 0.22f) size *= 1 + m.bump * (1 - Ease(UIEase::Out, anim->bumpT / 0.22f));
        size += (m.selectedScale - size) * anim->select;
        size += (m.pressedScale - size) * anim->press;
        r = Scaled(r, size);
        k *= size;
      }
      out.push_back({c->id, e, v, look, r, s * k, 0, o.id, canvasId, parent, clipped, clip, 0, laidOut,
                     hit, mine.alpha, mine.leaving, motion, anim, fit, range, press, list, help, fade.modal || v->kind == UIKind::Dialog, false, fade.clipRadius, r});
      const size_t self_ = out.size() - 1;
      mine.group = v;
      out[self_].styleName = below.style;
      mine.modal = out[self_].modal;
      if (list && Scrolls(v->kind) && v->kind != UIKind::ScrollView) { // a list's content: its rows
        const ListCache& lc2 = ListFor(c->id, *list);
        const int cols = v->kind == UIKind::TileView ? std::max(1, (int)(v->size.x / std::max(list->tileWidth, 1.f))) : 1;
        out[self_].contentH = std::ceil((float)lc2.shown.size() / (float)cols) * list->itemHeight;
      }
      // a cell or page of a container: a shadow that only the style gave is left out
      out[self_].flat = holder == UIKind::Split || holder == UIKind::Tabs || holder == UIKind::Switcher || holder == UIKind::Expander;
      if (out[self_].flat && lc && static_cast<const UILook*>(lc->data)->shadowColor.a > 0) out[self_].flat = false;
      float cs = s * k; // what the children are laid out with
      Rect area = r;    // and where
      if (v->kind == UIKind::Tabs || v->kind == UIKind::Expander) { // a header on top, the content below
        const float head = std::min(v->fontSize * 1.8f * cs, r.h);
        out[self_].head = {r.x, r.y, r.w, head};
        out[self_].hit = hit;
        area = {r.x, r.y + head, r.w, r.h - head};
        if (v->kind == UIKind::Expander && v->value < 0.5f) continue;
      }
      const Vec2 design = !fit || !fit->scaleContent ? Vec2{0, 0} : fit->designSize.x > 0 && fit->designSize.y > 0 ? fit->designSize : v->size;
      if (design.x > 0 && design.y > 0) { // laid out in the design size, scaled into its place
        const float to = std::min(area.w / (design.x * cs), area.h / (design.y * cs));
        const float w = design.x * cs * to, h = design.y * cs * to;
        area = {area.x + (area.w - w) * 0.5f, area.y + (area.h - h) * 0.5f, w, h};
        cs *= to;
      }
      bool inClip = clipped;
      Rect cut = clip;
      if (fit && fit->mask) { // children cut to its shape
        cut = area;
        if (clipped) {
          const float x0 = std::max(cut.x, clip.x), y0 = std::max(cut.y, clip.y), x1 = std::min(cut.x + cut.w, clip.x + clip.w), y1 = std::min(cut.y + cut.h, clip.y + clip.h);
          cut = {x0, y0, std::max(x1 - x0, 0.f), std::max(y1 - y0, 0.f)};
        }
        inClip = true;
        mine.clipRadius = std::min(v->cornerRadius * cs, std::min(cut.w, cut.h) * 0.5f);
      }
      if (v->kind == UIKind::ScrollView) { // the content moves up by the scroll and is cut at the view's edges
        Rect inner = area;
        inner.x -= e->scroll.x * cs;
        inner.y -= e->scroll.y * cs;
        Rect cl = area;
        if (clipped) { // inside another scroll view: both
          const float x0 = std::max(cl.x, clip.x), y0 = std::max(cl.y, clip.y), x1 = std::min(cl.x + cl.w, clip.x + clip.w), y1 = std::min(cl.y + cl.h, clip.y + clip.h);
          cl = {x0, y0, std::max(x1 - x0, 0.f), std::max(y1 - y0, 0.f)};
        }
        const float h = self(self, *c, inner, cs, true, cl, mine, out);
        out[self_].contentH = h;
      } else {
        self(self, *c, area, cs, inClip, cut, mine, out);
      }
    }
    return bottom;
  };
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    if (Component* cc = o->Find("UICanvas")) {
      const auto* cv = static_cast<const UICanvas*>(cc->data);
      if (!cv->visible) continue;
      const float sx = view.w / std::max(cv->referenceSize.x, 1.f), sy = view.h / std::max(cv->referenceSize.y, 1.f);
      const float m = std::clamp(cv->matchHeight, 0.f, 1.f), s = sx + (sy - sx) * m;
      Canvas c{{}, cv->order, canvases.size()};
      canvasId = o->id;
      Fade top;
      if (const Component* lc = o->Find("UILook"); lc && !static_cast<const UILook*>(lc->data)->style.empty()) top.style = &static_cast<const UILook*>(lc->data)->style;
      place(place, *o, view, s, false, Rect{}, top, c.items);
      canvases.push_back(std::move(c));
      continue; // a canvas inside a canvas is not supported: its children belong to it
    }
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
  }
  std::stable_sort(canvases.begin(), canvases.end(), [](const Canvas& a, const Canvas& b) { return a.order < b.order; });
  for (Canvas& c : canvases)
    for (Item& i : c.items) layout_.push_back(std::move(i));
  // dialogs on top of everything
  std::stable_partition(layout_.begin(), layout_.end(), [](const Item& i) { return !i.modal; });
  // input goes to a dialog alone, else to the topmost menu canvas (closeOnBack) and what is over it
  bool modal = false;
  for (const Item& i : layout_) modal = modal || i.modal;
  size_t from = 0;
  for (size_t k = 0; k < layout_.size(); ++k) {
    SceneObject* canvas = scene.Find(layout_[k].canvas);
    Component* cc = canvas ? canvas->Find("UICanvas") : nullptr;
    if (cc && static_cast<const UICanvas*>(cc->data)->closeOnBack && (k == 0 || layout_[k - 1].canvas != layout_[k].canvas)) from = k;
  }
  for (size_t k = 0; k < layout_.size(); ++k) layout_[k].shut = modal ? !layout_[k].modal : k < from;
}

std::vector<std::string> GameUI::Options(const UIElement& e) const {
  std::vector<std::string> out;
  for (size_t a = 0; a <= e.options.size();) {
    size_t n = e.options.find('|', a);
    if (n == std::string::npos) n = e.options.size();
    if (n > a) out.push_back(e.options.substr(a, n - a));
    a = n + 1;
  }
  return out;
}

const GameUI::Item* GameUI::Hit(float x, float y, bool controlsOnly) const {
  const Item* top = nullptr; // the last drawn (topmost) under the point
  for (const Item& i : layout_)
    if (!i.leaving && !i.shut && i.alpha > 0 && Inside(i.hit, x, y) && (!i.clipped || Inside(i.clip, x, y)) && (!controlsOnly || ((IsControl(i.e->kind) || (i.e->kind == UIKind::RichText && i.list)) && i.e->interactable))) top = &i;
  return top;
}

bool GameUI::DropdownRow(const std::string& id, int index, Rect& out) const {
  if (id != openList_) return false;
  for (const Item& i : layout_)
    if (i.object == id) {
      const int n = (int)Options(*i.e).size();
      if (index < 0 || index >= n) return false;
      out = {i.r.x, i.r.y + i.r.h * (float)(index + 1), i.r.w, i.r.h};
      return true;
    }
  return false;
}

void GameUI::Input(Scene& scene, const Rect& view, const Pointer& p) {
  Layout(scene, view);
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  const float dtIn = fixedDt >= 0 ? fixedDt : lastInput_ > 0 ? (float)std::min(now - lastInput_, 0.1) : 0.f;
  lastInput_ = now;
  const bool pressed = p.down && !wasDown_, released = !p.down && wasDown_;
  if (!capture_.empty()) { // a KeyBind waits: nothing else happens until a key (or Escape) arrives
    Capture(scene);
    wasDown_ = p.down;
    pressedOn_.clear();
    return;
  }
  for (const Item& i : layout_) {
    i.e->hovered = i.e->pressed = false;
    i.e->focused = i.object == focused_;
    i.e->open = i.object == openList_;
  }
  mouseX_ = p.x, mouseY_ = p.y;
  if (!openList_.empty() && (p.navY || p.activate || p.back)) { // an open list by keys / pad
    for (const Item& i : layout_)
      if (i.object == openList_) {
        const int n = (int)Options(*i.e).size();
        if (p.navY) picked_ = std::clamp(picked_ + p.navY, 0, std::max(n - 1, 0));
        if (p.activate && n > 0) {
          i.e->value = (float)picked_;
          ++i.e->clicks;
          ++clicks_;
        }
        if (p.activate || p.back) openList_.clear();
      }
    wasDown_ = p.down;
    return;
  }
  if (p.back) { // a dialog answers -1; else the topmost menu canvas asks to be closed
    const Item* dialog = nullptr;
    for (const Item& i : layout_)
      if (i.e->kind == UIKind::Dialog && !i.leaving) dialog = &i;
    if (dialog) {
      dialog->e->value = -1;
      ++dialog->e->clicks;
      dialog->e->visible = false;
    } else {
      UICanvas* top = nullptr;
      for (const Item& i : layout_) {
        SceneObject* canvas = scene.Find(i.canvas);
        Component* cc = canvas ? canvas->Find("UICanvas") : nullptr;
        if (cc && static_cast<UICanvas*>(cc->data)->closeOnBack) top = static_cast<UICanvas*>(cc->data);
      }
      if (top) top->backRequested = true;
      else
        for (const Item& i : layout_) {
          SceneObject* canvas = scene.Find(i.canvas);
          Component* cc = canvas ? canvas->Find("UICanvas") : nullptr;
          if (cc && !static_cast<UICanvas*>(cc->data)->backOpens.empty()) {
            static_cast<UICanvas*>(cc->data)->openRequested = true;
            break;
          }
        }
    }
    focused_.clear();
  }
  // an open dropdown list is on top of everything: a press picks a row or closes it
  if (!openList_.empty() && pressed) {
    const Item* dd = nullptr;
    for (const Item& i : layout_)
      if (i.object == openList_) dd = &i;
    openList_.clear();
    if (dd) {
      dd->e->open = false;
      const int n = (int)Options(*dd->e).size();
      for (int k = 0; k < n; ++k) {
        const Rect row{dd->r.x, dd->r.y + dd->r.h * (float)(k + 1), dd->r.w, dd->r.h}; // as DropdownRow
        if (Inside(row, p.x, p.y)) {
          dd->e->value = (float)k;
          ++dd->e->clicks;
          ++clicks_;
          LogInfo("ui: {} chose {}", scene.Find(dd->object) ? scene.Find(dd->object)->name : dd->object, k);
          wasDown_ = p.down;
          pressedOn_.clear();
          return;
        }
      }
      if (Inside(dd->r, p.x, p.y)) { // a press on the dropdown itself closes it
        wasDown_ = p.down;
        pressedOn_.clear();
        return;
      }
    }
  }
  const Item* top = Hit(p.x, p.y, true);
  if (top) top->e->hovered = true;
  if (pressed) {
    pressedOn_ = top ? top->object : std::string();
    if (focused_ != pressedOn_) focused_.clear(); // a press elsewhere ends typing
    if (top && (top->e->kind == UIKind::Slider || WidgetPress(*top, p))) sliding_ = top->object;
    // a press inside a scroll view can become a drag of its content (touch), or takes its bar
    scrolling_.clear();
    scrollMoved_ = barDrag_ = false;
    for (const Item& i : layout_)
      if (Scrolls(i.e->kind) && !i.leaving && !i.shut && Inside(i.r, p.x, p.y) && i.contentH * i.scale > i.r.h + 0.5f && sliding_.empty()) {
        scrolling_ = i.object;
        dragFrom_ = p.y;
        scrollFrom_ = i.e->scroll.y;
        barDrag_ = p.x >= i.r.x + i.r.w - 16 * i.scale;
      }
  }
  {
    const Item* help = nullptr; // hover help: the pointer's element, else the pad's
    for (const Item& i : layout_)
      if (i.help && !i.shut && !i.leaving && Inside(i.hit, p.x, p.y)) help = &i;
    if (!help)
      for (const Item& i : layout_)
        if (i.help && i.object == navFocus_) help = &i;
    const std::string on = help ? help->object : std::string();
    if (on != hintOn_) hintOn_ = on, hintSince_ = time_;
  }
  if (!scrolling_.empty() && p.down) {
    for (const Item& i : layout_)
      if (i.object == scrolling_) {
        if (std::fabs(p.y - dragFrom_) > 8 * i.scale || barDrag_) scrollMoved_ = true;
        if (scrollMoved_) {
          const float viewH = i.r.h / i.scale, most = std::max(i.contentH - viewH, 0.f);
          const float moved = (p.y - dragFrom_) / i.scale;
          i.e->scroll.y = std::clamp(scrollFrom_ + (barDrag_ ? moved * i.contentH / std::max(viewH, 1.f) : -moved), 0.f, most);
          pressedOn_.clear(); // no longer a click
        }
      }
  }
  if (!p.down) scrolling_.clear();
  if (p.down && top && top->object == pressedOn_) top->e->pressed = true;
  if (!sliding_.empty()) { // the slider follows the pointer while held
    for (const Item& i : layout_)
      if (i.object == sliding_ && i.r.w > 0) {
        if (i.e->kind == UIKind::Slider) i.e->value = std::clamp((p.x - i.r.x) / i.r.w, 0.f, 1.f);
        else WidgetDrag(i, p);
      }
    if (!p.down) sliding_.clear();
  }
  if (released) {
    if (top && top->object == pressedOn_) { // released on the control it was pressed on: a click
      if (!top->press || (top->press->holdTime <= 0 && top->press->repeatRate <= 0)) { // held buttons click in Held()
        WidgetClick(*top, p);
        Click(scene, *top);
      }
    }
    pressedOn_.clear();
  }
  if (!focused_.empty()) // typing into the focused input field
    for (const Item& i : layout_)
      if (i.object == focused_) {
        for (int k = 0; k < p.backspaces; ++k) PopUtf8(i.e->text);
        for (char ch : p.text)
          if (ch != '\r' && ch != '\n') i.e->text += ch;
        if (p.enter && i.e->kind == UIKind::TextArea) i.e->text += '\n';
        else if (p.enter) focused_.clear();
      }
  Held(scene, p, dtIn);
  if (p.wheel != 0) { // the scroll view under the pointer
    const Item* sv = nullptr;
    for (const Item& i : layout_)
      if (Scrolls(i.e->kind) && !i.shut && Inside(i.r, p.x, p.y) && (!i.clipped || Inside(i.clip, p.x, p.y))) sv = &i;
    if (sv) {
      const float viewH = sv->r.h / std::max(sv->scale, 1e-6f), maxScroll = std::max(sv->contentH - viewH, 0.f);
      sv->e->scroll.y = std::clamp(sv->e->scroll.y - p.wheel * 40.f, 0.f, maxScroll);
    }
  }
  for (const Item& i : layout_) {
    i.e->focused = i.object == focused_;
    i.e->open = i.object == openList_;
  }
  if ((p.navX || p.navY || p.activate) && focused_.empty() && (navigateAlways || UIRuntime::AnyOpen(scene) || UIRuntime::MenuUp(scene))) Navigate(scene, p);
  if (!p.down && !joystick_.empty()) { // let go: back to the middle
    for (const Item& i : layout_)
      if (i.object == joystick_) InputSystem::Instance().SetVirtualStick(i.e->options == "right" ? 1 : 0, {0, 0});
    joystick_.clear();
    joyX_ = joyY_ = 0;
  }
  wasDown_ = p.down;
}

void GameUI::Click(Scene& scene, const Item& i) {
  UIElement& e = *i.e;
  switch (e.kind) {
    case UIKind::Toggle: e.value = e.value >= 0.5f ? 0.f : 1.f; break;
    case UIKind::InputField:
    case UIKind::TextArea: focused_ = i.object; break;
    case UIKind::Dropdown:
    case UIKind::Menu:
      openList_ = i.object;
      picked_ = e.kind == UIKind::Menu ? 0 : (int)std::lround(e.value);
      if (e.kind == UIKind::Menu) return; // the click is the choice, not the opening
      break;
    case UIKind::KeyBind:
      capture_ = i.object;
      InputSystem::Instance().BeginCapture();
      break;
    default: break;
  }
  ++e.clicks;
  ++clicks_;
  LogInfo("ui: {} clicked", scene.Find(i.object) ? scene.Find(i.object)->name : i.object);
}

void GameUI::Capture(Scene& scene) {
  InputSystem& in = InputSystem::Instance();
  if (in.Capturing()) return;
  const std::string key = in.Captured(); // "" after Escape
  for (const Item& i : layout_)
    if (i.object == capture_ && !key.empty()) {
      std::string why;
      if (!GameSettings::Instance().SetBindings(i.e->text, {key}, &why)) LogWarn("ui: {}: {}", scene.Find(i.object) ? scene.Find(i.object)->name : i.object, why);
      else ++i.e->clicks;
    }
  capture_.clear();
}

// Repeating and hold-to-confirm buttons, and the spin box's - / + while held.
void GameUI::Held(Scene& scene, const Pointer& p, float dt) {
  const Item* at = nullptr;
  for (const Item& i : layout_) {
    const bool pointer = p.down && i.object == pressedOn_ && i.e->hovered;
    const bool keys = p.activateHeld && i.object == navFocus_ && i.press;
    const bool holds = (i.press && (i.press->holdTime > 0 || i.press->repeatRate > 0)) || i.e->kind == UIKind::SpinBox;
    if (holds && (pointer || keys) && i.e->interactable && !i.leaving) {
      at = &i;
      break;
    }
  }
  if (!at) {
    held_.clear();
    heldFor_ = 0;
    repeats_ = 0;
    return;
  }
  const bool first = held_ != at->object;
  if (first) {
    held_ = at->object;
    heldFor_ = 0;
    repeats_ = 0;
  } else {
    heldFor_ += dt;
  }
  if (at->press && at->press->holdTime > 0) { // confirm: one click once held long enough
    if (heldFor_ >= at->press->holdTime && repeats_ == 0) {
      repeats_ = 1;
      Click(scene, *at);
    }
    return;
  }
  const float rate = at->press ? at->press->repeatRate : 10.f, delay = at->press ? at->press->repeatDelay : 0.4f;
  const int due = 1 + (heldFor_ >= delay && rate > 0 ? 1 + (int)((heldFor_ - delay) * rate) : 0);
  for (; repeats_ < due; ++repeats_) {
    if (at->e->kind == UIKind::SpinBox) SpinStep(*at, p);
    else Click(scene, *at);
  }
}

// Keyboard / gamepad navigation: the arrows move the focus to the nearest control in that direction, Enter / Space / A
// presses it. A focused slider takes left / right as changes. The first press of any of them focuses the first control.
void GameUI::Navigate(Scene& scene, const Pointer& p) {
  for (const Item& i : layout_)
    if (i.e->kind == UIKind::Dialog && !i.leaving && navFocus_ != i.object) {
      bool inside = false;
      for (const Item& k : layout_)
        inside = inside || (k.object == navFocus_ && k.modal);
      if (!inside) navFocus_ = i.object, picked_ = 0;
    }
  auto focusable = [](const Item& i) {
    const UIElement& e = *i.e;
    const bool control = IsControl(e.kind) || (e.kind == UIKind::RichText && i.list);
    return control && !i.leaving && !i.shut && e.visible && e.interactable && e.navigable && i.r.w > 0 && i.r.h > 0;
  };
  const Item* cur = nullptr;
  for (const Item& i : layout_)
    if (i.object == navFocus_ && focusable(i)) cur = &i;
  if (!cur) {
    for (const Item& i : layout_)
      if (focusable(i)) { cur = &i; break; }
    navFocus_ = cur ? cur->object : std::string();
    return; // the first press only shows where the focus is
  }
  UIElement& e = *cur->e;
  if (p.activate) {
    if (cur->press && cur->press->holdTime > 0) return; // held: Held() counts the time
    if (e.kind == UIKind::Expander) e.value = e.value >= 0.5f ? 0.f : 1.f;
    if (e.kind == UIKind::RangeSlider) upperKnob_ = !upperKnob_;
    if (e.kind == UIKind::Dialog) {
      e.value = (float)picked_;
      e.visible = false;
    }
    Click(scene, *cur);
    return;
  }
  if (WidgetNav(*cur, p)) return;
  if (e.kind == UIKind::Slider && p.navX != 0) {
    e.value = std::clamp(e.value + (float)p.navX * 0.05f, 0.f, 1.f);
    return;
  }
  const float cx = cur->r.x + cur->r.w * 0.5f, cy = cur->r.y + cur->r.h * 0.5f;
  const Item* best = nullptr;
  float bestScore = 1e30f;
  for (const Item& i : layout_) {
    if (&i == cur || !focusable(i)) continue;
    const float dx = i.r.x + i.r.w * 0.5f - cx, dy = i.r.y + i.r.h * 0.5f - cy;
    const float along = p.navX ? dx * (float)p.navX : dy * (float)p.navY, across = std::fabs(p.navX ? dy : dx);
    if (along <= 1.f) continue;               // not in that direction
    const float score = along + 2.f * across; // near and in line first
    if (score < bestScore) { bestScore = score; best = &i; }
  }
  if (best) navFocus_ = best->object;
}

void GameUI::Draw(Scene& scene, Batch2D& b, Font* font, RHI& rhi, const Rect& view, const std::string& assetsDir) {
  ++frame_;
  const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  dt_ = fixedDt >= 0 ? fixedDt : lastClock_ > 0 ? (float)std::min(now - lastClock_, 0.1) : 0.f;
  lastClock_ = now;
  time_ += dt_ * (animate ? 1.f : 0.f);
  if (!animate) anims_.clear();
  assets = assetsDir;
  UIStyles::SetAssetsDir(assetsDir);
  stepping_ = true;
  Layout(scene, view);
  stepping_ = false;
  if (layout_.empty()) return;
  b.PushClip(view.x, view.y, view.w, view.h);
  UIPaint& paint = *paint_;
  paint.Begin(b, font, rhi, assetsDir);
  auto radii = [](const Item& i, float radius, float out[4]) { UIPaint::Radii(*i.look, radius, i.scale, out); };
  auto box = [&](const Item& i, const Rect& r, Color fill, float radius, float border = 0.f, Color borderColor = {0, 0, 0, 0}, float shade = 1.f) {
    paint.Box(*i.look, i.scale, {r.x, r.y, r.w, r.h}, fill, radius, border, borderColor, shade, !i.flat);
  };
  auto picture = [&](const Item& i, const std::string& path, const Rect& r, Color tint) {
    return paint.Picture(path, {r.x, r.y, r.w, r.h}, i.e->slice, i.scale, tint);
  };
  auto textIn = [&](const Item& i, const Rect& r, const std::string& str, UITextAlign align, Color col) {
    paint.Text(*i.look, i.scale, i.e->fontSize, {r.x, r.y, r.w, r.h}, str, align, col);
  };
  auto text = [&](const Item& i, const std::string& s, UITextAlign align) { textIn(i, i.r, s, align, i.e->textColor); };

  auto progress = [&](const Item& i, float rad) {
    const UIElement& e = *i.e;
    const UILook& L = *i.look;
    const float s = i.scale, v = std::clamp(e.value, 0.f, 1.f);
    const float inset = L.fillPadding < 0 ? std::min(3 * s, i.r.h * 0.2f) : L.fillPadding * s;
    const Color back = e.color.a > 0 ? e.color : kBarFill;
    const Color white{1, 1, 1, 1};
    if (L.fillShape == UIFillShape::Radial) {
      const float cx = i.r.x + i.r.w * 0.5f, cy = i.r.y + i.r.h * 0.5f;
      float radius = std::min(i.r.w, i.r.h) * 0.5f, th = std::min(L.thickness * s, radius);
      const float start = L.arcStart * 0.01745329252f, sweep = L.arcSweep * 0.01745329252f;
      if (L.shadowColor.a > 0)
        b.Arc(cx + L.shadowOffset.x * s, cy + L.shadowOffset.y * s, radius, th, start, sweep, L.shadowColor, L.roundCaps);
      if (e.image.empty() || !picture(i, e.image, i.r, e.color.a > 0 ? e.color : white)) {
        if (L.outlineWidth > 0) {
          const float ow = std::min(L.outlineWidth * s, th > 0 ? th * 0.15f : L.outlineWidth * s); // one thin rim, outside
          b.Arc(cx, cy, radius, th, start, sweep, L.outlineColor, L.roundCaps);
          radius -= ow;
          if (th > 0) th = std::max(th - ow, 1.f);
        }
        if (L.gradient) b.Ramp(i.r.x, i.r.y, i.r.w, i.r.h, L.gradientColor, L.gradientAngle);
        b.Arc(cx, cy, radius, th, start, sweep, back, L.roundCaps);
        b.EndRamp();
      }
      const float gap = th > 0 ? std::min(inset, th * 0.08f) : inset; // the value must read
      const float fr = radius - gap, ft = th > 0 ? std::max(th - 2 * gap, 1.f) : 0.f;
      if (i.anim && i.motion->ghost && i.anim->ghost > v) b.Arc(cx, cy, fr, ft, start, sweep * i.anim->ghost, i.motion->ghostColor, L.roundCaps);
      if (L.fillGradient) b.Ramp(i.r.x, i.r.y, i.r.w, i.r.h, L.fillGradientColor, L.fillGradientAngle);
      const UIPaint::Image& img = paint.ImageFor(L.fillImage);
      if (img.t.Valid()) b.ArcImage(cx, cy, fr, ft, start, sweep * v, img.t, white);
      else b.Arc(cx, cy, fr, ft, start, sweep * v, e.fillColor, L.roundCaps);
      b.EndRamp();
      return;
    }
    if (e.image.empty() || !picture(i, e.image, i.r, e.color.a > 0 ? e.color : white)) box(i, i.r, back, rad);
    const float ghost = i.anim && i.motion->ghost ? i.anim->ghost : 0.f;
    const Rect in{i.r.x + inset, i.r.y + inset, i.r.w - 2 * inset, i.r.h - 2 * inset};
    auto portion = [&](float of) {
      Rect part = in;
      switch (L.fillShape) {
        case UIFillShape::Left: part.x += in.w * (1 - of), part.w = in.w * of; break;
        case UIFillShape::Up: part.y += in.h * (1 - of), part.h = in.h * of; break;
        case UIFillShape::Down: part.h = in.h * of; break;
        default: part.w = in.w * of; break;
      }
      return part;
    };
    if (ghost > v) { // what was just lost, behind the fill
      const Rect g = portion(ghost);
      b.Rect(g.x, g.y, g.w, g.h, i.motion->ghostColor, std::max(rad - inset, 0.f));
    }
    if (v <= 0) return;
    const Rect part = portion(v);
    if (L.fillGradient) b.Ramp(in.x, in.y, in.w, in.h, L.fillGradientColor, L.fillGradientAngle); // revealed, not squeezed
    if (!L.fillImage.empty() && paint.ImageFor(L.fillImage).t.Valid()) {
      b.PushClip(part.x, part.y, part.w, part.h);
      picture(i, L.fillImage, in, white);
      b.PopClip();
    } else if (&L == &PlainLook()) {
      b.Rect(part.x, part.y, part.w, part.h, e.fillColor, std::max(rad - inset, 0.f));
    } else {
      float rr[4];
      radii(i, rad, rr);
      for (float& k : rr) k = std::max(k - inset, 0.f);
      b.RoundRect(part.x, part.y, part.w, part.h, rr, e.fillColor);
    }
    b.EndRamp();
  };

  Item openDropdown;
  bool anyOpen = false;
  UIElement posed, openElement; // an element as its motion shows it this frame
  for (const Item& placed : layout_) {
    Item i = placed;
    i.e = i.v;
    if (const Anim* a = i.anim) {
      const UIMotion& m = *i.motion;
      posed = *i.v;
      posed.hovered = placed.e->hovered, posed.pressed = placed.e->pressed;
      if (posed.kind == UIKind::ProgressBar) posed.value = a->shown;
      const Color base = posed.color.a > 0 ? posed.color : posed.kind == UIKind::Button || posed.kind == UIKind::Dropdown ? kButtonFill : Color{1, 1, 1, posed.kind == UIKind::Image ? 1.f : 0.f};
      Color c = base;
      bool own = false;
      auto state = [&](const Color& to, float w) {
        if (to.a <= 0 || w <= 0) return;
        c = {c.r + (to.r - c.r) * w, c.g + (to.g - c.g) * w, c.b + (to.b - c.b) * w, c.a + (to.a - c.a) * w};
        own = true;
      };
      state(m.hoverColor, a->hover);
      state(m.selectedColor, a->select);
      state(m.pressedColor, a->press);
      state(m.disabledColor, a->off);
      if (own) posed.color = c;
      if (m.hoverColor.a > 0) posed.hovered = false; // its own colour: not the built-in lighter / darker
      if (m.pressedColor.a > 0) posed.pressed = false;
      if (m.disabledColor.a > 0) posed.interactable = true;
      i.e = &posed;
    }
    b.Opacity(i.alpha);
    const UIElement& e = *i.e;
    const float rad = e.cornerRadius * i.scale, s = i.scale;
    if (i.clipped) b.PushClip(i.clip.x, i.clip.y, i.clip.w, i.clip.h);
    if (i.clipRadius > 0) b.Mask(i.clip.x, i.clip.y, i.clip.w, i.clip.h, i.clipRadius);
    if (i.look->backgroundBlur > 0) Blur(i, i.look->backgroundBlur);
    switch (e.kind) {
      case UIKind::Panel:
      case UIKind::Text:
        box(i, i.r, e.color, rad);
        if (e.kind == UIKind::Panel && !e.image.empty()) picture(i, e.image, i.r, {1, 1, 1, 1});
        text(i, e.text, e.align);
        break;
      case UIKind::Image: {
        const Color tint = e.color.a > 0 ? e.color : Color{1, 1, 1, 1};
        const UILook& L = *i.look;
        const bool loaded = paint.ImageFor(e.image).t.Valid();
        if (!loaded) {
          box(i, i.r, e.color, rad);
          break;
        }
        float rr[4];
        radii(i, rad, rr);
        if (L.shadowColor.a > 0)
          b.DropShadow(i.r.x, i.r.y, i.r.w, i.r.h, rr, L.shadowOffset.x * s, L.shadowOffset.y * s, L.shadowBlur * s, L.shadowColor);
        if (L.gradient) b.Ramp(i.r.x, i.r.y, i.r.w, i.r.h, L.gradientColor, L.gradientAngle);
        picture(i, e.image, i.r, tint);
        b.EndRamp();
        if (L.outlineWidth > 0)
          b.RoundRect(i.r.x, i.r.y, i.r.w, i.r.h, rr, {L.outlineColor.r, L.outlineColor.g, L.outlineColor.b, 0}, L.outlineWidth * s, L.outlineColor);
        break;
      }
      case UIKind::Button: {
        Color c = e.color.a > 0 ? e.color : kButtonFill;
        float shade = 1.f;
        if (!e.interactable) c.a *= 0.5f;
        else if (e.pressed) shade = 0.75f;
        else if (e.hovered) shade = 1.35f;
        c = Shade(c, shade);
        const float line = e.hovered ? 2 * s : 0;
        if (e.image.empty() || !picture(i, e.image, i.r, Shade(Color{1, 1, 1, 1}, shade))) box(i, i.r, c, rad, line, {1, 1, 1, 0.5f}, shade);
        if (i.press && i.press->holdTime > 0 && i.object == held_ && repeats_ == 0) // hold to confirm: how far
          b.Rect(i.r.x + 4 * s, i.r.y + i.r.h - 8 * s, (i.r.w - 8 * s) * std::clamp(heldFor_ / i.press->holdTime, 0.f, 1.f), 5 * s, e.fillColor, 2.5f * s);
        text(i, e.text, UITextAlign::Center);
        break;
      }
      case UIKind::ProgressBar:
        progress(i, rad);
        text(i, e.text, UITextAlign::Center);
        break;
      case UIKind::Toggle: { // a box (ticked when on) and the label beside it
        box(i, i.r, e.color, rad);
        const float side = std::min(i.r.h - 8 * s, 40 * s), bx = i.r.x + 4 * s, by = i.r.y + (i.r.h - side) * 0.5f;
        const bool on = e.value >= 0.5f;
        const UILook& L = *i.look;
        const Color off = L.knobColor.a > 0 ? L.knobColor : kFieldFill;
        const float corner = L.knobCorner < 0 ? 4 * s : L.knobCorner * s;
        if (L.knobOutlineWidth < 0) b.Rect(bx, by, side, side, on ? e.fillColor : off, corner, (e.hovered ? 2.5f : 1.5f) * s, Color{1, 1, 1, e.hovered ? 0.8f : 0.5f});
        else b.Rect(bx, by, side, side, on ? e.fillColor : off, corner, (L.knobOutlineWidth + (e.hovered ? 1.f : 0.f)) * s, L.knobOutlineColor);
        if (on) {
          b.Line(bx + side * 0.22f, by + side * 0.52f, bx + side * 0.42f, by + side * 0.72f, 3 * s, Color{1, 1, 1, 1});
          b.Line(bx + side * 0.42f, by + side * 0.72f, bx + side * 0.78f, by + side * 0.3f, 3 * s, Color{1, 1, 1, 1});
        }
        textIn(i, {bx + side + 10 * s, i.r.y, i.r.w - side - 14 * s, i.r.h}, e.text, UITextAlign::Left, e.textColor);
        break;
      }
      case UIKind::Slider: { // a track, its filled part and the knob
        const UILook& L = *i.look;
        const float v = std::clamp(e.value, 0.f, 1.f), th = std::max(6 * s, i.r.h * 0.2f), ty = i.r.y + (i.r.h - th) * 0.5f;
        const float knob = std::min(i.r.h, 34 * s), kx = i.r.x + knob * 0.5f + (i.r.w - knob) * v;
        const float track = L.knobCorner < 0 ? th * 0.5f : std::min(L.knobCorner * s, th * 0.5f);
        box(i, {i.r.x, ty, i.r.w, th}, e.color.a > 0 ? e.color : kBarFill, track);
        if (L.fillGradient) b.Ramp(i.r.x, ty, i.r.w, th, L.fillGradientColor, L.fillGradientAngle);
        b.Rect(i.r.x, ty, kx - i.r.x, th, e.fillColor, track);
        b.EndRamp();
        const Color face = L.knobColor.a > 0 ? L.knobColor : Color{1, 1, 1, 1};
        const bool usual = L.knobOutlineWidth < 0;
        b.Rect(kx - knob * 0.5f, i.r.y + (i.r.h - knob) * 0.5f, knob, knob, e.pressed ? Shade(face, 0.8f) : face,
               L.knobCorner < 0 ? knob * 0.5f : std::min(L.knobCorner * s, knob * 0.5f),
               usual ? (e.hovered ? 2 * s : 0) : (L.knobOutlineWidth + (e.hovered ? 1.f : 0.f)) * s, usual ? kAccent : L.knobOutlineColor);
        break;
      }
      case UIKind::InputField: { // a field, its text (or the placeholder) and a caret while focused
        box(i, i.r, e.color.a > 0 ? e.color : kFieldFill, rad, (e.focused ? 2.f : 1.f) * s, e.focused ? kAccent : Color{1, 1, 1, e.hovered ? 0.6f : 0.3f});
        const bool empty = e.text.empty();
        Color dim = e.textColor;
        dim.a *= 0.45f;
        b.PushClip(i.r.x + 4 * s, i.r.y, i.r.w - 8 * s, i.r.h);
        textIn(i, i.r, empty ? e.placeholder : e.text, e.align, empty ? dim : e.textColor);
        if (Font* f = paint.FontFor(i.look->font); e.focused && f) {
          const float size = e.fontSize * s, pad = std::min(12 * s, i.r.w * 0.1f);
          const float tw = empty ? 0.f : f->Measure(size, e.text);
          const float cx = e.align == UITextAlign::Left ? i.r.x + pad + tw : e.align == UITextAlign::Right ? i.r.x + i.r.w - pad : i.r.x + (i.r.w + tw) * 0.5f;
          b.Rect(cx + 1 * s, i.r.y + i.r.h * 0.22f, 2 * s, i.r.h * 0.56f, e.textColor);
        }
        b.PopClip();
        break;
      }
      case UIKind::ScrollView: { // its background, and a bar when the content is taller than it
        box(i, i.r, e.color, rad);
        const float viewH = i.r.h / std::max(s, 1e-6f);
        if (i.contentH > viewH + 0.5f) {
          const float frac = viewH / i.contentH, bh = std::max(i.r.h * frac, 20 * s);
          const float at = std::clamp(e.scroll.y / std::max(i.contentH - viewH, 1.f), 0.f, 1.f);
          b.Rect(i.r.x + i.r.w - 8 * s, i.r.y + (i.r.h - bh) * at, 5 * s, bh, Color{1, 1, 1, 0.35f}, 2.5f * s);
        }
        break;
      }
      case UIKind::Menu:
      case UIKind::Dropdown: { // the chosen option (a menu: its name) and a chevron; the list is drawn last, on top
        Color c = e.color.a > 0 ? e.color : kButtonFill;
        const float shade = e.hovered || e.open ? 1.25f : 1.f;
        box(i, i.r, Shade(c, shade), rad, e.open ? 2 * s : 0, kAccent, shade);
        const std::vector<std::string> opts = Options(e);
        const int at = (int)std::lround(e.value);
        textIn(i, {i.r.x, i.r.y, i.r.w - 24 * s, i.r.h}, e.kind == UIKind::Menu ? e.text : at >= 0 && at < (int)opts.size() ? opts[(size_t)at] : std::string(), UITextAlign::Left, e.textColor);
        const float cx = i.r.x + i.r.w - 18 * s, cy = i.r.y + i.r.h * 0.5f;
        const float tri[4][2] = {{cx - 6 * s, cy - 3 * s}, {cx + 6 * s, cy - 3 * s}, {cx, cy + 4 * s}, {cx, cy + 4 * s}};
        b.Quad(tri, e.textColor);
        if (e.open && i.object == openList_) openDropdown = i, openElement = e, openDropdown.e = &openElement, anyOpen = true;
        break;
      }
      case UIKind::ListView:
      case UIKind::TileView:
      case UIKind::TreeView: DrawList(i); break;
      case UIKind::Dialog: DrawDialog(i, view); break;
      case UIKind::Hints: DrawHints(i); break;
      default: DrawWidget(i); break;
    }
    if (i.clipRadius > 0) b.EndMask();
    if (i.clipped) b.PopClip();
    b.Opacity(1);
  }
  if (anyOpen) { // the open list over everything
    const Item& i = openDropdown;
    const std::vector<std::string> opts = Options(*i.e);
    const int at = (int)std::lround(i.e->value);
    for (int k = 0; k < (int)opts.size(); ++k) {
      Rect row;
      if (!DropdownRow(i.object, k, row)) continue;
      b.Rect(row.x, row.y, row.w, row.h, k == picked_ ? Shade(kButtonFill, 1.9f) : k == at && i.e->kind != UIKind::Menu ? Shade(kButtonFill, 1.5f) : Color{0.1f, 0.11f, 0.15f, 0.97f}, 0, 1 * i.scale, Color{1, 1, 1, 0.15f});
      textIn(i, row, opts[(size_t)k], UITextAlign::Left, i.e->textColor);
    }
  }
  if (!navFocus_.empty()) // where keyboard / gamepad navigation is
    for (const Item& i : layout_)
      if (const Rect r = i.e->kind == UIKind::Tabs || i.e->kind == UIKind::Expander ? i.head : i.r; i.object == navFocus_ && r.w > 0 && i.e->visible && !i.leaving && i.alpha > 0.5f) b.Rect(r.x - 4 * i.scale, r.y - 4 * i.scale, r.w + 8 * i.scale, r.h + 8 * i.scale, {0, 0, 0, 0}, (i.v->cornerRadius + 4) * i.scale, 2 * i.scale, Color{1.f, 0.8f, 0.25f, 1.f});
  DrawTooltip(view);
  b.PopClip();
}

void GameUI::Shutdown(RHI& rhi) { paint_->Shutdown(rhi); }
uint64_t GameUI::ImageBytes() const { return paint_->ImageBytes(); }

void GameUI::NineSlice(const Rect& r, float border, float slicePx, int texW, int texH, Rect out[9], float uv[9][4]) {
  const float bx = std::clamp(border, 0.f, r.w * 0.5f), by = std::clamp(border, 0.f, r.h * 0.5f);
  const float ux = texW > 0 ? std::clamp(slicePx / (float)texW, 0.f, 0.5f) : 0.f, vy = texH > 0 ? std::clamp(slicePx / (float)texH, 0.f, 0.5f) : 0.f;
  const float xs[4] = {r.x, r.x + bx, r.x + r.w - bx, r.x + r.w}, ys[4] = {r.y, r.y + by, r.y + r.h - by, r.y + r.h};
  const float us[4] = {0, ux, 1 - ux, 1}, vs[4] = {0, vy, 1 - vy, 1};
  for (int row = 0; row < 3; ++row)
    for (int col = 0; col < 3; ++col) {
      const int k = row * 3 + col;
      out[k] = {xs[col], ys[row], xs[col + 1] - xs[col], ys[row + 1] - ys[row]};
      uv[k][0] = us[col];
      uv[k][1] = vs[row];
      uv[k][2] = us[col + 1];
      uv[k][3] = vs[row + 1];
    }
}

std::vector<GameUI::CameraView> GameUI::CameraViews() const {
  std::vector<CameraView> out;
  for (const Item& i : layout_)
    if (i.e->kind == UIKind::View3D && !i.e->text.empty() && i.r.w >= 1 && i.r.h >= 1)
      out.push_back({i.e->text, (int)std::lround(i.r.w), (int)std::lround(i.r.h)});
  return out;
}

std::vector<GameUI::Placed> GameUI::Placement() const {
  std::vector<Placed> out;
  out.reserve(layout_.size());
  for (const Item& i : layout_) out.push_back({i.object, i.parent, i.canvas, i.r, i.parentRect, i.scale, i.clipped, i.clip, i.laidOut});
  return out;
}

bool GameUI::ElementRect(const std::string& objectId, Rect& out) const {
  for (const Item& i : layout_)
    if (i.object == objectId) { out = i.r; return true; }
  return false;
}

} // namespace bdg

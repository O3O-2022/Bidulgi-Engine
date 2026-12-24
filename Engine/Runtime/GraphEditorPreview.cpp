// The material graph's preview (QUEUE 5-2b): a small panel in the lower left of the canvas showing the material on a sphere or a cube,
// dragged to turn. The picture comes from Engine through `preview` (AssetPreviews::Live of the material file, which the engine keeps
// current while the graph has no errors), so it follows every edit.
#include "Runtime/GraphEditor.h"
#include "Render2D/Batch2D.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>

namespace bdg {
namespace {
bool In(float x, float y, float rx, float ry, float rw, float rh) { return x >= rx && y >= ry && x < rx + rw && y < ry + rh; }
Color A(Color c, float a) { return {c.r, c.g, c.b, a}; }
constexpr float kPvW = 184, kPvBar = 24;
const char* const kShapes[] = {"구", "큐브", "선택"}; // (the last: the mesh of the object selected in the scene)
} // namespace

bool GraphEditor::PreviewRect(float& x, float& y, float& w, float& h) const {
  const GraphDoc* d = Doc();
  if (!d || !d->material || !previewOn || viewW_ < 520 || viewH_ < 330) return false;
  w = kPvW;
  h = kPvW + kPvBar;
  x = viewX_ + 12;
  y = viewY_ + viewH_ - h - 12;
  return true;
}

bool GraphEditor::PreviewEvent(const InputEvent& e) {
  using T = InputEvent::Type;
  float x, y, w, h;
  if (!PreviewRect(x, y, w, h)) { pvDrag_ = false; return false; }
  const bool mouse = e.type == T::MouseDown || e.type == T::MouseUp || e.type == T::MouseMove || e.type == T::Wheel;
  if (!mouse) return false;
  if (pvDrag_) {
    if (e.type == T::MouseMove) { pvYaw_ -= (e.x - pvX_) * 0.8f; pvPitch_ = std::clamp(pvPitch_ + (e.y - pvY_) * 0.5f, -80.f, 80.f); pvX_ = e.x; pvY_ = e.y; return true; }
    if (e.type == T::MouseUp) { pvDrag_ = false; return true; }
    return false;
  }
  if (!In(e.x, e.y, x, y, w, h)) return false;
  if (e.type == T::Wheel) { pvZoom_ = std::clamp(pvZoom_ * (e.wheel > 0 ? 1.1f : 0.9f), 0.5f, 3.f); return true; }
  if (e.type == T::MouseDown && e.button == 1) {
    if (e.y < y + kPvBar) {
      const int i = (int)((e.x - x) / 44.f);
      if (i >= 0 && i < 3 && e.x - x < 3 * 44.f) pvShape_ = i;
    } else {
      pvDrag_ = true;
      pvX_ = e.x;
      pvY_ = e.y;
    }
    return true;
  }
  return e.type == T::MouseUp;
}

bool GraphEditor::PreviewWant(float scale, PreviewAsk& ask) const {
  float x, y, w, h;
  if (!PreviewRect(x, y, w, h)) return false;
  ask.path = doc_;
  ask.w = std::max(32, (int)((w - 8) * scale));
  ask.h = std::max(32, (int)((h - kPvBar - 4) * scale));
  ask.shape = pvShape_;
  ask.mesh.clear();
  ask.yaw = pvYaw_;
  ask.pitch = pvPitch_;
  ask.zoom = pvZoom_;
  return true;
}

void GraphEditor::DrawPreview(Batch2D& b, UIContext& ui, const Theme& t, float scale) {
  float x, y, w, h;
  pvShown_ = PreviewRect(x, y, w, h);
  if (!pvShown_) return;
  b.Rect(x, y, w, h, A(t.C("win"), 0.92f), 4, 1, t.C("line"));
  const float fs = t.FontSize("label", 12);
  const bool effect = Doc() && Doc()->vfx;
  if (effect) { // a particle module: the effect itself, and what a node input may name
    ui.Text(x + 8, y + (kPvBar - fs) * 0.5f, fs, t.C("fg"), "이펙트 미리보기");
    const char* names = "입력: age age01 life seed time dt position velocity color size";
    b.Rect(x, y - fs - 10, ui.Measure(fs, names) + 16, fs + 8, A(t.C("win"), 0.92f), 4);
    ui.Text(x + 8, y - fs - 7, fs, t.C("fg-dim"), names);
  }
  for (int i = 0; i < (effect ? 0 : 3); ++i) {
    const bool on = pvShape_ == i;
    b.Rect(x + 4 + i * 44.f, y + 3, 40, kPvBar - 6, on ? t.C("selection") : A(t.C("fg"), 0.08f), 3);
    ui.Text(x + 4 + i * 44.f + (40 - ui.Measure(fs, kShapes[i])) * 0.5f, y + (kPvBar - fs) * 0.5f, fs, on ? t.C("fg") : t.C("fg-dim"), kShapes[i]);
  }
  const float ix = x + 4, iy = y + kPvBar, iw = w - 8, ih = h - kPvBar - 4;
  const bool flip = previewFlip;
  const TextureHandle tex = previewTex;
  (void)scale;
  if (!tex.Valid()) {
    const char* msg = "미리보기 없음";
    ui.Text(ix + (iw - ui.Measure(fs, msg)) * 0.5f, iy + (ih - fs) * 0.5f, fs, t.C("fg-faint"), msg);
    return;
  }
  pvDrawn_ = true;
  const float s = std::min(iw, ih);
  if (flip) b.Image(ix + (iw - s) * 0.5f, iy + (ih - s) * 0.5f, s, s, tex, 0, 1, 1, 0);
  else b.Image(ix + (iw - s) * 0.5f, iy + (ih - s) * 0.5f, s, s, tex);
}
} // namespace bdg

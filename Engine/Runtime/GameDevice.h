#pragma once
// Convenience tools: the Game view as a phone or tablet (docs/planning/convenience-features.md, "모바일 기기 미리보기",
// the part that needs no device). A picked device letterboxes the Game view to its aspect ratio; the safe area (notch,
// status bar, home bar) is drawn over it, and the game's UI anchors are laid out inside it.
#include <algorithm>
#include <string>
#include <vector>

namespace bdg {
struct GameDevice {
  const char* name;
  int w, h;               // portrait size in points
  float top, bottom, side; // portrait safe-area insets in points; rotated to landscape: side <- top (the notch), top <- 0, bottom <- bottom
};
inline const std::vector<GameDevice>& GameDevices() {
  static const std::vector<GameDevice> list = {
      {"iPhone SE", 375, 667, 20, 0, 0},  {"iPhone 15", 393, 852, 59, 34, 0}, {"Pixel 8", 412, 915, 32, 16, 0},
      {"Galaxy S (작은 폰)", 360, 800, 28, 0, 0}, {"iPad", 810, 1080, 24, 20, 0}, {"Android 태블릿", 800, 1280, 24, 0, 0}};
  return list;
}
struct GameFrame {
  float x = 0, y = 0, w = 0, h = 0;       // the picture inside the Game view
  float sx = 0, sy = 0, sw = 0, sh = 0;   // the safe area inside it
  float aspect = 0;                       // 0 = the view's own shape (no device)
  std::string label;                      // "iPhone 15 · 393×852 · 세로" ("" = no device)
};
// device < 0: free (the whole view). Otherwise the biggest rectangle of the device's shape that fits the view, centred.
inline GameFrame FitGameFrame(float vx, float vy, float vw, float vh, int device, bool landscape) {
  GameFrame f;
  f.x = vx, f.y = vy, f.w = vw, f.h = vh;
  f.sx = vx, f.sy = vy, f.sw = vw, f.sh = vh;
  const auto& list = GameDevices();
  if (device < 0 || device >= (int)list.size()) return f;
  const GameDevice& d = list[(size_t)device];
  const float dw = (float)(landscape ? d.h : d.w), dh = (float)(landscape ? d.w : d.h);
  f.aspect = dw / dh;
  const float scale = std::min(vw / dw, vh / dh);
  f.w = dw * scale, f.h = dh * scale;
  f.x = vx + (vw - f.w) * 0.5f, f.y = vy + (vh - f.h) * 0.5f;
  const float left = landscape ? d.top : d.side, right = left, top = landscape ? 0.f : d.top, bottom = d.bottom;
  f.sx = f.x + left * scale, f.sy = f.y + top * scale;
  f.sw = f.w - (left + right) * scale, f.sh = f.h - (top + bottom) * scale;
  f.label = std::string(d.name) + " · " + std::to_string(d.w) + "×" + std::to_string(d.h) + (landscape ? " · 가로" : " · 세로");
  return f;
}
} // namespace bdg

#pragma once
// What a view hands the game UI each frame (the player and the editor's Game view), less what OnGUI keeps: a pointer on
// its windows, keys while it types, the pad while it is in them. Back (Escape / pad B) goes only when OnGUI holds neither.
#include "GameUI/GameUI.h"
#include "GameUI/OnGui.h"
#include "Input/InputActions.h"
#include <cstdio>
#include <cstdlib>
#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace bdg {
inline GameUI::Pointer GamePointer(const InputSystem& in, const InputSystem::UIKeys& keys, const OnGui::Capture& held) {
  GameUI::Pointer p;
  const bool free = !held.pad && !held.keyboard;
  p.x = held.pointer ? -1e6f : in.MousePosition().x; // no hover or help under an OnGUI window
  p.y = held.pointer ? -1e6f : in.MousePosition().y;
  p.down = in.MouseButton(1) && !held.pointer;
  p.wheel = held.pointer ? 0.f : keys.wheel;
  if (!held.keyboard) p.text = keys.text, p.backspaces = keys.backspaces, p.enter = keys.enter;
  if (!held.pad) p.navX = keys.navX, p.navY = keys.navY;
  p.activate = free && keys.activate;
  p.activateHeld = free && in.UIActivateHeld();
  p.back = free && keys.cancel;
  return p;
}

// The screen's unsafe edges (notch, rounded corners) in the view's pixels, into GameUI::safeInset: left, top, right,
// bottom. The web asks the browser (CSS env(safe-area-inset-*)), a PC has none; BDG_SAFE_AREA="l,t,r,b" sets them (checks).
inline void SafeInsets(float out[4]) {
  out[0] = out[1] = out[2] = out[3] = 0;
  if (const char* v = std::getenv("BDG_SAFE_AREA")) {
    if (std::sscanf(v, "%f,%f,%f,%f", &out[0], &out[1], &out[2], &out[3]) != 4) out[0] = out[1] = out[2] = out[3] = 0;
    return;
  }
#ifdef __EMSCRIPTEN__
  EM_ASM({
    var d = document.getElementById('bdg-safe');
    if (!d) {
      d = document.createElement('div');
      d.id = 'bdg-safe';
      d.style.cssText = 'position:fixed;visibility:hidden;pointer-events:none;padding:env(safe-area-inset-top) env(safe-area-inset-right) env(safe-area-inset-bottom) env(safe-area-inset-left)';
      document.body.appendChild(d);
    }
    var s = getComputedStyle(d); // one declaration per line: a bare comma would split the macro's arguments
    var k = window.devicePixelRatio || 1;
    HEAPF32[($0 >> 2)] = parseFloat(s.paddingLeft) * k || 0;
    HEAPF32[($0 >> 2) + 1] = parseFloat(s.paddingTop) * k || 0;
    HEAPF32[($0 >> 2) + 2] = parseFloat(s.paddingRight) * k || 0;
    HEAPF32[($0 >> 2) + 3] = parseFloat(s.paddingBottom) * k || 0;
  }, out);
#endif
}
} // namespace bdg

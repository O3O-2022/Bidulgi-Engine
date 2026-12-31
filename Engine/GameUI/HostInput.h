#pragma once
// What a view hands the game UI each frame (the player and the editor's Game view), less what OnGUI keeps: a pointer on
// its windows, keys while it types, the pad while it is in them. Back (Escape / pad B) goes only when OnGUI holds neither.
#include "GameUI/GameUI.h"
#include "GameUI/OnGui.h"
#include "Input/InputActions.h"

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
} // namespace bdg

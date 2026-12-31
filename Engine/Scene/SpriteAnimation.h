#pragma once
// Sprite sheet animation (queue 2D-3): SpriteAnimator components set their Sprite's `frame` from the playing clip.
#include "Scene/Components.h"
#include "Scene/Scene.h"

namespace bdg {
// The cell a clip shows `time` seconds after it started; `finished` is set when a clip that does not loop has ended.
int SpriteClipFrame(const SpriteClip& clip, float time, bool* finished = nullptr);
// Advances every SpriteAnimator by dt seconds (game time): starts `clip` once when playOnStart is on, then plays.
void TickSpriteAnimators(Scene& scene, float dt);
} // namespace bdg

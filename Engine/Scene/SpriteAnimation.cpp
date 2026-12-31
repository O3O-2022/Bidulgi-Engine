#include "Scene/SpriteAnimation.h"
#include <algorithm>
#include <cmath>

namespace bdg {
int SpriteClipFrame(const SpriteClip& c, float time, bool* finished) {
  const int lo = std::min(c.first, c.last), hi = std::max(c.first, c.last), count = hi - lo + 1;
  const int step = (int)std::floor(std::max(time, 0.f) * std::max(c.fps, 0.001f));
  if (finished) *finished = false;
  if (c.loop) return lo + step % count;
  if (step >= count - 1 && finished) *finished = step >= count;
  return lo + std::min(step, count - 1);
}

void TickSpriteAnimators(Scene& scene, float dt) {
  std::vector<std::string> stack(scene.Roots().begin(), scene.Roots().end());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.begin(), o->children.end());
    Component* ac = o->Find("SpriteAnimator");
    Component* sc = ac ? o->Find("Sprite") : nullptr;
    if (!sc) continue;
    SpriteAnimator& a = *static_cast<SpriteAnimator*>(ac->data);
    Sprite& s = *static_cast<Sprite*>(sc->data);
    if (!a.started) {
      a.started = true;
      if (a.playOnStart && !a.clip.empty()) {
        a.playing = true;
        a.time = 0;
      }
    } else if (a.playing) a.time += dt * a.speed;
    if (!a.playing) continue;
    const SpriteClip* clip = nullptr;
    for (const SpriteClip& c : a.clips)
      if (c.name == a.clip) { clip = &c; break; }
    if (!clip) continue;
    bool finished = false;
    s.frame = SpriteClipFrame(*clip, a.time, &finished);
    if (finished) a.playing = false; // stays on the last cell
  }
}
} // namespace bdg

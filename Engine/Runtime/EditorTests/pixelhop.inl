// The pixel hop template (BDG_PIXELHOP_TEST=1, run in a project made by `bdg new <dir> --template pixelhop` with that folder as
// the working folder; --frames is only a cap, the check ends itself when every item is seen, so it does not depend on the speed
// of the machine or the graphics card). Play; D held runs through the first two coins; Space jumps; the hero's Sprite cell
// follows the clips (Run, Jump); a coin's Sprite cell turns (SpriteAnimator); A held turns the hero round (flipX); Stop.
namespace edtest_hop {
std::string logCoins;
bool level = false, ran = false, jumped = false, anim = false, spin = false, flip = false;
int phase = 0, done = 0;
float startX = 0, startY = 0, yMax = -1e9f;
}
void InjectPixelhopTest(bdg_engine* e, int frame, float) {
  using namespace edtest_hop;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  auto key = [&](bdg::Key k, bool down) {
    bdg::InputEvent ev{down ? T::KeyDown : T::KeyUp};
    ev.key = k;
    e->window.InjectEvent(ev);
  };
  auto comp = [&](const char* id, const char* type) -> void* {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* c = o ? o->Find(type) : nullptr;
    return c ? c->data : nullptr;
  };
  auto pos = [&](const char* id) { auto* t = static_cast<const bdg::Transform*>(comp(id, "Transform")); return t ? t->position : bdg::Vec3{-999, -999, -999}; };
  const auto* hero = static_cast<const bdg::Sprite*>(comp("hero", "Sprite"));
  if (frame == 2) {
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) {
      if (l.rfind("hop: level read", 0) == 0) edtest_hop::level = true;
      if (l.rfind("hop: coin ", 0) == 0) edtest_hop::logCoins = l;
    });
    TogglePlay(e);
  }
  if (frame < 6 || done) {
    if (done && frame == done + 2) {
      bdg::SetLogHook({});
      const int count = logCoins.size() > 10 ? std::atoi(logCoins.c_str() + 10) : 0;
      bdg::LogInfo("pixelhop test: level={} ran={} coins={} jumped={} anim={} spin={} flip={}", level ? 1 : 0, ran ? 1 : 0, count >= 2 ? 1 : 0, jumped ? 1 : 0,
                   anim ? 1 : 0, spin ? 1 : 0, flip ? 1 : 0);
      e->maxFrames = frame + 1;
    }
    return;
  }
  if (frame >= 5900) { // never reached on a healthy run: report what was seen
    done = frame;
    TogglePlay(e);
    return;
  }
  if (hero && hero->frame >= 2 && hero->frame <= 7) anim = true;
  if (const auto* coin = static_cast<const bdg::Sprite*>(comp("coin5", "Sprite")); coin && coin->frame != 0) spin = true;
  const int count = logCoins.size() > 10 ? std::atoi(logCoins.c_str() + 10) : 0;
  if (phase == 0 && frame >= 6) { // run right
    startX = pos("hero").x;
    startY = pos("hero").y;
    key(bdg::Key::D, true);
    phase = 1;
  } else if (phase == 1 && count >= 2) { // two coins: now jump
    ran = pos("hero").x - startX > 2;
    key(bdg::Key::Space, true);
    phase = 2;
  } else if (phase == 2) {
    yMax = std::max(yMax, pos("hero").y);
    if (yMax - startY > 1.f) { // up in the air
      jumped = true;
      key(bdg::Key::Space, false);
      key(bdg::Key::D, false);
      key(bdg::Key::A, true); // now back left: the picture turns round
      phase = 3;
    }
  } else if (phase == 3) {
    if (hero && hero->flipX) { flip = true; key(bdg::Key::A, false); phase = 4; }
  } else if (phase == 4 && anim && spin) {
    done = frame;
    TogglePlay(e);
  }
}
BDG_EDITOR_TEST("BDG_PIXELHOP_TEST", InjectPixelhopTest, nullptr)

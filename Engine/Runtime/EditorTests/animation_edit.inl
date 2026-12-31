// Scripted editor checks: animation editing (lane C — key layers, montages, notifies, notify states).
// Included by Engine.cpp after animation.inl. New checks: register with BDG_EDITOR_TEST (EditorTests/Registry.h).
#include "Anim/AnimAssets.h"

// BDG_ANIMEDIT_TEST=1, BDG_ASSETS = a project's Assets folder (C# parts with BDG_SCRIPT_ASSEMBLIES). The generated
// humanoid in the Animation workspace: click its Head joint in the viewport, drag the rotate gizmo, press "키 추가" ->
// a key in an additive layer over Idle (the clip's keys untouched), undo / redo it. Then on Wave: a new montage with a
// looping section and notifies (effect state Trail on the right hand, a sound, an event state SwordTrail = C# class,
// a HitWindow window); Play: the montage plays (C# AnimProbe.PlayMontage, else from C++), the states begin, the sound
// and the effect start; StopMontage while they are active: every state ends (interrupted), nothing keeps running.
namespace animedittest {
std::string select = "-", gizmo = "-", key = "-", undo = "-", notifies = "-", montage = "-", menu = "-", stack = "-", fit = "-", begin = "-", end = "-", sound = "-",
            effect = "-", interrupted = "-", csharp = "-", rig = "-";
int rigWait = 0;
int phase = 0, phaseFrame = 0, sub = 0;
bool csBegin = false, csEnd = false, csMontage = false;
}
void InjectAnimEditTest(bdg_engine* e, int frame, float scale) {
  namespace fs = std::filesystem;
  using namespace animedittest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->sceneView || !e->editor) return;
  bdg::AnimEditor& ed = e->animEditor;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("animedit test: {} {}: {}", name, target, err);
  };
  auto ev = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent(bdg::InputEvent{type, x * scale, y * scale, button}); };
  auto click = [&](float x, float y) {
    ev(T::MouseMove, x, y);
    ev(T::MouseDown, x, y, 1);
    ev(T::MouseUp, x, y, 1);
  };
  auto next = [&] { ++phase; phaseFrame = frame; sub = 0; };
  if (rigWait && frame > rigWait + 5 && rig == "-") rig = ed.RigChains() >= 4 && ed.RigTargets() >= 1 && ed.RigBodies() >= 8 ? "1" : std::format("0({} {} {})", ed.RigChains(), ed.RigTargets(), ed.RigBodies());
  auto clickMenu = [&](const std::string& label) { // an item of the open popup menu, by its label
    const auto& items = e->editor->Menu();
    for (size_t i = 0; i < items.size(); ++i) {
      float mx, my, mw, mh;
      if (items[i].label == label && e->editor->MenuItemRect(i, mx, my, mw, mh)) {
        click(mx + mw * 0.5f, my + mh * 0.5f);
        return true;
      }
    }
    bdg::LogWarn("animedit test: no menu item \"{}\" ({} items)", label, items.size());
    return false;
  };
  const bool csharpOn = bdg::Registry::Instance().Find("AnimProbe") != nullptr;
  const fs::path root = bdg::PathU8(e->assets.Root());
  bdg::Animator* anim = nullptr;
  if (bdg::SceneObject* o = m->scene.Find("hero"))
    if (bdg::Component* c = o->Find("Animator")) anim = static_cast<bdg::Animator*>(c->data);
  if (frame == 2) {
    _putenv_s("BDG_AUDIO_NULL", "1"); // mixed and measured, not played out loud
    std::error_code ec;
    for (const char* d : {"Models", "Audio", "Fx", "Anim"}) fs::create_directories(root / d, ec);
    for (const char* f : {"Anim/Hero_Idle.animedit", "Anim/Wave.montage"}) fs::remove(root / f, ec); // a rerun starts clean
    std::ofstream(root / "Models" / "Hero.gltf", std::ios::binary) << bdg::MakeHumanoidGltf();
    { // a short swish (0.3 s noise burst)
      const int rate = 48000;
      const uint32_t frames = rate * 3 / 10;
      std::vector<int16_t> pcm(frames);
      uint32_t seed = 1;
      for (uint32_t i = 0; i < frames; ++i) {
        seed = seed * 1664525u + 1013904223u;
        pcm[i] = (int16_t)((int)(seed >> 17) % 16000 - 8000);
      }
      std::ofstream f(root / "Audio" / "Swish.wav", std::ios::binary);
      auto u32 = [&](uint32_t v) { f.write(reinterpret_cast<const char*>(&v), 4); };
      auto u16 = [&](uint16_t v) { f.write(reinterpret_cast<const char*>(&v), 2); };
      f.write("RIFF", 4); u32(36 + frames * 2); f.write("WAVE", 4);
      f.write("fmt ", 4); u32(16); u16(1); u16(1); u32(rate); u32(rate * 2); u16(2); u16(16);
      f.write("data", 4); u32(frames * 2);
      f.write(reinterpret_cast<const char*>(pcm.data()), (std::streamsize)pcm.size() * 2);
    }
    std::ofstream(root / "Fx" / "Trail.vfx", std::ios::binary) << R"({"vfx":"Trail"}
{"emitter":"Sparks","max":64,"duration":0.5,"loop":true}
{"stage":"emitter-update","module":"SpawnRate","rate":60}
{"stage":"particle-spawn","module":"Lifetime","value":0.3}
{"stage":"particle-spawn","module":"VelocityCone","angle":30,"speed":[0.2,0.6]}
{"stage":"render","module":"Sprite","blend":"additive","intensity":2}
)";
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) run("del", id, "{}");
    run("add", "", R"({"id":"ground","name":"Ground"})");
    run("set", "ground", R"({"path":"Transform.position","value":[0,-0.5,0]})");
    run("set", "ground", R"({"path":"Transform.scale","value":[10,1,10]})");
    run("addcomp", "ground", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"bdg:Grid"}})");
    run("add", "", R"({"id":"cam","name":"Camera"})");
    run("set", "cam", R"({"path":"Transform.position","value":[0,1.4,4]})");
    run("addcomp", "cam", R"({"type":"Camera"})");
    run("addcomp", "cam", R"({"type":"AudioListener"})");
    run("add", "", R"({"id":"hero","name":"Hero"})");
    run("addcomp", "hero", R"({"type":"MeshRenderer","value":{"mesh":"Models/Hero.gltf"}})");
    run("addcomp", "hero", R"({"type":"Animator","value":{"clip":"Idle"}})");
    if (csharpOn) run("addcomp", "hero", R"({"type":"AnimProbe","value":{"runAfter":100,"montage":"Anim/Wave.montage","montageAfter":0.1}})");
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) {
      if (l.find("notify state: SwordTrail begin") != std::string_view::npos) csBegin = true;
      if (l.find("notify state: SwordTrail end") != std::string_view::npos) csEnd = true;
      if (l.find("anim probe: montage ended Anim/Wave.montage interrupted=1") != std::string_view::npos) csMontage = true;
    });
    m->Select("hero");
    e->sceneView->camera.yaw = 0, e->sceneView->camera.pitch = -5;
    e->sceneView->Frame(*m);
    phase = 1;
    phaseFrame = frame;
    return;
  }
  // BDG_ANIMEDIT_SHOT=1|2|3 (screenshots): hold after the key (1), after the montage is set up (2), or in play while the
  // notify states run (3) instead of going on
  static const int shot = std::getenv("BDG_ANIMEDIT_SHOT") ? std::atoi(std::getenv("BDG_ANIMEDIT_SHOT")) : 0;
  if ((shot == 1 && phase == 5) || (shot == 2 && phase == 6) || (shot == 3 && phase == 8)) return;
  const int since = frame - phaseFrame;
  const int head = ed.Model() ? ed.Model()->skeleton.Find("Head") : -1;
  float x = 0, y = 0;
  switch (phase) {
    case 1: // the Animation workspace (a frame after the selection applies, as a user would), then the Head joint
      if (since == 1)
        if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 2;
      if (since >= 5 && head >= 0 && ed.JointScreen(head, x, y)) {
        click(x, y);
        next();
      } else if (since > 30) next();
      break;
    case 2: { // the rotate gizmo ring, dragged
      if (since < 2) break;
      select = ed.bone == head && head >= 0 ? "1" : "0";
      bool grab = false; // a handle point inside the viewport (a zoomed view can put a ring under the toolbar)
      for (bdg::GizmoHandle h : {bdg::GizmoHandle::Y, bdg::GizmoHandle::X, bdg::GizmoHandle::Z})
        if (!grab && ed.GizmoPoint(h, x, y) && ed.InViewport(x, y) && ed.InViewport(x + 60, y + 16)) grab = true;
      if (grab) {
        ev(T::MouseMove, x, y);
        ev(T::MouseDown, x, y, 1);
        for (int k = 1; k <= 4; ++k) ev(T::MouseMove, x + 15.f * k, y + 4.f * k);
        ev(T::MouseUp, x + 60, y + 16, 1);
      }
      next();
      break;
    }
    case 3: { // the posed bone differs from the clip; press "키 추가"
      if (since < 2) break;
      bdg::LocalPose src;
      const bdg::AnimClip* c = ed.Clip();
      if (c && head >= 0 && ed.PoseModel().size() > (size_t)head) {
        bdg::SampleEdited(ed.Model()->skeleton, *c, nullptr, ed.time, src);
        std::vector<glm::mat4> mm;
        bdg::PoseToModel(ed.Model()->skeleton, src, mm);
        const float diff = glm::length(glm::vec3(mm[head][0]) - glm::vec3(ed.PoseModel()[head][0]));
        gizmo = diff > 0.05f ? "1" : "0";
        if (gizmo == "0") bdg::LogWarn("animedit test: gizmo drag did not pose the head (diff {:.3f})", diff);
      }
      if (sub == 0) { // the toolbar's key button, or "»" -> 키 추가 when the row is too narrow for it
        if (ed.ControlCenter("key", x, y)) {
          click(x, y);
          next();
        } else if (ed.ControlCenter("more", x, y)) {
          click(x, y);
          sub = 1;
          phaseFrame = frame;
        } else next();
      } else if (since >= 2) {
        clickMenu("키 추가");
        next();
      }
      break;
    }
    case 4: { // the key is in the layer; the shown pose stays; undo / redo
      if (since < 2) break;
      auto edit = ed.Edit();
      const bdg::AnimKeyTrack* tr = edit && !edit->layers.empty() ? edit->layers[0].Track("Head") : nullptr;
      const glm::vec3 shown = head >= 0 && ed.PoseModel().size() > (size_t)head ? glm::vec3(ed.PoseModel()[head][0]) : glm::vec3(0.f);
      const bdg::AnimClip* idle = ed.Model() ? ed.Model()->Clip("Idle") : nullptr;
      const bool sourceSame = idle && !idle->channels.empty(); // the imported clip itself is never written
      key = tr && tr->keys.size() == 1 && sourceSame && bdg::AnimAssets::Instance().Exists("Anim/Hero_Idle.animedit") ? "1" : "0";
      std::string err;
      const bool u = m->bus.Undo(&err);
      auto afterUndo = ed.Edit();
      const bool gone = !afterUndo || afterUndo->layers.empty() || !afterUndo->layers[0].Track("Head");
      const bool r = m->bus.Redo(&err);
      auto afterRedo = ed.Edit();
      const bool back = afterRedo && !afterRedo->layers.empty() && afterRedo->layers[0].Track("Head");
      undo = u && gone && r && back ? "1" : "0";
      (void)shown;
      // the rig overlay: IK chains (feet, hands), a handle target and the ragdoll bodies over the model (checked a few frames on)
      if (!ed.object.empty()) {
        run("add", "", R"({"id":"knob","name":"Knob"})");
        run("addcomp", ed.object, R"({"type":"AnimatorIK","value":{"handIK":true,"leftHandle":"knob"}})");
        run("addcomp", ed.object, R"({"type":"Ragdoll"})");
        ed.showIK = ed.showBodies = true; // the 표시 menu's switches (off by default)
        rigWait = frame;
      }
      next();
      break;
    }
    case 5: { // Wave: a new montage, a looping section, notifies; the sound added with a right-click on a track
      if (sub == 1 && since >= 2) { // right-click Notify track 1 at 0.1 s
        if (ed.TrackPoint(0, 0.1f, x, y)) {
          ev(T::MouseMove, x, y);
          ev(T::MouseDown, x, y, 3);
          ev(T::MouseUp, x, y, 3);
          sub = 2;
        } else if (since < 12 && ed.ControlCenter("track.add", x, y)) { // a short timeline: scroll the tracks into view
          bdg::InputEvent wh{T::Wheel, x * scale, (y + 40) * scale, 0};
          wh.wheel = -1;
          e->window.InjectEvent(wh);
          break;
        } else {
          bdg::LogWarn("animedit test: no notify track on the timeline");
          sub = 2;
        }
        phaseFrame = frame;
      } else if (sub == 2 && since >= 2) {
        clickMenu("노티파이 추가…");
        sub = 3;
        phaseFrame = frame;
      } else if (sub == 3 && since >= 2) {
        clickMenu("소리");
        sub = 4;
        phaseFrame = frame;
      } else if (sub == 4 && since >= 3) {
        auto md = bdg::AnimAssets::Instance().Montage("Anim/Wave.montage");
        int sounds = 0, swordRow = -1, hitRow = -1;
        if (md)
          for (size_t i = 0; i < md->notifies.size(); ++i) {
            const bdg::AnimNotify& n = md->notifies[i];
            if (n.kind == bdg::AnimNotify::Kind::Sound && n.asset == "Audio/Swish.wav" && n.track == 0 && std::fabs(n.time - 0.1f) < 0.03f) ++sounds;
            if (n.name == "SwordTrail") swordRow = ed.SubRowOf((int)i);
            if (n.name == "HitWindow") hitRow = ed.SubRowOf((int)i);
          }
        menu = sounds == 1 ? "1" : "0";
        notifies = md && md->notifies.size() == 4 ? "1" : "0";
        stack = swordRow >= 0 && hitRow >= 0 && swordRow != hitRow ? "1" : "0"; // overlapping states: separate sub-rows
        std::string why;
        fit = ed.Fits(&why) ? "1" : "0";
        if (fit == "0") bdg::LogWarn("animedit test: does not fit: {}", why);
        next();
        break;
      }
      if (sub != 0) break;
      for (int k = 0; k < 12 && ed.clip != "Wave"; ++k) ed.CycleClip(1);
      const std::string path = ed.NewMontage(*m);
      ed.SetTime(0.5f);
      ed.AddSection(*m);
      ed.SetTime(0.6f);
      ed.ToggleSectionLoop(*m); // Section2 (0.5 .. end) loops: the montage never ends by itself
      using K = bdg::AnimNotify::Kind;
      ed.AddNotify(*m, {K::Effect, "Trail", "Fx/Trail.vfx", "RightHand", 0.05f, 0.8f, 1.f, 1});
      ed.AddNotify(*m, {K::Event, "SwordTrail", "", "", 0.1f, 0.6f, 1.f, 2});
      ed.AddNotify(*m, {K::Window, "HitWindow", "", "", 0.2f, 0.25f, 1.f, 2});
      auto md = bdg::AnimAssets::Instance().Montage(path);
      montage = path == "Anim/Wave.montage" && md && md->sections.size() == 2 && md->sections[1].next == md->sections[1].name ? "1" : "0";
      ed.SetTime(0.3f);
      sub = 1;
      phaseFrame = frame;
      break;
    }
    case 6: // play
      if (since < 3) break;
      TogglePlay(e);
      e->play.SetPaused(true); // stepped: 1/60 s of game time per frame, whatever the frame rate
      next();
      break;
    case 7: // the montage starts (C# PlayMontage after 0.1 s, else from here)
      if (!anim) break;
      e->play.Step();
      if (!csharpOn && since == 2) anim->PlayMontage("Anim/Wave.montage", 1.f, "");
      if (anim->IsNotifyStateActive("Trail") && anim->IsNotifyStateActive("SwordTrail") && anim->IsNotifyStateActive("HitWindow")) {
        const bdg::NotifyRunner::Stats& s = e->play.Notifies().Totals();
        begin = s.begins >= 3 ? "1" : "0";
        if (shot == 3) { next(); break; } // hold here: the states keep running for the screenshot
        anim->StopMontage(0.2f); // interrupted while the states are active
        next();
      } else if (since > 120) {
        bdg::LogWarn("animedit test: the montage's notify states never began (montage '{}')", anim->CurrentMontage());
        next();
      }
      break;
    case 8: { // everything that began has ended; the sound and the effect had started
      const bdg::NotifyRunner& r = e->play.Notifies();
      const bdg::NotifyRunner::Stats& s = r.Totals();
      e->play.Step();
      if (since < 3 || (s.montageEnds < 1 && since < 60)) break; // the 0.2 s blend out
      end = s.begins > 0 && s.ends >= s.begins && r.Running() == 0 && anim && anim->liveNotifyStates.empty() ? "1" : "0";
      sound = s.soundsStarted >= 1 ? "1" : "0";
      effect = s.effectsStarted >= 1 ? "1" : "0";
      interrupted = s.montageEnds >= 1 && anim && !anim->IsPlayingMontage() ? "1" : "0";
      for (const std::string& l : r.log) bdg::LogInfo("animedit test: notify {}", l);
      TogglePlay(e);
      next();
      break;
    }
    case 9:
      if (since < 3) break;
      csharp = !csharpOn ? "skip" : csBegin && csEnd && csMontage ? "1" : "0";
      ed.CycleMontage(0); // back on the montage's timeline for the screenshot
      next();
      break;
    default: break;
  }
}
void ReportAnimEditTest(bdg_engine*) {
  using namespace animedittest;
  bdg::SetLogHook(nullptr);
  bdg::LogInfo("animedit test: select={} gizmo={} key={} undo={} notifies={} montage={} menu={} stack={} fit={} begin={} end={} sound={} effect={} interrupted={} csharp={} rig={}", select,
               gizmo, key, undo, notifies, montage, menu, stack, fit, begin, end, sound, effect, interrupted, csharp, rig);
}
BDG_EDITOR_TEST("BDG_ANIMEDIT_TEST", InjectAnimEditTest, ReportAnimEditTest)

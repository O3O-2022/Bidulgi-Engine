// Scripted editor checks: the Sequencer (queue 7-2). Included by Engine.cpp after animation_edit.inl.
// New checks: register with BDG_EDITOR_TEST (EditorTests/Registry.h).
#include "Sequencer/SequenceComponents.h"

// BDG_SEQUENCER_TEST=1, BDG_ASSETS = a project's Assets folder. In the Sequencer panel: "시퀀스" menu -> 새 시퀀스;
// select "mover", K at 0 s; at 2 s move it (a "set" command, like the Inspector) and K again; a camera cut track
// (camA, then camB blended over 0.5 s) and an event track whose section is added with a right-click on its lane
// (renamed "Ding", 1.5 s). Scrub to 1 s / 1.25 s: the mover is between its keys, the Game camera is camA then halfway
// to camB. Play (stepped, a SequencePlayer at 4x): the event fires at 1.5 s of sequence time and the mover ends on
// its last key. After Stop, closing the sequence puts the scene back exactly as it was before the Sequencer.
// BDG_SEQ_SHOT=1 holds at the scrubbed frame for a screenshot.
namespace seqtest {
std::string created = "-", key = "-", tracks = "-", menu = "-", scrub = "-", camera = "-", fit = "-", play = "-", event = "-", restored = "-";
int phase = 0, phaseFrame = 0;
std::string before;
}
void InjectSequencerTest(bdg_engine* e, int frame, float scale) {
  using namespace seqtest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->editor) return;
  bdg::SequencerEditor& sq = e->sequencer;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("sequencer test: {} {}: {}", name, target, err);
  };
  auto ev = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent(bdg::InputEvent{type, x * scale, y * scale, button}); };
  auto click = [&](float x, float y, int button = 1) {
    ev(T::MouseMove, x, y);
    ev(T::MouseDown, x, y, button);
    ev(T::MouseUp, x, y, button);
  };
  auto press = [&](bdg::Key k) {
    bdg::InputEvent i{T::KeyDown, 0, 0, 0};
    i.key = k;
    e->window.InjectEvent(i);
    i.type = T::KeyUp;
    e->window.InjectEvent(i);
  };
  auto clickMenu = [&](const std::string& label) {
    const auto& items = e->editor->Menu();
    for (size_t i = 0; i < items.size(); ++i) {
      float mx, my, mw, mh;
      if (items[i].label == label && e->editor->MenuItemRect(i, mx, my, mw, mh)) {
        click(mx + mw * 0.5f, my + mh * 0.5f);
        return true;
      }
    }
    bdg::LogWarn("sequencer test: no menu item \"{}\" ({} items)", label, items.size());
    return false;
  };
  auto pos = [&](const char* id) {
    std::string j;
    bdg::GetFieldJson(m->scene, id, "Transform.position", j);
    return bdg::JsonNumbers(j);
  };
  auto next = [&] { ++phase; phaseFrame = frame; };
  static const int shot = std::getenv("BDG_SEQ_SHOT") ? std::atoi(std::getenv("BDG_SEQ_SHOT")) : 0;
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) run("del", id, "{}");
    run("add", "", R"({"id":"ground","name":"Ground"})");
    run("set", "ground", R"({"path":"Transform.position","value":[0,-0.5,0]})");
    run("set", "ground", R"({"path":"Transform.scale","value":[20,1,20]})");
    run("addcomp", "ground", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"bdg:Grid"}})");
    run("add", "", R"({"id":"mover","name":"Mover"})");
    run("set", "mover", R"({"path":"Transform.position","value":[0,0.5,0]})");
    run("addcomp", "mover", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_Gold"}})");
    run("add", "", R"({"id":"camA","name":"Cam A"})");
    run("set", "camA", R"({"path":"Transform.position","value":[0,1.5,6]})");
    run("addcomp", "camA", R"({"type":"Camera"})");
    run("add", "", R"({"id":"camB","name":"Cam B"})");
    run("set", "camB", R"({"path":"Transform.position","value":[6,1.5,0]})");
    run("set", "camB", R"({"path":"Transform.rotation","value":[0,90,0]})");
    run("addcomp", "camB", R"({"type":"Camera"})");
    run("add", "", R"({"id":"door","name":"Door"})");
    m->Select("mover");
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) {
      bdg::DockState& d = *dw->dock;
      d.SelectPanel("sequencer");
      // a short window (768 x 432 UI units: 1920 px at 2.5, CI's 1280 px at 1.6667): give the timeline room, as a user
      // drags the splitter. By the dock's height in UI units, not the scale: the same scale fits on a taller window.
      const int leaf = d.FindLeaf("sequencer");
      if (leaf >= 0 && d.nodes[leaf].parent >= 0 && dw->h < 600.f) d.nodes[d.nodes[leaf].parent].ratio = 0.35f;
    }
    phase = 1;
    phaseFrame = frame;
    return;
  }
  if (shot == 1 && phase == 7) return;
  const int since = frame - phaseFrame;
  float x = 0, y = 0;
  switch (phase) {
    case 1: // the sequence menu -> 새 시퀀스 만들기
      if (since == 3) {
        before = [&] { std::string j; bdg::GetFieldJson(m->scene, "mover", "Transform.position", j); return j; }();
        if (sq.ControlCenter("seq", x, y)) click(x, y);
      } else if (since == 5) {
        clickMenu("새 시퀀스 만들기");
        next();
      }
      break;
    case 2: // K at 0 s
      if (since < 2) break;
      created = !sq.path.empty() && sq.Doc() ? "1" : "0";
      sq.SetTime(0);
      press(bdg::Key::K);
      next();
      break;
    case 3: // at 2 s: move it (like the Inspector), K
      if (since == 2) sq.SetTime(2.f);
      if (since == 4) {
        run("set", "mover", R"({"path":"Transform.position","value":[4,0.5,0]})");
        press(bdg::Key::K);
        next();
      }
      break;
    case 4: { // the transform track has its two keys; a camera cut and an event track
      if (since < 2) break;
      auto d = sq.Doc();
      const bdg::SeqTrack* tr = d && !d->tracks.empty() ? &d->tracks[0] : nullptr;
      key = tr && tr->kind == bdg::SeqTrack::Kind::Transform && tr->object == "mover" && tr->curves[0].keys.size() == 2 &&
                    std::fabs(tr->curves[0].keys[1].v - 4.f) < 1e-3f
                ? "1"
                : "0";
      bdg::SequenceDef nd = *d;
      nd.length = 3;
      sq.EditSequence(*m, nd, "Length");
      bdg::SeqTrack cam;
      cam.kind = bdg::SeqTrack::Kind::Camera;
      const int ci = sq.AddTrack(*m, cam);
      sq.AddSection(*m, ci, {0.f, 1.f, "", "", "camA"});
      sq.AddSection(*m, ci, {1.f, 3.f, "", "", "camB", 0.5f});
      bdg::SeqTrack evt;
      evt.kind = bdg::SeqTrack::Kind::Event;
      evt.object = "door";
      sq.AddTrack(*m, evt);
      next();
      break;
    }
    case 5: // right-click the event lane at 1.5 s -> 섹션 추가
      if (since == 2) {
        if (sq.TrackPoint(2, 1.5f, x, y)) click(x, y, 3);
        else if (sq.ControlCenter("seq", x, y)) { // a short panel: scroll the lanes up, try again
          bdg::InputEvent wh{T::Wheel, x * scale, (y + 50) * scale, 0};
          wh.wheel = -1;
          e->window.InjectEvent(wh);
          phaseFrame = frame - 1;
        }
      } else if (since == 4) {
        clickMenu("섹션 추가");
      } else if (since == 6) {
        auto d = sq.Doc();
        const bool ok = d && d->tracks.size() == 3 && d->tracks[2].sections.size() == 1 && std::fabs(d->tracks[2].sections[0].start - 1.5f) < 0.05f;
        menu = ok ? "1" : "0";
        tracks = d && d->tracks.size() == 3 && d->tracks[1].sections.size() == 2 ? "1" : "0";
        if (ok) {
          bdg::SeqSection s = d->tracks[2].sections[0];
          s.name = "Ding";
          sq.EditSection(*m, 2, 0, s);
        }
        sq.SetTime(1.f);
        next();
      }
      break;
    case 6: // scrubbed to 1 s: between the keys, camera A cut to B
      if (since == 2) {
        const auto p = pos("mover");
        scrub = p.size() == 3 && std::fabs(p[0] - 2.f) < 0.02f && std::fabs(p[1] - 0.5f) < 1e-3f ? "1" : "0";
        if (scrub == "0") bdg::LogWarn("sequencer test: mover at {} after scrubbing to 1 s", p.empty() ? -1.f : p[0]);
        sq.SetTime(1.25f);
      } else if (since == 4) {
        const bdg::SequenceCameraState& c = bdg::SequenceCamera();
        camera = c.on && c.cut == "camB" && std::fabs(c.camera.position.x - 3.f) < 0.05f && std::fabs(c.camera.position.z - 3.f) < 0.05f ? "1" : "0";
        if (camera == "0") bdg::LogWarn("sequencer test: camera {} {} at ({:.2f}, {:.2f})", c.on, c.cut, c.camera.position.x, c.camera.position.z);
        std::string why;
        fit = sq.Fits(&why) ? "1" : "0";
        if (fit == "0") bdg::LogWarn("sequencer test: does not fit: {}", why);
        next();
      }
      break;
    case 7: // play (stepped): a SequencePlayer at 4x
      if (since == 1) {
        run("add", "", R"({"id":"director","name":"Director"})");
        run("addcomp", "director", std::format(R"({{"type":"SequencePlayer","value":{{"sequence":"{}","speed":4}}}})", sq.path));
      } else if (since == 3) {
        TogglePlay(e);
        e->play.SetPaused(true);
        next();
      }
      break;
    case 8: { // until it finishes
      e->play.Step();
      const bdg::SequenceRunner& r = e->play.Sequences();
      const bool done = std::any_of(r.log.begin(), r.log.end(), [](const auto& f) { return f.kind == "finished"; });
      if (!done && since < 120) break;
      for (const auto& f : r.log)
        if (f.kind == "event") event = f.name == "Ding" && f.object == "door" && std::fabs(f.time - 1.5f) < 0.05f ? "1" : "0";
      const auto p = pos("mover");
      play = done && p.size() == 3 && std::fabs(p[0] - 4.f) < 1e-3f ? "1" : "0";
      TogglePlay(e);
      next();
      break;
    }
    case 9: // closing the sequence puts the scene back
      if (since < 3) break;
      sq.Close(*m);
      {
        std::string after;
        bdg::GetFieldJson(m->scene, "mover", "Transform.position", after);
        restored = after == before && !bdg::SequenceCamera().on ? "1" : "0";
        if (restored == "0") bdg::LogWarn("sequencer test: mover {} (was {}), camera {}", after, before, bdg::SequenceCamera().on);
      }
      next();
      break;
    default: break;
  }
}
void ReportSequencerTest(bdg_engine*) {
  using namespace seqtest;
  bdg::LogInfo("sequencer test: new={} key={} tracks={} menu={} scrub={} camera={} fit={} play={} event={} restored={}", created, key, tracks, menu, scrub, camera,
               fit, play, event, restored);
}
BDG_EDITOR_TEST("BDG_SEQUENCER_TEST", InjectSequencerTest, ReportSequencerTest)

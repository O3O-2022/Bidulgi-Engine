// Queue 7-2: sequences — curves and tangents, restore state, camera cuts, sections, the play-mode runner.
#include "bdg_test.h"
#include "Anim/AnimAssets.h"
#include "Core/Command.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include "Sequencer/Sequence.h"
#include "Sequencer/SequenceComponents.h"
#include "Sequencer/SequencePlayback.h"
#include <cmath>
#include <format>

using namespace bdg;

namespace {
bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
Curve Two(KeyInterp m) {
  Curve c;
  c.Set({0, 0, m});
  c.Set({1, 10, m});
  return c;
}
}

TEST_CASE("sequence curves: linear, constant, auto (flat ends, no overshoot), bezier tangents (queue 7-2)") {
  Curve lin = Two(KeyInterp::Linear);
  CHECK(Near(lin.Eval(0.5f), 5.f) && Near(lin.Eval(-1), 0.f) && Near(lin.Eval(3), 10.f)); // held outside
  Curve step = Two(KeyInterp::Constant);
  CHECK(Near(step.Eval(0.99f), 0.f) && Near(step.Eval(1.f), 10.f));
  Curve aut = Two(KeyInterp::Auto); // flat end tangents: eases in and out, symmetric
  CHECK(Near(aut.Eval(0.5f), 5.f) && aut.Eval(0.25f) < 2.5f && aut.Eval(0.75f) > 7.5f);
  Curve bez = Two(KeyInterp::Bezier);
  bez.keys[0].outTan = 30; // steep start
  CHECK(bez.Eval(0.2f) > lin.Eval(0.2f) + 1.f);
  bez.keys[0].outTan = 10, bez.keys[1].inTan = 10; // tangents equal to the slope: a straight line
  CHECK(Near(bez.Eval(0.3f), 3.f));
  // auto through a peak and a plateau: never beyond the keys
  Curve peak;
  for (auto [t, v] : {std::pair{0.f, 0.f}, {1.f, 10.f}, {2.f, 0.f}, {3.f, 0.f}, {4.f, 5.f}}) peak.Set({t, v});
  CHECK(Near(peak.keys[1].outTan, 0.f) && Near(peak.keys[3].outTan, 0.f));
  float lo = 1e9f, hi = -1e9f;
  for (float t = 0; t <= 4.f; t += 0.01f) lo = std::min(lo, peak.Eval(t)), hi = std::max(hi, peak.Eval(t));
  CHECK(lo >= -1e-3f && hi <= 10.f + 1e-3f);
  Curve rise; // a monotone run stays monotone (clamped auto tangents)
  for (auto [t, v] : {std::pair{0.f, 0.f}, {1.f, 9.f}, {2.f, 10.f}}) rise.Set({t, v});
  float prev = -1;
  bool mono = true;
  for (float t = 0; t <= 2.f; t += 0.01f) mono = mono && rise.Eval(t) >= prev - 1e-4f, prev = rise.Eval(t);
  CHECK(mono);
  CHECK(rise.Remove(1.f) && rise.keys.size() == 2);
}

TEST_CASE("sequence files: JSONL round trip, track kinds, sections (queue 7-2)") {
  SequenceDef d;
  d.length = 6;
  SeqTrack tr = MakeTransformTrack("hero");
  tr.curves[0].Set({0, 0, KeyInterp::Linear});
  tr.curves[0].Set({2, 4, KeyInterp::Bezier, 1, 2});
  d.tracks.push_back(tr);
  SeqTrack f = MakeFieldTrack("lamp", "Light.color", "[1,0.5,0.25,1]");
  CHECK(f.value == "array" && f.channels.size() == 4);
  f.curves[1].Set({1, 0.75f});
  d.tracks.push_back(f);
  SeqTrack cam;
  cam.kind = SeqTrack::Kind::Camera;
  cam.sections = {{0, 3, "", "", "camA"}, {3, 6, "", "", "camB", 0.5f}};
  d.tracks.push_back(cam);
  SeqTrack ev;
  ev.kind = SeqTrack::Kind::Event;
  ev.object = "door";
  ev.sections = {{2.5f, 2.5f, "", "Open"}};
  d.tracks.push_back(ev);
  SequenceDef back;
  std::string err;
  CHECK(ParseSequence(WriteSequence(d), back, &err));
  CHECK(back.tracks.size() == 4 && Near(back.length, 6) && back.tracks[0].curves[0].keys.size() == 2);
  CHECK(back.tracks[0].curves[0].keys[1].interp == KeyInterp::Bezier && Near(back.tracks[0].curves[0].keys[1].outTan, 2));
  CHECK(back.tracks[1].field == "Light.color" && back.tracks[1].curves[1].keys.size() == 1);
  CHECK(back.tracks[2].sections[1].target == "camB" && Near(back.tracks[2].sections[1].blend, 0.5f));
  CHECK(WriteSequence(back) == WriteSequence(d));
  CHECK(!ParseSequence("{\"track\":\"teleport\"}", back, &err) && !err.empty());
}

TEST_CASE("sequence restore state: the preview writes values, Restore puts every one back (queue 7-2)") {
  Scene scene;
  scene.Create("box", "Box");
  std::string err;
  CHECK(scene.AddComponent("box", Transform::StaticType(), R"({"position":[1,2,3]})", &err));
  CHECK(scene.AddComponent("box", Camera::StaticType(), R"({"fov":60})", &err));
  std::string before;
  CHECK(GetFieldJson(scene, "box", "Transform.position", before));
  SequenceDef d;
  SeqTrack tr = MakeTransformTrack("box");
  tr.curves[0].Set({0, 0, KeyInterp::Linear}); // pos.x 0 -> 10 over 2 s; y and z keep the object's values
  tr.curves[0].Set({2, 10, KeyInterp::Linear});
  d.tracks.push_back(tr);
  SeqTrack fov = MakeFieldTrack("box", "Camera.fov", "60");
  fov.curves[0].Set({0, 30, KeyInterp::Linear});
  fov.curves[0].Set({2, 90, KeyInterp::Linear});
  d.tracks.push_back(fov);
  SequenceApplier a;
  a.Apply(scene, d, 1.f, {});
  std::vector<float> p = JsonNumbers([&] { std::string j; GetFieldJson(scene, "box", "Transform.position", j); return j; }());
  CHECK(p.size() == 3 && Near(p[0], 5) && Near(p[1], 2) && Near(p[2], 3));
  std::string fj;
  CHECK(GetFieldJson(scene, "box", "Camera.fov", fj) && Near(JsonNumbers(fj)[0], 60));
  a.Apply(scene, d, 2.f, {}); // again: originals are kept from the first time, not overwritten
  CHECK(a.Saved() == 2);
  a.Restore(scene);
  std::string after;
  CHECK(GetFieldJson(scene, "box", "Transform.position", after) && after == before);
  CHECK(GetFieldJson(scene, "box", "Camera.fov", fj) && Near(JsonNumbers(fj)[0], 60));
  CHECK(!a.Active() && a.Saved() == 0);
}

TEST_CASE("sequence camera cuts: the active cut by time, blended from the previous one (queue 7-2)") {
  Scene scene;
  std::string err;
  for (auto [id, x] : {std::pair{"camA", 0.f}, {"camB", 10.f}}) {
    scene.Create(id, id);
    CHECK(scene.AddComponent(id, Transform::StaticType(), std::format(R"({{"position":[{},1,5]}})", x), &err));
    CHECK(scene.AddComponent(id, Camera::StaticType(), R"({"fov":50})", &err));
  }
  SequenceDef d;
  d.length = 4;
  SeqTrack cam;
  cam.kind = SeqTrack::Kind::Camera;
  cam.sections = {{0, 2, "", "", "camA"}, {2, 4, "", "", "camB", 0.5f}};
  d.tracks.push_back(cam);
  CHECK(EvalCamera(d, 1.99f).camera == "camA" && EvalCamera(d, 1.99f).from.empty());
  SeqCut c = EvalCamera(d, 2.25f);
  CHECK(c.camera == "camB" && c.from == "camA" && Near(c.blend, 0.5f));
  CHECK(EvalCamera(d, 2.6f).from.empty() && EvalCamera(d, 4.f).camera == "camB"); // the last cut holds to the end
  SequenceApplier a;
  a.Apply(scene, d, 2.25f, {});
  CHECK(SequenceCamera().on && SequenceCamera().cut == "camB" && Near(SequenceCamera().camera.position.x, 5.f));
  a.Apply(scene, d, 3.f, {});
  CHECK(Near(SequenceCamera().camera.position.x, 10.f));
  a.Restore(scene);
  CHECK(!SequenceCamera().on);
}

TEST_CASE("sequence sections: crossed once in time order, sub-sequences in the parent's time (queue 7-2)") {
  SequenceDef sub;
  sub.length = 2;
  SeqTrack se;
  se.kind = SeqTrack::Kind::Event;
  se.object = "door";
  se.sections = {{0.5f, 0.5f, "", "Creak"}};
  sub.tracks.push_back(se);
  SequenceDef d;
  d.length = 6;
  SeqTrack ev;
  ev.kind = SeqTrack::Kind::Event;
  ev.object = "door";
  ev.sections = {{1.f, 1.f, "", "Open"}, {0.f, 0.f, "", "Start"}};
  d.tracks.push_back(ev);
  SeqTrack st;
  st.kind = SeqTrack::Kind::Sub;
  st.sections = {{3.f, 5.f, "Sub.sequence"}};
  d.tracks.push_back(st);
  auto load = [&](const std::string& p) -> const SequenceDef* { return p == "Sub.sequence" ? &sub : nullptr; };
  std::vector<SeqFire> f;
  CrossedSections(d, 0.f, 0.5f, true, f, load);
  CHECK(f.size() == 1 && f[0].section.name == "Start");
  f.clear();
  CrossedSections(d, 0.9f, 1.1f, false, f, load);
  CHECK(f.size() == 1 && f[0].section.name == "Open");
  f.clear();
  CrossedSections(d, 1.f, 1.2f, false, f, load); // already passed
  CHECK(f.empty());
  CrossedSections(d, 3.4f, 3.6f, false, f, load);
  CHECK(f.size() == 1 && f[0].section.name == "Creak" && Near(f[0].section.start, 3.5f));
}

TEST_CASE("sequence runner: SequencePlayer plays on start, moves the scene, fires events, finishes (queue 7-2)") {
  AnimAssets& store = AnimAssets::Instance();
  store.SetRoot("");
  SequenceDef d;
  d.length = 1;
  SeqTrack tr = MakeTransformTrack("box");
  tr.curves[1].Set({0, 0, KeyInterp::Linear});
  tr.curves[1].Set({1, 2, KeyInterp::Linear});
  d.tracks.push_back(tr);
  SeqTrack ev;
  ev.kind = SeqTrack::Kind::Event;
  ev.object = "box";
  ev.sections = {{0.5f, 0.5f, "", "Ding"}};
  d.tracks.push_back(ev);
  store.Remember("Cut/Test.sequence", WriteSequence(d));
  Scene scene;
  std::string err;
  scene.Create("box", "Box");
  CHECK(scene.AddComponent("box", Transform::StaticType(), "", &err));
  scene.Create("director", "Director");
  CHECK(scene.AddComponent("director", SequencePlayer::StaticType(), R"({"sequence":"Cut/Test.sequence"})", &err));
  CommandBus bus(scene);
  SequenceRunner r;
  r.Begin(scene, nullptr);
  for (int i = 0; i < 30; ++i) r.Tick(scene, bus, 1.f / 60, nullptr, nullptr);
  std::string j;
  CHECK(GetFieldJson(scene, "box", "Transform.position", j) && Near(JsonNumbers(j)[1], 1.f, 0.02f));
  CHECK(!r.log.empty() && r.log[0].name == "Ding" && Near(r.log[0].time, 0.5f));
  SequencePlayer& sp = *static_cast<SequencePlayer*>(scene.Find("director")->Find("SequencePlayer")->data);
  CHECK(sp.IsPlaying() && Near(sp.GetTime(), 0.5f, 0.02f));
  sp.Pause();
  r.Tick(scene, bus, 1.f / 60, nullptr, nullptr);
  const float paused = sp.GetTime();
  for (int i = 0; i < 10; ++i) r.Tick(scene, bus, 1.f / 60, nullptr, nullptr);
  CHECK(!sp.IsPlaying() && Near(sp.GetTime(), paused));
  sp.SetTime(0.9f);
  sp.Play();
  for (int i = 0; i < 12; ++i) r.Tick(scene, bus, 1.f / 60, nullptr, nullptr);
  CHECK(!sp.IsPlaying() && Near(sp.GetTime(), 1.f) && r.log.back().kind == "finished");
  CHECK(GetFieldJson(scene, "box", "Transform.position", j) && Near(JsonNumbers(j)[1], 2.f));
  r.End(scene);
  store.Clear();
}

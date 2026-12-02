// Lane C: animation editing — additive key layers, montages, notifies and notify states.
#include "bdg_test.h"
#include "Anim/AnimAssets.h"
#include "Anim/AnimEdit.h"
#include "Anim/AnimationSystem.h"
#include "Anim/Montage.h"
#include "Anim/TestRig.h"
#include "Assets/GltfImport.h"
#include "Core/Command.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include <cmath>
#include <cstdio>

using namespace bdg;

namespace {
bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
bool SameRot(const glm::quat& a, const glm::quat& b, float eps = 1e-3f) { return std::fabs(std::fabs(glm::dot(a, b)) - 1.f) <= eps; }
std::shared_ptr<SkinnedModelData> Rig(ImportedModel& im) {
  const std::string text = MakeTestRigGltf();
  std::string err;
  if (!ImportGltfMemory(text.data(), text.size(), ".", im, &err)) return nullptr;
  return im.skinned;
}
std::string Phases(const std::vector<NotifyFire>& f) {
  std::string s;
  for (const NotifyFire& x : f) s += std::string(s.empty() ? "" : " ") + NotifyPhaseName(x.phase) + std::to_string(x.index);
  return s;
}
const glm::vec3 kUp(0, 1, 0);
}

TEST_CASE("anim edit: additive key layers interpolate over the source clip, weight / mute, solve, bake, files (lane C-1)") {
  ImportedModel im;
  auto data = Rig(im);
  CHECK(data != nullptr);
  if (!data) return;
  const Skeleton& sk = data->skeleton;
  const AnimClip& idle = *data->Clip("Idle");
  const int spine = sk.Find("Spine");
  AnimClipEdit edit;
  edit.model = "Tests/Rig.gltf";
  edit.clip = "Idle";
  edit.layers.push_back({});
  AnimKeyTrack* tr = edit.layers[0].Track("Spine", true);
  tr->Set({0.f, glm::vec3(0.f), glm::quat(1, 0, 0, 0)});
  tr->Set({1.f, glm::vec3(0, 0.2f, 0), glm::angleAxis(glm::radians(90.f), kUp)});
  tr->Set({1.f, glm::vec3(0, 0.1f, 0), glm::angleAxis(glm::radians(90.f), kUp)}); // same time: replaced
  CHECK_EQ(tr->keys.size(), (size_t)2);
  LocalPose src, ed;
  for (float t : {0.f, 0.5f, 1.f, 1.7f}) {
    RestPose(sk, src);
    SampleClip(idle, t, src);
    SampleEdited(sk, idle, &edit, t, ed);
    const float deg = std::min(t, 1.f) * 90.f; // halfway between keys: half the delta; after the last key: held
    CHECK(SameRot(ed.r[spine], glm::normalize(src.r[spine] * glm::angleAxis(glm::radians(deg), kUp))));
    CHECK(Near(ed.t[spine].y - src.t[spine].y, std::min(t, 1.f) * 0.1f));
    CHECK(ed.r[sk.Find("Head")] == src.r[sk.Find("Head")]); // bones without keys keep the source
  }
  // the source clip's keys never change
  const AnimClip before = idle;
  CHECK(idle.channels.size() == before.channels.size());
  edit.layers[0].weight = 0.5f;
  SampleEdited(sk, idle, &edit, 1.f, ed);
  RestPose(sk, src);
  SampleClip(idle, 1.f, src);
  CHECK(SameRot(ed.r[spine], glm::normalize(src.r[spine] * glm::angleAxis(glm::radians(45.f), kUp))));
  CHECK(Near(ed.t[spine].y - src.t[spine].y, 0.05f));
  edit.layers[0].mute = true;
  SampleEdited(sk, idle, &edit, 1.f, ed);
  CHECK(SameRot(ed.r[spine], src.r[spine]) && Near(ed.t[spine].y, src.t[spine].y));
  edit.layers[0].mute = false;
  edit.layers[0].weight = 1.f;

  // "Add Key": the key that puts the bone at a gizmo target, with a second (half-weight) layer above it
  edit.layers.push_back({"Layer 2", 0.5f, false, {}});
  edit.layers[1].Track("Spine", true)->Set({0.f, glm::vec3(0.f), glm::angleAxis(glm::radians(40.f), glm::vec3(1, 0, 0))});
  const glm::quat target = glm::angleAxis(glm::radians(30.f), glm::normalize(glm::vec3(0, 1, 1)));
  const glm::vec3 targetT(0.05f, 0.4f, 0.f);
  AnimKey k = SolveLayerKey(sk, idle, edit.layers, 0, spine, 0.5f, targetT, target);
  edit.layers[0].Track("Spine", true)->Set(k);
  SampleEdited(sk, idle, &edit, 0.5f, ed);
  CHECK(SameRot(ed.r[spine], target) && Near(glm::length(ed.t[spine] - targetT), 0.f));
  k = SolveLayerKey(sk, idle, edit.layers, 1, spine, 0.5f, targetT, glm::angleAxis(glm::radians(-20.f), kUp)); // layer at weight 0.5
  edit.layers[1].Track("Spine", true)->Set(k);
  SampleEdited(sk, idle, &edit, 0.5f, ed);
  CHECK(SameRot(ed.r[spine], glm::angleAxis(glm::radians(-20.f), kUp)));

  // bake: a new clip that plays the edited motion by itself
  AnimClip baked = BakeKeyLayers(sk, idle, edit.layers, 30.f, "IdleEdited");
  CHECK(baked.name == "IdleEdited" && Near(baked.duration, idle.duration));
  LocalPose bp;
  for (float t : {0.f, 0.5f, 1.f, 2.f}) {
    RestPose(sk, bp);
    SampleClip(baked, t, bp);
    SampleEdited(sk, idle, &edit, t, ed);
    CHECK(SameRot(bp.r[spine], ed.r[spine]) && Near(glm::length(bp.t[spine] - ed.t[spine]), 0.f));
  }
  // files: .animedit and .anim round trips
  edit.notifies.push_back({AnimNotify::Kind::Sound, "", "Audio/Step.wav", "Head", 0.25f, 0.f, 0.8f, 1});
  edit.notifies.push_back({AnimNotify::Kind::Effect, "Trail", "Fx/Trail.vfx", "Spine", 0.5f, 0.4f, 1.f, 2});
  AnimClipEdit back;
  std::string err;
  CHECK(ParseAnimEdit(WriteAnimEdit(edit), back, &err));
  CHECK(back.model == edit.model && back.clip == "Idle" && back.layers.size() == 2 && back.layers[1].weight == 0.5f);
  CHECK(back.layers[0].Track("Spine") && back.layers[0].Track("Spine")->keys.size() == 3);
  CHECK(back.notifies.size() == 2 && back.notifies[1].IsState() && Near(back.notifies[1].End(), 0.9f) && back.notifies[0].volume == 0.8f);
  CHECK(WriteAnimEdit(back) == WriteAnimEdit(edit)); // same document, same bytes
  AnimClip clipBack;
  std::string model;
  CHECK(ParseAnimClipFile(WriteAnimClipFile(baked, sk, "Tests/Rig.gltf"), sk, clipBack, &model, &err));
  CHECK(model == "Tests/Rig.gltf" && clipBack.name == "IdleEdited" && clipBack.channels.size() == baked.channels.size());
}

TEST_CASE("anim notify: point and state timing — begin / tick / end, passed over in one step, looping (lane C-3, C-4)") {
  std::vector<AnimNotify> list(3);
  list[0].time = 0.3f;                              // point
  list[1].time = 0.5f, list[1].duration = 0.3f;     // state [0.5, 0.8)
  list[2].time = 1.0f, list[2].duration = 0.05f;    // short state
  NotifyTracker t;
  std::vector<NotifyFire> f;
  t.Advance(list, 0.f, 0.25f, true, 0.25f, f);
  CHECK(f.empty());
  t.Advance(list, 0.25f, 0.35f, false, 0.1f, f);
  CHECK_EQ(Phases(f), std::string("point0"));
  f.clear();
  t.Advance(list, 0.35f, 0.6f, false, 0.25f, f);
  CHECK_EQ(Phases(f), std::string("begin1"));
  CHECK(t.Active(1));
  f.clear();
  t.Advance(list, 0.6f, 0.7f, false, 0.1f, f);
  CHECK(Phases(f) == "tick1" && Near(f[0].dt, 0.1f));
  f.clear();
  t.Advance(list, 0.7f, 1.1f, false, 0.4f, f); // leaves [0.5, 0.8) and passes the whole short state
  CHECK_EQ(Phases(f), std::string("end1 begin2 end2"));
  CHECK(t.ActiveStates().empty());
  f.clear();
  // a point exactly at the start fires only on the first step
  std::vector<AnimNotify> atZero(1);
  NotifyTracker z;
  z.Advance(atZero, 0.f, 0.1f, true, 0.1f, f);
  z.Advance(atZero, 0.1f, 0.2f, false, 0.1f, f);
  CHECK_EQ(Phases(f), std::string("point0"));
  f.clear();
  // looping: the state that covers the loop point ends at the wrap and begins again
  std::vector<AnimNotify> loop(1);
  loop[0].time = 0.f, loop[0].duration = 2.f;
  NotifyTracker l;
  l.Advance(loop, 0.f, 1.9f, true, 1.9f, f);
  l.Advance(loop, 1.9f, 2.f, false, 0.1f, f); // reaches the clip end: [0, 2) is left
  l.EndAll(f);
  l.Advance(loop, 0.f, 0.05f, true, 0.1f, f);
  CHECK_EQ(Phases(f), std::string("begin0 end0 begin0"));
  f.clear();
  l.EndAll(f);
  CHECK_EQ(Phases(f), std::string("end0"));
}

TEST_CASE("montage: sections jump and loop, auto blend out, stop and interruption always end notify states (lane C-2, C-4)") {
  auto def = std::make_shared<MontageDef>();
  def->clip = "Attack";
  def->length = 2.f;
  def->blendIn = 0.1f;
  def->blendOut = 0.2f;
  def->sections = {{"Start", 0.f, "Loop"}, {"Loop", 0.5f, "Loop"}, {"End", 1.5f, ""}};
  def->notifies.resize(2);
  def->notifies[0].kind = AnimNotify::Kind::Window, def->notifies[0].name = "Hit", def->notifies[0].time = 0.6f, def->notifies[0].duration = 1.0f;
  def->notifies[1].time = 1.7f; // point in End
  def->Normalize();
  CHECK(def->FindSection("Loop") == 1 && Near(def->SectionEnd(1), 1.5f) && Near(def->SectionEnd(2), 2.f) && def->SectionAt(1.f) == 1);
  MontageInstance m;
  CHECK(m.Start(def, "Attack.montage", 1.f, ""));
  std::vector<MontageInstance::Event> ev;
  std::vector<NotifyFire> f;
  m.Update(0.05f, ev, f);
  CHECK(m.GetState() == MontageInstance::State::BlendingIn && Near(m.Weight(), 0.5f));
  m.Update(0.25f, ev, f);
  CHECK(Near(m.Weight(), 1.f) && m.SectionName() == "Start" && Near(m.Position(), 0.3f));
  m.Update(0.4f, ev, f); // into Loop (contiguous) and into the Hit window
  CHECK(m.SectionName() == "Loop" && Near(m.Position(), 0.7f) && Phases(f) == "begin0");
  f.clear();
  m.Update(0.9f, ev, f); // 1.6 -> past Loop's end (1.5): back to 0.5 (+0.1), the window ends at the jump, begins again
  CHECK(Near(m.Position(), 0.6f) && m.SectionName() == "Loop");
  CHECK_EQ(Phases(f), std::string("tick0 end0 begin0"));
  f.clear();
  CHECK(m.JumpToSection("End", f));
  CHECK(Phases(f) == "end0" && Near(m.Position(), 1.5f) && ev.empty());
  f.clear();
  m.Update(0.15f, ev, f); // 1.65: not yet within blendOut (0.2) of the end
  CHECK(ev.empty() && Phases(f) == "begin0 end0"); // End starts inside the window's range (to 1.6): it runs there again
  f.clear();
  m.Update(0.2f, ev, f);  // 1.85: blend out starts (not interrupted), timed to end at 2.0; the point at 1.7 fires
  CHECK(ev.size() == 1 && ev[0].kind == MontageInstance::Event::Kind::BlendingOut && !ev[0].interrupted && Phases(f) == "point1");
  m.Update(0.1f, ev, f);
  CHECK(m.Weight() < 1.f && m.Weight() > 0.f && !m.Done());
  m.Update(0.3f, ev, f);
  CHECK(m.Done() && ev.size() == 2 && ev[1].kind == MontageInstance::Event::Kind::Ended && !ev[1].interrupted);

  // interrupted: Stop while the window is active ends it at once, then blends out, then ends (interrupted)
  MontageInstance s;
  s.Start(def, "Attack.montage", 2.f, "Loop"); // rate 2, from Loop
  ev.clear();
  f.clear();
  s.Update(0.1f, ev, f);
  CHECK(Phases(f) == "begin0" && Near(s.Position(), 0.7f));
  f.clear();
  s.Stop(0.2f, ev, f);
  CHECK(Phases(f) == "end0" && ev.size() == 1 && ev[0].interrupted && s.GetState() == MontageInstance::State::BlendingOut);
  f.clear();
  s.Update(0.1f, ev, f);
  CHECK(f.empty() && !s.Done()); // no notifies after an interruption
  s.Update(0.15f, ev, f);
  CHECK(s.Done() && ev.size() == 2 && ev[1].kind == MontageInstance::Event::Kind::Ended && ev[1].interrupted);
  // stop with no blend: blending out and ended in the same call
  MontageInstance q;
  q.Start(def, "Attack.montage", 1.f, "Loop");
  ev.clear();
  f.clear();
  q.Update(0.2f, ev, f);
  q.Stop(0.f, ev, f);
  CHECK(q.Done() && Phases(f) == "begin0 end0" && ev.size() == 2);
  // file round trip
  MontageDef back;
  std::string err;
  CHECK(ParseMontage(WriteMontage(*def), back, &err));
  CHECK(back.sections.size() == 3 && back.sections[1].next == "Loop" && back.notifies.size() == 2 && back.notifies[0].kind == AnimNotify::Kind::Window);
}

TEST_CASE("animation system: edited clips, PlayMontage on a slot, notifies end when interrupted and when play stops (lane C)") {
  ImportedModel im;
  auto data = Rig(im);
  CHECK(data != nullptr);
  if (!data) return;
  RememberSkinnedModel("Tests/LaneCRig.gltf", 0, data);
  Scene scene;
  scene.Create("hero", "Hero");
  std::string err;
  CHECK(scene.AddComponent("hero", Transform::StaticType(), "", &err));
  CHECK(scene.AddComponent("hero", MeshRenderer::StaticType(), R"({"mesh":"Tests/LaneCRig.gltf"})", &err));
  CHECK(scene.AddComponent("hero", Animator::StaticType(), R"({"clip":"Idle"})", &err));
  AnimationSystem sys;
  sys.Begin(nullptr);
  AnimAssets& store = AnimAssets::Instance();
  store.SetRoot(""); // documents in memory only (no files written by this test)
  store.Remember("Anim/LaneCRig_Idle.animedit",
                 R"({"v":1, "model":"Tests/LaneCRig.gltf", "clip":"Idle", "layers":[{"name":"L", "weight":1, "tracks":[{"bone":"Head", "keys":[{"t":0, "pos":[0,0,0], "rot":[0,0.7071068,0,0.7071068]}]}]}],
      "notifies":[{"kind":"window", "name":"Breath", "t":1.5, "dur":0.5}, {"kind":"event", "name":"Blink", "t":0.25}]})");
  store.Remember("Anim/Swing.montage", R"({"v":1, "model":"Tests/LaneCRig.gltf", "clip":"Run", "slot":"UpperBody", "fromBone":"Spine", "blendIn":0.1, "blendOut":0.1,
      "sections":[{"name":"A", "t":0}], "notifies":[{"kind":"effect", "name":"Trail", "asset":"Fx/Trail.vfx", "bone":"Head", "t":0.05, "dur":10}]})");
  std::vector<AnimationSystem::Event> events;
  auto count = [](const std::vector<AnimationSystem::NotifyEvent>& v, NotifyFire::Phase p, const char* label) {
    int n = 0;
    for (const auto& e : v) n += e.phase == p && e.notify.Label() == label;
    return n;
  };
  for (int i = 0; i < 30; ++i) sys.Tick(scene, 1.f / 60, events);
  // the key layer turns the head 90 degrees about Y on top of Idle
  const AnimationSystem::Pose* pose = sys.PoseOf("hero");
  const AnimatorRuntime* rt = sys.RuntimeOf("hero");
  auto edited = store.Edit("Tests/LaneCRig.gltf", "Idle");
  CHECK(pose != nullptr && rt != nullptr && edited != nullptr);
  if (pose && rt && edited) {
    LocalPose lp;
    std::vector<glm::mat4> model;
    SampleEdited(data->skeleton, *data->Clip("Idle"), edited.get(), rt->Current().time, lp);
    PoseToModel(data->skeleton, lp, model);
    CHECK(Near(glm::length(glm::vec3(model[3][0]) - glm::vec3(pose->model[3][0])), 0.f, 1e-3f)); // the layer is in the played pose
    SampleEdited(data->skeleton, *data->Clip("Idle"), nullptr, rt->Current().time, lp);
    PoseToModel(data->skeleton, lp, model);
    CHECK(glm::length(glm::vec3(model[3][0]) - glm::vec3(pose->model[3][0])) > 0.5f); // and differs from the source
  }
  std::vector<AnimationSystem::NotifyEvent> n = sys.TakeNotifies();
  CHECK_EQ(count(n, NotifyFire::Phase::Point, "Blink"), 1);
  Animator& a = *static_cast<Animator*>(scene.Find("hero")->Find("Animator")->data);
  for (int i = 0; i < 70; ++i) sys.Tick(scene, 1.f / 60, events); // 1.67 s: inside the Breath window
  CHECK(a.IsNotifyStateActive("Breath"));
  n = sys.TakeNotifies();
  CHECK(count(n, NotifyFire::Phase::Begin, "Breath") == 1 && count(n, NotifyFire::Phase::Tick, "Breath") > 0);
  for (int i = 0; i < 40; ++i) sys.Tick(scene, 1.f / 60, events); // Idle loops at 2 s: the window ends, Blink again
  n = sys.TakeNotifies();
  CHECK(count(n, NotifyFire::Phase::End, "Breath") == 1 && count(n, NotifyFire::Phase::Point, "Blink") == 1 && !a.IsNotifyStateActive("Breath"));

  a.PlayMontage("Anim/Swing.montage", 1.f, "");
  for (int i = 0; i < 12; ++i) sys.Tick(scene, 1.f / 60, events);
  CHECK(a.IsPlayingMontage() && a.CurrentMontage() == "Anim/Swing.montage" && a.CurrentSection() == "A" && a.IsNotifyStateActive("Trail"));
  n = sys.TakeNotifies();
  CHECK_EQ(count(n, NotifyFire::Phase::Begin, "Trail"), 1);
  for (const auto& e : n)
    if (e.phase == NotifyFire::Phase::Begin && e.notify.name == "Trail") CHECK(e.position.y > 0.5f); // at the head bone
  const auto* ms = sys.MontagesOf("hero");
  CHECK(ms && ms->size() == 1 && Near((*ms)[0].Weight(), 1.f));
  // the same montage again on the same slot: the first is interrupted, its Trail ends at once
  a.PlayMontage("Anim/Swing.montage", 1.f, "");
  sys.Tick(scene, 1.f / 60, events);
  n = sys.TakeNotifies();
  std::vector<AnimationSystem::MontageEvent> me = sys.TakeMontageEvents();
  CHECK(count(n, NotifyFire::Phase::End, "Trail") == 1 && me.size() == 1 && !me[0].ended && me[0].interrupted);
  for (int i = 0; i < 12; ++i) sys.Tick(scene, 1.f / 60, events);
  me = sys.TakeMontageEvents();
  CHECK(me.size() == 1 && me[0].ended && me[0].interrupted);
  n = sys.TakeNotifies();
  CHECK_EQ(count(n, NotifyFire::Phase::Begin, "Trail"), 1); // the new one's
  // play stops: every active state ends
  sys.EndNotifies();
  n = sys.TakeNotifies();
  me = sys.TakeMontageEvents();
  CHECK(count(n, NotifyFire::Phase::End, "Trail") == 1 && me.size() == 2 && me[1].ended && me[1].interrupted);
  // undo through the command bus
  RegisterAnimAssetCommand();
  CommandBus bus(scene);
  std::string text;
  CHECK(store.Read("Anim/Swing.montage", text));
  Command c;
  c.name = "animasset";
  c.args = R"({"path":"Anim/Swing.montage","text":"{\"v\":1,\"clip\":\"Jump\"}","label":"Set clip"})";
  const bool executed = bus.Execute(c, &err);
  if (!executed) std::printf("animasset: %s\n", err.c_str());
  CHECK(executed);
  CHECK(store.Montage("Anim/Swing.montage") && store.Montage("Anim/Swing.montage")->clip == "Jump");
  CHECK(bus.Undo(&err));
  CHECK(store.Montage("Anim/Swing.montage") && store.Montage("Anim/Swing.montage")->clip == "Run");
  sys.End();
  store.Clear();
}

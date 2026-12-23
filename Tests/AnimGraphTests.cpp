// Queue 7-1: the animation graph (Unreal's AnimBP) — transition rules, blend timing and curves, triggers, conduits,
// machine states, the pose graph (layered blend, blend by bool) and no heap allocation once an animator is warm.
#include "bdg_test.h"
#include "Anim/AnimGraph.h"
#include "Anim/AnimationSystem.h"
#include "Anim/TestRig.h"
#include "Assets/GltfImport.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <new>

using namespace bdg;

// Counts heap allocations while g_countAllocs is on (this test binary only).
static std::atomic<bool> g_countAllocs{false};
static std::atomic<long> g_allocs{0};
void* operator new(std::size_t n) {
  // Debug builds with checked iterators (_ITERATOR_DEBUG_LEVEL > 0) give every std container a 16-byte proxy object when it is
  // constructed (a temporary vector or string in the code under test costs one). That is the checking, not a heap use of the
  // code: measured on this test, all 5976 Debug allocations were exactly 16 bytes. They are not counted there; Release counts all.
#if defined(_ITERATOR_DEBUG_LEVEL) && _ITERATOR_DEBUG_LEVEL > 0
  if (g_countAllocs.load(std::memory_order_relaxed) && n != 16) g_allocs.fetch_add(1, std::memory_order_relaxed);
#else
  if (g_countAllocs.load(std::memory_order_relaxed)) g_allocs.fetch_add(1, std::memory_order_relaxed);
#endif
  if (void* p = std::malloc(n ? n : 1)) return p;
  throw std::bad_alloc();
}
void operator delete(void* p) noexcept { std::free(p); }
long TestAllocCount() { return g_allocs.load(); } // GX-P: GraphPerfTests counts too
void TestCountAllocs(bool on) { g_allocs = 0; g_countAllocs = on; }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {
bool Near(float a, float b, float eps = 1e-3f) { return std::fabs(a - b) <= eps; }
std::shared_ptr<SkinnedModelData> Rig(ImportedModel& im) {
  const std::string text = MakeTestRigGltf();
  std::string err;
  if (!ImportGltfMemory(text.data(), text.size(), ".", im, &err)) return nullptr;
  return im.skinned;
}
float Dur(const std::string& c) { return c == "Idle" ? 2.f : c == "Run" ? 1.f : c == "Jump" ? 0.8f : -1.f; }
std::shared_ptr<AnimGraphDef> Parse(const char* json) {
  auto d = std::make_shared<AnimGraphDef>();
  std::string err;
  if (!ParseAnimGraph(json, *d, &err)) {
    std::printf("parse: %s\n", err.c_str());
    return nullptr;
  }
  return d;
}
const char* kMachine = R"({"v":1, "vars":{"Speed":"float", "Go":"trigger", "Back":"bool"},
 "stateMachines":{"M":{"entry":"A", "states":{
   "A":{"play":"Idle"}, "B":{"play":"Run"}, "C":{"conduit":true}, "J":{"play":"Jump", "loop":false}, "K":{"play":"Jump", "loop":false}},
  "transitions":[
   {"from":"A", "to":"B", "when":"Speed > 1", "blend":0.2, "curve":"ease"},
   {"from":"B", "to":"C", "when":"Go", "blend":0.1},
   {"from":"C", "to":"J", "when":"Back"},
   {"from":"C", "to":"K", "when":"!Back"},
   {"from":"J", "to":"A", "timeRemaining":0.2, "blend":0},
   {"from":"K", "to":"A", "auto":true, "blend":0.1}]}}})";
}

TEST_CASE("anim graph: transition rules — conditions, conduits, time remaining, automatic, triggers (queue 7-1)") {
  auto g = Parse(kMachine);
  CHECK(g != nullptr);
  if (!g) return;
  AnimatorRuntime rt;
  rt.Init(g.get(), Dur);
  rt.Start("");
  std::vector<AnimatorRuntime::FiredEvent> ev;
  rt.Update(0.1f, 1, ev);
  CHECK(rt.StateName() == "A");
  rt.SetFloat("Speed", 2);
  rt.Update(1.f / 60, 1, ev);
  CHECK(rt.StateName() == "B" && rt.Fading());
  for (int i = 0; i < 20; ++i) rt.Update(1.f / 60, 1, ev);
  CHECK(!rt.Fading() && rt.StateName() == "B");
  // the trigger is only consumed when its transition is taken
  rt.SetTrigger("Go");
  rt.SetFloat("Back", 1);
  rt.Update(1.f / 60, 1, ev);
  CHECK(rt.StateName() == "J" && rt.Get("Go") == 0.f); // through the conduit (Back) to J, the trigger used up
  for (int i = 0; i < 20; ++i) rt.Update(1.f / 60, 1, ev);
  // J -> A when 0.2 s remain (J is 0.8 s): at 0.6 s, not before
  float t = 0;
  int guard = 0;
  while (rt.StateName() == "J" && guard++ < 200) {
    t = rt.Current().time;
    rt.Update(1.f / 120, 1, ev);
  }
  CHECK(rt.StateName() == "A" && t >= 0.59f && t <= 0.61f);
  // auto: K -> A when the clip is about to end (remaining <= the 0.1 s blend)
  rt.SetFloat("Back", 0);
  rt.SetFloat("Speed", 2);
  for (int i = 0; i < 30; ++i) rt.Update(1.f / 60, 1, ev);
  rt.SetFloat("Speed", 0);
  rt.SetTrigger("Go");
  rt.Update(1.f / 60, 1, ev);
  CHECK(rt.StateName() == "K");
  for (int i = 0; i < 20; ++i) rt.Update(1.f / 60, 1, ev);
  guard = 0;
  while (rt.StateName() == "K" && guard++ < 200) {
    t = rt.Current().time;
    rt.Update(1.f / 120, 1, ev);
  }
  CHECK(rt.StateName() == "A" && t >= 0.69f && t <= 0.71f);
  // a conduit whose rules all fail is not taken
  auto g2 = Parse(R"({"v":1, "vars":{"Go":"trigger", "X":"bool"}, "stateMachines":{"M":{"entry":"A", "states":{"A":{"play":"Idle"}, "C":{"conduit":true}, "B":{"play":"Run"}},
    "transitions":[{"from":"A", "to":"C", "when":"Go"}, {"from":"C", "to":"B", "when":"X"}]}}})");
  AnimatorRuntime r2;
  r2.Init(g2.get(), Dur);
  r2.Start("");
  r2.SetTrigger("Go");
  r2.Update(1.f / 60, 1, ev);
  CHECK(r2.StateName() == "A" && r2.Get("Go") == 1.f); // not taken: the trigger waits
}

TEST_CASE("anim graph: blend timing and curves — linear and ease, interrupted blends (queue 7-1)") {
  auto g = Parse(R"({"v":1, "vars":{"S":"float"}, "stateMachines":{"M":{"entry":"A", "states":{"A":{"play":"Idle"}, "B":{"play":"Run"}, "C":{"play":"Jump"}},
    "transitions":[{"from":"A", "to":"B", "when":"S == 1", "blend":0.2}, {"from":"B", "to":"C", "when":"S == 2", "blend":0.4, "curve":"ease"}]}}})");
  CHECK(g != nullptr);
  if (!g) return;
  AnimatorRuntime rt;
  rt.Init(g.get(), Dur);
  rt.Start("");
  std::vector<AnimatorRuntime::FiredEvent> ev;
  rt.SetFloat("S", 1);
  rt.Update(0.01f, 1, ev); // the transition starts this update
  rt.Update(0.05f, 1, ev);
  CHECK(Near(rt.FadeWeight(), 0.25f));
  rt.Update(0.05f, 1, ev);
  CHECK(Near(rt.FadeWeight(), 0.5f));
  rt.Update(0.1f, 1, ev);
  CHECK(!rt.Fading() && rt.StateName() == "B");
  rt.SetFloat("S", 2);
  rt.Update(0.01f, 1, ev);
  rt.Update(0.1f, 1, ev); // 0.1 of 0.4 s eased: smoothstep(0.25) = 0.15625
  CHECK(Near(rt.FadeWeight(), 0.15625f) && rt.StateName() == "C");
  CHECK(rt.LastTransition() == 1);
}

TEST_CASE("anim graph files: pose graph, conduits, machine states and rules round trip; bad graphs are refused (queue 7-1)") {
  const char* text = R"({"v":1, "vars":{"Speed":"float", "Aim":"bool", "W":"float"},
 "stateMachines":{"Base":{"entry":"Walk", "states":{"Walk":{"play":"Run", "x":10, "y":20, "slot":"Upper"}, "Inner":{"machine":"Sub"}, "C":{"conduit":true}},
   "transitions":[{"from":"Walk", "to":"C", "when":"Aim", "timeRemaining":0.3, "blend":0.1}, {"from":"C", "to":"Inner", "auto":true, "curve":"ease", "blend":0.2}]},
  "Sub":{"entry":"I", "states":{"I":{"play":"Idle"}}}},
 "pose":[{"id":"a", "op":"StateMachine", "machine":"Base"}, {"id":"b", "op":"StateMachine", "machine":"Sub"},
   {"id":"l", "op":"LayeredBlend", "base":"a", "blend":"b", "fromBone":"Head", "weight":"W"},
   {"id":"s", "op":"BlendBool", "var":"Aim", "true":"l", "false":"a", "blend":0.3},
   {"id":"o", "op":"Output", "in":"s", "x":300, "y":40}]})";
  auto g = Parse(text);
  CHECK(g != nullptr);
  if (!g) return;
  CHECK(g->pose.size() == 5 && g->OutputNode() == 4 && g->pose[2].inputs[1] == "b" && g->pose[2].weightVar == "W");
  CHECK(g->machines[0].states[1].IsMachine() && g->machines[0].states[2].conduit && g->machines[0].states[0].slot == "Upper");
  CHECK(g->machines[0].transitions[0].timeRemaining == 0.3f && g->machines[0].transitions[1].automatic && g->machines[0].transitions[1].ease);
  AnimGraphDef back;
  std::string err;
  CHECK(ParseAnimGraph(WriteAnimGraph(*g), back, &err));
  CHECK(WriteAnimGraph(back) == WriteAnimGraph(*g));
  CHECK(back.pose[4].x == 300 && back.machines[0].states[0].x == 10);
  AnimGraphDef bad;
  CHECK(!ParseAnimGraph(R"({"vars":{}, "stateMachines":{"M":{"states":{"A":{"machine":"Nope"}}}}})", bad, &err));
  CHECK(!ParseAnimGraph(R"({"vars":{}, "stateMachines":{"M":{"states":{"A":{"play":"Idle"}}}}, "pose":[{"id":"x","op":"StateMachine","machine":"M"}]})", bad, &err)); // no Output
  CHECK(!ParseAnimGraph(R"({"vars":{}, "stateMachines":{"M":{"states":{"A":{"play":"Idle"}}}}, "pose":[{"id":"o","op":"Output","in":"ghost"}]})", bad, &err));
}

TEST_CASE("anim graph pose: layered blend per bone, blend by bool over time, a machine state, no allocation when warm (queue 7-1)") {
  ImportedModel im;
  auto data = Rig(im);
  CHECK(data != nullptr);
  if (!data) return;
  RememberSkinnedModel("Tests/AgRig.gltf", 0, data);
  auto g = Parse(R"({"v":1, "vars":{"Aim":"bool", "Speed":"float"},
 "stateMachines":{"Base":{"entry":"I", "states":{"I":{"play":"Idle"}, "R":{"play":"Run"}}, "transitions":[{"from":"I","to":"R","when":"Speed > 1","blend":0.1},{"from":"R","to":"I","when":"Speed < 1","blend":0.1}]},
  "Top":{"entry":"S", "states":{"S":{"machine":"Inner"}}}, "Inner":{"entry":"Run", "states":{"Run":{"play":"Run"}}}},
 "pose":[{"id":"base", "op":"StateMachine", "machine":"Base"}, {"id":"top", "op":"StateMachine", "machine":"Top"},
   {"id":"layer", "op":"LayeredBlend", "base":"base", "blend":"top", "fromBone":"Head", "weight":1},
   {"id":"pick", "op":"BlendBool", "var":"Aim", "true":"layer", "false":"base", "blend":0.5},
   {"id":"out", "op":"Output", "in":"pick"}]})");
  CHECK(g != nullptr);
  if (!g) return;
  RememberAnimGraph("Tests/Ag.animgraph", g);
  Scene scene;
  std::string err;
  scene.Create("hero", "Hero");
  CHECK(scene.AddComponent("hero", Transform::StaticType(), "", &err));
  CHECK(scene.AddComponent("hero", MeshRenderer::StaticType(), R"({"mesh":"Tests/AgRig.gltf"})", &err));
  CHECK(scene.AddComponent("hero", Animator::StaticType(), R"({"graph":"Tests/Ag.animgraph"})", &err));
  AnimationSystem sys;
  sys.Begin(nullptr);
  std::vector<AnimationSystem::Event> events;
  events.reserve(64);
  Animator& a = *static_cast<Animator*>(scene.Find("hero")->Find("Animator")->data);
  a.SetBool("Aim", true);
  for (int i = 0; i < 60; ++i) sys.Tick(scene, 1.f / 60, events); // Aim held 1 s: fully the layered pose
  const Skeleton& sk = data->skeleton;
  const int head = sk.Find("Head"), spine = sk.Find("Spine");
  const AnimatorRuntime* base = sys.RuntimeOf("hero", 0);
  const AnimatorRuntime* inner = sys.RuntimeOf("hero", 2);
  CHECK(base && inner && base->StateName() == "I" && inner->StateName() == "Run" && sys.RuntimeOf("hero", 1)->StateName() == "S");
  const AnimationSystem::Pose* pose = sys.PoseOf("hero");
  CHECK(pose != nullptr);
  if (pose && base && inner) {
    LocalPose idle, run;
    RestPose(sk, idle);
    SampleClip(*data->Clip("Idle"), base->Current().time, idle);
    RestPose(sk, run);
    SampleClip(*data->Clip("Run"), inner->Current().time, run);
    std::vector<glm::mat4> mi, mr;
    PoseToModel(sk, idle, mi);
    // Head from Run (through Top's machine state), the rest from Idle
    LocalPose mixed = idle;
    mixed.r[head] = run.r[head], mixed.t[head] = run.t[head];
    PoseToModel(sk, mixed, mr);
    CHECK(Near(glm::length(glm::vec3(pose->model[head][3]) - glm::vec3(mr[head][3])), 0.f, 1e-3f));
    CHECK(Near(glm::length(glm::vec3(pose->model[head][0]) - glm::vec3(mr[head][0])), 0.f, 1e-3f));
    CHECK(Near(glm::length(glm::vec3(pose->model[spine][0]) - glm::vec3(mi[spine][0])), 0.f, 1e-3f));
  }
  CHECK(Near(sys.PoseNodeWeight("hero", 3), 1.f));
  a.SetBool("Aim", false); // the bool blend moves over 0.5 s
  for (int i = 0; i < 15; ++i) sys.Tick(scene, 1.f / 60, events);
  CHECK(Near(sys.PoseNodeWeight("hero", 3), 0.5f, 0.02f));
  // warm: transitions and blends keep running, nothing is allocated
  for (int i = 0; i < 120; ++i) {
    a.SetFloat("Speed", (i / 30) % 2 ? 2.f : 0.f);
    sys.Tick(scene, 1.f / 60, events);
    events.clear();
  }
  g_allocs = 0;
  g_countAllocs = true;
  for (int i = 0; i < 240; ++i) {
    if (i % 30 == 0) a.pending.push_back({AnimatorOp::SetFloat, "Speed", (i / 30) % 2 ? 2.f : 0.f}); // a script call, its op made before counting matters
    sys.Tick(scene, 1.f / 60, events);
    events.clear();
  }
  g_countAllocs = false;
  const long allocs = g_allocs;
  if (allocs) std::printf("allocations while warm: %ld\n", allocs);
  CHECK_EQ(allocs, 0L);
  sys.End();
}

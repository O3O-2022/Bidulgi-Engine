// Waiting (queue 4-6b) and multithreaded game code (4-6c): C++ BTask, Lua wait, graph wait nodes, jobs, thread check.
#include "Core/Command.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphRunner.h"
#include "Scene/Components.h"
#include "Scene/SampleComponents.h"
#include "Scene/Scene.h"
#include "Scripting/LuaComponents.h"
#include "Scripting/LuaRunner.h"
#include "Scripting/ScriptApi.h"
#include "Tasks/BTask.h"
#include "Tasks/GameTasks.h"
#include "Tasks/Jobs.h"
#include "bdg_test.h"
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

using namespace bdg;

namespace {
struct Log {
  std::vector<std::string> lines;
  void Add(const std::string& s) { lines.push_back(s); }
  bool Has(const std::string& s) const { return std::find(lines.begin(), lines.end(), s) != lines.end(); }
};
struct Guard { // RAII inside a coroutine: runs when the task is cancelled too
  Log* log;
  ~Guard() { log->Add("guard"); }
};

BTask Waiter(Log& log, double seconds) {
  Guard g{&log};
  log.Add("start");
  co_await Wait(seconds);
  log.Add("waited");
  co_await NextFrame();
  log.Add("next");
}
BTask UntilTask(Log& log, const bool& flag) {
  co_await WaitUntil([&] { return flag; });
  log.Add("until");
}
BTask EventTask(Log& log, std::string name) {
  co_await WaitForEvent(name);
  log.Add("event " + name);
}
BTask WorkerTask(Log& log, int& result) {
  const bool before = IsGameThread();
  result = co_await RunOnWorker([] {
    int s = 0;
    for (int i = 1; i <= 100; ++i) s += i;
    return Jobs::OnWorker() ? s : -1;
  });
  log.Add(before && IsGameThread() ? "back on game thread" : "wrong thread");
}

// one game frame with no Update in it
void Step(Scene& scene, double dt) {
  GameTasks::Get().Advance(dt);
  GameTasks::Get().Tick(&scene);
}
// `frames` frames (each Tick pumps worker results)
void Frames(Scene& scene, int frames, double dt = 0.1) {
  for (int i = 0; i < frames; ++i) GameTasks::Get().Advance(dt);
    GameTasks::Get().Tick(&scene);
}
} // namespace

TEST_CASE("BTask: Wait is game time, never finishes in its own frame; NextFrame; RAII at the end (4-6b)") {
  Scene scene;
  scene.Create("door", "Door", "");
  GameTasks& gt = GameTasks::Get();
  gt.Begin();
  Log log;
  BTask t = StartTask("door", [&] { return Waiter(log, 0.25); });
  CHECK(log.Has("start") && !log.Has("waited")); // ran up to its first co_await at once
  CHECK(t.Waiting() && t.Owner() == "door");
  Step(scene, 0.1); // 0.1
  Step(scene, 0.1); // 0.2
  CHECK(!log.Has("waited"));
  // pause: the play mode does not tick, so nothing moves however long it is
  Step(scene, 0.1); // 0.3
  CHECK(log.Has("waited") && !log.Has("next")); // NextFrame not in the same frame
  Step(scene, 0.1);
  CHECK(log.Has("next") && log.Has("guard") && t.Done() && !t.Cancelled());
  // a zero wait still waits for the next frame
  Log z;
  StartTask("door", [&] { return Waiter(z, 0); });
  Step(scene, 0.0); // a step with dt 0 is a frame
  CHECK(z.Has("waited"));
  gt.End();
}

TEST_CASE("BTask: time scale is the dt the game gives; WaitUntil checked once per frame; WaitForEvent (4-6b)") {
  Scene scene;
  GameTasks& gt = GameTasks::Get();
  gt.Begin();
  Log log;
  StartTask("", [&] { return Waiter(log, 1.0); });
  Step(scene, 0.5 * 2.0); // time scale 2: half a second of real time is one second of game time
  CHECK(log.Has("waited"));
  bool flag = false;
  StartTask("", [&] { return UntilTask(log, flag); });
  Frames(scene, 3);
  CHECK(!log.Has("until"));
  flag = true;
  Step(scene, 0.1);
  CHECK(log.Has("until"));
  GameTasks::Get().Emit("Ping"); // before the wait: does not count
  StartTask("", [&] { return EventTask(log, "Ping"); });
  Frames(scene, 2);
  CHECK(!log.Has("event Ping"));
  EmitEvent("Ping");
  Step(scene, 0.1);
  CHECK(log.Has("event Ping"));
  CHECK(gt.EventCount("Ping") == 2);
  gt.End();
}

TEST_CASE("BTask: destroying the owner, CancelOwner, Cancel() and Stop cancel at the co_await; destructors run (4-6b)") {
  Scene scene;
  scene.Create("a", "A", "");
  scene.Create("b", "B", "");
  GameTasks& gt = GameTasks::Get();
  gt.Begin();
  Log la, lb, lc, ld;
  BTask ta = StartTask("a", [&] { return Waiter(la, 5); });
  BTask tb = StartTask("b", [&] { return Waiter(lb, 5); });
  BTask tc = StartTask("", [&] { return Waiter(lc, 5); });
  BTask td = StartTask("", [&] { return Waiter(ld, 5); });
  CommandBus bus(scene);
  std::string err;
  Command del;
  del.name = "del";
  del.target = "a";
  CHECK(bus.Execute(del, &err)); // the owner object is destroyed
  Step(scene, 0.1);
  CHECK(ta.Cancelled() && la.Has("guard") && !la.Has("waited")); // no crash, never continues
  CHECK(gt.CancelOwner("b") == 1);
  CHECK(tb.Cancelled() && lb.Has("guard"));
  tc.Cancel();
  CHECK(tc.Cancelled() && lc.Has("guard"));
  gt.End(); // Stop
  CHECK(td.Cancelled() && ld.Has("guard"));
  Frames(scene, 60);
  CHECK(!la.Has("waited") && !lb.Has("waited") && !lc.Has("waited") && !ld.Has("waited"));
  CHECK(gt.Waiting() == 0);
}

TEST_CASE("RunOnWorker: work on a worker, the task continues on the game thread with the result; cancel drops it (4-6c)") {
  Scene scene;
  scene.Create("p", "P", "");
  GameTasks& gt = GameTasks::Get();
  gt.Begin();
  Log log;
  int result = 0;
  BTask t = StartTask("p", [&] { return WorkerTask(log, result); });
  for (int i = 0; i < 2000 && !t.Done(); ++i) {
    Step(scene, 0.016);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(t.Done() && result == 5050 && log.Has("back on game thread"));
  // the callback form
  std::atomic<int> got{0};
  JobHandle h = RunOnWorker([] { return 7; }, [&](int v) { got = IsGameThread() ? v : -1; });
  Jobs::Wait(h);
  gt.Drain();
  CHECK(got == 7);
  // cancelled while the worker runs: the result is dropped, nothing continues
  Log lc;
  int r2 = 0;
  BTask t2 = StartTask("p", [&] { return WorkerTask(lc, r2); });
  CHECK(gt.CancelOwner("p") == 1);
  for (int i = 0; i < 50; ++i) {
    Step(scene, 0.016);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(t2.Cancelled() && r2 == 0 && lc.lines.empty());
  gt.End();
}

TEST_CASE("Jobs: ParallelFor covers every index once, dependencies run in order, shuffle mode is seeded (4-6c)") {
  CHECK(Jobs::Workers() >= 1);
  const int n = 100000;
  std::vector<int> hits((size_t)n, 0);
  Jobs::ParallelFor(n, [&](int i) { ++hits[(size_t)i]; });
  CHECK(std::all_of(hits.begin(), hits.end(), [](int h) { return h == 1; }));
  std::vector<double> v((size_t)n);
  Jobs::ParallelFor(n, [&](int i) { v[(size_t)i] = i * 0.5; });
  CHECK(std::accumulate(v.begin(), v.end(), 0.0) == 0.5 * (double)n * (n - 1) / 2);
  // A -> B -> C, and D after A and B
  std::mutex mx;
  std::vector<std::string> order;
  auto rec = [&](const char* s) { return [&, s] { std::this_thread::sleep_for(std::chrono::milliseconds(2)); std::lock_guard l(mx); order.push_back(s); }; };
  JobHandle a = Jobs::Run(rec("A"));
  JobHandle b = Jobs::Run(rec("B"), {a});
  JobHandle c = Jobs::Run(rec("C"), {b});
  JobHandle d = Jobs::Run(rec("D"), {a, b});
  Jobs::Wait(c);
  Jobs::Wait(d);
  CHECK(order.size() == 4 && order[0] == "A" && order[1] == "B");
  CHECK(std::find(order.begin(), order.end(), "C") > order.begin() + 1 && std::find(order.begin(), order.end(), "D") > order.begin() + 1);
  CHECK(a.Done() && b.Done() && c.Done() && d.Done());
  // shuffle: one piece runs on this thread, so the order is exactly the seeded permutation
  auto run = [](uint64_t seed) {
    Jobs::SetShuffle(seed);
    std::vector<int> seen;
    Jobs::ParallelFor(64, [&](int i) { seen.push_back(i); }, 64);
    return seen;
  };
  const std::vector<int> inOrder = run(0), s1 = run(42), s1again = run(42), s2 = run(7);
  Jobs::SetShuffle(0);
  std::vector<int> sorted = s1;
  std::sort(sorted.begin(), sorted.end());
  CHECK(sorted == inOrder);                // still every index once
  CHECK(s1 != inOrder && s1 == s1again);   // shuffled, the same for the same seed
  CHECK(s2 != s1);
}

TEST_CASE("thread check: the command bus and the script API called from a worker fail with an error, the scene is untouched (4-6c)") {
  Scene scene;
  scene.Create("hero", "Hero", "");
  scene.AddComponent("hero", Transform::StaticType());
  CommandBus bus(scene);
  bool execOk = true, reqOk = true, waitOk = true;
  std::string err, answer;
  JobHandle h = Jobs::Run([&] { // a worker runs it, or the game thread while it waits: job code either way
    Command c;
    c.name = "set";
    c.target = "hero";
    c.args = R"({"path":"Transform.position","value":[5,5,5]})";
    execOk = bus.Execute(c, &err);
    answer = HandleScriptRequest(scene, bus, R"({"op":"set","target":"hero","path":"Transform.position","value":[6,6,6]})");
    reqOk = answer.find("\"ok\":true") != std::string::npos;
    waitOk = GameTasks::Get().Add("", "cpp", WaitSpec{}, [] {}) != 0;
  });
  Jobs::Wait(h);
  CHECK(!execOk && err.find("game-thread-only") != std::string::npos);
  CHECK(!reqOk && answer.find("game-thread-only") != std::string::npos && answer.find("worker") != std::string::npos);
  CHECK(!waitOk);
  const Vec3 p = static_cast<Transform*>(scene.Find("hero")->Find("Transform")->data)->position;
  CHECK(p.x == 0 && p.y == 0 && p.z == 0);
  CHECK(IsGameThread());
  Command c; // the same edit on the game thread works
  c.name = "set";
  c.target = "hero";
  c.args = R"({"path":"Transform.position","value":[5,5,5]})";
  CHECK(bus.Execute(c, &err));
}

namespace {
struct LuaFix {
  Scene scene;
  CommandBus bus{scene};
  LuaRunner lua;
  std::map<std::string, std::string> files;
  LuaFix() {
    lua.load = [this](const std::string& p) {
      auto it = files.find(p);
      return it == files.end() ? std::string() : it->second;
    };
    GameTasks::Get().Begin();
  }
  ~LuaFix() { GameTasks::Get().End(); }
  void Add(const std::string& id, const std::string& script) {
    scene.Create(id, id, "");
    scene.AddComponent(id, Transform::StaticType());
    static_cast<LuaBehaviour*>(scene.AddComponent(id, LuaBehaviour::StaticType()))->script = script;
  }
  void Frame(double dt = 0.1) {
    GameTasks::Get().Advance(dt);
    lua.Frame(scene, bus, dt);
    GameTasks::Get().Tick(&scene);
  }
};
} // namespace

TEST_CASE("lua: wait / nextFrame / waitUntil / waitForEvent in Start and StartCoroutine; game time (4-6b)") {
  LuaFix f;
  f.files["w.lua"] =
      "return Behaviour { step = 0, flag = false, got = 0,\n"
      "  Start = function(self)\n"
      "    wait(0.25); self.step = 1\n"
      "    nextFrame(); self.step = 2\n"
      "    waitUntil(function() return self.flag end); self.step = 3\n"
      "    Game.WaitForEvent('Bell'); self.step = 4\n"
      "  end,\n"
      "  Update = function(self, dt)\n"
      "    if self.got == 0 then self.got = 1; self:StartCoroutine(function() wait(0.1); self.got = 2 end) end\n"
      "  end }\n";
  f.files["bad.lua"] = "return Behaviour { Update = function(self) self.err = pcall(wait, 1) end }\n";
  f.Add("w", "w.lua");
  f.Add("bad", "bad.lua");
  f.lua.Begin(f.scene, f.bus, nullptr);
  f.Frame(); // game time 0.1 (this frame's, as C# Time.time): Start waits until 0.35
  CHECK(f.lua.Field("w", "step") == "0");
  f.Frame(); // 0.2
  CHECK(f.lua.Field("w", "step") == "0" && f.lua.Field("w", "got") == "2");
  f.Frame(); // 0.3
  CHECK(f.lua.Field("w", "step") == "0");
  f.Frame(); // 0.4
  CHECK(f.lua.Field("w", "step") == "1");
  f.Frame();
  CHECK(f.lua.Field("w", "step") == "2");
  f.Frame();
  f.Frame();
  CHECK(f.lua.Field("w", "step") == "2"); // flag still false
  f.lua.SetField("w", "flag", "true");
  f.Frame();
  CHECK(f.lua.Field("w", "step") == "3");
  f.Frame();
  CHECK(f.lua.Field("w", "step") == "3");
  GameTasks::Get().Emit("Bell"); // C++ (or C#, a graph) emits: Lua hears it
  f.Frame();
  CHECK(f.lua.Field("w", "step") == "4");
  CHECK(f.lua.Field("bad", "err") == "false"); // wait in Update: an error, not a hang
  CHECK(f.lua.Waits() == 0);
  f.lua.End();
}

TEST_CASE("lua: a destroyed object's or a disabled behaviour's waits are cancelled; Stop ends them (4-6b)") {
  LuaFix f;
  f.files["w.lua"] = "return Behaviour { done = false, Start = function(self) wait(0.3); self.done = true end }\n";
  f.Add("a", "w.lua");
  f.Add("b", "w.lua");
  f.Add("c", "w.lua");
  f.lua.Begin(f.scene, f.bus, nullptr);
  f.Frame();
  CHECK(f.lua.Waits() == 3);
  std::string err;
  Command del;
  del.name = "del";
  del.target = "a";
  CHECK(f.bus.Execute(del, &err));
  static_cast<LuaBehaviour*>(f.scene.Find("b")->Find("LuaBehaviour")->data)->enabled = false;
  for (int i = 0; i < 6; ++i) f.Frame();
  CHECK(f.lua.Field("b", "done") == "false"); // disabled: cancelled, not just paused
  CHECK(f.lua.Field("c", "done") == "true");
  CHECK(f.lua.Waits() == 0);
  CHECK(f.lua.Errors() == 0);
  f.lua.End();
}

namespace {
struct GraphFix {
  Scene scene;
  CommandBus bus{scene};
  GraphRunner runner;
  std::map<std::string, std::string> files;
  GraphFix() {
    runner.load = [this](const std::string& p) {
      auto it = files.find(p);
      return it == files.end() ? std::string() : it->second;
    };
    GameTasks::Get().Begin();
  }
  ~GraphFix() { GameTasks::Get().End(); }
  void Add(const std::string& id, const std::string& graph) {
    scene.Create(id, id, "");
    scene.AddComponent(id, Transform::StaticType());
    static_cast<GraphBehaviour*>(scene.AddComponent(id, GraphBehaviour::StaticType()))->graph = graph;
  }
  void Frame(double dt = 0.1) { runner.Frame(scene, bus, dt); }
};
} // namespace

TEST_CASE("graph: Game.Wait / WaitUntil / NextFrame / WaitForEvent nodes stop the exec line; Events.Emit; disable cancels (4-6b)") {
  GraphFix f;
  f.files["g.graph"] =
      R"({"v":1,"vars":{"step":{"default":0}}})" "\n"
      R"({"id":"st","op":"Event.Start"})" "\n"
      R"({"id":"d","op":"Api.Game.Wait","after":"st","in":{"seconds":0.25}})" "\n"
      R"({"id":"s1","op":"Set","after":"d","in":{"var":"step","value":1}})" "\n"
      R"({"id":"nf","op":"Api.Game.NextFrame","after":"s1"})" "\n"
      R"({"id":"s2","op":"Set","after":"nf","in":{"var":"step","value":2}})" "\n"
      R"({"id":"wu","op":"Api.Game.WaitUntil","after":"s2","in":{"condition":"time >= 0.75"}})" "\n"
      R"({"id":"s3","op":"Set","after":"wu","in":{"var":"step","value":3}})" "\n"
      R"({"id":"we","op":"Api.Game.WaitForEvent","after":"s3","in":{"name":"'Bell'"}})" "\n"
      R"({"id":"s4","op":"Set","after":"we","in":{"var":"step","value":4}})" "\n"
      R"({"id":"em","op":"Api.Events.Emit","after":"s4","in":{"name":"'Rang'"}})" "\n"
      R"({"id":"up","op":"Event.Update"})" "\n"
      R"({"id":"ud","op":"Api.Game.Wait","after":"up","in":{"seconds":10}})" "\n";
  f.Add("g", "g.graph");
  f.Add("h", "g.graph");
  auto step = [&](const char* id) {
    const std::string v = f.runner.VarsJson(id);
    const size_t at = v.find("\"step\":");
    return at == std::string::npos ? -1 : v[at + 7] - '0';
  };
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.Frame(); // t .1
  f.Frame(); // .2
  CHECK(step("g") == 0);
  CHECK(f.runner.Waiting() == 4); // Start's Wait and Update's Wait (started again every frame: ignored) per object
  static_cast<GraphBehaviour*>(f.scene.Find("h")->Find("GraphBehaviour")->data)->enabled = false;
  f.Frame(); // .3
  CHECK(step("g") == 0); // started at .1: due at .35
  f.Frame(); // .4
  CHECK(step("g") == 1);
  f.Frame(); // .5
  CHECK(step("g") == 2);
  f.Frame(); // .6
  f.Frame(); // .7
  CHECK(step("g") == 2);
  f.Frame(); // .8
  CHECK(step("g") == 3);
  f.Frame();
  CHECK(step("g") == 3);
  const uint64_t rang = GameTasks::Get().EventCount("Rang");
  GameTasks::Get().Emit("Bell"); // from C++ (or Lua, C#)
  f.Frame();
  CHECK(step("g") == 4 && GameTasks::Get().EventCount("Rang") == rang + 1);
  CHECK(step("h") == 0); // disabled: its waits were dropped
  static_cast<GraphBehaviour*>(f.scene.Find("h")->Find("GraphBehaviour")->data)->enabled = true;
  for (int i = 0; i < 4; ++i) f.Frame();
  CHECK(step("h") == 0); // and they do not come back when it is enabled again
  f.runner.End();
}

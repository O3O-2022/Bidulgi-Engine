// Scripted check of waiting in game code (queues 4-6b / 4-6c; BDG_TASKS_TEST=1 with BDG_ASSETS=<a project's Assets>,
// --frames 120): in Play, a Lua script (wait + waitForEvent in Start), a graph (Game.Wait node + WaitForEvent node +
// Events.Emit) and a C++ BTask (co_await Wait + WaitForEvent) each wait 0.25 s of game time, then for the event "Go".
// The game is paused first: however many frames pass, nothing moves. Then it advances one frame at a time (Step,
// 1/60 s each): all three go on after 0.25 s. A fourth object whose Lua, graph and C++ waits last 100 s is destroyed
// meanwhile: its waits are cancelled (the C++ task's destructors run), no crash. "Go" is emitted: all three finish, and
// the graph's Events.Emit("GraphDone") is seen. A job on the workers (ParallelFor) and a RunOnWorker result come back
// on the game thread; a worker's scene edit is refused. Stop ends every wait.
#include "Graph/GraphComponents.h"
#include "Scripting/LuaComponents.h"
#include "Tasks/BTask.h"
namespace taskstest {
std::string lua = "-", graph = "-", cpp = "-", paused = "-", cancel = "-", event = "-", worker = "-", threadcheck = "-", stopped = "-";
int cppPhase = 0, guards = 0, workerResult = 0, playAt = -1;
bool workerOnGame = false;
double pausedTime = -1;
struct Guard {
  ~Guard() { ++guards; }
};
bdg::BTask CppWaits() {
  co_await bdg::Wait(0.25);
  cppPhase = 1;
  co_await bdg::WaitForEvent("Go");
  cppPhase = 2;
  workerResult = co_await bdg::RunOnWorker([] {
    std::vector<int> v(10000);
    bdg::Jobs::ParallelFor((int)v.size(), [&](int i) { v[(size_t)i] = i % 7; });
    int s = 0;
    for (int x : v) s += x;
    return s;
  });
  workerOnGame = bdg::IsGameThread();
  cppPhase = 3;
}
bdg::BTask Doomed() {
  Guard g;
  co_await bdg::Wait(100);
  cppPhase = -100; // never
}
void WriteAsset(bdg::EditorModel* m, const std::string& name, const std::string& text) {
  std::FILE* f = bdg::OpenU8(m->assets->Root() + "/" + name, "wb");
  if (f) {
    std::fwrite(text.data(), 1, text.size(), f);
    std::fclose(f);
  }
}
} // namespace taskstest
void InjectTasksTest(bdg_engine* e, int frame, float) {
  using namespace taskstest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !m->assets) return;
  bdg::GameTasks& gt = bdg::GameTasks::Get();
  auto add = [&](const char* id, const char* luaScript, const char* graphFile) {
    m->scene.Create(id, id, "");
    m->scene.AddComponent(id, bdg::Transform::StaticType());
    if (luaScript) static_cast<bdg::LuaBehaviour*>(m->scene.AddComponent(id, bdg::LuaBehaviour::StaticType()))->script = luaScript;
    if (graphFile) static_cast<bdg::GraphBehaviour*>(m->scene.AddComponent(id, bdg::GraphBehaviour::StaticType()))->graph = graphFile;
  };
  auto luaPhase = [&](const char* id) { return e->play.Lua().Field(id, "phase"); };
  auto graphStep = [&](const char* id) {
    const std::string v = e->play.Graphs().VarsJson(id);
    const size_t at = v.find("\"step\":");
    return at == std::string::npos ? -1 : v[at + 7] - '0';
  };
  if (frame == 3) {
    WriteAsset(m, "Waits.lua",
               "return Behaviour { phase = 0, seconds = 0.25,\n"
               "  Start = function(self)\n"
               "    wait(self.seconds); self.phase = 1\n"
               "    waitForEvent('Go'); self.phase = 2\n"
               "  end }\n");
    WriteAsset(m, "Doomed.lua", "return Behaviour { Start = function(self) wait(100); self.never = true end }\n");
    const char* graphText =
        R"({"v":1,"vars":{"step":{"default":0},"seconds":{"default":0.25}}})" "\n"
        R"({"id":"st","op":"Event.Start"})" "\n"
        R"({"id":"d","op":"Api.Game.Wait","after":"st","in":{"seconds":"seconds"}})" "\n"
        R"({"id":"s1","op":"Set","after":"d","in":{"var":"step","value":1}})" "\n"
        R"({"id":"we","op":"Api.Game.WaitForEvent","after":"s1","in":{"name":"'Go'"}})" "\n"
        R"({"id":"s2","op":"Set","after":"we","in":{"var":"step","value":2}})" "\n"
        R"({"id":"em","op":"Api.Events.Emit","after":"s2","in":{"name":"'GraphDone'"}})" "\n";
    WriteAsset(m, "Waits.graph", graphText);
    WriteAsset(m, "Doomed.graph", std::string(graphText).replace(std::string(graphText).find("0.25"), 4, "100."));
    add("tw_lua", "Waits.lua", nullptr);
    add("tw_graph", nullptr, "Waits.graph");
    add("tw_cpp", nullptr, nullptr);
    add("tw_doomed", "Doomed.lua", "Doomed.graph");
  }
  if (frame == 6) {
    TogglePlay(e);
    playAt = frame;
    bdg::StartTask("tw_cpp", [] { return CppWaits(); });
    bdg::StartTask("tw_doomed", [] { return Doomed(); });
    e->play.SetPaused(true);
  }
  if (playAt < 0) return;
  const int f = frame - playAt;
  if (f == 3) pausedTime = gt.Time(); // Start ran in the first frame; everything waits now
  if (f == 30) { // 27 paused frames later: nothing moved
    const bool still = gt.Time() == pausedTime && luaPhase("tw_lua") == "0" && graphStep("tw_graph") == 0 && cppPhase == 0;
    paused = still ? "1" : std::format("0(time {} -> {}, lua {} graph {} cpp {})", pausedTime, gt.Time(), luaPhase("tw_lua"), graphStep("tw_graph"), cppPhase);
    bdg::Command del;
    del.name = "del";
    del.target = "tw_doomed";
    std::string err;
    if (!m->bus.Execute(del, &err)) bdg::LogError("tasks test: del: {}", err);
  }
  if (f >= 31 && f < 31 + 24) e->play.Step(); // 24 frames of 1/60 s = 0.4 s of game time
  if (f == 58) {
    lua = luaPhase("tw_lua") == "1" ? "1" : "0(" + luaPhase("tw_lua") + ")";
    graph = graphStep("tw_graph") == 1 ? "1" : std::format("0({})", graphStep("tw_graph"));
    cpp = cppPhase == 1 ? "1" : std::format("0({})", cppPhase);
    const int luaWaits = e->play.Lua().Waits();
    const size_t graphWaits = e->play.Graphs().Waiting();
    cancel = guards == 1 && luaWaits == 1 && graphWaits == 1 && gt.Waiting() == 1 ? "1"
             : std::format("0(guards {} lua {} graph {} cpp {})", guards, luaWaits, graphWaits, gt.Waiting());
    bdg::EmitEvent("Go");
  }
  if (f >= 59 && f < 59 + 3) e->play.Step();
  if (f >= 62 && f < 62 + 40 && cppPhase < 3) e->play.Step(); // the worker's result comes back in a later frame
  if (f == 104) {
    const bool done = luaPhase("tw_lua") == "2" && graphStep("tw_graph") == 2 && cppPhase == 3 && gt.EventCount("GraphDone") == 1;
    event = done ? "1" : std::format("0(lua {} graph {} cpp {} GraphDone {})", luaPhase("tw_lua"), graphStep("tw_graph"), cppPhase, gt.EventCount("GraphDone"));
    worker = workerResult == 29994 && workerOnGame ? "1" : std::format("0({} {})", workerResult, workerOnGame);
    // a worker that edits the scene is refused, the scene keeps its value
    bool ok = true;
    bdg::JobHandle h = bdg::Jobs::Run([&] {
      bdg::Command c;
      c.name = "set";
      c.target = "tw_lua";
      c.args = R"({"path":"Transform.position","value":[9,9,9]})";
      std::string err;
      ok = m->bus.Execute(c, &err);
    });
    bdg::Jobs::Wait(h);
    const bdg::Vec3 p = static_cast<bdg::Transform*>(m->scene.Find("tw_lua")->Find("Transform")->data)->position;
    threadcheck = !ok && p.x != 9 ? "1" : "0";
    TogglePlay(e);
  }
  if (f == 107) {
    stopped = !e->play.Playing() && gt.Waiting() == 0 ? "1" : std::format("0({})", gt.Waiting());
    bdg::LogInfo("tasks test: lua={} graph={} cpp={} paused={} cancel={} event={} worker={} threadcheck={} stopped={} errors={}", lua, graph,
                 cpp, paused, cancel, event, worker, threadcheck, stopped, e->play.Lua().Errors());
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_TASKS_TEST", InjectTasksTest, nullptr)

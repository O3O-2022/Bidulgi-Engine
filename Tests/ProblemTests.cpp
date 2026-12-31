// Problem finder tests (UX-2): every problem is found, fixed and undone; the templates have none; a big scene is cheap.
#include "Assets/AssetDatabase.h"
#include "Assets/AssetRefs.h"
#include "Build/Templates.h"
#include "Project/Projects.h"
#include "Core/Command.h"
#include "Core/Utf8Path.h"
#include "Graph/Graph.h"
#include "Runtime/Problems.h"
#include "Scene/Components.h"
#include "Scene/SceneFile.h"
#include "bdg_test.h"
#include <chrono>
#include <filesystem>
#include <fstream>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
fs::path ProblemDir(const char* name) {
  const fs::path d = fs::temp_directory_path() / "bdg-problem-tests" / name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d, ec);
  return d;
}
std::string Get(Scene& s, const char* id, const char* comp, const char* field) {
  std::string v;
  Component* c = s.Find(id)->Find(comp);
  if (!c) return "(none)";
  Registry::Get(c->data, *c->type, field, v);
  return v;
}
size_t Count(const std::vector<Problem>& ps, const char* kind) {
  size_t n = 0;
  for (const Problem& p : ps) n += p.kind == kind;
  return n;
}
const Problem* First(const std::vector<Problem>& ps, const char* kind) {
  for (const Problem& p : ps)
    if (p.kind == kind) return &p;
  return nullptr;
}
// One camera, so only what a test adds is a problem.
void WithCamera(Scene& s) {
  s.Create("cam", "Main Camera");
  s.AddComponent("cam", Transform::StaticType());
  s.AddComponent("cam", Camera::StaticType());
}
} // namespace

TEST_CASE("UX-2 problems: missing material found, fixed, undone") {
  Scene s;
  CommandBus bus(s);
  WithCamera(s);
  s.Create("g1", "Lamp 02");
  s.AddComponent("g1", Transform::StaticType());
  s.AddComponent("g1", MeshRenderer::StaticType(), R"({"mesh":"Cube","material":"Brass"})");
  const std::set<std::string> names = {"Concrete"};
  ProblemInputs in;
  in.assetNames = &names;
  auto ps = FindProblems(s, in);
  CHECK_EQ(ps.size(), (size_t)1);
  const Problem* p = First(ps, "material");
  CHECK(p && p->sure && p->target == "g1" && p->what.find("Lamp 02") != std::string::npos);
  std::string note;
  CHECK(FixProblem(*p, bus, &note));
  CHECK_EQ(Get(s, "g1", "MeshRenderer", "material"), std::string("\"\""));
  CHECK(FindProblems(s, in).empty());
  CHECK(bus.Undo());
  CHECK_EQ(Get(s, "g1", "MeshRenderer", "material"), std::string("\"Brass\""));
  // a material that exists, a built-in one, or none: fine
  const std::set<std::string> more = {"Brass"};
  in.assetNames = &more;
  CHECK(FindProblems(s, in).empty());
}

TEST_CASE("UX-2 problems: no camera / two cameras") {
  Scene s;
  CommandBus bus(s);
  ProblemInputs in;
  auto ps = FindProblems(s, in);
  const Problem* none = First(ps, "camera");
  CHECK(none && none->sure);
  CHECK(FixProblem(*none, bus));
  CHECK_EQ(Count(FindProblems(s, in), "camera"), (size_t)0);
  CHECK_EQ(s.ObjectCount(), (size_t)1);
  CHECK(bus.Undo());
  CHECK_EQ(s.ObjectCount(), (size_t)0);

  WithCamera(s);
  s.Create("cam2", "Camera 02");
  s.AddComponent("cam2", Transform::StaticType());
  s.AddComponent("cam2", Camera::StaticType());
  ps = FindProblems(s, in);
  const Problem* two = First(ps, "camera");
  CHECK(two && !two->sure && two->effect.find("Main Camera") != std::string::npos);
  CHECK(FixProblem(*two, bus));
  CHECK(s.Find("cam2")->Find("Camera") == nullptr && s.Find("cam")->Find("Camera") != nullptr);
  CHECK(FindProblems(s, in).empty());
  CHECK(bus.Undo());
  CHECK(s.Find("cam2")->Find("Camera") != nullptr);
}

TEST_CASE("UX-2 problems: player without collision") {
  Scene s;
  CommandBus bus(s);
  WithCamera(s);
  s.Create("p", "Player");
  s.AddComponent("p", Transform::StaticType());
  s.Create("ps", "PlayerStart 1"); // not a player
  s.AddComponent("ps", Transform::StaticType());
  ProblemInputs in;
  auto ps = FindProblems(s, in);
  CHECK_EQ(ps.size(), (size_t)1);
  const Problem* p = First(ps, "collider");
  CHECK(p && p->sure && p->target == "p");
  CHECK(FixProblem(*p, bus));
  CHECK(s.Find("p")->Find("Collider") != nullptr);
  CHECK_EQ(Get(s, "p", "Collider", "shape"), std::string("\"Capsule\""));
  CHECK(FindProblems(s, in).empty());
  CHECK(bus.Undo());
  CHECK(s.Find("p")->Find("Collider") == nullptr);
  // a rigidbody alone gets an automatic shape: fine
  s.AddComponent("p", Rigidbody::StaticType());
  CHECK(FindProblems(s, in).empty());
}

TEST_CASE("UX-2 problems: missing asset, script errors") {
  Scene s;
  CommandBus bus(s);
  WithCamera(s);
  s.Create("g1", "Statue");
  s.AddComponent("g1", Transform::StaticType());
  s.AddComponent("g1", MeshRenderer::StaticType(), R"({"mesh":"Models/Statue.glb"})");
  const std::set<std::string> names;
  ProblemInputs in;
  in.assetNames = &names;
  auto ps = FindProblems(s, in);
  const Problem* a = First(ps, "asset");
  CHECK(a && !a->sure && a->fix == "Cube로 바꾸기");
  CHECK(FixProblem(*a, bus));
  CHECK_EQ(Get(s, "g1", "MeshRenderer", "mesh"), std::string("\"Cube\""));
  CHECK(bus.Undo());
  CHECK_EQ(Get(s, "g1", "MeshRenderer", "mesh"), std::string("\"Models/Statue.glb\""));

  const auto errs = ParseDotnetErrors("C:\\G\\Assets\\Scripts\\Enemy.cs(12,5): error CS1002: ; expected [C:\\G\\Game.csproj]\r\n"
                                      "C:\\G\\Assets\\Scripts\\Enemy.cs(12,5): error CS1002: ; expected [C:\\G\\Game.csproj]\r\n"
                                      "Build FAILED.\r\n    1 Warning(s)\r\n");
  CHECK_EQ(errs.size(), (size_t)1);
  CHECK(errs.size() == 1 && errs[0].line == 12 && errs[0].message == "CS1002: ; expected" && errs[0].file.ends_with("Enemy.cs"));
  int line = 0;
  CHECK(!CompileLuaError("local x = 1\nfunction f(\n", &line).empty());
  CHECK_EQ(line, 3);
  CHECK(CompileLuaError("local x = 1\nreturn x\n").empty());
  in.scriptErrors = errs;
  ps = FindProblems(s, in);
  const Problem* sc = First(ps, "script");
  CHECK(sc && sc->fix.empty() && !sc->sure && sc->line == 12 && sc->what.find("Enemy.cs") != std::string::npos);
  // a script problem has nothing to fix here
  CHECK(!FixProblem(*sc, bus));
}

TEST_CASE("UX-2 problems: broken graph repaired as one undoable command") {
  const fs::path dir = ProblemDir("graph");
  const fs::path file = dir / "Enemy.graph";
  const std::string text = "{\"v\":1}\n{\"id\":\"upd\",\"op\":\"Event.Update\"}\n{\"id\":\"lg\",\"op\":\"Log\",\"after\":\"nowhere\",\"in\":{\"text\":\"'x'\"}}\n";
  { std::ofstream(file, std::ios::binary) << text; }
  Scene s;
  CommandBus bus(s);
  WithCamera(s);
  ProblemInputs in;
  in.graphs.push_back({"Graphs/Enemy.graph", PathToU8(file), text});
  auto ps = FindProblems(s, in);
  const Problem* g = First(ps, "graph");
  CHECK(g && g->sure && g->fix == "고치기");
  std::string note;
  CHECK(FixProblem(*g, bus, &note));
  std::string now;
  CHECK(ReadTextU8(PathToU8(file), now));
  CHECK(now != text);
  CHECK(Graph::Parse(now)->problems.empty());
  CHECK(bus.Undo());
  CHECK(ReadTextU8(PathToU8(file), now));
  CHECK(now == text);
}

TEST_CASE("UX-2 problems: fix all applies only sure fixes, one undo") {
  Scene s;
  CommandBus bus(s);
  s.Create("p", "Player");
  s.AddComponent("p", Transform::StaticType());
  s.AddComponent("p", MeshRenderer::StaticType(), R"({"mesh":"Missing.glb","material":"Nope"})");
  const std::set<std::string> names;
  ProblemInputs in;
  in.assetNames = &names;
  auto ps = FindProblems(s, in);
  CHECK_EQ(ps.size(), (size_t)4); // asset (not sure), material, collider, camera
  const std::string before = s.Dump();
  const auto done = FixAllProblems(ps, bus);
  CHECK_EQ(done.size(), (size_t)3);
  ps = FindProblems(s, in);
  CHECK(ps.size() == 1 && ps[0].kind == "asset");
  CHECK_EQ(bus.UndoDepth(), (size_t)1);
  CHECK(bus.Undo());
  CHECK(s.Dump() == before);
  // nothing sure: nothing done, no undo step
  CHECK(FixAllProblems({}, bus).empty());
  CHECK_EQ(bus.UndoDepth(), (size_t)0);
}

TEST_CASE("UX-2 problems: a project from every template has none") {
  int checked = 0;
  for (const char* t : {"empty", "basic3d", "basic2d", "arena", "fps", "platformer2d", "thirdperson", "webrunner", "pixelhop"}) {
    const fs::path dir = ProblemDir(t) / "Game";
    std::string err;
    CHECK(CreateProject(t, PathToU8(dir), "게임", false, &err)); // no dotnet build in unit tests
    Scene s;
    std::vector<std::string> warnings;
    CHECK(LoadSceneFile(s, PathToU8(dir / "Scenes" / "Main.scene"), nullptr, &warnings));
    AssetDatabase db;
    CHECK(db.Open(PathToU8(dir / "Assets"), nullptr, PathToU8(dir / ".cache" / "assetdb.jsonl")));
    ProblemWatcher w;
    w.Update(s, 1, &db, PathToU8(dir), 0);
    for (const Problem& p : w.Problems()) std::printf("  %s: %s %s / %s\n", t, p.kind.c_str(), p.what.c_str(), p.effect.c_str());
    CHECK_EQ(w.Problems().size(), (size_t)0);
    ++checked;
  }
  CHECK_EQ(checked, 9);
}

TEST_CASE("UX-2 problems: big scene is cheap, watcher runs only on change") {
  Scene s;
  WithCamera(s);
  for (int i = 0; i < 10000; ++i) {
    const std::string id = "o" + std::to_string(i);
    s.Create(id, "Block " + std::to_string(i));
    s.AddComponent(id, Transform::StaticType());
    s.AddComponent(id, MeshRenderer::StaticType(), R"({"mesh":"Cube","material":"Concrete"})");
  }
  const std::set<std::string> names = {"Concrete"};
  ProblemInputs in;
  in.assetNames = &names;
  const auto t0 = std::chrono::steady_clock::now();
  const auto ps = FindProblems(s, in);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  std::printf("  10000 objects: %.2f ms\n", ms);
  CHECK(ps.empty());
  CHECK(ms < 100);
  // the editor's watcher: a pass is spread over frames, at most `budget` objects each
  ProblemWatcher w;
  int frames = 0;
  double worst = 0;
  for (double t = 0; frames < 100; t += 1.0 / 144, ++frames) {
    const auto f0 = std::chrono::steady_clock::now();
    const bool finished = w.Update(s, 7, nullptr, "", t);
    worst = std::max(worst, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - f0).count());
    if (finished) break;
  }
  std::printf("  watcher: %d frames, worst frame %.2f ms, pass %.2f ms\n", frames + 1, worst, w.lastMs);
  CHECK_EQ(frames + 1, 6); // 10001 objects, 2000 a frame
  CHECK(worst < ms);
  CHECK_EQ(w.runs, 1);
  CHECK(!w.Update(s, 7, nullptr, "", 2.0)); // nothing changed: nothing done
  CHECK(!w.Scanning());
  w.Update(s, 8, nullptr, "", 2.5);         // the scene changed: a new pass
  CHECK(w.Scanning());
}

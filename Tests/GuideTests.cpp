// Guide tests (UX-2): the six steps are read from the scene, 대신 해 줘 does each as one undo, the move script compiles,
// a new project starts with the floor half done and nothing else.
#include "Assets/AssetDatabase.h"
#include "Build/Templates.h"
#include "Core/Command.h"
#include "Core/Utf8Path.h"
#include "Project/Projects.h"
#include "Runtime/Problems.h"
#include "Runtime/Tutorial.h"
#include "GameUI/GameUIComponents.h"
#include "Scene/Components.h"
#include "Scripting/LuaComponents.h"
#include "Scene/SceneFile.h"
#include "bdg_test.h"
#include <filesystem>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
fs::path GuideDir(const char* name) {
  const fs::path d = fs::temp_directory_path() / "bdg-guide-tests" / name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d, ec);
  return d;
}
std::string Flags(const std::vector<bool>& d) {
  std::string s;
  for (bool b : d) s += b ? '1' : '0';
  return s;
}
} // namespace

TEST_CASE("UX-2 guide: steps are read from the scene") {
  Scene s;
  CHECK_EQ(Flags(Tutorial::Done(s, false)), std::string("000000"));
  s.Create("f", "Ground");
  s.Create("w", "Wall 1");
  CHECK_EQ(Flags(Tutorial::Done(s, false)), std::string("100000"));
  s.Create("p", "Player");
  CHECK_EQ(Flags(Tutorial::Done(s, false)), std::string("110000"));
  s.AddComponent("p", LuaBehaviour::StaticType(), R"({"script":"Scripts/Move.lua"})");
  s.Create("e", "Enemy");
  CHECK_EQ(Flags(Tutorial::Done(s, true)), std::string("111101"));
  s.Create("c", "HUD");
  s.AddComponent("c", UICanvas::StaticType());
  CHECK_EQ(Flags(Tutorial::Done(s, false)), std::string("111100")); // a canvas without a text is not a score yet
  s.Create("t", "Score", "c");
  s.AddComponent("t", UIElement::StaticType(), R"({"kind":"Text","text":"0"})");
  CHECK_EQ(Flags(Tutorial::Done(s, false)), std::string("111110"));

  Tutorial t; // the open step is the first one not done, in any order
  t.active = true;
  Scene s2;
  s2.Create("e", "Enemy");
  t.Update({&s2, false});
  CHECK_EQ(t.doneCount, (size_t)1);
  CHECK_EQ(t.step, (size_t)0);
  CHECK(!t.finished);
}

TEST_CASE("UX-2 guide: 대신 해 줘 does each step as one undo") {
  const fs::path assets = GuideDir("do") / "Assets";
  fs::create_directories(assets);
  Tutorial t;
  for (size_t i = 0; i < 5; ++i) { // each step alone, from an empty scene: done, then one undo puts it all back
    Scene s;
    CommandBus bus(s);
    const std::string before = s.Dump();
    std::string note, err;
    CHECK(t.DoStep(i, s, bus, PathToU8(assets), &note, &err));
    if (!err.empty()) std::printf("  step %zu: %s\n", i + 1, err.c_str());
    CHECK(Tutorial::Done(s, false)[i]);
    CHECK(!note.empty());
    CHECK_EQ(bus.UndoDepth(), (size_t)1);
    CHECK(bus.Undo());
    CHECK(s.Dump() == before);
    CHECK(!Tutorial::Done(s, false)[i]);
  }
  // step 3 writes PlayerMove.lua (it compiles); its undo removes the file again
  const fs::path script = assets / "Scripts" / "PlayerMove.lua";
  CHECK(!fs::exists(script));
  Scene s;
  CommandBus bus(s);
  for (size_t i = 0; i < 5; ++i) CHECK(t.DoStep(i, s, bus, PathToU8(assets)));
  CHECK_EQ(Flags(Tutorial::Done(s, false)), std::string("111110"));
  CHECK(fs::exists(script));
  std::string text;
  CHECK(ReadTextU8(PathToU8(script), text));
  int line = 0;
  const std::string luaErr = CompileLuaError(text, &line);
  if (!luaErr.empty()) std::printf("  PlayerMove.lua:%d: %s\n", line, luaErr.c_str());
  CHECK(luaErr.empty());
  CHECK(bus.Undo()); // step 5
  CHECK(bus.Undo()); // step 4
  CHECK(bus.Undo()); // step 3: the script goes with it
  CHECK(!fs::exists(script));
  CHECK(bus.Redo());
  CHECK(fs::exists(script));
  // what the guide made has no problems (the player has its collider, one camera added for the check)
  s.Create("cam", "Main Camera");
  s.AddComponent("cam", Transform::StaticType());
  s.AddComponent("cam", Camera::StaticType());
  ProblemInputs in;
  const std::set<std::string> names;
  in.assetNames = &names;
  std::vector<Problem> ps = FindProblems(s, in);
  for (const Problem& p : ps) std::printf("  problem: %s %s\n", p.kind.c_str(), p.what.c_str());
  CHECK_EQ(ps.size(), (size_t)0);
  // step 6 is the editor's build
  int builds = 0;
  t.build = [&] { ++builds; };
  CHECK(t.DoStep(5, s, bus, PathToU8(assets)));
  CHECK_EQ(builds, 1);
}

TEST_CASE("UX-2 guide: a new project starts with nothing done but its floor") {
  const fs::path dir = GuideDir("template") / "Game";
  std::string err;
  CHECK(CreateProject("basic3d", PathToU8(dir), "게임", false, &err));
  Scene s;
  CHECK(LoadSceneFile(s, PathToU8(dir / "Scenes" / "Main.scene"), nullptr, nullptr));
  CHECK_EQ(Flags(Tutorial::Done(s, false)), std::string("000000")); // Ground, no wall yet
  CommandBus bus(s);
  Tutorial t;
  CHECK(t.DoStep(0, s, bus, PathToU8(dir / "Assets")));
  CHECK(Tutorial::Done(s, false)[0]);
  size_t floors = 0; // the template's Ground is kept: only the wall is added
  for (const std::string& id : s.Roots())
    if (const SceneObject* o = s.Find(id); o && (o->name == "Floor" || o->name == "Ground")) ++floors;
  CHECK_EQ(floors, (size_t)1);
}

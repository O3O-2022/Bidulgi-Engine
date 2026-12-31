// 1.0 project hub: the recent-projects file (order, cap, remove, persistence, "N분 전") and making projects from the
// hub's templates (scene templates write their scene, game templates copy their folder, a project is never overwritten).
#include "bdg_test.h"
#include "Core/Utf8Path.h"
#include "Project/ProjectSettings.h"
#include "Project/Projects.h"
#include "Scene/DefaultScene.h"
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
fs::path TempDir(const char* name) {
  const fs::path d = fs::temp_directory_path() / "bdg-hub-tests" / name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d, ec);
  return d;
}
std::string ReadAll(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::stringstream s;
  s << f.rdbuf();
  return s.str();
}
}

TEST_CASE("Hub: recent projects — newest first, opening moves up, keeps the template") {
  const fs::path d = TempDir("recents-order");
  RecentProjects r(PathToU8(d / "recents.jsonl"));
  CHECK(r.Load()); // no file yet: empty, fine
  CHECK(r.List().empty());
  r.Touch("C:/P/A", "A", "fps", 100);
  r.Touch("C:/P/B", "B", "basic3d", 200);
  r.Touch("c:\\p\\a", "", "", 300); // the same folder (case, slashes): moves up, name and template kept
  CHECK_EQ(r.List().size(), (size_t)2);
  CHECK_EQ(r.List()[0].path, std::string("c:\\p\\a"));
  CHECK_EQ(r.List()[0].name, std::string("A"));
  CHECK_EQ(r.List()[0].templ, std::string("fps"));
  CHECK_EQ(r.List()[0].lastOpened, (int64_t)300);
  CHECK_EQ(r.List()[1].name, std::string("B"));
}

TEST_CASE("Hub: recent projects — at most 20, remove, saved and read back") {
  const fs::path d = TempDir("recents-file");
  const std::string file = PathToU8(d / "sub" / "recents.jsonl"); // the folder is made on save
  RecentProjects r(file);
  for (int i = 0; i < 25; ++i) r.Touch("C:/P/" + std::to_string(i), "이름 " + std::to_string(i), "basic3d", 1000 + i);
  CHECK_EQ(r.List().size(), RecentProjects::kMax);
  CHECK_EQ(r.List()[0].path, std::string("C:/P/24"));
  CHECK(r.Remove("C:/P/24"));
  CHECK(!r.Remove("C:/P/nope"));
  CHECK(r.Save());
  RecentProjects back(file);
  CHECK(back.Load());
  CHECK_EQ(back.List().size(), RecentProjects::kMax - 1);
  CHECK_EQ(back.List()[0].path, std::string("C:/P/23"));
  CHECK_EQ(back.List()[0].name, std::string("이름 23")); // UTF-8 survives
  CHECK_EQ(back.List()[0].lastOpened, (int64_t)1023);
  // a broken line and a BOM are skipped, the rest still read
  std::ofstream(PathU8(file), std::ios::binary) << "\xEF\xBB\xBF{\"path\":\"C:/X\",\"name\":\"X\",\"template\":\"\",\"opened\":5}\nnot json\n{\"path\":\"C:/Y\",\"opened\":6}\n";
  CHECK(back.Load());
  CHECK_EQ(back.List().size(), (size_t)2);
  CHECK_EQ(back.List()[0].path, std::string("C:/Y")); // newest first, whatever the line order
}

TEST_CASE("Hub: last opened in words") {
  const int64_t now = 1'800'000'000;
  CHECK_EQ(RecentProjects::Ago(now - 20, now), std::string("방금"));
  CHECK_EQ(RecentProjects::Ago(now - 5 * 60, now), std::string("5분 전"));
  CHECK_EQ(RecentProjects::Ago(now - 3 * 3600, now), std::string("3시간 전"));
  CHECK_EQ(RecentProjects::Ago(now - 30 * 3600, now), std::string("어제"));
  CHECK_EQ(RecentProjects::Ago(now - 4 * 86400, now), std::string("4일 전"));
  CHECK(RecentProjects::Ago(now - 90 * 86400, now).size() == 10); // a date: 2026-11-02
  CHECK(RecentProjects::SamePath("C:/Games/My Game/", "c:\\games\\my game"));
  CHECK(!RecentProjects::SamePath("C:/Games/A", "C:/Games/AB"));
}

TEST_CASE("Hub: the templates offered, each with a picture") {
  const std::vector<HubTemplate> t = HubTemplates();
  std::vector<std::string> names;
  for (const HubTemplate& h : t) names.push_back(h.name);
  for (const char* want : {"empty", "basic3d", "basic2d", "fps", "thirdperson", "platformer2d", "arena", "webrunner", "pixelhop"}) {
    bool found = false;
    for (const HubTemplate& h : t)
      if (h.name == want) {
        found = true;
        CHECK(!h.title.empty() && !h.description.empty());
        std::error_code ec;
        CHECK(!h.thumbnail.empty() && fs::exists(PathU8(h.thumbnail), ec)); // Templates/thumbnails/<name>.png
      }
    CHECK(found);
  }
  CHECK_EQ(t[0].name, std::string("empty")); // the scene templates first
}

TEST_CASE("Hub: a project from the scene templates (empty, basic 3D, basic 2D)") {
  for (const char* templ : {"empty", "basic3d", "basic2d"}) {
    const fs::path dir = TempDir(templ) / "My Game";
    std::string err;
    CHECK(CreateProject(templ, PathToU8(dir), "내 게임", false, &err));
    CHECK(err.empty());
    for (const char* f : {"Assets", "ProjectSettings/Project.json", "Scenes/Main.scene", ".gitignore"}) CHECK(fs::exists(dir / f));
    CHECK_EQ(ProjectName(PathToU8(dir)), std::string("내 게임"));
    const std::string scene = ReadAll(dir / "Scenes" / "Main.scene");
    CHECK(scene.find("\"Camera\"") != std::string::npos);
    if (std::string(templ) == "basic2d") CHECK(scene.find("Floor") != std::string::npos);
    if (std::string(templ) == "empty") CHECK(scene.find("MeshRenderer") == std::string::npos);
  }
}

TEST_CASE("Hub: a project from a game template; an existing project is never overwritten") {
  const fs::path dir = TempDir("arena") / "Arena Game";
  std::string err, note;
  CHECK(CreateProject("arena", PathToU8(dir), "아레나", false, &err, &note)); // no dotnet build in unit tests
  for (const char* f : {"Assets", "Scenes/Main.scene", "ProjectSettings/Project.json"}) CHECK(fs::exists(dir / f));
  CHECK_EQ(ProjectName(PathToU8(dir)), std::string("아레나"));
  const std::string before = ReadAll(dir / "Scenes" / "Main.scene");
  CHECK(!CreateProject("basic3d", PathToU8(dir), "덮어쓰기", false, &err));
  CHECK(!err.empty());
  CHECK_EQ(ReadAll(dir / "Scenes" / "Main.scene"), before);
  CHECK(!CreateProject("nope", PathToU8(TempDir("nope") / "X"), "X", false, &err)); // unknown template
  CHECK_EQ(ProjectName(PathToU8(TempDir("plain") / "Folder Name")), std::string("Folder Name")); // no settings: the folder
}

TEST_CASE("Hub: \"멀티플레이 기본\" adds the network scene, scripts and the Play option; without it nothing changes (N-5)") {
  const fs::path dir = TempDir("multiplayer") / "Net Game";
  std::string err, note;
  CHECK(CreateProject("basic3d", PathToU8(dir), "Net Game", false, &err, &note, true)); // no dotnet build in unit tests
  for (const char* f : {"Game.csproj", "Directory.Build.props", "Assets/Scripts/NetPlayer.cs", "Assets/Scripts/GameRules.cs",
                        "Assets/Scripts/PlayerView.cs", "Input/Actions.jsonl", "Input/Contexts/Play.jsonl"})
    CHECK(fs::exists(dir / f));
  CHECK(ReadAll(dir / "Assets" / "Scripts" / "GameRules.cs").find("[ServerOnly]") != std::string::npos);
  CHECK(ReadAll(dir / "Assets" / "Scripts" / "PlayerView.cs").find("[ClientOnly]") != std::string::npos);
  CHECK(ReadAll(dir / "Game.csproj").find("<AssemblyName>NetGame</AssemblyName>") != std::string::npos);
  const std::string scene = ReadAll(dir / "Scenes" / "Main.scene");
  CHECK(scene.find("\"Camera\"") != std::string::npos); // the basic 3D scene is still there
  CHECK(scene.find(R"("GameMode":{"playerPrefab":"PlayerProto")") != std::string::npos);
  CHECK(scene.find("\"PlayerStart\"") != std::string::npos);
  CHECK(scene.find(R"("NetworkObject":{},"NetworkTransform")") != std::string::npos);
  ProjectSettings ps;
  CHECK(LoadProjectSettings(PathToU8(dir / "ProjectSettings" / "Project.json"), ps, &err));
  CHECK(ps.multiplayer.enabled);
  CHECK_EQ(ps.multiplayer.players, 2);
  CHECK_EQ(ps.description.name, std::string("Net Game")); // kept
  CHECK_EQ(note, std::string("멀티플레이 기본"));

  // without the option: the same project as before (no scripts, no network objects, no multiplayer key)
  const fs::path plain = TempDir("multiplayer-off") / "Plain";
  CHECK(CreateProject("basic3d", PathToU8(plain), "Plain", false, &err));
  CHECK(!fs::exists(plain / "Game.csproj"));
  CHECK(!fs::exists(plain / "Assets" / "Scripts"));
  CHECK(ReadAll(plain / "Scenes" / "Main.scene").find("GameMode") == std::string::npos);
  CHECK(ReadAll(plain / "ProjectSettings" / "Project.json").find("multiplayer") == std::string::npos);
  ProjectSettings off;
  CHECK(LoadProjectSettings(PathToU8(plain / "ProjectSettings" / "Project.json"), off, &err));
  CHECK(!off.multiplayer.enabled);

  // game templates bring their own scenes: refused, nothing written
  const fs::path game = TempDir("multiplayer-fps") / "Shooter";
  CHECK(!CreateProject("fps", PathToU8(game), "Shooter", false, &err, nullptr, true));
  CHECK(err.find("arena") != std::string::npos);
  CHECK(!fs::exists(game / "Scenes"));
}

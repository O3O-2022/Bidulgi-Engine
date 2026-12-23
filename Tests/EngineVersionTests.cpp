// Engine versions side by side (projects-and-templates §2): versions, the .bdgproject file, the installed engines, what to do
// when a project records another version.
#include "Core/Utf8Path.h"
#include "Project/EngineVersions.h"
#include "Project/Projects.h"
#include "bdg_test.h"
#include <filesystem>
#include <fstream>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
fs::path Temp(const char* name) {
  const fs::path p = fs::temp_directory_path() / "bdg-engver" / name;
  std::error_code ec;
  fs::remove_all(p, ec);
  fs::create_directories(p, ec);
  return p;
}
InstalledEngine Eng(const char* v, const char* exe = "x.exe", bool current = false) { return {v, "folder", exe, current, false}; }
} // namespace

TEST_CASE("engine versions: parse and compare") {
  CHECK(EngineVer::Parse("1.2.3").ok && EngineVer::Parse("1.2.3").minor == 2);
  CHECK(EngineVer::Parse("v1.2").Str() == "1.2.0");
  CHECK(EngineVer::Parse("2.0.1-beta.3").Str() == "2.0.1");
  CHECK(!EngineVer::Parse("").ok && !EngineVer::Parse("abc").ok && !EngineVer::Parse("1.x").ok && !EngineVer::Parse("1.2.3.4").ok);
  CHECK(EngineVer::Parse("1.10.0").Compare(EngineVer::Parse("1.9.9")) > 0);
  CHECK(EngineVer::Parse("1.2.3").Compare(EngineVer::Parse("1.2.3")) == 0);
  CHECK(EngineVer::Parse("0.9.0").Compare(EngineVer::Parse("1.0.0")) < 0);
}

TEST_CASE("engine versions: what to do with a project's recorded version") {
  const std::string cur = "1.2.3";
  const std::vector<InstalledEngine> none = {Eng("1.2.3", "cur.exe", true)};
  using K = OpenDecision::Kind;
  CHECK(DecideOpen("", cur, none).kind == K::Open);                 // no version recorded: as before
  CHECK(DecideOpen("junk", cur, none).kind == K::Open);              // unreadable: as before
  CHECK(DecideOpen("1.2.3", cur, none).kind == K::Open);             // the same
  CHECK(DecideOpen("1.2.1", cur, none).kind == K::Open);             // an older patch: just open
  CHECK(DecideOpen("1.1.0", cur, none).kind == K::Choose);           // older minor, not installed: ask
  CHECK(DecideOpen("0.9.0", cur, none).kind == K::Choose);
  CHECK(DecideOpen("1.2.9", cur, none).kind == K::Choose);           // a newer patch, same format: ask with a warning
  CHECK(DecideOpen("1.3.0", cur, none).kind == K::Blocked);          // newer than this engine and not installed: blocked
  CHECK(DecideOpen("2.0.0", cur, none).kind == K::Blocked);
  // installed side by side: that engine opens it
  const std::vector<InstalledEngine> many = {Eng("1.3.0", "new.exe"), Eng("1.2.3", "cur.exe", true), Eng("0.9.0", "old.exe")};
  const OpenDecision d = DecideOpen("1.3.0", cur, many);
  CHECK(d.kind == K::Launch && d.editor == "new.exe");
  const OpenDecision d2 = DecideOpen("0.9.0", cur, many);
  CHECK(d2.kind == K::Launch && d2.editor == "old.exe");
  CHECK(DecideOpen("1.2.3", cur, many).kind == K::Open);             // this engine itself is never "launched"
  CHECK(!DecideOpen("1.3.0", cur, none).message.empty() && DecideOpen("1.3.0", cur, none).message.find("서버") != std::string::npos); // says why nothing is downloaded
}

TEST_CASE("engine versions: the .bdgproject file") {
  const fs::path dir = Temp("proj");
  ProjectFile pf;
  CHECK(!ReadProjectFile(PathToU8(dir), pf)); // none: nothing recorded
  std::string err;
  CHECK(WriteProjectFile(PathToU8(dir), "My Game", "1.2.3", &err));
  CHECK(fs::exists(dir / "My Game.bdgproject"));
  CHECK(ReadProjectFile(PathToU8(dir), pf) && pf.engine == "1.2.3" && pf.name == "My Game");
  CHECK(WriteProjectFile(PathToU8(dir), "Other", "2.0.0", &err)); // an existing file keeps its name: only the version changes
  CHECK(ReadProjectFile(PathToU8(dir), pf) && pf.engine == "2.0.0" && pf.name == "My Game");
  CHECK(!fs::exists(dir / "Other.bdgproject"));
  std::ofstream(dir / "My Game.bdgproject", std::ios::binary) << "{\"name\":\"X\"}"; // a file without a version
  CHECK(ReadProjectFile(PathToU8(dir), pf) && pf.engine.empty());
  std::ofstream(dir / "My Game.bdgproject", std::ios::binary) << "garbage, not json";
  CHECK(ReadProjectFile(PathToU8(dir), pf) && pf.engine.empty()); // unreadable: no version, the project still opens
}

TEST_CASE("engine versions: new projects record this engine; the registry lists, adds and removes engines") {
  const fs::path proj = Temp("created") / "P";
  std::string err;
  CHECK(CreateProject("basic3d", PathToU8(proj), "Probe", false, &err));
  ProjectFile pf;
  CHECK(ReadProjectFile(PathToU8(proj), pf) && pf.engine == CurrentEngineVersion() && pf.name == "Probe");

  const fs::path root = Temp("engines");
  EngineRegistry reg(PathToU8(root));
  auto fake = [&](const fs::path& folder) {
    fs::create_directories(folder);
    std::ofstream(folder / "BidulgiEditor.exe", std::ios::binary) << "x";
  };
  fake(root / "7.1.0"); // installed under the engines folder
  fake(root.parent_path() / "built-from-source");
  std::vector<InstalledEngine> list = reg.List();
  bool found71 = false, cur = false;
  for (const InstalledEngine& e : list) {
    found71 = found71 || (e.version == "7.1.0" && !e.registered);
    cur = cur || (e.version == CurrentEngineVersion() && e.current);
  }
  CHECK(found71 && cur);
  CHECK(!reg.Add(PathToU8(root.parent_path() / "built-from-source"), "", &err)); // the folder name is no version
  CHECK(reg.Add(PathToU8(root.parent_path() / "built-from-source"), "7.2.0", &err));
  InstalledEngine e;
  CHECK(reg.Find("7.2.0", e) && e.registered && e.editor.find("BidulgiEditor.exe") != std::string::npos);
  CHECK(DecideOpen("7.2.0", CurrentEngineVersion(), reg.List()).kind == OpenDecision::Kind::Launch);
  CHECK(!reg.Add(PathToU8(root / "nothing-here"), "1.0.0", &err)); // no BidulgiEditor.exe
  CHECK(reg.Remove("7.2.0", &err));
  CHECK(!reg.Find("7.2.0", e));
  CHECK(!reg.Remove("7.1.0", &err)); // an engine under the folder is not a registration: the files stay
  CHECK(reg.Find("7.1.0", e));
}

// bdg build --platform web and bdg serve: what the check refuses, and the local server's path rules.
#include "Build/Build.h"
#include "Tools/WebServe.h"
#include "bdg_test.h"
#include <filesystem>
#include <fstream>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
bool HasProblem(const BuildResult& r, const std::string& what, const std::string& cause) {
  for (const BuildProblem& p : r.problems)
    if (p.error && p.step == "웹" && p.what.find(what) != std::string::npos && p.cause.find(cause) != std::string::npos) return true;
  return false;
}
void Write(const fs::path& f, const std::string& text) {
  fs::create_directories(f.parent_path());
  std::ofstream(f, std::ios::binary) << text;
}
} // namespace

TEST_CASE("web build: C# scripts, C++ modules and a missing web player stop the build and are named") {
  const fs::path root = fs::temp_directory_path() / "bdg_webbuild_test";
  fs::remove_all(root);
  Write(root / "Assets" / "Game" / "Mover.cs", "class Mover {}");
  Write(root / "Native" / "Spinner" / "spin.cpp", "int x;");
  Write(root / "Scenes" / "Main.scene", "");
  BuildOptions o;
  o.project = root.string();
  o.platform = "web";
  o.webPlayer = (root / "NoPlayer").string();
  const BuildResult r = CheckBuild(o);
  CHECK(!r.ok);
  CHECK(HasProblem(r, "Mover.cs", "C#"));
  CHECK(HasProblem(r, "Native/Spinner", "C++"));
  CHECK(HasProblem(r, "bidulgi_player", "웹 플레이어"));
  int webErrors = 0;
  for (const BuildProblem& p : r.problems) webErrors += p.error ? 1 : 0;
  CHECK(webErrors == 2); // the C#/C++ message (one line for both) and the missing player: no scene errors on top
  o.platform = "ps5";
  CHECK(!CheckBuild(o).ok);
  fs::remove_all(root);
}

TEST_CASE("bdg serve: content types and request paths stay inside the folder") {
  CHECK(std::string(MimeType("a.wasm")) == "application/wasm");
  CHECK(std::string(MimeType("index.HTML")).rfind("text/html", 0) == 0);
  CHECK(std::string(MimeType("game.bpak")) == "application/octet-stream");
  const fs::path root = fs::temp_directory_path() / "bdg_serve_test";
  fs::remove_all(root);
  Write(root / "index.html", "<html>");
  Write(root / "sub" / "a.js", "1");
  Write(fs::temp_directory_path() / "bdg_serve_secret.txt", "secret");
  const std::string r = root.string();
  CHECK(!ResolveRequestPath(r, "/").empty());
  CHECK(!ResolveRequestPath(r, "/index.html?x=1").empty());
  CHECK(!ResolveRequestPath(r, "/sub/a.js").empty());
  CHECK(ResolveRequestPath(r, "/missing.js").empty());
  CHECK(ResolveRequestPath(r, "/../bdg_serve_secret.txt").empty());
  CHECK(ResolveRequestPath(r, "/%2e%2e/bdg_serve_secret.txt").empty());
  CHECK(ResolveRequestPath(r, "/sub/..%2f..%2fbdg_serve_secret.txt").empty());
  CHECK(ResolveRequestPath(r, "/C:/Windows/win.ini").empty());
  CHECK(ResolveRequestPath(r, "/sub\\a.js").empty());
  CHECK(ResolveRequestPath(r, "/%zz").empty());
  CHECK(ResolveRequestPath(r, "/%2").empty());
  fs::remove_all(root);
  fs::remove(fs::temp_directory_path() / "bdg_serve_secret.txt");
}

#pragma once
// Projects for the hub (1.0, Docs/features/projects-and-templates.md §1, §3, §4):
//   RecentProjects  the recent list, one JSON line per project in %LOCALAPPDATA%/Bidulgi/RecentProjects.jsonl (or
//                   BDG_RECENTS): path, name, template, last opened. Newest first, at most 20; opening one moves it up.
//   HubTemplates    what "새 프로젝트" offers: empty, basic 3D, basic 2D, then the game templates found in Templates/
//                   (fps, thirdperson, platformer2d, arena), each with a Korean title, a line of description and its
//                   picture (Templates/thumbnails/<name>.png, made once from a project made from it).
//   CreateProject   a project folder from one of them (the scene templates write Scenes/Main.scene; the game
//                   templates copy Templates/<name>/ and build its C# scripts).
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace bdg {
struct RecentProject {
  std::string path;     // the project folder (holds Assets/, Scenes/)
  std::string name;
  std::string templ;    // the template it was made from ("" = unknown)
  int64_t lastOpened = 0; // seconds since 1970
};

class RecentProjects {
public:
  static constexpr size_t kMax = 20;
  explicit RecentProjects(std::string file = DefaultFile()) : file_(std::move(file)) {}
  static std::string DefaultFile(); // BDG_RECENTS, else %LOCALAPPDATA%/Bidulgi/RecentProjects.jsonl
  bool Load();                      // missing file: empty list, true
  bool Save() const;
  void Touch(const std::string& path, const std::string& name, const std::string& templ, int64_t now); // add or move up
  bool Remove(const std::string& path);
  const std::vector<RecentProject>& List() const { return list_; }
  const std::string& File() const { return file_; }
  static int64_t Now();
  static std::string Ago(int64_t then, int64_t now); // "방금", "5분 전", "3시간 전", "어제", "4일 전", "2026-11-02"
  static bool SamePath(const std::string& a, const std::string& b);

private:
  std::string file_;
  std::vector<RecentProject> list_;
};

struct HubTemplate {
  std::string name, title, description, thumbnail; // thumbnail: absolute path of its picture ("" = none)
  bool game = false;                                // a game template (Templates/<name>/, C# scripts)
};
std::vector<HubTemplate> HubTemplates();
std::string TemplateThumbnailDir(); // <Templates>/thumbnails

// dir must not hold a project yet (it may exist empty). note: what happened besides (scripts built or not).
// multiplayer: "멀티플레이 기본" (N-5, scene templates only): AddMultiplayerBasics after the scene is written.
bool CreateProject(const std::string& templ, const std::string& dir, const std::string& name, bool buildScripts, std::string* error = nullptr,
                   std::string* note = nullptr, bool multiplayer = false);
// The behaviour names a project's own scripts define: "class X" in Assets/**/*.cs (Scripts/**/*.cs too), the stem of every
// *.lua and *.graph. A scene component that is no engine type but is in this set is a script class, not a problem (the
// editor and `bdg doctor` use the same list). `unknownComponentName` picks the name out of a scene-load warning.
std::set<std::string> ProjectScriptNames(const std::string& projectRoot);
std::string UnknownComponentName(const std::string& sceneWarning); // "" when the warning is something else
std::string ProjectName(const std::string& dir); // ProjectSettings/Project.json "name", else the folder's name
}

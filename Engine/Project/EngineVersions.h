#pragma once
// Engine versions side by side (Docs/features/projects-and-templates.md §2; local versions only, nothing is downloaded: that
// needs a server). A project records the engine that made it in <Name>.bdgproject ({"engine":"1.2.3"}); the hub and
// `bdg open` open it with that engine when it is installed, and ask before opening it with another one. A project without
// the file (or without a version in it) opens as before, with whatever engine was started.
//   Installed engines: %LOCALAPPDATA%\Bidulgi\Engines\<version>\BidulgiEditor.exe (BDG_ENGINES = another root), engines
//   registered from anywhere (`bdg engine add <folder>`, e.g. one built from source or unpacked from a zip), and the engine
//   that is running now.
#include <string>
#include <vector>

namespace bdg {
struct EngineVer {
  int major = 0, minor = 0, patch = 0;
  bool ok = false;
  static EngineVer Parse(const std::string& s); // "1.2.3" (a leading v and a -suffix are ignored; "1.2" is 1.2.0)
  std::string Str() const;
  int Compare(const EngineVer& o) const;        // <0 older, 0 same, >0 newer
};
std::string CurrentEngineVersion(); // this build's

struct InstalledEngine {
  std::string version, folder, editor; // editor: the BidulgiEditor.exe to start
  bool current = false;                // the engine that is running
  bool registered = false;             // added with `bdg engine add` (never deleted by `remove`)
};

class EngineRegistry {
public:
  explicit EngineRegistry(std::string root = DefaultRoot()) : root_(std::move(root)) {}
  static std::string DefaultRoot(); // BDG_ENGINES, else %LOCALAPPDATA%\Bidulgi\Engines
  const std::string& Root() const { return root_; }
  // Every engine known, by version (newest first); the running one is in it with current = true (a folder under Root
  // or a registered one with the same version is the same engine).
  std::vector<InstalledEngine> List() const;
  bool Find(const std::string& version, InstalledEngine& out) const;
  // Registers a folder that holds BidulgiEditor.exe under `version` (empty: the folder's name when it is a version).
  bool Add(const std::string& folder, const std::string& version, std::string* error = nullptr);
  bool Remove(const std::string& version, std::string* error = nullptr); // only the registration; files stay

private:
  std::string root_;
  std::string RegisteredFile() const;
};

struct ProjectFile {
  std::string path;   // <dir>/<Name>.bdgproject
  std::string name;   // the project's name
  std::string engine; // "" = none recorded
};
bool ReadProjectFile(const std::string& dir, ProjectFile& out); // the first *.bdgproject in the folder
// Writes <Name>.bdgproject with the engine version (an existing file keeps its name and only changes "engine").
bool WriteProjectFile(const std::string& dir, const std::string& name, const std::string& engine, std::string* error = nullptr);

struct OpenDecision {
  enum class Kind {
    Open,    // open with the running engine (as before)
    Launch,  // start `editor` (another installed engine) on the project
    Choose,  // ask: open here anyway (`message`), maybe record this engine's version
    Blocked  // newer than this engine and not installed: cannot be opened here
  } kind = Kind::Open;
  std::string editor;  // Launch: the BidulgiEditor.exe
  std::string version; // the project's version
  std::string message; // Korean text for the dialog / the CLI
};
// What to do with a project recorded for `projectVersion` when the running engine is `current`.
OpenDecision DecideOpen(const std::string& projectVersion, const std::string& current, const std::vector<InstalledEngine>& installed);
} // namespace bdg

#pragma once
// Problem finder (UX-2, Docs/features/problems.md): what in the open scene and project will not work as the user
// expects, one line each ("what", "so what happens", a fix). Every fix goes through the command bus as one undo step;
// FixAllProblems applies only the fixes marked sure and says what it did.
//
//   material  a MeshRenderer names a material that is not in the project      fix: the default material (sure)
//   camera    no Camera in the scene (fix: add Main Camera, sure) or two and more (fix: keep the one play uses)
//   collider  a player (named "Player", or with a ...Controller component) with no collider and no rigidbody
//                                                                               fix: a capsule collider (sure)
//   asset     a MeshRenderer mesh / GraphBehaviour graph that is not in the project   fix: Cube for a mesh
//   script    a script that does not compile (Lua: compiled here; C#: the errors in .cache/Scripts/build.log)
//   graph     a .graph with problems (links to nothing, duplicate ids, circles)  fix: Graph::Repair (sure when it
//             leaves nothing broken), as the undoable "graphfix" command
#include "Core/Command.h"
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace bdg {
class AssetDatabase;

struct Problem {
  std::string kind;   // material, camera, collider, asset, script, graph
  std::string target; // the object id (scene problems), or the file (script, graph: Assets-relative)
  std::string what;   // "Lamp 02의 머티리얼 'Brass'가 없습니다"
  std::string effect; // "이름 규칙 색으로 그려집니다"
  std::string fix;    // the button: "기본 머티리얼 넣기" ("" = nothing to do here but look at it)
  bool sure = false;  // "모두 고치기" applies it
  std::string data;   // what the fix needs (camera: the id that stays; graph: the absolute file)
  int line = 0;       // script / graph: where to look
};

struct ScriptError {
  std::string file; // as the compiler wrote it
  int line = 0;
  std::string message;
};

struct ProblemInputs {
  const std::set<std::string>* assetNames = nullptr; // every name an asset can be referred to by (RefTokens); null = skip asset checks
  struct GraphFile { std::string key, file, text; };  // key: Assets-relative path; file: absolute
  std::vector<GraphFile> graphs;
  std::vector<ScriptError> scriptErrors;
};

std::vector<Problem> FindProblems(const Scene& scene, const ProblemInputs& in);
bool FindGraphProblem(const ProblemInputs::GraphFile& graph, Problem& out); // false: the graph is fine
// FindProblems in slices: Step looks at up to `budget` objects (true = done), Finish adds the scene-wide problems.
class ProblemScan {
public:
  void Begin(const Scene& scene);
  bool Step(const Scene& scene, const ProblemInputs& in, size_t budget);
  std::vector<Problem> Finish(const ProblemInputs& in);
  size_t objects = 0; // looked at in this pass

private:
  std::vector<std::string> stack_;
  std::vector<Problem> out_;
  std::vector<std::pair<std::string, std::string>> cameras_, players_; // id, name
  bool twoD_ = false;
};

// Applies one problem's fix as one undo step. note: what was done ("Lamp 02에 기본 머티리얼을 넣었습니다").
bool FixProblem(const Problem& p, CommandBus& bus, std::string* note = nullptr, std::string* error = nullptr);
// Every sure fix of the list as one undo step; one message per fix done (empty: nothing was sure).
std::vector<std::string> FixAllProblems(const std::vector<Problem>& problems, CommandBus& bus);

// "Foo.cs(12,5): error CS1002: ; expected [..]" lines of a dotnet build log (each error once).
std::vector<ScriptError> ParseDotnetErrors(const std::string& log);
// Luau compile of one script: "" when it compiles, else the message ("3: Expected 'end' ...").
std::string CompileLuaError(const std::string& source, int* line = nullptr);

// The editor's side: a pass starts when the scene or project changed (at most every `interval` seconds) and looks at
// `budget` objects a frame, so a big scene never loses a frame to it; Problems() is the last finished pass. lastMs: what
// one pass cost in all. Files are read again only when their hash changed, and only between passes.
class ProblemWatcher {
public:
  double interval = 0.25;
  size_t budget = 2000;
  // revision: the command bus's revision (anything that changes the scene). db / root may be null / empty.
  // Call every frame; true when a pass finished (Problems() changed).
  bool Update(const Scene& scene, uint64_t revision, const AssetDatabase* db, const std::string& root, double now);
  void Invalidate() { force_ = true; }
  bool Scanning() const { return scanning_; }
  const std::vector<Problem>& Problems() const { return problems_; }
  double lastMs = 0;
  int runs = 0;

private:
  std::vector<Problem> problems_;
  ProblemScan scan_;
  ProblemInputs inputs_;
  bool scanning_ = false;
  double stepMs_ = 0;
  uint64_t revision_ = UINT64_MAX;
  double last_ = -1e9, filesChecked_ = -1e9;
  bool force_ = true;
  std::set<std::string> names_;
  uint64_t namesKey_ = 0;
  struct Cached { uint64_t hash = 0; std::string text; std::vector<ScriptError> errors; std::vector<Problem> problems; };
  std::map<std::string, Cached> files_; // Assets-relative path -> what it had
  long long logTime_ = 0;
  std::vector<ScriptError> csErrors_;
};

} // namespace bdg

#pragma once
// Builds game C++ modules (4-6): <project>/Native/<Module>/*.cpp -> one DLL per module, compiled against the
// SDK headers only (Engine/include/bdg: bdg_module.h + game.h). Only the .cpp files that changed since their
// .obj (or whose module headers / SDK headers changed) are compiled again, then the DLL is linked.
//
// The compiler is MSVC found with vswhere (BDG_VCVARS = a vcvars64.bat to use instead). Its environment is
// captured once and cached in <cache>/msvc-env.txt, so a rebuild does not pay for vcvars again.
// BDG_CPP_LAUNCHER (for example "sccache") goes in front of each cl.exe call.
//
// NativeWatcher polls a project's Native/ folder, builds a module on a worker thread when one of its files
// changed (and then stayed the same for one poll), and swaps the new DLL into NativeModules on the game thread.
// A failed build leaves the last good module running and logs the compiler errors.
#include <chrono>
#include <functional>
#include <future>
#include <map>
#include <string>
#include <vector>

namespace bdg {
struct NativeBuildResult {
  bool ok = false;
  std::string dll;                 // the linked module (ok)
  std::string output;              // compiler + linker output
  std::vector<std::string> errors; // "file(line): error C2065: ..." lines (also fatal errors / link errors)
  int compiled = 0;                // .cpp files compiled this time (0 = everything was up to date)
  double ms = 0;
};

// The SDK include folder the modules build against: BDG_SDK/include, <exe>/sdk/include, else the source
// tree's Engine/include found above the executable. "" = none.
std::string NativeSdkInclude();
// MSVC's environment ("NAME=value" lines) for cl.exe and link.exe; false + *error when there is no MSVC.
bool NativeToolchain(const std::string& cacheDir, std::vector<std::string>& env, std::string* error);
// Compiler error lines of an output: the ones with an error code (error C2065, error D8003, error LNK1104).
std::vector<std::string> NativeErrorLines(const std::string& output);
// The source of a new module (the editor's "새 C++ 모듈", bdg sdk's example): rotates the object named "Cube".
std::string NativeModuleTemplate(const std::string& name);
// Creates <projectRoot>/Native/<name>/<name>.cpp (name, name2, ... when taken); returns its path or "".
std::string CreateNativeModule(const std::string& projectRoot, const std::string& name);
// Builds the module in moduleDir into outDir/<name>.dll (objects in outDir/obj/<name>).
NativeBuildResult BuildNativeModule(const std::string& moduleDir, const std::string& outDir, const std::string& sdkInclude,
                                    const std::vector<std::string>& env);

class NativeWatcher {
public:
  // Watches <projectRoot>/Native/*/ (each folder with a .cpp is one module named after the folder) and builds
  // into <projectRoot>/.cache/Native. Every module present is built (in the background) at once.
  void Open(const std::string& projectRoot);
  void Close(); // waits for a build that is running, unloads nothing (NativeModules keeps them)
  // Call each frame (it looks at the files twice a second): starts builds, finishes them, swaps modules in.
  // Returns true when a module was swapped in this call.
  bool Poll();
  bool Busy() const { return building_.valid(); }
  const std::string& Root() const { return root_; }
  std::function<void()> wake; // called from the build thread when a build finished (wakes an idle editor loop)

  struct Stats {
    int builds = 0, failures = 0, swaps = 0;
    double lastEditToRunMs = 0, lastBuildMs = 0, lastSwapMs = 0; // last swap: edit (file time) -> running
    std::vector<std::string> lastErrors;                          // of the last failed build
  };
  const Stats& GetStats() const { return stats_; }

private:
  struct Module {
    std::string dir;
    long long stamp = 0, pending = 0, built = -1; // newest file time (ticks)
    bool dirty = false; // its files changed (and then stayed the same for one scan)
  };
  // A build in the background; the first one also finds the SDK and MSVC (vcvars takes seconds: never on the main
  // thread).
  struct Job {
    NativeBuildResult build;
    bool lookedUp = false, toolchainOk = false; // lookedUp: this job found the toolchain (below)
    std::string sdk, error;
    std::vector<std::string> env;
  };
  void Scan();
  void Start(const std::string& name);
  void Finish();

  std::string root_, cache_, sdk_;
  std::vector<std::string> env_;
  bool toolchainTried_ = false, toolchainOk_ = false;
  std::map<std::string, Module> mods_;
  std::future<Job> building_;
  std::string buildingName_;
  long long buildingStamp_ = 0;
  std::chrono::steady_clock::time_point nextScan_{};
  Stats stats_;
};
} // namespace bdg

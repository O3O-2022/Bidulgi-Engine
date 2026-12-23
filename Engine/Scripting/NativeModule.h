#pragma once
// Game C++ modules (4-6 fast C++ iteration): DLLs built from <project>/Native/<Module>/ against the SDK headers
// (Engine/include/bdg/game.h) and swapped in while the editor runs.
//
// Load copies the DLL to a shadow file first (the build can overwrite the original while it is loaded), checks
// its exports and ABI, and hands it the state the running version saves. Only when the new one accepted that
// state is the old one unloaded: a build or a load that fails leaves the last good module running.
// Calls into a module are guarded: one that crashes is stopped (not called again) and reported.
#include <cstddef>
#include <string>
#include <vector>

namespace bdg {
class Scene;
class CommandBus;

class NativeModules {
public:
  static NativeModules& Instance();
  ~NativeModules();

  // The scene and bus that module requests (bdg::Find / Get / Set ...) go to; nullptr = requests fail.
  void Attach(Scene* scene, CommandBus* bus);
  // Loads module `name` from dll, or swaps it for the running one (its state carried over). false = the
  // running module (if any) is unchanged and *error says why.
  bool Load(const std::string& name, const std::string& dll, std::string* error = nullptr);
  // A built game (no watching, no reload): loads <dir>/<name>.dll for every name in <dir>/modules.txt (written
  // by `bdg build`), or every .dll in dir when there is no list. Each module that is missing or does not load
  // (another engine version, a damaged file) adds a sentence for players to *problems. Returns modules loaded.
  int LoadShipped(const std::string& dir, std::vector<std::string>* problems = nullptr);
  void Unload(const std::string& name);
  void UnloadAll();
  void Play(bool playing); // play mode started / stopped (modules loaded later during play are told too)
  void Update(double dt);  // every module, each play-mode frame

  bool Has(const std::string& name) const;
  bool Stopped(const std::string& name) const; // it crashed and is no longer called
  int Count() const { return (int)mods_.size(); }
  int Reloads() const { return reloads_; }        // swaps that carried state into a new build
  double LastSwapMs() const { return lastSwapMs_; } // save + load + unload of the last swap
  std::string shadowDir;                           // where the loaded copies go ("" = %TEMP%/bdg-native)

private:
  struct Mod {
    std::string name, shadow;
    void* lib = nullptr;
    void* fns[6] = {};
    bool stopped = false;
  };
  static bool Open(const std::string& name, const std::string& dll, const std::string& shadow, Mod& out, std::string* error);
  static void Close(Mod& m, bool callUnload);
  void Stop(Mod& m, const std::string& why);
  static const char* Request(void* ctx, const char* json);
  static void LogFrom(void* ctx, int level, const char* text);

  std::vector<Mod> mods_;
  Scene* scene_ = nullptr;
  CommandBus* bus_ = nullptr;
  std::string answer_;
  bool playing_ = false;
  int reloads_ = 0, copies_ = 0;
  double lastSwapMs_ = 0;
};
} // namespace bdg

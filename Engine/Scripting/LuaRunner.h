#pragma once
// Lua (Luau, MIT) scripts (queue 5-3). A LuaBehaviour component names a .lua / .luau asset; the script returns a
// Behaviour{} table with the same lifecycle names as C# (Awake, OnEnable, Start, Update(dt), FixedUpdate(dt),
// LateUpdate(dt), OnDisable, OnDestroy, OnCollisionEnter/Exit(info), OnTriggerEnter/Exit(info)):
//
//   local Coin = Behaviour {
//     spin = 90,                                  -- plain values are the instance's fields (copied per instance)
//     Update = function(self, dt) self.transform.rotation = self.transform.rotation + Vector3(0, self.spin * dt, 0) end,
//   }
//   return Coin
//
// Sandbox (built for the mod system, MOD-3, to reuse): the script sees Luau's safe libraries and the easy API
// (Game, Audio, Physics, Input, UI, Vector3 ... see LuaPrelude.cpp), nothing else: no io, os, debug, require, loadstring,
// getfenv / setfenv; the standard tables are read-only; each script runs in its own global table. Every call into a
// script has a time limit (callMs) and the whole state a memory limit (memoryBytes); going over stops that call with an
// error and the editor / game carries on. Errors reach the Console as "path:line: message" (once per distinct message).
// Hot reload: when the file changes the new code replaces the old on the next check; each instance keeps its fields
// (the instance table), new default fields are added, and OnReload(self) is called when the script has it.
#include "Core/Command.h"
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct lua_State;

namespace bdg {
class AssetDatabase;
const char* LuaPreludeSource();

class LuaRunner {
public:
  double callMs = 50;                      // time limit of one call into a script
  size_t memoryBytes = 64u * 1024 * 1024;  // limit of everything the scripts allocate
  double reloadCheckSeconds = 0.25;        // how often the files are looked at while playing
  // path -> file text (empty = not found). Default: the project's assets (by path or file name).
  std::function<std::string(const std::string& path)> load;
  // request ops (prefixes) a script may not use, e.g. {"save.", "net."} for a mod (MOD-3); the default allows the whole easy API
  std::vector<std::string> deniedOps;

  LuaRunner();
  ~LuaRunner();
  LuaRunner(const LuaRunner&) = delete;
  LuaRunner& operator=(const LuaRunner&) = delete;

  void Begin(Scene& scene, CommandBus& bus, const AssetDatabase* assets);
  void Frame(Scene& scene, CommandBus& bus, double dt); // Start (first frame), Update, hot reload check
  void FixedStep(Scene& scene, CommandBus& bus, double step);
  void LateFrame(Scene& scene, CommandBus& bus, double dt);
  void Gui(Scene& scene, CommandBus& bus); // GUI-5: OnGUI of every running script
  void SendEvent(Scene& scene, CommandBus& bus, const std::string& object, const std::string& method, const std::string& json);
  void End();
  bool Active() const { return active_; }
  size_t Instances() const { return insts_.size(); }
  int Reloads() const { return reloads_; }
  size_t MemoryUsed() const { return used_; } // bytes the scripts hold (the Profiler tab)
  int Errors() const { return errors_; } // errors reported so far (a repeated message counts once)
  int Waits();                           // 4-6b: coroutines waiting (wait / waitUntil / nextFrame / waitForEvent)
  int CancelWaits(const std::string& object); // ends that object's waits; how many
  // Looks at the scripts' files now (tests); returns how many were reloaded.
  int CheckReload();
  // A field of an instance as JSON text ("" = no such instance / field): tests and the editor's debug view.
  std::string Field(const std::string& object, const std::string& name);
  bool SetField(const std::string& object, const std::string& name, const std::string& json);
  // Every field of the object's instance as a JSON object (functions and the engine's own handles left out): the runtime state panel.
  std::string AllFields(const std::string& object);

  // Runs source text once in a fresh sandbox (tests, the console): the first returned value as text. false + error on
  // a compile / run error or when a limit stopped it.
  bool Run(const std::string& chunkName, const std::string& source, std::string* result, std::string* error);

private:
  struct Module {
    std::string path, text;
    int classRef = 0, threadRef = 0; // registry references: the table the script returned (0 = failed to load), its thread
    bool failed = false;
  };
  struct Inst {
    std::string object, path;
    int selfRef = 0;
    bool enabled = true, started = false, seen = false, created = false;
    std::vector<std::string> reported;
  };
  bool EnsureState();
  void CloseState();
  Module* LoadModule(const std::string& path, bool reload);
  bool Compile(const std::string& chunkName, const std::string& source, int* funcOnStack);
  bool Call(Inst* in, const char* what, int nargs, int nresults); // function and arguments are on the stack
  bool CallMethod(Inst& in, const char* method, const std::string& payloadJson, double dt, bool hasDt);
  void Sync(Scene& scene);
  void Report(Inst* in, const std::string& what, const std::string& msg);
  std::string ReadScript(const std::string& path);
  static int NativeReq(lua_State* L);
  static int NativeLogErr(lua_State* L);
  static int NativeGraphOp(lua_State* L);
  static int NativePrint(lua_State* L);
  static void Interrupt(lua_State* L, int gc);
  static void* Alloc(void* ud, void* ptr, size_t osize, size_t nsize);

  lua_State* L_ = nullptr;
  size_t used_ = 0;
  double deadline_ = 0;
  bool limited_ = false;
  std::map<std::string, Module> modules_;
  std::vector<Inst> insts_;
  Scene* scene_ = nullptr;
  CommandBus* bus_ = nullptr;
  const AssetDatabase* assets_ = nullptr;
  bool active_ = false, lastLoadOk_ = false;
  double time_ = 0, sinceCheck_ = 0;
  int reloads_ = 0, errors_ = 0;
  std::vector<std::string> reportedGlobal_;
};

} // namespace bdg

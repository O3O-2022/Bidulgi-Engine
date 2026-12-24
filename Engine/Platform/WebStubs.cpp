// Web build: the crash handling, freeze watchdog and guarded calls that are Windows-only (structured exceptions, dbghelp) reduced to what a
// browser tab can do. Same API as Core/Guard.h, Crash.h, FreezeWatchdog.h.
#include "Core/Guard.h"
#include "Core/Crash.h"
#include "Core/FreezeWatchdog.h"
#include "Scripting/NativeModule.h"
#include <atomic>
#include <exception>

namespace bdg {
namespace {
std::atomic<uint32_t> g_checks{0}, g_guards{0};
std::function<void(const std::string&, const std::string&)> g_onGuardFailure;
}

bool CheckFailed(const char* expr, const char* file, int line, const std::string& message) {
  ++g_checks;
  LogError("check failed: {} ({}:{}) {}", expr, file, line, message);
  return false;
}
uint32_t CheckFailureCount() { return g_checks; }

bool GuardedCall(const char* what, const std::function<void()>& fn, std::string* error) {
  try {
    fn();
    return true;
  } catch (const std::exception& e) {
    ++g_guards;
    if (error) *error = e.what();
    LogError("{}: {}", what, e.what());
    if (g_onGuardFailure) g_onGuardFailure(what, e.what());
  } catch (...) {
    ++g_guards;
    if (error) *error = "unknown exception";
    LogError("{}: unknown exception", what);
    if (g_onGuardFailure) g_onGuardFailure(what, "unknown exception");
  }
  return false;
}
uint32_t GuardFailureCount() { return g_guards; }
void SetGuardFailureHandler(std::function<void(const std::string&, const std::string&)> handler) { g_onGuardFailure = std::move(handler); }

void InstallCrashHandler(const std::string&) {}
std::string TakePendingCrash(const std::string&) { return {}; }
void CrashForTest() { std::terminate(); }

void StartFreezeWatchdog(double) {}
void StopFreezeWatchdog() {}
void FreezeBeat() {}
void FreezeWaiting(bool) {}
int FreezeReports() { return 0; }
std::string LastFreezeReport() { return {}; }
void FreezeSleepForTest(int) {}

// Native C++ modules are DLLs: not loadable in a browser (bdg build --platform web refuses a project that has them).
NativeModules& NativeModules::Instance() { static NativeModules m; return m; }
NativeModules::~NativeModules() = default;
void NativeModules::Attach(Scene*, CommandBus*) {}
bool NativeModules::Load(const std::string& name, const std::string&, std::string* error) {
  if (error) *error = "native C++ modules cannot run in a browser: " + name;
  return false;
}
int NativeModules::LoadShipped(const std::string&, std::vector<std::string>*) { return 0; }
void NativeModules::Unload(const std::string&) {}
void NativeModules::UnloadAll() {}
void NativeModules::Play(bool) {}
void NativeModules::Update(double) {}
bool NativeModules::Has(const std::string&) const { return false; }
bool NativeModules::Stopped(const std::string&) const { return false; }
}

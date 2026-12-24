#include "Core/FreezeWatchdog.h"
#include "Core/Log.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <format>
#include <mutex>
#include <thread>
#include <vector>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <dbghelp.h>

namespace bdg {
namespace {
std::atomic<long long> g_beat{0};
std::atomic<bool> g_waiting{false}, g_stop{false}, g_started{false};
std::atomic<int> g_reports{0};
std::mutex g_mutex;
std::string g_last;
std::thread g_thread;
HANDLE g_main = nullptr;
double g_limit = 5.0;

long long NowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

// The main thread's return addresses. Called with the thread suspended: nothing here allocates or takes a lock (a suspended
// thread may hold the heap's or the log's). Plain arrays and the unwinder in ntdll only.
int CaptureRaw(HANDLE thread, void** out, int max) {
  int n = 0;
#ifdef _M_X64
  __try {
    CONTEXT ctx;
    RtlCaptureContext(&ctx); // (only to size it; overwritten below)
    ctx.ContextFlags = CONTEXT_FULL;
    if (!GetThreadContext(thread, &ctx)) return 0;
    while (n < max && ctx.Rip) {
      out[n++] = (void*)ctx.Rip;
      DWORD64 base = 0;
      PRUNTIME_FUNCTION fn = RtlLookupFunctionEntry(ctx.Rip, &base, nullptr);
      if (!fn) { // a leaf: the return address is on top of the stack
        ctx.Rip = *(DWORD64*)ctx.Rsp;
        ctx.Rsp += 8;
      } else {
        void* handler = nullptr;
        DWORD64 frame = 0;
        RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, fn, &ctx, &handler, &frame, nullptr);
      }
    }
  } __except (EXCEPTION_EXECUTE_HANDLER) {
  }
#else
  (void)thread, (void)out, (void)max;
#endif
  return n;
}

std::string Describe(void* addr, bool symbols) {
  HMODULE module = nullptr;
  char moduleName[MAX_PATH] = "?";
  if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCSTR)addr, &module))
    GetModuleFileNameA(module, moduleName, MAX_PATH);
  const char* base = moduleName;
  for (const char* p = moduleName; *p; ++p)
    if (*p == '\\' || *p == '/') base = p + 1;
  const DWORD64 off = (DWORD64)((char*)addr - (char*)module);
  if (symbols) {
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256] = {};
    SYMBOL_INFO* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
    sym->SizeOfStruct = sizeof(SYMBOL_INFO);
    sym->MaxNameLen = 255;
    DWORD64 disp = 0;
    if (SymFromAddr(GetCurrentProcess(), (DWORD64)addr, &disp, sym)) {
      std::string s = std::format("{}!{}+0x{:X}", base, sym->Name, disp);
      IMAGEHLP_LINE64 line{};
      line.SizeOfStruct = sizeof(line);
      DWORD ld = 0;
      if (SymGetLineFromAddr64(GetCurrentProcess(), (DWORD64)addr, &ld, &line)) {
        const char* f = line.FileName;
        for (const char* p = line.FileName; *p; ++p)
          if (*p == '\\' || *p == '/') f = p + 1;
        s += std::format(" ({}:{})", f, line.LineNumber);
      }
      return s;
    }
  }
  return std::format("{}+0x{:X}", base, off);
}

void Run() {
  static bool symbolsOk = false;
  long long reportedAt = 0;
  bool inFreeze = false;
  while (!g_stop) {
    std::this_thread::sleep_for(std::chrono::milliseconds(500));
    const long long beat = g_beat.load();
    if (g_waiting.load() || beat == 0) { inFreeze = false; reportedAt = 0; continue; }
    const double idle = (double)(NowMs() - beat) / 1000.0;
    if (idle < g_limit) { inFreeze = false; reportedAt = 0; continue; }
    if (inFreeze && idle - (double)reportedAt < 15.0) continue; // reported: again after 15 s more
    inFreeze = true;
    reportedAt = (long long)idle;
    void* frames[48];
    int n = 0;
    if (SuspendThread(g_main) != (DWORD)-1) {
      n = CaptureRaw(g_main, frames, 48);
      ResumeThread(g_main);
    }
    if (!symbolsOk) { // (after the main thread runs again: dbghelp allocates)
      SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES | SYMOPT_FAIL_CRITICAL_ERRORS);
      symbolsOk = SymInitialize(GetCurrentProcess(), nullptr, TRUE) != FALSE;
    }
    std::string report;
    for (int i = 0; i < n; ++i) report += std::format("  #{} {}\n", i, Describe(frames[i], symbolsOk));
    if (n == 0) report = "  (the stack could not be read)\n";
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      g_last = report;
    }
    ++g_reports;
    LogWarn("freeze: the main loop has not advanced for {:.1f} s; the main thread is at:", idle);
    size_t at = 0;
    while (at < report.size()) {
      const size_t nl = report.find('\n', at);
      LogWarn("{}", report.substr(at, nl - at));
      if (nl == std::string::npos) break;
      at = nl + 1;
    }
  }
}
} // namespace

void StartFreezeWatchdog(double seconds) {
  if (g_started.exchange(true)) return;
  const char* off = std::getenv("BDG_NO_WATCHDOG");
  if ((off && *off && *off != '0') || IsDebuggerPresent()) return;
  g_limit = seconds;
  if (!DuplicateHandle(GetCurrentProcess(), GetCurrentThread(), GetCurrentProcess(), &g_main, THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, 0)) return;
  g_beat = NowMs();
  g_stop = false;
  g_thread = std::thread(Run);
}

void StopFreezeWatchdog() {
  g_stop = true;
  if (g_thread.joinable()) g_thread.join();
  if (g_main) CloseHandle(g_main);
  g_main = nullptr;
  g_started = false;
}

void FreezeBeat() { g_beat = NowMs(); }
void FreezeWaiting(bool on) {
  g_waiting = on;
  if (!on) g_beat = NowMs();
}
int FreezeReports() { return g_reports.load(); }
std::string LastFreezeReport() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_last;
}
void FreezeSleepForTest(int ms) { Sleep((DWORD)ms); }

} // namespace bdg

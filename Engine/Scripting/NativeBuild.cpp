#include "Scripting/NativeBuild.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Scripting/NativeModule.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <regex>
#include <sstream>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace bdg {
namespace fs = std::filesystem;
namespace {
using Clock = std::chrono::steady_clock;

long long Stamp(const fs::path& p) {
  std::error_code ec;
  const auto t = fs::last_write_time(p, ec);
  return ec ? 0 : (long long)t.time_since_epoch().count();
}
bool IsSource(const fs::path& p) {
  const auto e = p.extension();
  return e == ".cpp" || e == ".h" || e == ".hpp" || e == ".inl";
}

#ifdef _WIN32
std::wstring W(const std::string& s) { return PathU8(s).wstring(); }
std::string FromWide(const wchar_t* w, int n) {
  const int len = WideCharToMultiByte(CP_UTF8, 0, w, n, nullptr, 0, nullptr, nullptr);
  std::string o((size_t)std::max(0, len), '\0');
  if (len > 0) WideCharToMultiByte(CP_UTF8, 0, w, n, o.data(), len, nullptr, nullptr);
  return o;
}
// cl.exe / link.exe print in the system locale's ANSI code page (949 on Korean Windows). Not CP_ACP: the editor's
// manifest makes that UTF-8 for this process. Output that already is UTF-8 (the system-wide UTF-8 option) stays.
std::string FromAnsi(const std::string& s) {
  if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0) > 0 || s.empty()) return s;
  UINT cp = CP_ACP;
  wchar_t acp[8] = {};
  if (GetLocaleInfoEx(LOCALE_NAME_SYSTEM_DEFAULT, LOCALE_IDEFAULTANSICODEPAGE, acp, 8) > 0) cp = (UINT)std::wcstoul(acp, nullptr, 10);
  const int n = MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)std::max(0, n), L'\0');
  if (n > 0) MultiByteToWideChar(cp, 0, s.data(), (int)s.size(), w.data(), n);
  return FromWide(w.data(), (int)w.size());
}
// Runs a command line (env: "NAME=value" lines, empty = this process's) and returns its exit code and output.
int Run(const std::wstring& exe, std::wstring cmd, const std::vector<std::string>& env, const std::string& cwd, std::string& out) {
  std::wstring block;
  for (const std::string& e : env) block += W(e) + L'\0';
  block += L'\0';
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE rd = nullptr, wr = nullptr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = nullptr;
  si.hStdOutput = wr;
  si.hStdError = wr;
  PROCESS_INFORMATION pi{};
  const std::wstring dir = cwd.empty() ? std::wstring() : W(cwd);
  const BOOL ok = CreateProcessW(exe.empty() ? nullptr : exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT,
                                 env.empty() ? nullptr : block.data(), dir.empty() ? nullptr : dir.c_str(), &si, &pi);
  CloseHandle(wr);
  if (!ok) {
    CloseHandle(rd);
    return -1;
  }
  char buf[8192];
  DWORD got = 0;
  while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got > 0) out.append(buf, got);
  CloseHandle(rd);
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return (int)code;
}
std::wstring Q(const std::wstring& s) { // a quoted argument; a trailing backslash is doubled so it does not escape the quote
  return L"\"" + s + (!s.empty() && s.back() == L'\\' ? L"\\" : L"") + L"\"";
}
std::string EnvValue(const std::vector<std::string>& env, const char* name) {
  const size_t n = std::strlen(name);
  for (const std::string& e : env)
    if (e.size() > n && e[n] == '=' && _strnicmp(e.c_str(), name, n) == 0) return e.substr(n + 1);
  return {};
}
// A tool on the toolchain's PATH (cl.exe, link.exe).
std::wstring FindTool(const std::vector<std::string>& env, const char* exe) {
  std::stringstream path(EnvValue(env, "PATH"));
  std::string dir;
  std::error_code ec;
  while (std::getline(path, dir, ';'))
    if (!dir.empty() && fs::exists(PathU8(dir) / exe, ec)) return (PathU8(dir) / exe).wstring();
  return {};
}
#endif

std::string Env(const char* name) {
  const char* v = std::getenv(name);
  return v ? v : "";
}
} // namespace

std::string NativeSdkInclude() {
  std::error_code ec;
  if (const std::string sdk = Env("BDG_SDK"); !sdk.empty()) return PathToU8(PathU8(sdk) / "include");
#ifdef _WIN32
  wchar_t buf[MAX_PATH * 4];
  const DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)std::size(buf));
  const fs::path exeDir = n > 0 && n < std::size(buf) ? fs::path(std::wstring(buf, n)).parent_path() : fs::current_path();
#else
  const fs::path exeDir = fs::current_path();
#endif
  if (fs::exists(exeDir / "sdk" / "include" / "bdg" / "game.h", ec)) return PathToU8(exeDir / "sdk" / "include");
  for (fs::path p = exeDir; !p.empty(); p = p.parent_path()) { // developers: the source tree
    if (fs::exists(p / "Engine" / "include" / "bdg" / "game.h", ec)) return PathToU8(p / "Engine" / "include");
    if (p == p.parent_path()) break;
  }
  return {};
}

bool NativeToolchain(const std::string& cacheDir, std::vector<std::string>& env, std::string* error) {
#ifdef _WIN32
  auto fail = [&](std::string why) {
    if (error) *error = std::move(why);
    return false;
  };
  std::string vcvars = Env("BDG_VCVARS");
  if (vcvars.empty()) {
    std::wstring vswhere;
    if (const char* pf = std::getenv("ProgramFiles(x86)")) vswhere = (PathU8(pf) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe").wstring();
    std::error_code ec;
    if (vswhere.empty() || !fs::exists(vswhere, ec)) return fail("Visual Studio (C++) is not installed: vswhere.exe was not found");
    std::string out;
    Run(vswhere, Q(vswhere) + L" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath", {}, "", out);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    if (out.empty()) return fail("Visual Studio has no C++ tools (install the \"Desktop development with C++\" workload)");
    vcvars = PathToU8(PathU8(FromAnsi(out)) / "VC" / "Auxiliary" / "Build" / "vcvars64.bat");
  }
  const fs::path cache = PathU8(cacheDir) / "msvc-env.txt";
  env.clear();
  { // cached: the first line names the vcvars it came from
    std::ifstream f(cache, std::ios::binary);
    std::string line;
    if (f && std::getline(f, line) && line == "vcvars=" + vcvars)
      while (std::getline(f, line))
        if (!line.empty()) env.push_back(line);
    if (!FindTool(env, "cl.exe").empty()) return true;
    env.clear();
  }
  std::error_code ec;
  if (!fs::exists(PathU8(vcvars), ec)) return fail(std::format("{} does not exist", vcvars));
  wchar_t comspec[MAX_PATH];
  if (!GetEnvironmentVariableW(L"ComSpec", comspec, MAX_PATH)) wcscpy_s(comspec, L"C:\\Windows\\System32\\cmd.exe");
  std::string out; // /u: "set" prints UTF-16
  if (Run(comspec, Q(comspec) + L" /d /u /s /c \"" + Q(W(vcvars)) + L" >nul 2>&1 && set\"", {}, "", out) != 0) return fail(std::format("{} failed", vcvars));
  const std::string text = FromWide(reinterpret_cast<const wchar_t*>(out.data()), (int)(out.size() / 2));
  std::stringstream lines(text);
  std::string line;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line.find('=') != std::string::npos && line[0] != '=') env.push_back(line);
  }
  if (FindTool(env, "cl.exe").empty()) return fail(std::format("{} did not put cl.exe on PATH", vcvars));
  fs::create_directories(PathU8(cacheDir), ec);
  std::ofstream f(cache, std::ios::binary);
  f << "vcvars=" << vcvars << "\n";
  for (const std::string& e : env) f << e << "\n";
  return true;
#else
  (void)cacheDir;
  (void)env;
  if (error) *error = "C++ modules are Windows-only for now";
  return false;
#endif
}

std::vector<std::string> NativeErrorLines(const std::string& output) {
  std::vector<std::string> out;
  std::stringstream s(output);
  std::string line;
  while (std::getline(s, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    static const std::regex code(R"(\berror (C|D|LNK)\d{4})"); // the code is English in every compiler language
    if (std::regex_search(line, code)) out.push_back(line);
  }
  return out;
}

NativeBuildResult BuildNativeModule(const std::string& moduleDir, const std::string& outDir, const std::string& sdkInclude,
                                    const std::vector<std::string>& env) {
  NativeBuildResult r;
  const auto t0 = Clock::now();
  auto done = [&](bool ok) {
    r.ok = ok;
    r.errors = NativeErrorLines(r.output);
    r.ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    return r;
  };
#ifdef _WIN32
  const fs::path dir = PathU8(moduleDir);
  const std::string name = PathToU8(dir.filename());
  const fs::path out = PathU8(outDir), obj = out / "obj" / dir.filename();
  std::error_code ec;
  fs::create_directories(obj, ec);
  const std::wstring cl = FindTool(env, "cl.exe"), link = FindTool(env, "link.exe");
  if (cl.empty() || link.empty()) {
    r.output = "error: cl.exe / link.exe not found (no MSVC toolchain)";
    return done(false);
  }
  long long newestHeader = 0;
  std::vector<fs::path> sources;
  for (const auto& f : fs::recursive_directory_iterator(dir, ec)) {
    if (!f.is_regular_file(ec)) continue;
    if (f.path().extension() == ".cpp") sources.push_back(f.path());
    else if (IsSource(f.path())) newestHeader = std::max(newestHeader, Stamp(f.path()));
  }
  for (const auto& f : fs::directory_iterator(PathU8(sdkInclude) / "bdg", ec)) newestHeader = std::max(newestHeader, Stamp(f.path()));
  if (sources.empty()) {
    r.output = std::format("error: {} has no .cpp file", moduleDir);
    return done(false);
  }
  std::sort(sources.begin(), sources.end());
  std::vector<fs::path> stale, objs;
  for (const fs::path& s : sources) {
    // one object per source; a sub-folder's file gets its path in the name (a/b.cpp -> a_b.obj)
    std::wstring rel = fs::relative(s, dir, ec).replace_extension(".obj").wstring();
    std::replace(rel.begin(), rel.end(), L'\\', L'_');
    std::replace(rel.begin(), rel.end(), L'/', L'_');
    const fs::path o = obj / rel;
    objs.push_back(o);
    const long long ot = Stamp(o);
    if (!ot || ot < Stamp(s) || ot < newestHeader) stale.push_back(s);
  }
  const std::wstring flags = L" /nologo /c /std:c++20 /EHsc /O2 /MD /W4 /permissive- /utf-8 /DNDEBUG /I" + Q(PathU8(sdkInclude).wstring()) +
                             L" /I" + Q(dir.wstring());
  const std::string launcher = Env("BDG_CPP_LAUNCHER");
  int code = 0;
  if (launcher.empty() && !stale.empty()) { // one cl.exe for all of them (/MP compiles in parallel)
    std::wstring cmd = Q(cl) + flags + L" /MP /Fo" + Q(obj.wstring() + L"\\");
    for (const fs::path& s : stale) cmd += L" " + Q(s.wstring());
    std::string o;
    code = Run(cl, cmd, env, moduleDir, o);
    r.output += FromAnsi(o);
  } else {
    for (size_t i = 0; i < stale.size() && code == 0; ++i) {
      const size_t k = (size_t)(std::find(sources.begin(), sources.end(), stale[i]) - sources.begin());
      const std::wstring cmd = Q(W(launcher)) + L" " + Q(cl) + flags + L" /Fo" + Q(objs[k].wstring()) + L" " + Q(stale[i].wstring());
      std::string o;
      code = Run(L"", cmd, env, moduleDir, o);
      r.output += FromAnsi(o);
    }
  }
  r.compiled = (int)stale.size();
  if (code != 0) {
    for (const fs::path& s : stale) { // a failed object must not look up to date next time
      const size_t k = (size_t)(std::find(sources.begin(), sources.end(), s) - sources.begin());
      fs::remove(objs[k], ec);
    }
    return done(false);
  }
  const fs::path dll = out / (name + ".dll");
  std::wstring cmd = Q(link) + L" /nologo /DLL /INCREMENTAL:NO /OUT:" + Q(dll.wstring()) + L" /IMPLIB:" + Q((obj / (name + ".lib")).wstring());
  for (const fs::path& o : objs) cmd += L" " + Q(o.wstring());
  std::string o;
  code = Run(link, cmd, env, moduleDir, o);
  r.output += FromAnsi(o);
  if (code != 0) return done(false);
  r.dll = PathToU8(dll);
  return done(true);
#else
  (void)moduleDir;
  (void)outDir;
  (void)sdkInclude;
  (void)env;
  r.output = "error: C++ modules are Windows-only for now";
  return done(false);
#endif
}

std::string NativeModuleTemplate(const std::string& name) {
  return std::format(R"(// A game C++ module (Docs/features/native-modules.md). Save this file while the editor runs: it is built
// (only this module, never the engine) and swapped in; State is kept across the swap.
#include <bdg/game.h>

struct {0}State {{
  float angle = 0; // plain data only: it is carried into the next build
}};

struct {0} : bdg::Module<{0}State> {{
  void OnPlay() override {{ state = {{}}; }}
  void Update(double dt) override {{
    state.angle += float(90 * dt);
    const std::string cube = bdg::Find("Cube");
    if (!cube.empty()) bdg::Set(cube, "Transform.rotation.y", state.angle);
  }}
}};

BDG_MODULE({0})
)",
                     name);
}

std::string CreateNativeModule(const std::string& projectRoot, const std::string& name) {
  const fs::path native = PathU8(projectRoot) / "Native";
  std::string n = name;
  std::error_code ec;
  for (int i = 2; fs::exists(native / PathU8(n), ec); ++i) n = std::format("{}{}", name, i);
  const fs::path dir = native / PathU8(n);
  fs::create_directories(dir, ec);
  std::ofstream f(dir / PathU8(n + ".cpp"), std::ios::binary);
  f << NativeModuleTemplate(n);
  return f ? PathToU8(dir / PathU8(n + ".cpp")) : std::string();
}

// ---- NativeWatcher ----------------------------------------------------------------------------------------

void NativeWatcher::Open(const std::string& projectRoot) {
  Close();
  root_ = projectRoot;
  cache_ = PathToU8(PathU8(projectRoot) / ".cache" / "Native");
  mods_.clear();
  toolchainTried_ = toolchainOk_ = false;
  nextScan_ = {};
}

void NativeWatcher::Close() {
  if (building_.valid()) building_.wait();
  building_ = {};
  root_.clear();
}

void NativeWatcher::Scan() {
  const fs::path native = PathU8(root_) / "Native";
  std::error_code ec;
  if (!fs::is_directory(native, ec)) return;
  for (const auto& d : fs::directory_iterator(native, ec)) {
    if (!d.is_directory(ec)) continue;
    long long newest = 0;
    bool hasCpp = false;
    for (const auto& f : fs::recursive_directory_iterator(d.path(), ec))
      if (f.is_regular_file(ec) && IsSource(f.path())) {
        newest = std::max(newest, Stamp(f.path()));
        hasCpp = hasCpp || f.path().extension() == ".cpp";
      }
    if (!hasCpp) continue;
    Module& m = mods_[PathToU8(d.path().filename())];
    m.dir = PathToU8(d.path());
    if (newest == m.stamp) continue;
    if (newest != m.pending) { m.pending = newest; continue; } // still being written: look again next time
    m.stamp = newest;
    m.dirty = true;
  }
}

void NativeWatcher::Start(const std::string& name) {
  Module& m = mods_[name];
  m.dirty = false;
  buildingName_ = name;
  buildingStamp_ = m.stamp;
  LogInfo("C++ 모듈 {} 빌드 중…", name);
  const bool lookUp = !toolchainTried_;
  toolchainTried_ = true;
  building_ = std::async(std::launch::async, [dir = m.dir, out = cache_, sdk = sdk_, env = env_, wake = wake, lookUp] {
    Job j;
    j.sdk = sdk;
    j.env = env;
    if (lookUp) { // the first build: the SDK headers and MSVC's environment (cached in .cache/Native after the first time)
      j.lookedUp = true;
      j.sdk = NativeSdkInclude();
      j.toolchainOk = !j.sdk.empty() && NativeToolchain(out, j.env, &j.error);
    }
    if (!lookUp || j.toolchainOk) j.build = BuildNativeModule(dir, out, j.sdk, j.env);
    if (wake) wake();
    return j;
  });
}

void NativeWatcher::Finish() {
  Job j = building_.get();
  building_ = {};
  if (j.lookedUp) {
    sdk_ = std::move(j.sdk);
    env_ = std::move(j.env);
    toolchainOk_ = j.toolchainOk;
    if (sdk_.empty()) LogError("C++ 모듈: SDK 헤더(bdg/game.h)를 찾지 못했습니다 (BDG_SDK로 SDK 폴더를 지정하세요)");
    else if (!toolchainOk_) LogError("C++ 모듈을 빌드할 수 없습니다: {}", j.error);
    if (!toolchainOk_) { // nothing can be built: no module waits for it
      for (auto& [name, m] : mods_) m.dirty = false;
      return;
    }
  }
  NativeBuildResult& r = j.build;
  ++stats_.builds;
  stats_.lastBuildMs = r.ms;
  Module& m = mods_[buildingName_];
  const bool first = m.built < 0; // the first build since the project opened: nothing was edited "just now"
  m.built = buildingStamp_;
  if (!r.ok) {
    ++stats_.failures;
    stats_.lastErrors = r.errors.empty() ? std::vector<std::string>{r.output.substr(0, 300)} : r.errors;
    std::string prefix = PathToU8(PathU8(root_).make_preferred()) + "\\"; // "C:\...\MyGame\Native\a.cpp(3)" -> "Native\a.cpp(3)"
    for (std::string& line : stats_.lastErrors)
      if (line.size() > prefix.size() && std::equal(prefix.begin(), prefix.end(), line.begin(), [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); }))
        line.erase(0, prefix.size());
    const bool running = NativeModules::Instance().Has(buildingName_);
    LogError("C++ 모듈 {} 빌드 실패 (오류 {}개){}", buildingName_, stats_.lastErrors.size(),
             running ? ": 마지막으로 성공한 버전이 계속 실행됩니다" : "");
    for (size_t i = 0; i < stats_.lastErrors.size() && i < 12; ++i) LogError("  {}", stats_.lastErrors[i]);
    return;
  }
  std::string err;
  if (!NativeModules::Instance().Load(buildingName_, r.dll, &err)) {
    ++stats_.failures;
    stats_.lastErrors = {err};
    LogError("C++ 모듈 {} 로드 실패: {} (이전 버전이 계속 실행됩니다)", buildingName_, err);
    return;
  }
  ++stats_.swaps;
  stats_.lastSwapMs = NativeModules::Instance().LastSwapMs();
  if (first) {
    LogInfo("C++ 모듈 {} 로드됨 (빌드 {:.2f}초, 파일 {}개 컴파일)", buildingName_, r.ms / 1000.0, r.compiled);
    return;
  }
  // edit -> running: from the newest source file's time to now
  const auto edited = std::chrono::clock_cast<std::chrono::system_clock>(fs::file_time_type(fs::file_time_type::duration(buildingStamp_)));
  stats_.lastEditToRunMs = std::chrono::duration<double, std::milli>(std::chrono::system_clock::now() - edited).count();
  LogInfo("C++ 모듈 {} 실행 중: 수정→실행 {:.2f}초 (빌드 {:.2f}초, 파일 {}개 컴파일, 교체 {:.1f}ms)", buildingName_, stats_.lastEditToRunMs / 1000.0,
          r.ms / 1000.0, r.compiled, stats_.lastSwapMs);
}

bool NativeWatcher::Poll() {
  if (root_.empty()) return false;
  bool swapped = false;
  if (building_.valid() && building_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
    const int before = stats_.swaps;
    Finish();
    swapped = stats_.swaps != before;
  }
  const auto now = Clock::now();
  if (now < nextScan_) return swapped;
  nextScan_ = now + std::chrono::milliseconds(200);
  Scan();
  if (building_.valid()) return swapped;
  for (auto& [name, m] : mods_) {
    if (!m.dirty || m.stamp == m.built) continue;
    if (toolchainTried_ && !toolchainOk_) { // the lookup failed (it runs with the first build, in the background)
      m.dirty = false;
      continue;
    }
    Start(name);
    break;
  }
  return swapped;
}
} // namespace bdg

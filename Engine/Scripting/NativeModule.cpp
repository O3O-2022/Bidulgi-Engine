#include "Scripting/NativeModule.h"
#include "Core/Guard.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Scripting/ScriptApi.h"
#include "bdg/bdg_module.h"
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <format>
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
enum Fn { kFnAbi, kFnLoad, kFnPlay, kFnUpdate, kFnSave, kFnUnload }; // index into Mod::fns
const char* const kNames[] = {"bdg_module_abi", "bdg_module_load", "bdg_module_play", "bdg_module_update", "bdg_module_save", "bdg_module_unload"};
bdg_host g_host{BDG_MODULE_ABI, nullptr, nullptr, nullptr};

#ifdef _WIN32
void* OpenLib(const std::string& path) { return LoadLibraryW(PathU8(path).wstring().c_str()); }
void* Sym(void* lib, const char* name) { return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(lib), name)); }
void CloseLib(void* lib) { FreeLibrary(static_cast<HMODULE>(lib)); }
std::string LastOsError() { return std::format("Windows error {}", GetLastError()); }
#else
void* OpenLib(const std::string&) { return nullptr; }
void* Sym(void*, const char*) { return nullptr; }
void CloseLib(void*) {}
std::string LastOsError() { return "C++ modules are Windows-only for now"; }
#endif
template <class F> F As(void* p) { return reinterpret_cast<F>(p); }
} // namespace

NativeModules& NativeModules::Instance() {
  static NativeModules m;
  return m;
}

NativeModules::~NativeModules() { UnloadAll(); }

void NativeModules::Attach(Scene* scene, CommandBus* bus) {
  scene_ = scene;
  bus_ = bus;
}

const char* NativeModules::Request(void* ctx, const char* json) {
  NativeModules& self = *static_cast<NativeModules*>(ctx);
  if (!self.scene_ || !self.bus_) self.answer_ = R"({"ok":false,"error":"no scene is attached to C++ modules"})";
  else self.answer_ = HandleScriptRequest(*self.scene_, *self.bus_, json ? json : "");
  return self.answer_.c_str();
}

void NativeModules::LogFrom(void*, int level, const char* text) {
  const std::string t = text ? text : "";
  if (level >= 2) LogError("C++: {}", t);
  else if (level == 1) LogWarn("C++: {}", t);
  else LogInfo("C++: {}", t);
}

int NativeModules::LoadShipped(const std::string& dir, std::vector<std::string>* problems) {
  std::error_code ec;
  const fs::path d = PathU8(dir);
  std::vector<std::string> names;
  if (FILE* f = _wfopen((d / "modules.txt").c_str(), L"rb")) {
    char line[512];
    while (std::fgets(line, sizeof line, f)) {
      std::string n = line;
      while (!n.empty() && (n.back() == '\n' || n.back() == '\r' || n.back() == ' ')) n.pop_back();
      if (!n.empty() && n[0] != '#') names.push_back(n);
    }
    std::fclose(f);
  } else {
    for (const auto& e : fs::directory_iterator(d, ec))
      if (e.path().extension() == ".dll") names.push_back(PathToU8(e.path().stem()));
  }
  int loaded = 0;
  for (const std::string& n : names) {
    const fs::path dll = d / PathU8(n + ".dll");
    std::string why;
    if (!fs::exists(dll, ec)) why = std::format("C++ 모듈 {}이(가) 없습니다 (Native/{}.dll). 게임 폴더를 통째로 다시 받으세요", n, n);
    else if (!Load(n, PathToU8(dll), &why))
      why = std::format("C++ 모듈 {}을(를) 불러올 수 없습니다: {}. 이 엔진 버전으로 게임을 다시 빌드하세요", n, why);
    else {
      ++loaded;
      LogInfo("C++ 모듈 {} 로드됨", n);
      continue;
    }
    LogError("{}", why);
    if (problems) problems->push_back(why);
  }
  return loaded;
}

bool NativeModules::Open(const std::string& name, const std::string& dll, const std::string& shadow, Mod& out, std::string* error) {
  auto fail = [&](std::string why) {
    if (error) *error = std::move(why);
    if (out.lib) CloseLib(out.lib);
    out.lib = nullptr;
    std::error_code ec;
    fs::remove(PathU8(shadow), ec);
    return false;
  };
  std::error_code ec;
  fs::create_directories(PathU8(shadow).parent_path(), ec);
  if (!fs::copy_file(PathU8(dll), PathU8(shadow), fs::copy_options::overwrite_existing, ec))
    return fail(std::format("cannot copy {} ({})", dll, ec.message()));
  out.name = name;
  out.shadow = shadow;
  out.lib = OpenLib(shadow);
  if (!out.lib) return fail(std::format("cannot load {} ({})", dll, LastOsError()));
  for (int i = 0; i < 6; ++i) {
    out.fns[i] = Sym(out.lib, kNames[i]);
    if (!out.fns[i]) return fail(std::format("{} has no {} (write BDG_MODULE(YourClass) once)", dll, kNames[i]));
  }
  const int abi = As<bdg_module_abi_fn>(out.fns[kFnAbi])();
  if (abi != BDG_MODULE_ABI) return fail(std::format("{} was built for module ABI {}, the engine has {} (rebuild it)", dll, abi, BDG_MODULE_ABI));
  return true;
}

void NativeModules::Close(Mod& m, bool callUnload) {
  if (!m.lib) return;
  if (callUnload && !m.stopped) GuardedCall("C++ module unload", [&] { As<bdg_module_unload_fn>(m.fns[kFnUnload])(); });
  CloseLib(m.lib);
  m.lib = nullptr;
  std::error_code ec;
  fs::remove(PathU8(m.shadow), ec);
}

void NativeModules::Stop(Mod& m, const std::string& why) {
  m.stopped = true;
  LogError("C++ 모듈 {}이(가) 멈췄습니다: {}. 고쳐서 저장하면 다시 빌드해 로드합니다", m.name, why);
}

bool NativeModules::Load(const std::string& name, const std::string& dll, std::string* error) {
  const auto t0 = std::chrono::steady_clock::now();
  g_host.ctx = this;
  g_host.request = &NativeModules::Request;
  g_host.log = &NativeModules::LogFrom;
  const fs::path dir = shadowDir.empty() ? fs::temp_directory_path() / "bdg-native" : PathU8(shadowDir);
#ifdef _WIN32
  const unsigned long pid = GetCurrentProcessId();
#else
  const unsigned long pid = 0;
#endif
  const std::string shadow = PathToU8(dir / std::format("{}-{}-{}.dll", name, pid, ++copies_));
  Mod next;
  if (!Open(name, dll, shadow, next, error)) return false;

  Mod* old = nullptr;
  for (Mod& m : mods_)
    if (m.name == name) old = &m;
  std::string state; // the running version's state (bdg_module_save)
  if (old && !old->stopped) {
    std::string why;
    const bool ok = GuardedCall("C++ module save", [&] {
      auto save = As<bdg_module_save_fn>(old->fns[kFnSave]);
      state.resize(save(nullptr, 0));
      if (!state.empty()) state.resize(save(state.data(), state.size()));
    }, &why);
    if (!ok) state.clear(); // the new build starts fresh; the old one is replaced anyway
  }
  int accepted = 0;
  std::string why;
  const bool loaded = GuardedCall("C++ module load", [&] {
    accepted = As<bdg_module_load_fn>(next.fns[kFnLoad])(&g_host, state.empty() ? nullptr : state.data(), state.size());
  }, &why);
  if (!loaded || !accepted) {
    Close(next, false);
    if (error) *error = loaded ? std::format("{} refused to load", dll) : std::format("{} crashed while loading: {}", dll, why);
    return false;
  }
  if (old) {
    Close(*old, true);
    *old = next;
    ++reloads_;
  } else mods_.push_back(next);
  if (playing_ && state.empty()) // a first load (or one after a crash) during play: it starts playing now
    GuardedCall("C++ module play", [&] { As<bdg_module_play_fn>(next.fns[kFnPlay])(1); });
  lastSwapMs_ = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return true;
}

void NativeModules::Unload(const std::string& name) {
  for (size_t i = 0; i < mods_.size(); ++i)
    if (mods_[i].name == name) {
      Close(mods_[i], true);
      mods_.erase(mods_.begin() + (long long)i);
      return;
    }
}

void NativeModules::UnloadAll() {
  for (Mod& m : mods_) Close(m, true);
  mods_.clear();
}

void NativeModules::Play(bool playing) {
  if (playing == playing_) return;
  playing_ = playing;
  for (Mod& m : mods_) {
    if (m.stopped) continue;
    std::string why;
    if (!GuardedCall("C++ module play", [&] { As<bdg_module_play_fn>(m.fns[kFnPlay])(playing ? 1 : 0); }, &why)) Stop(m, why);
  }
}

void NativeModules::Update(double dt) {
  for (Mod& m : mods_) {
    if (m.stopped) continue;
    std::string why;
    if (!GuardedCall("C++ module update", [&] { As<bdg_module_update_fn>(m.fns[kFnUpdate])(dt); }, &why)) Stop(m, why);
  }
}

bool NativeModules::Has(const std::string& name) const {
  for (const Mod& m : mods_)
    if (m.name == name) return true;
  return false;
}

bool NativeModules::Stopped(const std::string& name) const {
  for (const Mod& m : mods_)
    if (m.name == name) return m.stopped;
  return false;
}
} // namespace bdg

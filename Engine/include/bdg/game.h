// Bidulgi Engine game module API: the thin C++ header a game C++ module includes (4-6 fast C++ iteration).
//
// Only this header and bdg/bdg_module.h: no engine headers and no engine library, so a module builds in about a
// second and the editor swaps it in while the game runs (Docs/features/native-modules.md).
//
//   #include <bdg/game.h>
//   struct SpinnerState { float angle = 0; };             // kept across reloads (plain data, no pointers)
//   struct Spinner : bdg::Module<SpinnerState> {
//     void OnPlay() override { state = {}; }
//     void Update(double dt) override {
//       state.angle += float(90 * dt);
//       bdg::Set(bdg::Find("Cube"), "Transform.rotation.y", state.angle);
//     }
//   };
//   BDG_MODULE(Spinner)
#pragma once
#include "bdg/bdg_module.h"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <type_traits>

namespace bdg {
namespace detail {
inline const bdg_host*& Host() {
  static const bdg_host* host = nullptr;
  return host;
}
inline std::string& Error() {
  static std::string error;
  return error;
}
inline std::string Quote(std::string_view s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\', o += c;
    else if ((unsigned char)c < 0x20) {
      char u[8];
      std::snprintf(u, sizeof(u), "\\u%04x", (unsigned)(unsigned char)c);
      o += u;
    } else o += c;
  }
  return o + "\"";
}
inline std::string Unquote(std::string_view v) { // a JSON string value (simple escapes only)
  if (v.size() < 2 || v.front() != '"') return std::string(v);
  std::string o;
  for (size_t i = 1; i + 1 < v.size(); ++i) {
    if (v[i] == '\\' && i + 2 < v.size()) {
      const char n = v[++i];
      o += n == 'n' ? '\n' : n == 't' ? '\t' : n;
    } else o += v[i];
  }
  return o;
}
} // namespace detail

// A raw JSON request to the engine (the same API as C# and Lua); returns {"ok":...,"value":...}.
inline std::string Request(const std::string& json) {
  const bdg_host* h = detail::Host();
  if (!h) return R"({"ok":false,"error":"the module is not loaded"})";
  const char* a = h->request(h->ctx, json.c_str());
  return a ? a : "";
}
// The value of an answer, or "" with LastError() set when it failed.
inline std::string Answer(const std::string& answer) {
  if (answer.rfind(R"({"ok":true,"value":)", 0) == 0 && answer.size() > 20 && answer.back() == '}') {
    detail::Error().clear();
    return answer.substr(19, answer.size() - 20);
  }
  const size_t e = answer.find(R"("error":)");
  detail::Error() = e == std::string::npos ? answer : detail::Unquote(std::string_view(answer).substr(e + 8, answer.size() - e - 9));
  return "";
}
inline const std::string& LastError() { return detail::Error(); }

inline void Log(std::string_view text, int level = 0) {
  if (const bdg_host* h = detail::Host()) h->log(h->ctx, level, std::string(text).c_str());
}
inline void Warn(std::string_view text) { Log(text, 1); }
inline void Error(std::string_view text) { Log(text, 2); }

// The id of an object found by id or name ("" when there is none).
inline std::string Find(std::string_view nameOrId) {
  const std::string v = Answer(Request(R"({"op":"find","name":)" + detail::Quote(nameOrId) + "}"));
  return v.empty() || v == "null" ? std::string() : detail::Unquote(v);
}
// A property as JSON text ("Transform.position.x" -> "1.5"); "" when it failed (LastError()).
inline std::string Get(std::string_view id, std::string_view path) {
  return Answer(Request(R"({"op":"get","target":)" + detail::Quote(id) + R"(,"path":)" + detail::Quote(path) + "}"));
}
inline double GetNumber(std::string_view id, std::string_view path, double fallback = 0) {
  const std::string v = Get(id, path);
  return v.empty() ? fallback : std::strtod(v.c_str(), nullptr);
}
// Sets a property from JSON text (an undoable command, like the Inspector).
inline bool SetJson(std::string_view id, std::string_view path, std::string_view json) {
  const std::string a = Request(R"({"op":"set","target":)" + detail::Quote(id) + R"(,"path":)" + detail::Quote(path) +
                                R"(,"value":)" + std::string(json) + "}");
  Answer(a);
  return a.rfind(R"({"ok":true)", 0) == 0;
}
inline bool Set(std::string_view id, std::string_view path, double value) {
  char b[32];
  std::snprintf(b, sizeof(b), "%.9g", value);
  return SetJson(id, path, b);
}
inline void Emit(std::string_view event) { Answer(Request(R"({"op":"events.emit","name":)" + detail::Quote(event) + "}")); }

// Base of a module. State is plain data that the editor carries into the next build of the module, so a
// reload keeps it; when its size changes (a field was added) the new build starts from State{} with a warning.
template <class State> struct Module {
  static_assert(std::is_trivially_copyable_v<State>, "a module State must be plain data (no std::string, pointers into the old DLL ...)");
  State state{};
  bool playing = false; // true between OnPlay and OnStop (kept across reloads)
  virtual ~Module() = default;
  virtual void OnLoad() {}            // after every load (first load and each reload)
  virtual void OnPlay() {}            // play mode started
  virtual void OnStop() {}            // play mode stopped
  virtual void Update(double /*dt*/) {} // each play-mode frame (game time: pause and time scale apply)
  virtual void OnUnload() {}          // before the DLL goes (a reload or the editor closing)
};

namespace detail {
struct SavedHeader {
  uint32_t magic, size, playing, reserved;
};
constexpr uint32_t kStateMagic = 0x4D474442; // "BDGM"
template <class M> M& Instance() {
  static M m;
  return m;
}
template <class M> int Load(const bdg_host* host, const void* data, size_t size) {
  if (!host || host->abi != BDG_MODULE_ABI) return 0;
  Host() = host;
  M& m = Instance<M>();
  if (data && size >= sizeof(SavedHeader)) {
    SavedHeader h;
    std::memcpy(&h, data, sizeof(h));
    if (h.magic == kStateMagic && h.size == sizeof(m.state) && size == sizeof(h) + sizeof(m.state)) {
      std::memcpy(&m.state, static_cast<const char*>(data) + sizeof(h), sizeof(m.state));
      m.playing = h.playing != 0;
    } else if (h.magic == kStateMagic) {
      m.playing = h.playing != 0;
      Warn("C++ module: the State struct changed size, so this build starts from State{}");
    }
  }
  m.OnLoad();
  return 1;
}
template <class M> size_t Save(void* buffer, size_t capacity) {
  M& m = Instance<M>();
  const SavedHeader h{kStateMagic, (uint32_t)sizeof(m.state), m.playing ? 1u : 0u, 0u};
  const size_t need = sizeof(h) + sizeof(m.state);
  if (buffer && capacity >= need) {
    std::memcpy(buffer, &h, sizeof(h));
    std::memcpy(static_cast<char*>(buffer) + sizeof(h), &m.state, sizeof(m.state));
  }
  return need;
}
template <class M> void Play(int on) {
  M& m = Instance<M>();
  m.playing = on != 0;
  if (on) m.OnPlay();
  else m.OnStop();
}
} // namespace detail
} // namespace bdg

// Writes the module exports for the class M (one per module DLL).
#define BDG_MODULE(M)                                                                                                    \
  extern "C" BDG_MODULE_EXPORT int bdg_module_abi(void) { return BDG_MODULE_ABI; }                                       \
  extern "C" BDG_MODULE_EXPORT int bdg_module_load(const bdg_host* h, const void* s, size_t n) { return bdg::detail::Load<M>(h, s, n); } \
  extern "C" BDG_MODULE_EXPORT void bdg_module_play(int on) { bdg::detail::Play<M>(on); }                                \
  extern "C" BDG_MODULE_EXPORT void bdg_module_update(double dt) { bdg::detail::Instance<M>().Update(dt); }              \
  extern "C" BDG_MODULE_EXPORT size_t bdg_module_save(void* b, size_t c) { return bdg::detail::Save<M>(b, c); }          \
  extern "C" BDG_MODULE_EXPORT void bdg_module_unload(void) {                                                            \
    bdg::detail::Instance<M>().OnUnload();                                                                               \
    bdg::detail::Host() = nullptr;                                                                                       \
  }

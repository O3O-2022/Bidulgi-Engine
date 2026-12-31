#include "Scripting/LuaRunner.h"
#include "Assets/AssetDatabase.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Scene/Scene.h"
#include "Graph/Graph.h"
#include "Scripting/LuaComponents.h"
#include "Scripting/ScriptApi.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <format>
#include <lua.h>
#include <luacode.h>
#include <lualib.h>
#include <yyjson.h>

namespace bdg {

namespace {
double NowSec() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

std::string Quote(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"') o += "\\\"";
    else if (c == '\\') o += "\\\\";
    else if (c == '\n') o += "\\n";
    else if (c == '\r') o += "\\r";
    else if (c == '\t') o += "\\t";
    else if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
    else o += (char)c;
  }
  return o + "\"";
}

// Lua value -> JSON text. A table with 1..n is an array, with numeric x / y / z a vector (an array of three), else an object.
bool ToJson(lua_State* L, int idx, std::string& out, int depth) {
  idx = lua_absindex(L, idx);
  if (depth > 12 || out.size() > (4u << 20)) return false;
  switch (lua_type(L, idx)) {
    case LUA_TNIL: out += "null"; return true;
    case LUA_TBOOLEAN: out += lua_toboolean(L, idx) ? "true" : "false"; return true;
    case LUA_TNUMBER: {
      const double v = lua_tonumber(L, idx);
      out += std::isfinite(v) ? (v == std::floor(v) && std::fabs(v) < 1e15 ? std::format("{}", (long long)v) : std::format("{}", v)) : "null";
      return true;
    }
    case LUA_TSTRING: {
      size_t n = 0;
      const char* s = lua_tolstring(L, idx, &n);
      out += Quote(std::string(s, n));
      return true;
    }
    case LUA_TTABLE: {
      const int n = (int)lua_objlen(L, idx);
      if (n > 0) {
        out += "[";
        for (int i = 1; i <= n; ++i) {
          lua_rawgeti(L, idx, i);
          const bool ok = ToJson(L, -1, out, depth + 1);
          lua_pop(L, 1);
          if (!ok) return false;
          if (i < n) out += ",";
        }
        out += "]";
        return true;
      }
      double xyz[3];
      int found = 0;
      for (const char* k : {"x", "y", "z"}) {
        lua_getfield(L, idx, k);
        if (lua_type(L, -1) == LUA_TNUMBER) xyz[found++] = lua_tonumber(L, -1);
        lua_pop(L, 1);
      }
      if (found == 3) {
        out += std::format("[{},{},{}]", xyz[0], xyz[1], xyz[2]);
        return true;
      }
      out += "{";
      bool first = true;
      lua_pushnil(L);
      while (lua_next(L, idx) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
          if (!first) out += ",";
          first = false;
          out += Quote(lua_tostring(L, -2)) + ":";
          if (!ToJson(L, -1, out, depth + 1)) { lua_pop(L, 2); return false; }
        }
        lua_pop(L, 1);
      }
      out += "}";
      return true;
    }
    default: out += "null"; return true; // functions, userdata: not data
  }
}

void PushJson(lua_State* L, yyjson_val* v) {
  if (!v || yyjson_is_null(v)) { lua_pushnil(L); return; }
  if (yyjson_is_bool(v)) { lua_pushboolean(L, yyjson_get_bool(v)); return; }
  if (yyjson_is_num(v)) { lua_pushnumber(L, yyjson_get_num(v)); return; }
  if (yyjson_is_str(v)) { lua_pushlstring(L, yyjson_get_str(v), yyjson_get_len(v)); return; }
  if (yyjson_is_arr(v)) {
    lua_createtable(L, (int)yyjson_arr_size(v), 0);
    size_t i, n;
    yyjson_val* e;
    yyjson_arr_foreach(v, i, n, e) {
      PushJson(L, e);
      lua_rawseti(L, -2, (int)i + 1);
    }
    return;
  }
  lua_createtable(L, 0, (int)yyjson_obj_size(v));
  size_t i, n;
  yyjson_val *k, *e;
  yyjson_obj_foreach(v, i, n, k, e) {
    PushJson(L, e);
    lua_setfield(L, -2, yyjson_get_str(k));
  }
}
} // namespace

// ---------------- the state ----------------
LuaRunner::LuaRunner() = default;
LuaRunner::~LuaRunner() { CloseState(); }

void* LuaRunner::Alloc(void* ud, void* ptr, size_t osize, size_t nsize) {
  LuaRunner* r = static_cast<LuaRunner*>(ud);
  if (nsize == 0) {
    if (ptr) { r->used_ -= osize; std::free(ptr); }
    return nullptr;
  }
  const size_t old = ptr ? osize : 0;
  // over the limit while a script runs: the script gets "not enough memory". Outside script code (setting up a thread) the
  // engine's own small allocations always go through, so a full state can still be cleaned up.
  if (r->limited_ && nsize > old && r->used_ + (nsize - old) > r->memoryBytes) return nullptr;
  void* p = std::realloc(ptr, nsize);
  if (p) r->used_ = r->used_ - old + nsize;
  return p;
}

void LuaRunner::Interrupt(lua_State* L, int) {
  LuaRunner* r = static_cast<LuaRunner*>(lua_callbacks(L)->userdata);
  if (!r || !r->limited_) return;
  static thread_local unsigned tick = 0;
  if ((++tick & 63u) != 0) return; // the clock is read every 64th safepoint
  if (NowSec() > r->deadline_) luaL_error(L, "script ran too long (more than %g ms in one call)", r->callMs);
}

int LuaRunner::NativeLogErr(lua_State* L) {
  LuaRunner* r = static_cast<LuaRunner*>(lua_callbacks(L)->userdata);
  const char* m = lua_tostring(L, 1);
  if (r) r->Report(nullptr, "timer", m ? m : "?");
  return 0;
}

int LuaRunner::NativePrint(lua_State* L) {
  std::string line;
  for (int i = 1, n = lua_gettop(L); i <= n; ++i) {
    size_t len = 0;
    const char* s = luaL_tolstring(L, i, &len);
    if (i > 1) line += "\t";
    line.append(s, len);
    lua_pop(L, 1);
  }
  LogInfo("lua: {}", line);
  return 0;
}

// __req(table) -> ok, value | error text: one JSON request of the script channel (Scripting/ScriptApi.h)
int LuaRunner::NativeReq(lua_State* L) {
  LuaRunner* r = static_cast<LuaRunner*>(lua_callbacks(L)->userdata);
  if (!r || !r->scene_ || !r->bus_) {
    lua_pushboolean(L, 0);
    lua_pushstring(L, "the engine is not running a scene");
    return 2;
  }
  luaL_checktype(L, 1, LUA_TTABLE);
  lua_getfield(L, 1, "op");
  const std::string op = lua_isstring(L, -1) ? lua_tostring(L, -1) : "";
  lua_pop(L, 1);
  for (const std::string& d : r->deniedOps)
    if (op.rfind(d, 0) == 0) {
      lua_pushboolean(L, 0);
      lua_pushstring(L, ("not allowed here: " + op).c_str());
      return 2;
    }
  std::string json;
  if (!ToJson(L, 1, json, 0)) luaL_error(L, "the request is too deep or too big");
  // A request that makes the engine do real work once (a screen loaded, the ray tracing device made at the first
  // Settings.IsSupported) is not the script running long: that time is given back. Small calls count as before.
  const double asked = NowSec();
  const std::string answer = HandleScriptRequest(*r->scene_, *r->bus_, json);
  if (const double took = NowSec() - asked; took > 0.01) r->deadline_ += took;
  yyjson_doc* d = yyjson_read(answer.data(), answer.size(), 0);
  yyjson_val* root = d ? yyjson_doc_get_root(d) : nullptr;
  if (root && yyjson_get_bool(yyjson_obj_get(root, "ok"))) {
    lua_pushboolean(L, 1);
    PushJson(L, yyjson_obj_get(root, "value"));
  } else {
    lua_pushboolean(L, 0);
    const char* e = root ? yyjson_get_str(yyjson_obj_get(root, "error")) : nullptr;
    lua_pushstring(L, e ? e : "request failed");
  }
  if (d) yyjson_doc_free(d);
  return 2;
}

// GraphOp("Op.>=", a, b): the Graph operator nodes' math (comparison, logic, + - * / %, Min, Max, Abs, Clamp) for Lua scripts
int LuaRunner::NativeGraphOp(lua_State* L) {
  const std::string op = luaL_checkstring(L, 1);
  std::vector<GValue> args;
  for (int i = 2, n = lua_gettop(L); i <= n; ++i) {
    if (lua_type(L, i) == LUA_TSTRING) args.push_back(GValue::Str(lua_tostring(L, i)));
    else if (lua_type(L, i) == LUA_TBOOLEAN) args.push_back(GValue::Num(lua_toboolean(L, i) ? 1 : 0));
    else args.push_back(GValue::Num(luaL_checknumber(L, i)));
  }
  GValue out;
  std::string err;
  if (!ApplyGraphOp(op, args, out, &err)) luaL_error(L, "%s", err.c_str());
  if (out.kind == GValue::Kind::Num) lua_pushnumber(L, out.n);
  else lua_pushlstring(L, out.s.data(), out.s.size());
  return 1;
}

bool LuaRunner::Compile(const std::string& chunkName, const std::string& source, int* funcOnStack) {
  (void)funcOnStack;
  size_t size = 0;
  char* bc = luau_compile(source.data(), source.size(), nullptr, &size);
  if (!bc) return false;
  const int st = luau_load(L_, ("=" + chunkName).c_str(), bc, size, 0);
  std::free(bc);
  return st == 0; // on a failure the message is on the stack
}

bool LuaRunner::EnsureState() {
  if (L_) return true;
  used_ = 0;
  L_ = lua_newstate(&LuaRunner::Alloc, this);
  if (!L_) return false;
  lua_callbacks(L_)->userdata = this;
  lua_callbacks(L_)->interrupt = &LuaRunner::Interrupt;
  luaL_openlibs(L_);
  for (const char* n : {"os", "debug", "getfenv", "setfenv", "collectgarbage", "loadstring", "require", "dofile", "loadfile", "newproxy", "io"}) {
    lua_pushnil(L_);
    lua_setglobal(L_, n);
  }
  lua_pushcfunction(L_, &LuaRunner::NativeReq, "__req");
  lua_setglobal(L_, "__req");
  lua_pushcfunction(L_, &LuaRunner::NativeGraphOp, "GraphOp");
  lua_setglobal(L_, "GraphOp");
  lua_pushcfunction(L_, &LuaRunner::NativeLogErr, "__logerr");
  lua_setglobal(L_, "__logerr");
  lua_pushcfunction(L_, &LuaRunner::NativePrint, "print");
  lua_setglobal(L_, "print");
  if (!Compile("bidulgi/api", LuaPreludeSource(), nullptr) || lua_pcall(L_, 0, 0, 0) != 0) {
    LogError("lua: the built-in API did not load: {}", lua_tostring(L_, -1) ? lua_tostring(L_, -1) : "?");
    CloseState();
    return false;
  }
  luaL_sandbox(L_); // the libraries and the API become read-only; every script gets its own globals (luaL_sandboxthread)
  return true;
}

void LuaRunner::CloseState() {
  if (L_) lua_close(L_);
  L_ = nullptr;
  used_ = 0;
  modules_.clear();
  insts_.clear();
  limited_ = false;
}

void LuaRunner::Report(Inst* in, const std::string& what, const std::string& msg) {
  std::vector<std::string>& seen = in ? in->reported : reportedGlobal_;
  const std::string key = what + "|" + msg;
  if (std::find(seen.begin(), seen.end(), key) != seen.end()) return;
  seen.push_back(key);
  if (seen.size() > 64) seen.erase(seen.begin());
  ++errors_;
  LogError("lua: {}{}", in ? std::format("[{}.{}] ", in->object, what) : std::string(), msg);
}

// function and `nargs` arguments are on the stack; with a time limit. false: the error is reported, the stack is clean.
bool LuaRunner::Call(Inst* in, const char* what, int nargs, int nresults) {
  limited_ = true;
  deadline_ = NowSec() + callMs / 1000.0;
  const int st = lua_pcall(L_, nargs, nresults, 0);
  limited_ = false;
  if (st == 0) return true;
  const char* m = lua_tostring(L_, -1);
  Report(in, what, m ? m : "error");
  lua_pop(L_, 1);
  if (used_ > memoryBytes / 2) lua_gc(L_, LUA_GCCOLLECT, 0); // what the failed call left behind
  return false;
}

std::string LuaRunner::ReadScript(const std::string& path) {
  if (load) return load(path);
  std::string text;
  if (!assets_) return text;
  const AssetRecord* rec = assets_->ByPath(path);
  if (!rec)
    for (const AssetRecord* a : assets_->All()) {
      const size_t slash = a->path.find_last_of('/');
      if ((slash == std::string::npos ? a->path : a->path.substr(slash + 1)) == path) { rec = a; break; }
    }
  if (rec) ReadTextU8(assets_->Root() + "/" + rec->path, text);
  else ReadTextU8(assets_->Root() + "/" + path, text);
  return text;
}

// Runs a script file's chunk in its own sandboxed global table; the table it returns is the class. 0 = failed.
LuaRunner::Module* LuaRunner::LoadModule(const std::string& path, bool reload) {
  Module& m = modules_[path];
  lastLoadOk_ = false;
  if (!reload && (m.classRef || m.failed)) { lastLoadOk_ = m.classRef != 0; return &m; }
  m.path = path;
  m.text = ReadScript(path);
  if (m.text.empty()) {
    m.failed = true;
    Report(nullptr, "load", std::format("script \"{}\" not found", path));
    return &m;
  }
  lua_State* T = lua_newthread(L_); // one thread per script: its own globals, collected with the state
  luaL_sandboxthread(T);
  const int threadRef = lua_ref(L_, -1);
  lua_pop(L_, 1);
  size_t size = 0;
  char* bc = luau_compile(m.text.data(), m.text.size(), nullptr, &size);
  const int st = bc ? luau_load(T, ("=" + path).c_str(), bc, size, 0) : -1;
  if (bc) std::free(bc);
  bool ok = st == 0;
  if (ok) {
    limited_ = true;
    deadline_ = NowSec() + callMs / 1000.0;
    const int rs = lua_pcall(T, 0, 1, 0);
    limited_ = false;
    ok = rs == 0 && lua_istable(T, -1);
    if (rs == 0 && !ok) lua_pushstring(T, std::format("{}: the script must return its Behaviour{{}} table", path).c_str()), ok = false;
  }
  if (!ok) {
    const char* msg = lua_tostring(T, -1);
    Report(nullptr, "load", msg ? msg : "error");
    lua_unref(L_, threadRef);
    m.failed = !m.classRef; // a reload that fails keeps the code that worked
    return &m;
  }
  lua_xmove(T, L_, 1); // the class table
  if (m.classRef) lua_unref(L_, m.classRef);
  if (m.threadRef) lua_unref(L_, m.threadRef);
  m.classRef = lua_ref(L_, -1);
  m.threadRef = threadRef;
  lua_pop(L_, 1);
  m.failed = false;
  lastLoadOk_ = true;
  return &m;
}

// ---------------- instances ----------------
void LuaRunner::Begin(Scene& scene, CommandBus& bus, const AssetDatabase* assets) {
  const auto keepLoad = load;
  End();
  load = keepLoad;
  assets_ = assets;
  scene_ = &scene;
  bus_ = &bus;
  if (!EnsureState()) return;
  active_ = true;
  time_ = 0;
  sinceCheck_ = NowSec();
  Sync(scene);
}

void LuaRunner::End() {
  if (L_ && active_) {
    for (Inst& i : insts_) {
      CallMethod(i, "OnDisable", "", 0, false);
      CallMethod(i, "OnDestroy", "", 0, false);
    }
  }
  CloseState();
  active_ = false;
  scene_ = nullptr;
  bus_ = nullptr;
}

bool LuaRunner::CallMethod(Inst& in, const char* method, const std::string& payload, double dt, bool hasDt) {
  if (!L_ || !in.selfRef) return false;
  lua_getref(L_, in.selfRef);
  lua_getfield(L_, -1, method);
  if (!lua_isfunction(L_, -1)) {
    lua_pop(L_, 2);
    return false;
  }
  lua_insert(L_, -2); // function, self
  // 4-6b: everything but the per-frame methods runs as a coroutine, so Start / events can wait (__invoke)
  const bool frameMethod = hasDt;
  if (!frameMethod) {
    lua_getglobal(L_, "__invoke");
    lua_insert(L_, -3); // __invoke, function, self
  }
  int nargs = frameMethod ? 1 : 2;
  if (hasDt) {
    lua_pushnumber(L_, dt);
    ++nargs;
  }
  if (!payload.empty()) {
    yyjson_doc* d = yyjson_read(payload.data(), payload.size(), 0);
    PushJson(L_, d ? yyjson_doc_get_root(d) : nullptr);
    if (d) yyjson_doc_free(d);
    lua_getglobal(L_, "__fixevent");
    lua_insert(L_, -2);
    if (Call(&in, "event", 1, 1)) ++nargs;
    else { lua_settop(L_, lua_gettop(L_) - nargs - 1); return false; }
  }
  return Call(&in, method, nargs, 0);
}

int LuaRunner::CancelWaits(const std::string& object) {
  if (!L_) return 0;
  lua_getglobal(L_, "__cancelwaits");
  lua_pushstring(L_, object.c_str());
  if (!Call(nullptr, "cancel waits", 1, 1)) return 0;
  const int n = (int)lua_tonumber(L_, -1);
  lua_pop(L_, 1);
  return n;
}

int LuaRunner::Waits() {
  if (!L_) return 0;
  lua_getglobal(L_, "__waitcount");
  if (!Call(nullptr, "waits", 0, 1)) return 0;
  const int n = (int)lua_tonumber(L_, -1);
  lua_pop(L_, 1);
  return n;
}

void LuaRunner::Sync(Scene& scene) {
  for (Inst& i : insts_) i.seen = false;
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
    const Component* c = o->Find("LuaBehaviour");
    if (!c) continue;
    const LuaBehaviour& lb = *static_cast<const LuaBehaviour*>(c->data);
    auto it = std::find_if(insts_.begin(), insts_.end(), [&](const Inst& i) { return i.object == o->id; });
    if (it != insts_.end() && it->path != lb.script) { // another script: the old instance ends
      CallMethod(*it, "OnDisable", "", 0, false);
      CallMethod(*it, "OnDestroy", "", 0, false);
      CancelWaits(it->object);
      if (it->selfRef) lua_unref(L_, it->selfRef);
      insts_.erase(it);
      it = insts_.end();
    }
    if (it == insts_.end()) {
      Inst n;
      n.object = o->id;
      n.path = lb.script;
      n.enabled = lb.enabled;
      if (!lb.script.empty())
        if (Module* m = LoadModule(lb.script, false); m && m->classRef) {
          lua_getglobal(L_, "__newself");
          lua_getref(L_, m->classRef);
          lua_pushstring(L_, o->id.c_str());
          if (Call(&n, "create", 2, 1)) {
            n.selfRef = lua_ref(L_, -1);
            lua_pop(L_, 1);
          }
        }
      insts_.push_back(std::move(n));
      it = insts_.end() - 1;
      it->seen = true;
      CallMethod(*it, "Awake", "", 0, false);
      if (it->enabled) CallMethod(*it, "OnEnable", "", 0, false);
      continue;
    }
    it->seen = true;
    if (it->enabled != lb.enabled) {
      it->enabled = lb.enabled;
      CallMethod(*it, lb.enabled ? "OnEnable" : "OnDisable", "", 0, false);
      if (!lb.enabled) CancelWaits(it->object); // 4-6b: a disabled behaviour's waits end
    }
  }
  for (Inst& i : insts_)
    if (!i.seen) {
      if (i.enabled) CallMethod(i, "OnDisable", "", 0, false);
      CallMethod(i, "OnDestroy", "", 0, false);
      CancelWaits(i.object); // 4-6b: the object is gone
      if (i.selfRef) lua_unref(L_, i.selfRef);
    }
  std::erase_if(insts_, [](const Inst& i) { return !i.seen; });
}

void LuaRunner::Frame(Scene& scene, CommandBus& bus, double dt) {
  if (!active_ || !L_) return;
  scene_ = &scene;
  bus_ = &bus;
  Sync(scene);
  time_ += dt;
  const double wall = NowSec(); // real time: a slow frame must not postpone a reload
  if (wall - sinceCheck_ >= reloadCheckSeconds) {
    sinceCheck_ = wall;
    CheckReload();
  }
  lua_getglobal(L_, "__tick"); // Game.After / Game.Every timers
  lua_pushnumber(L_, dt);
  Call(nullptr, "timers", 1, 0);
  for (size_t i = 0; i < insts_.size(); ++i) {
    Inst& in = insts_[i];
    if (!in.enabled || !in.selfRef) continue;
    if (!in.started) {
      in.started = true;
      CallMethod(in, "Start", "", 0, false);
    }
    if (i < insts_.size()) CallMethod(insts_[i], "Update", "", dt, true);
  }
  lua_getglobal(L_, "__waits"); // 4-6b: wait / waitUntil / nextFrame / waitForEvent, after Update
  Call(nullptr, "waits", 0, 0);
}

void LuaRunner::LateFrame(Scene&, CommandBus&, double dt) {
  if (!active_ || !L_) return;
  for (size_t i = 0; i < insts_.size(); ++i)
    if (insts_[i].enabled && insts_[i].started) CallMethod(insts_[i], "LateUpdate", "", dt, true);
}

void LuaRunner::Gui(Scene& scene, CommandBus& bus) {
  if (!active_ || !L_) return;
  scene_ = &scene;
  bus_ = &bus;
  for (size_t i = 0; i < insts_.size(); ++i) {
    Inst& in = insts_[i];
    if (!in.enabled || !in.started || !in.selfRef) continue;
    lua_getref(L_, in.selfRef);
    lua_getfield(L_, -1, "OnGUI");
    const bool has = lua_isfunction(L_, -1);
    lua_pop(L_, 2);
    if (!has) continue;
    lua_getglobal(L_, "__ongui");
    lua_getref(L_, in.selfRef);
    lua_pushstring(L_, in.object.c_str());
    Call(&in, "OnGUI", 2, 0);
  }
}

void LuaRunner::FixedStep(Scene&, CommandBus&, double step) {
  if (!active_ || !L_) return;
  for (size_t i = 0; i < insts_.size(); ++i)
    if (insts_[i].enabled && insts_[i].started) CallMethod(insts_[i], "FixedUpdate", "", step, true);
}

void LuaRunner::SendEvent(Scene& scene, CommandBus& bus, const std::string& object, const std::string& method, const std::string& json) {
  if (!active_ || !L_) return;
  scene_ = &scene;
  bus_ = &bus;
  for (size_t i = 0; i < insts_.size(); ++i)
    if (insts_[i].object == object && insts_[i].enabled && insts_[i].started) CallMethod(insts_[i], method.c_str(), json, 0, false);
}

int LuaRunner::CheckReload() {
  if (!active_ || !L_) return 0;
  int count = 0;
  std::vector<std::string> paths;
  for (const auto& [p, m] : modules_) paths.push_back(p);
  for (const std::string& p : paths) {
    Module& m = modules_[p];
    const std::string text = ReadScript(p);
    if (text.empty() || text == m.text) continue;
    const bool hadClass = m.classRef != 0;
    const int oldClass = m.classRef;
    (void)oldClass;
    Module* nm = LoadModule(p, true); // keeps the old class when the new code does not load
    (void)hadClass;
    if (!nm || !lastLoadOk_) continue; // a bad edit: the code that worked stays
    ++count;
    ++reloads_;
    LogInfo("lua: reloaded {}", p);
    for (Inst& in : insts_) {
      if (in.path != p || !in.selfRef) continue;
      CancelWaits(in.object); // 4-6b: the old code's waits end (same as C# hot reload)
      lua_getglobal(L_, "__reload");
      lua_getref(L_, in.selfRef);
      lua_getref(L_, nm->classRef);
      Call(&in, "reload", 2, 0);
      CallMethod(in, "OnReload", "", 0, false);
    }
    for (Inst& in : insts_) { // an instance whose first load failed gets its chance now
      if (in.path != p || in.selfRef) continue;
      lua_getglobal(L_, "__newself");
      lua_getref(L_, nm->classRef);
      lua_pushstring(L_, in.object.c_str());
      if (Call(&in, "create", 2, 1)) {
        in.selfRef = lua_ref(L_, -1);
        lua_pop(L_, 1);
        CallMethod(in, "Awake", "", 0, false);
        if (in.enabled) CallMethod(in, "OnEnable", "", 0, false);
      }
    }
  }
  return count;
}

std::string LuaRunner::Field(const std::string& object, const std::string& name) {
  if (!L_) return {};
  for (Inst& in : insts_) {
    if (in.object != object || !in.selfRef) continue;
    lua_getref(L_, in.selfRef);
    lua_getfield(L_, -1, name.c_str());
    std::string out;
    const bool nil = lua_isnil(L_, -1);
    if (!nil) ToJson(L_, -1, out, 0);
    lua_pop(L_, 2);
    return out;
  }
  return {};
}

std::string LuaRunner::AllFields(const std::string& object) {
  if (!L_) return "{}";
  for (Inst& in : insts_) {
    if (in.object != object || !in.selfRef) continue;
    std::string out = "{";
    lua_getref(L_, in.selfRef);
    const int t = lua_gettop(L_);
    lua_pushnil(L_);
    while (lua_next(L_, t) != 0) { // raw fields of the instance table (the class's functions are behind __index)
      if (lua_type(L_, -2) == LUA_TSTRING) {
        const std::string key = lua_tostring(L_, -2);
        const int vt = lua_type(L_, -1);
        if (key != "object" && key != "gameObject" && key != "transform" && vt != LUA_TFUNCTION && vt != LUA_TUSERDATA && vt != LUA_TTHREAD) {
          std::string v;
          ToJson(L_, -1, v, 0);
          out += std::format("{}{}:{}", out.size() > 1 ? "," : "", Quote(key), v);
        }
      }
      lua_pop(L_, 1);
    }
    lua_pop(L_, 1);
    return out + "}";
  }
  return "{}";
}

bool LuaRunner::SetField(const std::string& object, const std::string& name, const std::string& json) {
  if (!L_) return false;
  for (Inst& in : insts_) {
    if (in.object != object || !in.selfRef) continue;
    yyjson_doc* d = yyjson_read(json.data(), json.size(), 0);
    if (!d) return false;
    lua_getref(L_, in.selfRef);
    PushJson(L_, yyjson_doc_get_root(d));
    lua_setfield(L_, -2, name.c_str());
    lua_pop(L_, 1);
    yyjson_doc_free(d);
    return true;
  }
  return false;
}

bool LuaRunner::Run(const std::string& chunkName, const std::string& source, std::string* result, std::string* error) {
  if (!EnsureState()) {
    if (error) *error = "the Lua state could not be created";
    return false;
  }
  lua_State* T = lua_newthread(L_);
  luaL_sandboxthread(T);
  const int threadRef = lua_ref(L_, -1);
  lua_pop(L_, 1);
  size_t size = 0;
  char* bc = luau_compile(source.data(), source.size(), nullptr, &size);
  int st = bc ? luau_load(T, ("=" + chunkName).c_str(), bc, size, 0) : -1;
  if (bc) std::free(bc);
  if (st == 0) {
    limited_ = true;
    deadline_ = NowSec() + callMs / 1000.0;
    st = lua_pcall(T, 0, 1, 0);
    limited_ = false;
  }
  bool ok = st == 0;
  if (ok) {
    if (result) {
      size_t n = 0;
      const char* s = luaL_tolstring(T, -1, &n);
      *result = std::string(s, n);
      lua_pop(T, 1);
    }
  } else if (error) {
    const char* m = lua_tostring(T, -1);
    *error = m ? m : "error";
  }
  lua_unref(L_, threadRef);
  if (!ok && used_ > memoryBytes / 2) lua_gc(L_, LUA_GCCOLLECT, 0);
  return ok;
}

} // namespace bdg

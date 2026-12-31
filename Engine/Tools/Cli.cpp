#include "Tools/Cli.h"
#include "Project/EngineVersions.h"
#include "Project/Projects.h"
#include "Tools/Mcp.h"
#include <sstream>
#include <bdg/bdg_api.h>
#include <cstdio>
#include "Assets/AssetDatabase.h"
#include "Assets/AssetImport.h"
#include "Assets/AssetRefs.h"
#include "Core/Command.h"
#include "Core/Log.h"
#include "Core/Reflection.h"
#include "Core/Utf8Path.h"
#include "Graph/Graph.h"
#include "Scene/DefaultScene.h"
#include "Scene/GraphLibrary.h"
#include "Scene/SceneFile.h"
#include "Scripting/CSharpBindings.h"
#include "Scripting/DataTable.h"
#include "Scripting/NativeBuild.h"
#include "VFX/VfxAsset.h"
#include "Build/Build.h"
#include "Tools/WebServe.h"
#include "Build/Templates.h"
#include "Packages/Packages.h"
#include <yyjson.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <format>
#include <fstream>
#include <functional>
#include <map>
#include <set>

namespace bdg {
namespace fs = std::filesystem;
namespace {

fs::path U8(const std::string& s) { return fs::path(std::u8string((const char8_t*)s.c_str())); }
std::string Utf8(const fs::path& p) {
  const std::u8string u = p.generic_u8string();
  return std::string((const char*)u.data(), u.size());
}
std::string Lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
std::string Q(const std::string& s) {
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    o += c;
  }
  return o + "\"";
}
std::string Trim0(std::string s) { // 1.500000 -> 1.5 in compact output
  if (s.find('.') == std::string::npos || s.find('e') != std::string::npos) return s;
  while (!s.empty() && s.back() == '0') s.pop_back();
  if (!s.empty() && s.back() == '.') s.pop_back();
  return s;
}
// glob with * and ? (case-insensitive)
bool Glob(std::string_view pat, std::string_view s) {
  size_t p = 0, i = 0, star = std::string::npos, mark = 0;
  auto eq = [](char a, char b) { return std::tolower((unsigned char)a) == std::tolower((unsigned char)b); };
  while (i < s.size()) {
    if (p < pat.size() && (pat[p] == '?' || eq(pat[p], s[i]))) { ++p; ++i; }
    else if (p < pat.size() && pat[p] == '*') { star = p++; mark = i; }
    else if (star != std::string::npos) { p = star + 1; i = ++mark; }
    else return false;
  }
  while (p < pat.size() && pat[p] == '*') ++p;
  return p == pat.size();
}
// JSON value -> compact text: [1,2,3] -> 1,2,3, "x" -> x
std::string Compact(yyjson_val* v) {
  if (yyjson_is_str(v)) return yyjson_get_str(v);
  if (yyjson_is_arr(v)) {
    std::string o;
    size_t i, n;
    yyjson_val* x;
    yyjson_arr_foreach(v, i, n, x) o += (i ? "," : "") + Compact(x);
    return o;
  }
  if (yyjson_is_obj(v)) {
    std::string o = "{";
    size_t i, n;
    yyjson_val *k, *x;
    yyjson_obj_foreach(v, i, n, k, x) o += std::string(i ? " " : "") + yyjson_get_str(k) + "=" + Compact(x);
    return o + "}";
  }
  size_t len = 0;
  char* t = yyjson_val_write(v, 0, &len);
  std::string o = t ? Trim0(std::string(t, len)) : std::string();
  free(t);
  return o;
}
// What the user typed after '=' -> JSON: JSON stays, "6,0,4" -> [6,0,4], other text -> a string
std::string ToJsonValue(const std::string& v) {
  if (yyjson_doc* d = yyjson_read(v.data(), v.size(), 0)) {
    yyjson_doc_free(d);
    return v;
  }
  if (v.find(',') != std::string::npos) {
    const std::string arr = "[" + v + "]";
    if (yyjson_doc* d = yyjson_read(arr.data(), arr.size(), 0)) {
      yyjson_doc_free(d);
      return arr;
    }
  }
  return Q(v);
}
std::string Alias(const std::string& path) {
  if (path == "pos" || path == "position") return "Transform.position";
  if (path == "rot" || path == "rotation") return "Transform.rotation";
  if (path == "scale") return "Transform.scale";
  return path;
}

// Live mode (RunCliLive): the commands work on an open editor's scene and command bus instead of a scene file.
struct Live {
  Scene* scene;
  CommandBus* bus;
  std::string name, path;
};
thread_local Live* g_live = nullptr;

struct Project {
  Project() : scene(g_live ? *g_live->scene : own) {}
  fs::path root;
  fs::path scenePath;
  Scene own;
  Scene& scene; // the loaded file, or the editor's scene in live mode
  std::string sceneName;
  std::vector<std::string> warnings;
};

struct Ctx {
  std::vector<std::string> pos;          // positional arguments
  std::map<std::string, std::vector<std::string>> opt; // --name value (repeatable)
  std::set<std::string> flags;           // --dry-run
  std::string& out;
  std::string& err;
  fs::path cwd;
  bool Has(const std::string& f) const { return flags.count(f) != 0; }
  std::string Opt(const std::string& k, const std::string& def = {}) const {
    auto it = opt.find(k);
    return it == opt.end() || it->second.empty() ? def : it->second.back();
  }
};

fs::path ProjectRoot(const Ctx& c) {
  const std::string p = c.Opt("project");
  return p.empty() ? c.cwd : (U8(p).is_absolute() ? U8(p) : c.cwd / U8(p));
}
fs::path ScenePath(const Ctx& c, const fs::path& root, const std::string& arg) {
  std::string s = arg.empty() ? c.Opt("scene", "Main") : arg;
  fs::path p = U8(s);
  if (p.extension() != ".scene") p = root / "Scenes" / U8(s + ".scene");
  else if (p.is_relative()) p = fs::exists(c.cwd / p) ? c.cwd / p : root / p;
  return p;
}
bool Load(Ctx& c, Project& pr, const std::string& sceneArg) {
  pr.root = ProjectRoot(c);
  if (g_live) { // already loaded: the open editor's scene
    pr.scenePath = g_live->path.empty() ? ScenePath(c, pr.root, sceneArg) : U8(g_live->path);
    pr.sceneName = g_live->name;
    return true;
  }
  pr.scenePath = ScenePath(c, pr.root, sceneArg);
  std::string error;
  if (!fs::exists(pr.scenePath)) {
    c.err += std::format("오류: 장면 파일이 없음: {} → --scene 이름 또는 경로를 주거나 `bdg new`로 만드세요\n", Utf8(pr.scenePath));
    return false;
  }
  if (!LoadSceneFile(pr.scene, Utf8(pr.scenePath), &pr.sceneName, &pr.warnings, &error)) {
    c.err += std::format("오류: {}: {}\n", Utf8(pr.scenePath), error);
    return false;
  }
  return true;
}
std::string KindOf(SceneObject& o) {
  if (o.prefab) return "Prefab";
  std::string k;
  for (const Component& comp : o.components) {
    const std::string& n = comp.type->name;
    if (n == "Camera") return "Camera";
    if (n == "Light") k = "Light";
    else if ((n == "MeshRenderer" || n == "Blockout") && k.empty()) k = "Mesh";
  }
  return k.empty() ? "Empty" : k;
}
// id -> its JSON line in the saved form (only changed fields): what `view` shows
std::map<std::string, std::string> SavedLines(const Scene& scene, const std::string& name) {
  std::map<std::string, std::string> lines;
  const std::string text = WriteSceneText(scene, name);
  size_t pos = 0;
  while (pos < text.size()) {
    size_t eol = text.find('\n', pos);
    if (eol == std::string::npos) eol = text.size();
    const std::string l = text.substr(pos, eol - pos);
    pos = eol + 1;
    if (yyjson_doc* d = yyjson_read(l.data(), l.size(), 0)) {
      if (const char* id = yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(d), "id"))) lines[id] = l;
      yyjson_doc_free(d);
    }
  }
  return lines;
}
void Walk(Scene& s, const std::function<void(SceneObject&, int, const std::string&)>& fn) {
  std::function<void(const std::string&, int, const std::string&)> go = [&](const std::string& id, int depth, const std::string& path) {
    SceneObject* o = s.Find(id);
    if (!o) return;
    const std::string p = path.empty() ? o->name : path + "/" + o->name;
    fn(*o, depth, p);
    for (const std::string& c : o->children) go(c, depth + 1, p);
  };
  for (const std::string& r : s.Roots()) go(r, 0, "");
}
std::vector<std::string> Match(Scene& s, const std::string& pattern) {
  std::vector<std::string> ids;
  if (s.Find(pattern)) return {pattern};
  Walk(s, [&](SceneObject& o, int, const std::string& path) {
    if (Glob(pattern, o.id) || Glob(pattern, o.name) || Glob(pattern, path)) ids.push_back(o.id);
  });
  return ids;
}
bool Save(Ctx& c, Project& pr, CommandBus& bus, const std::string& before) {
  const std::string after = WriteSceneText(pr.scene, pr.sceneName);
  if (c.Has("dry-run")) { // the lines that would change
    auto split = [](const std::string& t) {
      std::vector<std::string> v;
      size_t p = 0;
      while (p < t.size()) {
        size_t e = t.find('\n', p);
        if (e == std::string::npos) e = t.size();
        v.push_back(t.substr(p, e - p));
        p = e + 1;
      }
      return v;
    };
    const auto a = split(before), b = split(after);
    const std::set<std::string> sa(a.begin(), a.end()), sb(b.begin(), b.end());
    for (const std::string& l : a)
      if (!sb.count(l)) c.out += "- " + l + "\n";
    for (const std::string& l : b)
      if (!sa.count(l)) c.out += "+ " + l + "\n";
    c.out += "(--dry-run: 저장하지 않음)\n";
    return true;
  }
  if (g_live) return true; // the editor's command bus has it (one undo step); the editor saves
  std::string error;
  if (!SaveSceneFile(pr.scene, pr.sceneName, Utf8(pr.scenePath), &error)) {
    c.err += "오류: " + error + "\n";
    return false;
  }
  std::error_code ec;
  fs::create_directories(pr.root / ".cache", ec);
  std::ofstream log(pr.root / ".cache" / "bdg-commands.jsonl", std::ios::binary | std::ios::app);
  for (const std::string& l : bus.Log()) log << l << '\n';
  return true;
}
bool Exec(Ctx& c, CommandBus& bus, const char* name, const std::string& target, const std::string& args) {
  Command cmd;
  cmd.name = name;
  cmd.target = target;
  cmd.args = args;
  cmd.source = "terminal";
  std::string error;
  if (bus.Execute(cmd, &error)) return true;
  c.err += std::format("오류: {} {} → {}\n", name, target, error);
  return false;
}

// ---- commands ----------------------------------------------------------------------------------------------
int CmdView(Ctx& c) {
  Project pr;
  if (!Load(c, pr, c.pos.empty() ? "" : c.pos[0])) return 1;
  const auto lines = SavedLines(pr.scene, pr.sceneName);
  size_t idW = 2;
  Walk(pr.scene, [&](SceneObject& o, int depth, const std::string&) { idW = std::max(idW, o.id.size() + depth * 2); });
  c.out += std::format("# {} ({} objects)\n", pr.sceneName, pr.scene.ObjectCount());
  Walk(pr.scene, [&](SceneObject& o, int depth, const std::string&) {
    std::string row = std::string(depth * 2, ' ') + o.id;
    row += std::string(idW + 2 - row.size(), ' ') + std::format("{:<7}", KindOf(o));
    if (o.name != o.id) row += " #" + o.name;
    std::string tf, comps;
    auto it = lines.find(o.id);
    if (it != lines.end())
      if (yyjson_doc* d = yyjson_read(it->second.data(), it->second.size(), 0)) {
        yyjson_val* root = yyjson_doc_get_root(d);
        size_t i, n;
        yyjson_val *k, *x;
        yyjson_obj_foreach(root, i, n, k, x) {
          const std::string key = yyjson_get_str(k);
          if (key == "id" || key == "name" || key == "parent" || key == "prefab") continue;
          if (key == "pos" || key == "rot" || key == "scale") { tf += "  " + key + " " + Compact(x); continue; }
          comps += " | " + key;
          size_t fi, fn;
          yyjson_val *fk, *fx;
          yyjson_obj_foreach(x, fi, fn, fk, fx) comps += std::string(" ") + yyjson_get_str(fk) + "=" + Compact(fx);
        }
        yyjson_doc_free(d);
      }
    c.out += row + tf + comps + "\n";
  });
  return 0;
}

int CmdOutline(Ctx& c) {
  Project pr;
  if (!Load(c, pr, c.pos.empty() ? "" : c.pos[0])) return 1;
  Walk(pr.scene, [&](SceneObject& o, int depth, const std::string&) {
    std::string initials; // component names (Transform left out: everything has one)
    for (const Component& comp : o.components)
      if (comp.type->name != "Transform") initials += (initials.empty() ? "" : ",") + comp.type->name;
    c.out += std::string(depth * 2, ' ') + o.name + "  (" + o.id + (initials.empty() ? "" : ": " + initials) + ")\n";
  });
  return 0;
}

int CmdQuery(Ctx& c) {
  if (c.pos.empty()) { c.err += "사용법: bdg query <pattern> [-f pos,Health.hp]\n"; return 2; }
  Project pr;
  if (!Load(c, pr, "")) return 1;
  std::vector<std::string> fields;
  for (std::string f = c.Opt("f", "pos"), part; !f.empty();) {
    const size_t comma = f.find(',');
    part = f.substr(0, comma);
    if (!part.empty()) fields.push_back(part);
    f = comma == std::string::npos ? "" : f.substr(comma + 1);
  }
  c.out += "id\tname";
  for (const std::string& f : fields) c.out += "\t" + f;
  c.out += "\n";
  for (const std::string& id : Match(pr.scene, c.pos[0])) {
    SceneObject* o = pr.scene.Find(id);
    c.out += o->id + "\t" + o->name;
    for (const std::string& f : fields) {
      const std::string path = Alias(f);
      const size_t dot = path.find('.');
      std::string v = "-";
      if (Component* comp = dot == std::string::npos ? nullptr : o->Find(path.substr(0, dot))) {
        std::string json;
        if (Registry::Get(comp->data, *comp->type, path.substr(dot + 1), json))
          if (yyjson_doc* d = yyjson_read(json.data(), json.size(), 0)) {
            v = Compact(yyjson_doc_get_root(d));
            yyjson_doc_free(d);
          }
      }
      c.out += "\t" + v;
    }
    c.out += "\n";
  }
  return 0;
}

int CmdSchema(Ctx& c) {
  bool any = false;
  for (const TypeInfo* t : Registry::Instance().Types()) {
    if (std::find(t->tags.begin(), t->tags.end(), "Component") == t->tags.end()) continue;
    if (!c.pos.empty() && Lower(c.pos[0]) != Lower(t->name)) continue;
    any = true;
    void* fresh = t->create ? t->create() : nullptr;
    std::string line = t->name + ":";
    std::vector<const TypeInfo*> chain;
    for (const TypeInfo* x = t; x; x = x->base) chain.insert(chain.begin(), x);
    for (const TypeInfo* x : chain)
      for (const FieldInfo& f : x->fields) {
        if (!(f.flags & kEdit)) continue;
        std::string type = f.value.type == FieldType::Enum && f.value.enumType ? f.value.enumType->name : FieldTypeName(f.value.type);
        std::string def;
        if (fresh && Registry::Get(fresh, *t, f.name, def))
          if (yyjson_doc* d = yyjson_read(def.data(), def.size(), 0)) {
            def = Compact(yyjson_doc_get_root(d));
            yyjson_doc_free(d);
          }
        line += " " + f.name + ":" + type + (def.empty() ? "" : "=" + def);
      }
    if (fresh && t->destroy) t->destroy(fresh);
    c.out += line + "\n";
  }
  if (!any) {
    c.err += std::format("오류: 컴포넌트 '{}'가 없음 → `bdg schema`로 목록을 보세요\n", c.pos.empty() ? "" : c.pos[0]);
    return 1;
  }
  return 0;
}

int CmdSet(Ctx& c) {
  if (c.pos.size() < 2) { c.err += "사용법: bdg set <target> path=value ... (pos / rot / scale / name, 예: Health.hp=20 pos=6,0,4)\n"; return 2; }
  Project pr;
  if (!Load(c, pr, "")) return 1;
  const std::vector<std::string> ids = Match(pr.scene, c.pos[0]);
  if (ids.empty()) { c.err += std::format("오류: '{}'에 맞는 물체가 없음 → `bdg outline`으로 id를 확인하세요\n", c.pos[0]); return 1; }
  const std::string before = WriteSceneText(pr.scene, pr.sceneName);
  CommandBus ownBus(pr.scene);
  CommandBus& bus = g_live ? *g_live->bus : ownBus;
  bus.BeginGroup("bdg set " + c.pos[0], "terminal");
  bool ok = true;
  for (const std::string& id : ids)
    for (size_t i = 1; i < c.pos.size() && ok; ++i) {
      const std::string& kv = c.pos[i];
      const size_t eq = kv.find('=');
      if (eq == std::string::npos) { c.err += std::format("오류: '{}'에 '='가 없음 → path=value\n", kv); ok = false; break; }
      const std::string path = Alias(kv.substr(0, eq)), value = kv.substr(eq + 1);
      if (path == "name") ok = Exec(c, bus, "rename", id, std::format(R"({{"name":{}}})", Q(value)));
      else ok = Exec(c, bus, "set", id, std::format(R"({{"path":{},"value":{}}})", Q(path), ToJsonValue(value)));
    }
  bus.EndGroup();
  if (!ok) return 1;
  if (!Save(c, pr, bus, before)) return 1;
  if (!c.Has("dry-run")) c.out += std::format("{}개 물체를 바꿈: {}\n", ids.size(), Utf8(pr.scenePath));
  return 0;
}

int CmdAdd(Ctx& c) {
  if (c.pos.empty()) { c.err += "사용법: bdg add <id> [--name N] [--parent P] [--pos x,y,z] [--comp Type]\n"; return 2; }
  Project pr;
  if (!Load(c, pr, "")) return 1;
  const std::string before = WriteSceneText(pr.scene, pr.sceneName);
  CommandBus ownBus(pr.scene);
  CommandBus& bus = g_live ? *g_live->bus : ownBus;
  bus.BeginGroup("bdg add " + c.pos[0], "terminal");
  const std::string id = c.pos[0], parent = c.Opt("parent");
  std::string args = std::format(R"({{"id":{},"name":{})", Q(id), Q(c.Opt("name", id)));
  if (!parent.empty()) args += std::format(R"(,"parent":{})", Q(parent));
  args += "}";
  bool ok = Exec(c, bus, "add", "", args);
  if (ok && !c.Opt("pos").empty()) ok = Exec(c, bus, "set", id, std::format(R"({{"path":"Transform.position","value":{}}})", ToJsonValue(c.Opt("pos"))));
  auto comps = c.opt.find("comp");
  for (size_t i = 0; ok && comps != c.opt.end() && i < comps->second.size(); ++i)
    ok = Exec(c, bus, "addcomp", id, std::format(R"({{"type":{}}})", Q(comps->second[i])));
  bus.EndGroup();
  if (!ok || !Save(c, pr, bus, before)) return 1;
  if (!c.Has("dry-run")) c.out += std::format("추가함: {}\n", id);
  return 0;
}

int CmdSimple(Ctx& c, const char* name) { // del <id>... / addcomp <id> <Type> / rmcomp <id> <Type>
  const bool comp = std::string(name) != "del";
  if (c.pos.empty() || (comp && c.pos.size() < 2)) { c.err += std::format("사용법: bdg {} <id>{}\n", name, comp ? " <Type>" : "..."); return 2; }
  Project pr;
  if (!Load(c, pr, "")) return 1;
  const std::string before = WriteSceneText(pr.scene, pr.sceneName);
  CommandBus ownBus(pr.scene);
  CommandBus& bus = g_live ? *g_live->bus : ownBus;
  bus.BeginGroup(std::string("bdg ") + name, "terminal");
  bool ok = true;
  if (comp) ok = Exec(c, bus, name, c.pos[0], std::format(R"({{"type":{}}})", Q(c.pos[1])));
  else
    for (const std::string& pattern : c.pos) {
      const auto ids = Match(pr.scene, pattern);
      if (ids.empty()) { c.err += std::format("오류: '{}'에 맞는 물체가 없음\n", pattern); ok = false; }
      for (const std::string& id : ids)
        if (ok && pr.scene.Find(id)) ok = Exec(c, bus, "del", id, "{}");
    }
  bus.EndGroup();
  return ok && Save(c, pr, bus, before) ? 0 : 1;
}

// bdg validate <file.graph> [--fix] (5-1b): what is wrong with a graph file, without opening the editor
int CmdValidateGraph(Ctx& c) {
  const fs::path file = fs::path(c.pos[0]).is_absolute() ? fs::path(c.pos[0]) : c.cwd / c.pos[0];
  std::string text;
  if (!ReadTextU8(Utf8(file), text)) { c.err += std::format("오류: {} 을(를) 읽을 수 없습니다\n", Utf8(file)); return 1; }
  auto g = Graph::Parse(text);
  const std::string name = Utf8(file.filename());
  int errors = 0;
  for (const std::string& p : g->problems) {
    c.out += std::format("오류 {}: {}\n", name, p);
    ++errors;
  }
  if (c.Has("fix") && errors) {
    const std::vector<std::string> log = g->Repair();
    for (const std::string& l : log) c.out += std::format("고침 {}: {}\n", name, l);
    if (!log.empty()) {
      std::error_code ec;
      const fs::path bak = fs::path(Utf8(file) + ".bak");
      if (!fs::exists(bak, ec)) fs::copy_file(file, bak, ec);
      std::ofstream o(file, std::ios::binary | std::ios::trunc);
      const std::string out = g->Write();
      o.write(out.data(), (std::streamsize)out.size());
      c.out += std::format("{}: {}곳을 고쳤고 원본은 {}로 남겼습니다\n", name, log.size(), Utf8(bak.filename()));
    }
    int left = 0;
    for (const GraphNode& n : g->nodes) left += !n.error.empty();
    if (left) c.out += std::format("{}: 자동으로 못 고치는 노드 {}개가 남았습니다 (읽을 수 없는 줄·잘못된 식은 에디터에서 빨갛게 보입니다)\n", name, left);
    return left ? 1 : 0;
  }
  if (!errors) c.out += std::format("{}: 문제 없음 (노드 {}개)\n", name, g->nodes.size());
  return errors ? 1 : 0;
}

int CmdValidate(Ctx& c) {
  if (!c.pos.empty() && c.pos[0].size() > 6 && c.pos[0].ends_with(".graph")) return CmdValidateGraph(c);
  Project pr;
  if (!Load(c, pr, c.pos.empty() ? "" : c.pos[0])) return 1;
  int errors = 0, warnings = 0;
  const std::string scene = Utf8(fs::relative(pr.scenePath, pr.root));
  // line numbers of objects in the file, for "file:line" messages
  std::map<std::string, int> lineOf;
  {
    std::ifstream in(pr.scenePath, std::ios::binary);
    int n = 0;
    for (std::string l; std::getline(in, l);) {
      ++n;
      if (yyjson_doc* d = yyjson_read(l.data(), l.size(), 0)) {
        if (const char* id = yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(d), "id"))) lineOf[id] = n;
        yyjson_doc_free(d);
      }
    }
  }
  const std::set<std::string> scripts = ProjectScriptNames(Utf8(pr.root)); // the project's own behaviours load at Play: not unknown
  for (const std::string& w : pr.warnings) {
    if (const std::string type = UnknownComponentName(w); !type.empty() && scripts.count(type)) continue;
    c.out += std::format("경고 {}: {}\n", scene, w);
    ++warnings;
  }
  const fs::path assetsDir = pr.root / "Assets";
  AssetDatabase db;
  const bool haveAssets = fs::exists(assetsDir) && db.Open(Utf8(assetsDir), nullptr, Utf8(pr.root / ".cache" / "assetdb.jsonl"));
  std::set<std::string> tokens; // every name an asset can be referred to by
  if (haveAssets)
    for (const AssetRecord* r : db.All())
      for (const std::string& t : RefTokens(*r)) tokens.insert(t);
  static const std::set<std::string> builtinMeshes = {"plane", "cube", "sphere", "cylinder", "cone"};
  Walk(pr.scene, [&](SceneObject& o, int, const std::string& path) {
    const std::string where = std::format("{}:{} {}", scene, lineOf.count(o.id) ? lineOf[o.id] : 0, path);
    if (Component* mr = o.Find("MeshRenderer")) {
      std::string mesh, mat;
      Registry::Get(mr->data, *mr->type, "mesh", mesh);
      Registry::Get(mr->data, *mr->type, "material", mat);
      auto unq = [](std::string s) { return s.size() >= 2 && s.front() == '"' ? s.substr(1, s.size() - 2) : s; };
      mesh = unq(mesh);
      mat = unq(mat);
      const std::string stem = Lower(U8(mesh).stem().string());
      if (mesh.empty()) { c.out += std::format("경고 {} MeshRenderer.mesh → 비어 있음 → 메시를 정하세요\n", where); ++warnings; }
      else if (!tokens.count(mesh) && !builtinMeshes.count(stem)) {
        c.out += std::format("오류 {} MeshRenderer.mesh → '{}'가 프로젝트에 없음 → 에셋 경로를 확인하거나 Plane·Cube·Sphere·Cylinder·Cone 중 하나를 쓰세요\n", where, mesh);
        ++errors;
      }
      if (!mat.empty() && mat.rfind("bdg:", 0) != 0 && !tokens.count(mat)) {
        c.out += std::format("경고 {} MeshRenderer.material → '{}' 머티리얼 에셋이 없음 → 이름 규칙 색으로 그려짐\n", where, mat);
        ++warnings;
      }
    }
  });
  if (haveAssets) {
    for (const std::string& m : db.OrphanMetas()) {
      c.out += std::format("경고 Assets/{} → 짝 잃은 .meta(원본이 없음) → 원본을 되돌리거나 .meta를 지우세요\n", m);
      ++warnings;
    }
    AssetRules rules;
    std::string rerr;
    if (!rules.Load(pr.root / "ProjectSettings" / "AssetRules.json", &rerr)) { c.out += "오류 " + rerr + "\n"; ++errors; }
    AssetRuleChecker checker;
    for (const AssetIssue& is : checker.Check(db, rules)) {
      c.out += std::format("경고 Assets/{} → {}\n", is.path, is.message);
      ++warnings;
    }
  }
  c.out += std::format("{}: 오류 {}, 경고 {}\n", errors ? "실패" : "통과", errors, warnings);
  return errors ? 1 : 0;
}

int CmdRefs(Ctx& c, bool unused) {
  const fs::path root = ProjectRoot(c), assetsDir = root / "Assets";
  AssetDatabase db;
  if (!fs::exists(assetsDir) || !db.Open(Utf8(assetsDir), nullptr, Utf8(root / ".cache" / "assetdb.jsonl"))) {
    c.err += std::format("오류: 에셋 폴더가 없음: {}\n", Utf8(assetsDir));
    return 1;
  }
  std::vector<std::pair<std::string, std::string>> extra;
  std::error_code ec;
  for (auto& e : fs::directory_iterator(root / "Scenes", ec))
    if (e.path().extension() == ".scene") {
      std::ifstream in(e.path(), std::ios::binary);
      extra.emplace_back("Scenes/" + Utf8(e.path().filename()), std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
    }
  AssetRefIndex index;
  index.Build(db, extra);
  if (unused) {
    for (const std::string& p : index.Unused()) c.out += p + "\n";
    return 0;
  }
  if (c.pos.empty()) { c.err += "사용법: bdg refs <asset path>\n"; return 2; }
  const std::vector<AssetRef> refs = index.RefsTo(c.pos[0]);
  for (const AssetRef& r : refs) c.out += std::format("{}\t{}\t{}\n", r.from, r.where, r.token);
  c.out += std::format("{}곳\n", refs.size());
  return 0;
}

// bdg doctor [scene]: the project's health on one screen (convenience tools). Runs the scene / asset checks of
// `validate`, counts assets nothing refers to, and says what to do for each group. Exit code 1 only for errors.
int CmdDoctor(Ctx& c) {
  std::string vout, verr;
  Ctx sub{c.pos, c.opt, c.flags, vout, verr, c.cwd};
  const int rc = CmdValidate(sub);
  if (!verr.empty()) { c.err += verr; return rc ? rc : 1; }
  std::vector<std::string> sceneLines, assetLines;
  int errors = 0, warnings = 0;
  std::istringstream in(vout);
  for (std::string l; std::getline(in, l);) {
    const bool err = l.rfind("오류 ", 0) == 0, warn = l.rfind("경고 ", 0) == 0;
    if (!err && !warn) continue;
    (err ? errors : warnings)++;
    (l.find(" Assets/") != std::string::npos || l.rfind("경고 Assets/", 0) == 0 ? assetLines : sceneLines).push_back(l);
  }
  int unused = 0;
  {
    const fs::path root = ProjectRoot(c), assetsDir = root / "Assets";
    AssetDatabase db;
    if (fs::exists(assetsDir) && db.Open(Utf8(assetsDir), nullptr, Utf8(root / ".cache" / "assetdb.jsonl"))) {
      std::vector<std::pair<std::string, std::string>> extra;
      std::error_code ec;
      for (auto& e : fs::directory_iterator(root / "Scenes", ec))
        if (e.path().extension() == ".scene") {
          std::ifstream sin(e.path(), std::ios::binary);
          extra.emplace_back("Scenes/" + Utf8(e.path().filename()), std::string((std::istreambuf_iterator<char>(sin)), std::istreambuf_iterator<char>()));
        }
      AssetRefIndex index;
      index.Build(db, extra);
      unused = (int)index.Unused().size();
    }
  }
  auto section = [&](const char* title, const std::vector<std::string>& lines, const char* todo) {
    c.out += std::format("[{}] {}\n", title, lines.empty() ? "이상 없음" : std::format("{}건 → {}", lines.size(), todo));
    const size_t shown = c.Has("all") ? lines.size() : 5; // --all: every line (the editor's Problems tab reads them)
    for (size_t i = 0; i < lines.size() && i < shown; ++i) c.out += "  " + lines[i] + "\n";
    if (lines.size() > shown) c.out += std::format("  … 그 밖에 {}건 (bdg validate로 모두 보기)\n", lines.size() - 5);
  };
  c.out += "프로젝트 상태 점검\n";
  section("장면과 참조", sceneLines, "에셋 경로를 고치거나 빠진 에셋을 넣으세요 (Problems 탭의 고치기 버튼도 됩니다)");
  section("에셋 규칙·라이선스·큰 텍스처", assetLines, "Project 패널의 '규칙' 보기에서 확인하고 고치세요");
  c.out += std::format("[안 쓰는 에셋] {}\n", unused == 0 ? "이상 없음" : std::format("{}개 → bdg unused로 목록을 보고 지우세요", unused));
  c.out += std::format("결과: {} (오류 {}, 경고 {}, 안 쓰는 에셋 {})\n", errors ? "고칠 것 있음" : warnings || unused ? "주의" : "양호", errors, warnings, unused);
  return errors ? 1 : 0;
}

// Graph nodes from reflection (E-8): bdg nodes [filter]
int CmdNodes(Ctx& c) {
  const auto lib = BuildGraphNodeLibrary(c.pos.empty() ? "" : c.pos[0]);
  for (const GraphNodeDesc& n : lib) {
    const char* kind = n.kind == GraphNodeDesc::Kind::Call ? "call" : n.kind == GraphNodeDesc::Kind::Pure ? "pure"
                     : n.kind == GraphNodeDesc::Kind::Get ? "get" : "set";
    c.out += std::format("{:<5} {}\n", kind, n.Signature());
  }
  c.out += std::format("{} nodes\n", lib.size());
  return 0;
}

// bdg call <target> <Node.Id> [args...]: runs a node like the Graph will (calls and sets are undoable commands)
int CmdCall(Ctx& c) {
  if (c.pos.size() < 2) { c.err += "사용법: bdg call <target> <Component.Function | Component.Set field | ...> [인자...]\n"; return 2; }
  Project pr;
  if (!Load(c, pr, "")) return 1;
  const auto lib = BuildGraphNodeLibrary();
  const GraphNodeDesc* node = FindGraphNode(lib, c.pos[1]);
  if (!node) { c.err += std::format("오류: 노드 '{}'가 없음 → `bdg nodes {}`로 찾아보세요\n", c.pos[1], c.pos[1]); return 1; }
  std::vector<std::string> args;
  for (size_t i = 2; i < c.pos.size(); ++i) args.push_back(ToJsonValue(c.pos[i]));
  const std::string before = WriteSceneText(pr.scene, pr.sceneName);
  CommandBus ownBus(pr.scene);
  CommandBus& bus = g_live ? *g_live->bus : ownBus;
  std::string result, error;
  if (!RunGraphNode(bus, pr.scene, *node, c.pos[0], args, &result, &error)) { c.err += "오류: " + error + "\n"; return 1; }
  if (!result.empty()) c.out += result + "\n";
  const bool changes = node->kind == GraphNodeDesc::Kind::Call || node->kind == GraphNodeDesc::Kind::Set;
  return !changes || Save(c, pr, bus, before) ? 0 : 1;
}

// bdg csharp-bindings <file>: C# classes for the reflected components (4-1); rewrites only when the text changed
int CmdCSharpBindings(Ctx& c) {
  const std::string text = GenerateCSharpBindings();
  if (c.pos.empty()) { c.out += text; return 0; }
  const fs::path out = U8(c.pos[0]).is_absolute() ? U8(c.pos[0]) : c.cwd / U8(c.pos[0]);
  std::string old;
  if (std::ifstream in(out, std::ios::binary); in) old.assign(std::istreambuf_iterator<char>(in), {});
  if (old == text) return 0;
  std::error_code ec;
  if (out.has_parent_path()) fs::create_directories(out.parent_path(), ec);
  std::ofstream f(out, std::ios::binary);
  if (!(f << text)) { c.err += std::format("오류: 쓸 수 없음: {}\n", Utf8(out)); return 1; }
  return 0;
}

// bdg table import <file.csv> [out.table.jsonl] | export <table> [out.csv] | check <table> (data tables, 4-4d)
int CmdTable(Ctx& c) {
  if (c.pos.size() < 2 || (c.pos[0] != "import" && c.pos[0] != "export" && c.pos[0] != "check")) {
    c.err += "사용법: bdg table import <파일.csv> [출력.table.jsonl] | export <파일.table.jsonl> [출력.csv] | check <파일>\n";
    return 2;
  }
  const fs::path in = U8(c.pos[1]).is_absolute() ? U8(c.pos[1]) : c.cwd / U8(c.pos[1]);
  std::string text;
  if (!ReadTextU8(Utf8(in), text)) { c.err += std::format("오류: 읽을 수 없음: {}\n", Utf8(in)); return 1; }
  DataTable t;
  std::string stem = Utf8(in.filename());
  for (const char* ext : {".table.jsonl", ".csv"})
    if (stem.size() > std::strlen(ext) && stem.ends_with(ext)) stem.resize(stem.size() - std::strlen(ext));
  t.name = stem;
  std::vector<std::string> problems;
  std::string why;
  const bool csv = Utf8(in).ends_with(".csv");
  if (!(csv ? ImportCsv(text, t, &why, &problems) : ParseDataTable(text, t, &problems))) {
    c.err += std::format("오류: {}: {}\n", Utf8(in), why.empty() ? "표가 아님" : why);
    return 1;
  }
  for (const std::string& p : problems) c.err += std::format("경고: {}\n", p);
  if (c.pos[0] == "check") {
    c.out += std::format("{}: 행 {}개, 열 {}개 (키 {}), 문제 {}개\n", t.name, t.rows.size(), t.columns.size(), t.key, problems.size());
    return problems.empty() ? 0 : 1;
  }
  const std::string result = c.pos[0] == "import" ? WriteDataTable(t) : ExportCsv(t);
  fs::path out = c.pos.size() > 2 ? (U8(c.pos[2]).is_absolute() ? U8(c.pos[2]) : c.cwd / U8(c.pos[2]))
                                  : in.parent_path() / U8(t.name + (c.pos[0] == "import" ? ".table.jsonl" : ".csv"));
  std::error_code ec;
  if (out.has_parent_path()) fs::create_directories(out.parent_path(), ec);
  std::ofstream f(out, std::ios::binary);
  if (!(f << result)) { c.err += std::format("오류: 쓸 수 없음: {}\n", Utf8(out)); return 1; }
  c.out += std::format("{} -> {} (행 {}개)\n", Utf8(in), Utf8(out), t.rows.size());
  return 0;
}

// bdg build [--check] [--out <dir>] [--config Debug|Development|Shipping] [--zip] [--scripts a.dll;b.dll] [--platform windows|web] (7-4, 7-4b)
int CmdBuild(Ctx& c) {
  BuildOptions o;
  o.project = Utf8(ProjectRoot(c));
  o.output = c.Opt("out");
  o.config = c.Opt("config");
  o.playerExe = c.Opt("player");
  o.platform = c.Opt("platform");
  o.webPlayer = c.Opt("web-player");
  if (c.Has("zip")) o.zip = 1;
  const std::string scripts = c.Opt("scripts"); // kept alive: the view below reads it (a temporary dangled)
  for (std::string_view rest = scripts; !rest.empty();) {
    const size_t semi = rest.find(';');
    if (semi != 0) o.scriptDlls.emplace_back(rest.substr(0, semi));
    rest = semi == std::string_view::npos ? std::string_view() : rest.substr(semi + 1);
  }
  const bool check = c.Has("check");
  const BuildResult r = check ? CheckBuild(o) : BuildGame(o);
  for (const BuildProblem& p : r.problems) c.out += p.Line() + "\n";
  if (!r.ok) {
    c.out += std::format("빌드 {}: 오류 {}개, 경고 {}개 (위의 줄마다 원인과 고치는 법)\n", check ? "검사 실패" : "실패", r.Errors(), r.Warnings());
    return 1;
  }
  if (check) c.out += std::format("검사 통과: 오류 0개, 경고 {}개 → bdg build로 빌드하세요 (출력: {})\n", r.Warnings(), r.outDir);
  else
    c.out += std::format("빌드 완료: {} (파일 {}개, game.bpak {:.1f} MB, 경고 {}개)\n보고서: {}\n{}", r.exePath, r.files, r.pakBytes / (1024.0 * 1024.0),
                         r.Warnings(), r.reportPath, r.zipPath.empty() ? std::string() : "zip: " + r.zipPath + "\n");
  return 0;
}

// bdg serve <folder> [--port N]: a local web server for a web build (bdg build --platform web). Blocks until Ctrl+C.
int CmdServe(Ctx& c) {
  if (c.pos.empty()) {
    c.err += "사용법: bdg serve <웹 빌드 폴더> [--port 8080]  (bdg build --platform web 의 출력 폴더를 이 PC에서만 열어 보는 서버)\n";
    return 2;
  }
  const fs::path dir = U8(c.pos[0]).is_absolute() ? U8(c.pos[0]) : c.cwd / U8(c.pos[0]);
  int port = 8080;
  if (const std::string p = c.Opt("port"); !p.empty()) port = std::atoi(p.c_str());
  if (port < 1 || port > 65535) { c.err += "오류: --port는 1~65535\n"; return 2; }
  std::string log, error;
  const int rc = bdg::ServeFolder(Utf8(dir), port, log, error);
  if (rc != 0) c.err += "오류: " + error + "\n";
  return rc;
}

// bdg sdk <folder> (4-6): the game C++ module SDK. Headers only: a module talks to the engine through the function
// table it is handed at load (bdg/bdg_module.h), so there is no engine library to link and nothing of the engine
// is rebuilt. Also a CMakeLists.txt for IDEs and an example module.
int CmdSdk(Ctx& c) {
  if (c.pos.empty()) {
    c.err += "사용법: bdg sdk <폴더>  (게임 C++ 모듈용 SDK: include/bdg, CMakeLists.txt, 예제)\n";
    return 2;
  }
  const std::string inc = NativeSdkInclude();
  if (inc.empty()) {
    c.err += "오류: SDK 헤더(bdg/game.h)를 찾지 못했습니다 → 엔진 폴더에서 실행하거나 BDG_SDK를 지정하세요\n";
    return 1;
  }
  const fs::path out = U8(c.pos[0]).is_absolute() ? U8(c.pos[0]) : c.cwd / U8(c.pos[0]);
  std::error_code ec;
  fs::create_directories(out / "include" / "bdg", ec);
  int files = 0;
  for (const char* h : {"bdg_module.h", "game.h"})
    if (fs::copy_file(U8(inc) / "bdg" / h, out / "include" / "bdg" / h, fs::copy_options::overwrite_existing, ec)) ++files;
  std::ofstream(out / "CMakeLists.txt", std::ios::binary)
      << "# Bidulgi Engine game C++ module SDK (bdg sdk). The editor builds <project>/Native/<Module>/ by itself;\n"
         "# this file is for IDEs: cmake -S . -B build -DBDG_PROJECT=<project folder>\n"
         "cmake_minimum_required(VERSION 3.20)\nproject(BidulgiModules CXX)\n"
         "set(BDG_PROJECT \"${CMAKE_CURRENT_LIST_DIR}/Example\" CACHE PATH \"the game project folder\")\n"
         "file(GLOB modules LIST_DIRECTORIES true \"${BDG_PROJECT}/Native/*\")\n"
         "foreach(dir ${modules})\n  if(IS_DIRECTORY ${dir})\n    get_filename_component(name ${dir} NAME)\n"
         "    file(GLOB_RECURSE src CONFIGURE_DEPENDS \"${dir}/*.cpp\")\n    add_library(${name} SHARED ${src})\n"
         "    target_include_directories(${name} PRIVATE \"${CMAKE_CURRENT_LIST_DIR}/include\" ${dir})\n"
         "    target_compile_features(${name} PRIVATE cxx_std_20)\n    if(MSVC)\n      target_compile_options(${name} PRIVATE /W4 /utf-8)\n    endif()\n"
         "  endif()\nendforeach()\n";
  CreateNativeModule(Utf8(out / "Example"), "Spinner");
  c.out += std::format("SDK: {} (헤더 {}개, 엔진 라이브러리 없음: 모듈은 로드될 때 받는 함수 표로 엔진을 부릅니다)\n"
                       "예제 모듈: {}\n프로젝트의 Native/<이름>/ 폴더에 .cpp를 두면 에디터가 저장할 때마다 빌드해 실행 중에 바꿉니다\n",
                       Utf8(out), files, Utf8(out / "Example" / "Native" / "Spinner"));
  return files == 2 ? 0 : 1;
}

// bdg native build [--clean] (4-6): builds every module in <project>/Native like the editor does, with times.
int CmdNative(Ctx& c) {
  const std::string sub = c.pos.empty() ? "build" : c.pos[0];
  if (sub != "build") {
    c.err += "사용법: bdg native build [--project <폴더>] [--clean]\n";
    return 2;
  }
  const fs::path root = ProjectRoot(c), cache = root / ".cache" / "Native";
  std::error_code ec;
  if (c.Has("clean")) fs::remove_all(cache / "obj", ec);
  std::vector<fs::path> mods;
  for (const auto& d : fs::directory_iterator(root / "Native", ec))
    if (d.is_directory(ec)) mods.push_back(d.path());
  if (mods.empty()) {
    c.out += std::format("C++ 모듈 없음: {}\n", Utf8(root / "Native"));
    return 0;
  }
  const auto t0 = std::chrono::steady_clock::now();
  std::vector<std::string> env;
  std::string why;
  const std::string inc = NativeSdkInclude();
  if (inc.empty() || !NativeToolchain(Utf8(cache), env, &why)) {
    c.err += std::format("오류: C++ 모듈을 빌드할 수 없습니다: {}\n", inc.empty() ? std::string("SDK 헤더 없음") : why);
    return 1;
  }
  const double toolMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  int failed = 0;
  std::sort(mods.begin(), mods.end());
  for (const fs::path& m : mods) {
    const NativeBuildResult r = BuildNativeModule(Utf8(m), Utf8(cache), inc, env);
    c.out += std::format("{} {}: {:.2f}초, 파일 {}개 컴파일\n", r.ok ? "빌드됨" : "실패", Utf8(m.filename()), r.ms / 1000.0, r.compiled);
    if (!r.ok) {
      ++failed;
      for (const std::string& e : r.errors) c.err += e + "\n";
      if (r.errors.empty()) c.err += r.output.substr(0, 400) + "\n";
    }
  }
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  c.out += std::format("C++ 모듈 {}개{}: 전체 {:.2f}초 (컴파일러 준비 {:.2f}초)\n", mods.size(), c.Has("clean") ? " 클린 빌드" : "", ms / 1000.0, toolMs / 1000.0);
  return failed ? 1 : 0;
}

// bdg pkg add|remove|update|install|list|embed|why|pack (packages, Docs/features/packages.md)
int CmdPkg(Ctx& c) {
  const std::string sub = c.pos.empty() ? "" : c.pos[0];
  std::vector<std::string> rest(c.pos.size() > 1 ? c.pos.begin() + 1 : c.pos.end(), c.pos.end());
  PackageOptions o;
  o.offline = c.Has("offline");
  PackageManager pm(Utf8(ProjectRoot(c)), o);
  PackageResult r;
  if (sub == "add" && !rest.empty()) {
    std::string spec = rest[0];
    std::error_code ec; // a path given relative to where bdg runs
    if (spec.find("://") == std::string::npos && spec.rfind("git+", 0) != 0 && fs::exists(c.cwd / U8(spec), ec)) spec = Utf8(c.cwd / U8(spec));
    r = pm.Add(spec, c.Opt("registry"));
  } else if (sub == "remove" && rest.size() == 1) r = pm.Remove(rest[0]);
  else if (sub == "update") r = pm.Update(rest);
  else if (sub == "install") r = pm.Install();
  else if (sub == "list") r = pm.List();
  else if (sub == "embed" && rest.size() == 1) r = pm.Embed(rest[0]);
  else if (sub == "why" && rest.size() == 1) {
    r = pm.List();
    bool found = false;
    for (const ResolvedPackage& p : r.packages)
      if (p.name == rest[0]) {
        found = true;
        r.lines = {std::format("{} {} ({}) — 필요로 하는 곳: {}", p.name, p.version, p.spec, p.requiredBy.empty() ? std::string("없음") : [&] {
                     std::string s;
                     for (const std::string& b : p.requiredBy) s += (s.empty() ? "" : ", ") + b;
                     return s;
                   }())};
      }
    if (!found) {
      r.ok = false;
      r.error = rest[0] + "은(는) lock.json에 없음";
    }
  } else if (sub == "pack") {
    const fs::path dir = rest.empty() ? c.cwd : (U8(rest[0]).is_absolute() ? U8(rest[0]) : c.cwd / U8(rest[0]));
    const std::string out = c.Opt("out");
    r = PackageManager::Pack(Utf8(dir), out.empty() ? out : Utf8(U8(out).is_absolute() ? U8(out) : c.cwd / U8(out)));
  } else {
    c.err += "사용법: bdg pkg add <폴더|.bdgpkg|git URL#태그|이름@범위> [--registry <index.json>] | remove <이름> | update [이름...] | install | list | "
             "embed <이름> | why <이름> | pack [폴더] [--out 파일]   (--offline: 캐시만)\n";
    return 2;
  }
  for (const std::string& l : r.lines) c.out += l + "\n";
  if (!r.ok) {
    c.err += "오류: " + r.error + (r.hint.empty() ? "" : " " + r.hint) + "\n";
    return 1;
  }
  return 0;
}

fs::path SelfDir();

// The folder of the project that holds `from`: that folder or a parent with a .bdgproject (like rustup finds a toolchain file).
fs::path ProjectFolderFor(const fs::path& from) {
  std::error_code ec;
  fs::path p = fs::absolute(from, ec);
  if (fs::is_regular_file(p, ec) && p.extension() == ".bdgproject") return p.parent_path();
  for (; !p.empty(); p = p.parent_path()) {
    ProjectFile pf;
    if (ReadProjectFile(Utf8(p), pf)) return p;
    if (p == p.parent_path()) break;
  }
  return {};
}

// bdg engine ...: the engines installed side by side (local only: downloading one needs a server).
int CmdEngine(Ctx& c) {
  EngineRegistry reg;
  const std::string sub = c.pos.empty() ? "list" : c.pos[0];
  if (sub == "list") {
    for (const InstalledEngine& e : reg.List()) c.out += std::format("{}{}  {}\n", e.version, e.current ? " (이 엔진)" : e.registered ? " (등록)" : "", e.folder);
    c.out += std::format("엔진 폴더: {}   (내려받기는 서버가 필요해 아직 지원하지 않습니다 — 가진 엔진은 bdg engine add <폴더>)\n", reg.Root());
    return 0;
  }
  if (sub == "add") {
    if (c.pos.size() < 2) { c.err += "사용법: bdg engine add <BidulgiEditor.exe가 있는 폴더> [--version 1.2.3]\n"; return 2; }
    std::string err;
    const fs::path dir = U8(c.pos[1]).is_absolute() ? U8(c.pos[1]) : c.cwd / U8(c.pos[1]);
    if (!reg.Add(Utf8(dir), c.Opt("version"), &err)) { c.err += "오류: " + err + "\n"; return 1; }
    c.out += std::format("등록했습니다: {}\n", Utf8(dir));
    return 0;
  }
  if (sub == "remove") {
    if (c.pos.size() < 2) { c.err += "사용법: bdg engine remove <버전>\n"; return 2; }
    std::string err;
    if (!reg.Remove(c.pos[1], &err)) { c.err += "오류: " + err + "\n"; return 1; }
    c.out += "등록을 뺐습니다 (파일은 그대로)\n";
    return 0;
  }
  if (sub == "which" || sub == "install") {
    const bool install = sub == "install";
    if (install && !c.Has("from-project")) { c.err += "사용법: bdg engine install --from-project [프로젝트 폴더]   (버전을 내려받으려면 서버가 필요해 아직 지원하지 않습니다)\n"; return 2; }
    const fs::path from = c.pos.size() > 1 ? (U8(c.pos[1]).is_absolute() ? U8(c.pos[1]) : c.cwd / U8(c.pos[1])) : c.cwd;
    const fs::path dir = ProjectFolderFor(from);
    ProjectFile pf;
    if (dir.empty() || !ReadProjectFile(Utf8(dir), pf)) { c.out += "프로젝트 파일(.bdgproject)이 없습니다: 이 엔진으로 엽니다\n"; return 0; }
    if (pf.engine.empty()) { c.out += std::format("{}: 엔진 버전이 기록되어 있지 않습니다: 이 엔진({})으로 엽니다\n", pf.name, CurrentEngineVersion()); return 0; }
    const OpenDecision d = DecideOpen(pf.engine, CurrentEngineVersion(), reg.List());
    c.out += std::format("{}: 엔진 {} — {}\n", pf.name, pf.engine, d.kind == OpenDecision::Kind::Launch ? d.editor : d.kind == OpenDecision::Kind::Open ? "이 엔진으로 엽니다" : d.message);
    if (install && (d.kind == OpenDecision::Kind::Choose || d.kind == OpenDecision::Kind::Blocked)) {
      c.err += std::format("오류: 엔진 {}가 설치되어 있지 않습니다 → 엔진을 내려받으려면 서버가 필요해 아직 지원하지 않습니다. 가진 엔진은 bdg engine add <폴더>\n", pf.engine);
      return 1;
    }
    return 0;
  }
  c.err += "사용법: bdg engine list | add <폴더> | remove <버전> | which [프로젝트] | install --from-project [프로젝트]\n";
  return 2;
}

// bdg open [folder | file.bdgproject]: the project's own engine opens it.
int CmdOpen(Ctx& c) {
  const fs::path from = c.pos.empty() ? c.cwd : (U8(c.pos[0]).is_absolute() ? U8(c.pos[0]) : c.cwd / U8(c.pos[0]));
  fs::path dir = ProjectFolderFor(from);
  std::error_code ec;
  if (dir.empty()) dir = fs::is_directory(from, ec) ? from : from.parent_path(); // no project file: as before
  if (!fs::is_directory(dir / "Assets", ec)) { c.err += std::format("오류: Assets 폴더가 있는 프로젝트가 아닙니다: {}\n", Utf8(dir)); return 1; }
  ProjectFile pf;
  EngineRegistry reg;
  OpenDecision d;
  if (ReadProjectFile(Utf8(dir), pf) && !pf.engine.empty()) d = DecideOpen(pf.engine, CurrentEngineVersion(), reg.List());
  fs::path editor = SelfDir() / "BidulgiEditor.exe";
  if (d.kind == OpenDecision::Kind::Launch) editor = U8(d.editor);
  if (d.kind == OpenDecision::Kind::Blocked) { c.err += "오류: " + d.message + "\n"; return 1; }
  if (d.kind == OpenDecision::Kind::Choose && !c.Has("force")) {
    c.err += "오류: " + d.message + " → 그래도 이 엔진으로 열려면 --force\n";
    return 1;
  }
  c.out += std::format("{} — 엔진 {}\n", Utf8(dir), d.kind == OpenDecision::Kind::Launch ? d.version : CurrentEngineVersion());
  if (c.Has("dry-run")) { c.out += "(--dry-run: 편집기를 시작하지 않았습니다) " + Utf8(editor) + "\n"; return 0; }
  if (!fs::exists(editor, ec)) { c.err += std::format("오류: 편집기를 찾지 못함: {}\n", Utf8(editor)); return 1; }
  std::wstring cmdline = L"\"" + editor.wstring() + L"\" --project \"" + dir.wstring() + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof si;
  PROCESS_INFORMATION pi{};
  if (!CreateProcessW(editor.c_str(), cmdline.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si, &pi)) { c.err += "오류: 편집기를 시작하지 못함\n"; return 1; }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return 0;
}

int CmdNew(Ctx& c) {
  if (c.pos.empty()) { c.err += "사용법: bdg new <dir> [--template basic3d|basic2d|empty|fps|platformer2d|thirdperson|arena|webrunner|pixelhop] [--name 게임 이름] [--multiplayer]\n"; return 2; }
  const bool multiplayer = c.Has("multiplayer"); // N-5 "멀티플레이 기본"
  if (const std::string game = c.Opt("template"); IsGameTemplate(game)) { // a playable game (templates, §4)
    if (multiplayer) { c.err += "오류: --multiplayer는 basic3d, basic2d, empty 템플릿에서 씁니다 (멀티플레이 게임은 --template arena)\n"; return 2; }
    TemplateResult r;
    std::string error;
    const fs::path at = U8(c.pos[0]).is_absolute() ? U8(c.pos[0]) : c.cwd / U8(c.pos[0]);
    if (!CreateFromTemplate(game, Utf8(at), c.Opt("name"), r, &error)) { c.err += "오류: " + error + "\n"; return 1; }
    c.out += std::format("새 게임 프로젝트 ({}): {} — 파일 {}개\n", game, Utf8(at), r.files.size());
    if (r.scriptsBuilt) c.out += "C# 스크립트 빌드됨 (.cache/Scripts). 에디터에서 이 폴더를 열고 Play, 또는 bdg build.\n";
    else if (fs::exists(at / "Game.csproj")) c.out += "C# 스크립트를 빌드하지 못함 — 이 폴더에서 dotnet build Game.csproj\n" + r.scriptLog + "\n";
    else c.out += "Lua 게임: 에디터에서 이 폴더를 열고 Play, 또는 bdg build / bdg build --platform web\n";
    return 0;
  }
  SceneTemplate t = SceneTemplate::Basic3D;
  if (!ParseSceneTemplate(c.Opt("template", "basic3d"), t)) {
    std::string games;
    for (const GameTemplateInfo& g : GameTemplates()) games += ", " + g.name;
    c.err += "오류: 템플릿은 basic3d, basic2d, empty" + games + "\n";
    return 2;
  }
  const fs::path dir = U8(c.pos[0]).is_absolute() ? U8(c.pos[0]) : c.cwd / U8(c.pos[0]);
  std::error_code ec;
  if (fs::exists(dir / "Scenes" / "Main.scene", ec)) { c.err += std::format("오류: 이미 프로젝트가 있음: {}\n", Utf8(dir)); return 1; }
  for (const char* sub : {"Assets", "ProjectSettings", "Scenes"}) fs::create_directories(dir / sub, ec);
  std::string error;
  if (!WriteDefaultScene(Utf8(dir / "Scenes" / "Main.scene"), t, "Main", &error)) { c.err += "오류: " + error + "\n"; return 1; }
  if (!fs::exists(dir / ".gitignore")) std::ofstream(dir / ".gitignore", std::ios::binary) << ".cache/\nCaptures/\n";
  c.out += std::format("새 프로젝트 ({}): {}\n", SceneTemplateName(t), Utf8(dir));
  if (multiplayer) {
    TemplateResult r;
    if (!AddMultiplayerBasics(Utf8(dir), c.Opt("name"), r, &error)) { c.err += "오류: " + error + "\n"; return 1; }
    c.out += "멀티플레이 기본: Play가 리슨 서버 + 클라이언트 창 1개로 시작 (프로젝트 설정 → 멀티플레이)\n";
    if (r.scriptsBuilt) c.out += "C# 스크립트 빌드됨 (.cache/Scripts).\n";
    else c.out += "C# 스크립트를 빌드하지 못함 — 이 폴더에서 dotnet build Game.csproj\n" + r.scriptLog + "\n";
  }
  return 0;
}

// AI-1: `bdg shot` - the editor opened on a scene, pictures written, the paths printed. The editor exe next to bdg
// renders (bdg has no GPU context); existing switches do the work: BDG_SCREENSHOT (the whole editor window on the
// last frame), BDG_SCENE_CAMERA (the Scene view camera), BDG_RENDER_COMPARE (one picture of the Scene view per camera
// bookmark), BDG_QUALITY (tier).
fs::path SelfDir() {
#ifdef _WIN32
  wchar_t buf[MAX_PATH * 4];
  const DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)std::size(buf));
  if (n > 0 && n < std::size(buf)) return fs::path(std::wstring(buf, n)).parent_path();
#endif
  return fs::current_path();
}

// Runs exe in dir with extra environment variables; waits up to timeoutSec. Returns the exit code (-1: not started,
// -2: timed out and stopped).
int RunWithEnv(const fs::path& exe, const std::vector<std::string>& args, const fs::path& dir,
               const std::vector<std::pair<std::string, std::string>>& env, int timeoutSec) {
#ifdef _WIN32
  struct Saved { std::wstring key, value; bool had; };
  std::vector<Saved> saved;
  for (const auto& [k, v] : env) {
    const std::wstring wk = U8(k).wstring();
    wchar_t old[4096];
    const DWORD n = GetEnvironmentVariableW(wk.c_str(), old, (DWORD)std::size(old));
    const bool had = n > 0 && n < std::size(old);
    saved.push_back({wk, had ? std::wstring(old, n) : std::wstring(), had});
    SetEnvironmentVariableW(wk.c_str(), U8(v).wstring().c_str());
  }
  std::wstring cmd = L"\"" + exe.wstring() + L"\"";
  for (const std::string& a : args) cmd += L" \"" + U8(a).wstring() + L"\"";
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessW(exe.wstring().c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr,
                                 dir.wstring().c_str(), &si, &pi);
  for (const Saved& sv : saved) SetEnvironmentVariableW(sv.key.c_str(), sv.had ? sv.value.c_str() : nullptr);
  if (!ok) return -1;
  int code = -2;
  if (WaitForSingleObject(pi.hProcess, (DWORD)timeoutSec * 1000) == WAIT_OBJECT_0) {
    DWORD c = 0;
    GetExitCodeProcess(pi.hProcess, &c);
    code = (int)c;
  } else {
    TerminateProcess(pi.hProcess, 1);
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return code;
#else
  (void)exe, (void)args, (void)dir, (void)env, (void)timeoutSec;
  return -1;
#endif
}

int CmdShot(Ctx& c) {
  const fs::path root = ProjectRoot(c);
  const fs::path scene = ScenePath(c, root, c.pos.empty() ? std::string() : c.pos[0]);
  std::error_code ec;
  if (!fs::exists(scene, ec)) { c.err += std::format("오류: 장면이 없음: {}\n", Utf8(scene)); return 1; }
  const fs::path editor = SelfDir() / "BidulgiEditor.exe";
  if (!fs::exists(editor, ec)) { c.err += std::format("오류: 에디터를 찾지 못함: {} (bdg.exe 옆)\n", Utf8(editor)); return 1; }
  const bool bookmarks = c.Has("bookmarks");
  const std::string outOpt = c.Opt("out");
  const fs::path out = outOpt.empty() ? root / ".cache" / "shots" : (U8(outOpt).is_absolute() ? U8(outOpt) : c.cwd / U8(outOpt));
  fs::create_directories(out, ec);
  // Paths go to the editor relative to the project folder (its working folder) when they are inside it: the editor
  // reads variables with getenv, in the system code page, which cannot spell a Korean folder on an English Windows.
  auto forEditor = [&](const fs::path& p) {
    std::error_code e2;
    const fs::path r = fs::relative(p, root, e2);
    return Utf8(!e2 && !r.empty() && *r.begin() != ".." ? r : p);
  };
  std::vector<std::pair<std::string, std::string>> env{{"BDG_SCENE_FILE", forEditor(scene)}};
  if (fs::exists(root / "Assets", ec)) env.push_back({"BDG_ASSETS", "Assets"});
  if (!c.Opt("quality").empty()) env.push_back({"BDG_QUALITY", c.Opt("quality")});
  if (!c.Opt("camera").empty()) env.push_back({"BDG_SCENE_CAMERA", c.Opt("camera")});
  if (!c.Opt("set").empty()) env.push_back({"BDG_QUALITY_SET", c.Opt("set")});
  const fs::path base = root / ".cache" / "shot-base";
  const fs::path picture = out / U8(Utf8(scene.stem()) + ".png");
  const int frames = std::atoi(c.Opt("frames", bookmarks ? "44" : "30").c_str());
  if (bookmarks) {
    fs::remove_all(base, ec); // fresh baselines each time: every bookmark gets a picture
    for (int slot = 1; slot <= 9; ++slot) fs::remove(out / std::format("{}.png", slot), ec);
    env.push_back({"BDG_RENDER_COMPARE", forEditor(base)});
    env.push_back({"BDG_COMPARE_OUT", forEditor(out)});
  } else {
    fs::remove(picture, ec);
    env.push_back({"BDG_SCREENSHOT", forEditor(picture)});
  }
  const int code = RunWithEnv(editor, {"--frames", std::to_string(std::max(frames, 6))}, root, env, 300);
  if (bookmarks) fs::remove_all(base, ec);
  if (code != 0) { c.err += std::format("오류: 에디터가 코드 {}로 끝남 (로그: {})\n", code, Utf8(root / "Bidulgi.log")); return 1; }
  std::vector<std::string> files;
  if (bookmarks) {
    for (int slot = 1; slot <= 9; ++slot)
      if (fs::exists(out / std::format("{}.png", slot), ec)) files.push_back(Utf8(out / std::format("{}.png", slot)));
    if (files.empty()) { c.err += "오류: 카메라 북마크가 없음 (장면에 CameraBookmark를 넣거나 --bookmarks 없이)\n"; return 1; }
  } else if (fs::exists(picture, ec)) {
    files.push_back(Utf8(picture));
  } else {
    c.err += std::format("오류: 사진이 저장되지 않음 (로그: {})\n", Utf8(root / "Bidulgi.log"));
    return 1;
  }
  for (const std::string& f : files) c.out += f + "\n";
  return 0;
}

// One scripted editor check (BDG_*_TEST) in the project: the editor runs it with --frames and the result lines
// ("... test: a=1 b=1", probe lines, errors) are printed. Exit 0 when the editor ended well and a result line came.
int CmdCheck(Ctx& c) {
  if (c.pos.empty() || c.pos[0].rfind("BDG_", 0) != 0 || !c.pos[0].ends_with("_TEST")) {
    c.err += "사용법: bdg check <BDG_..._TEST> [--frames N] [--env 이름=값]...\n";
    return 2;
  }
  const fs::path root = ProjectRoot(c);
  const fs::path editor = SelfDir() / "BidulgiEditor.exe";
  std::error_code ec;
  if (!fs::exists(editor, ec)) { c.err += std::format("오류: 에디터를 찾지 못함: {} (bdg.exe 옆)\n", Utf8(editor)); return 1; }
  std::vector<std::pair<std::string, std::string>> env{{c.pos[0], "1"}, {"BDG_HIDDEN", "1"}};
  if (auto it = c.opt.find("env"); it != c.opt.end())
    for (const std::string& kv : it->second)
      if (const size_t eq = kv.find('='); eq != std::string::npos && eq > 0) env.push_back({kv.substr(0, eq), kv.substr(eq + 1)});
  const fs::path log = root / "Bidulgi.log";
  fs::remove(log, ec);
  const std::string frames = c.Opt("frames", "120");
  const int code = RunWithEnv(editor, {"--frames", frames}, root, env, 900);
  std::ifstream in(log, std::ios::binary);
  std::string line;
  bool result = false;
  while (std::getline(in, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    const bool isResult = line.find(" test: ") != std::string::npos;
    if (isResult || line.find("probe: ") != std::string::npos || line.rfind("[error]", 0) == 0) c.out += line + "\n";
    result = result || isResult;
  }
  if (code != 0) { c.err += std::format("오류: 에디터가 코드 {}로 끝남 (로그: {})\n", code, Utf8(log)); return 1; }
  if (!result) { c.err += std::format("오류: {}의 결과 줄이 없음 → --frames를 늘리거나 필요한 환경 변수를 --env로 (로그: {})\n", c.pos[0], Utf8(log)); return 1; }
  return 0;
}

// bdg vfx view <effect>: the module stack of a .vfx, indented, in the order it runs (and what the parser complains about).
int CmdVfx(Ctx& c) {
  if (c.pos.size() < 2 || c.pos[0] != "view") {
    c.err += "사용법: bdg vfx view <이펙트 이름 | 파일.vfx> [--project <dir>]\n";
    return 2;
  }
  const auto project = c.opt.find("project");
  const fs::path base = project != c.opt.end() && !project->second.empty() ? (U8(project->second[0]).is_absolute() ? U8(project->second[0]) : c.cwd / U8(project->second[0])) : c.cwd;
  const std::string file = c.pos[1].ends_with(".vfx") ? c.pos[1] : c.pos[1] + ".vfx";
  std::error_code ec;
  fs::path found;
  for (const fs::path& at : {U8(file).is_absolute() ? U8(file) : c.cwd / U8(file), base / "Assets" / U8(file), base / U8(file)})
    if (fs::is_regular_file(at, ec)) { found = at; break; }
  if (found.empty())
    for (auto it = fs::recursive_directory_iterator(base / "Assets", fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
      if (it->is_regular_file(ec) && it->path().filename() == U8(file).filename()) { found = it->path(); break; }
  if (found.empty()) { c.err += std::format("오류: 이펙트를 찾을 수 없음: {} → Assets 안의 .vfx 이름이나 파일 경로를 주세요\n", c.pos[1]); return 1; }
  vfx::EffectDef d;
  std::vector<std::string> problems;
  std::string error;
  if (!vfx::LoadEffectFile(Utf8(found), d, &problems, &error)) { c.err += std::format("오류: {}: {}\n", Utf8(found), error); return 1; }
  c.out += std::format("{}  ({})\n", d.name.empty() ? Utf8(found.stem()) : d.name, Utf8(found.filename()));
  for (const vfx::EmitterDef& e : d.emitters) {
    c.out += std::format("  에미터 {}  max {} · {}s{}{}\n", e.name, e.max, e.duration, e.loop ? " 반복" : " 한 번", e.local ? " · local" : "");
    int stage = -1;
    for (const vfx::Module& m : e.modules) {
      if ((int)m.stage != stage) c.out += std::format("    {}\n", vfx::StageName(m.stage)), stage = (int)m.stage;
      const std::string line = vfx::ModuleLine(m);
      const size_t at = line.find(std::format("\"module\":\"{}\"", vfx::KindName(m.kind)));
      std::string rest = at == std::string::npos ? "" : line.substr(at + 11 + std::strlen(vfx::KindName(m.kind)));
      if (!rest.empty() && rest.back() == '}') rest.pop_back();
      if (!rest.empty() && rest.front() == ',') rest.erase(0, 1);
      c.out += std::format("      {}{}{}{}\n", m.enabled ? "" : "(끔) ", vfx::KindName(m.kind), rest.empty() ? "" : "  ", rest);
    }
  }
  for (const std::string& p : problems) c.out += std::format("경고: {}\n", p);
  return 0;
}

const char* kHelp =
    "bdg — 비둘기 엔진 명령줄 (에디터와 같은 명령 버스)\n"
    "  new <dir> [--template basic3d|empty|fps|platformer2d|thirdperson|arena|webrunner|pixelhop] [--name 게임 이름] [--multiplayer]   (fps, platformer2d, thirdperson, arena, webrunner, pixelhop = 바로 할 수 있는 게임 템플릿; webrunner는 Lua라서 웹으로도 나감; arena = 멀티플레이; --multiplayer = 기본 장면에 멀티플레이 기본)\n"
    "  view [scene] | outline [scene] | query <pattern> [-f pos,Health.hp] | schema [Type]\n"
    "  set <target> path=value ... [--dry-run] | add <id> [--name N] [--parent P] [--pos x,y,z] [--comp Type]\n"
    "  del <id>... | addcomp <id> <Type> | rmcomp <id> <Type>\n"
    "  doctor [scene] [--all]   (프로젝트 상태 점검: 깨진 참조, 에셋 규칙, 안 쓰는 에셋을 한 화면에; --all: 모든 줄)\n"
    "  validate [scene | 파일.graph [--fix]] | refs <asset> | unused   (--fix: 깨진 연결·겹친 id·순환 \"after\"를 고치고 원본은 .bak으로 남김)\n"
    "  csharp-bindings [file]  (C# 클래스 생성)\n"
    "  table import <csv> [out] | export <table.jsonl> [out] | check <file>  (데이터 테이블)\n"
    "  pkg add <폴더|.bdgpkg|git URL#태그|이름@범위> | remove | update | install | list | embed | why | pack  (패키지, --offline)\n"
    "  engine list | add <폴더> [--version 1.2.3] | remove <버전> | which [프로젝트] | install --from-project [프로젝트]   (엔진 버전 여러 개: 로컬만, 내려받기는 서버가 필요해 아직 없음)\n"
    "  open [폴더 | 파일.bdgproject] [--dry-run] [--force]   (프로젝트가 기록한 엔진 버전으로 편집기를 엶)\n"
    "  sdk <폴더>                       게임 C++ 모듈 SDK (헤더, CMakeLists.txt, 예제)\n"
    "  native build [--clean]           Native/의 C++ 모듈을 에디터처럼 빌드 (걸린 시간)\n"
    "  serve <웹 빌드 폴더> [--port 8080]  (웹 빌드를 이 PC에서 열어 보는 서버, 127.0.0.1만)\n"
    "  build [--check] [--out <dir>] [--config Debug|Development|Shipping] [--zip] [--scripts a.dll;b.dll] [--platform windows|web] [--web-player <dir>]  (게임 빌드; web: 브라우저용 폴더)\n"
    "  vfx view <이펙트 이름 | 파일.vfx>   (파티클 모듈 스택을 단계별로 보기)\n"
    "  nodes [filter] | call <target> <Component.Function | Component.Get x | Component.Set x> [인자...]\n"
    "  check <BDG_..._TEST> [--frames N] [--env 이름=값]...  (에디터 자동 검사 하나, 결과 줄 출력)\n"
    "  mcp [--project <dir>]  (MCP 서버: AI 에이전트가 stdio로 붙음 — Docs/features/mcp.md)\n"
    "  shot [scene] [--bookmarks] [--camera yaw,pitch,dist[,x,y,z]] [--quality 최소|낮음|보통|높음|최고] [--out <dir>] [--frames N]  (장면 사진, 파일 경로 출력)\n"
    "공통: --project <dir> --scene <이름 또는 경로> --json (결과·오류를 JSON 한 개로)\n";

} // namespace

static int Dispatch(Ctx& c, const std::string& cmd);

int RunCli(const std::vector<std::string>& args, std::string& out, std::string& err, const fs::path& cwd) {
  Ctx c{{}, {}, {}, out, err, cwd};
  if (args.empty() || args[0] == "help" || args[0] == "--help" || args[0] == "-h") {
    out += kHelp;
    return args.empty() ? 2 : 0;
  }
  for (size_t i = 1; i < args.size(); ++i) {
    const std::string& a = args[i];
    if (a == "--dry-run" || a == "--check" || a == "--zip" || a == "--bookmarks" || a == "--json" || a == "--offline" || a == "--fix" || a == "--clean" ||
        a == "--multiplayer" || a == "--all" || a == "--force" || a == "--from-project") c.flags.insert(a.substr(2));
    else if ((a.rfind("--", 0) == 0 || a == "-f") && i + 1 < args.size()) c.opt[a.substr(a[1] == '-' ? 2 : 1)].push_back(args[++i]);
    else c.pos.push_back(a);
  }
  const std::string& cmd = args[0];
  if (!c.Has("json")) return Dispatch(c, cmd);
  // AI-3 `--json`: one JSON object instead of text, for tools and agents. The command's text lines go to "output";
  // "오류:" lines become error.message, a line after an arrow (→) or starting with "힌트" becomes error.hint.
  std::string textOut, textErr;
  Ctx j{c.pos, c.opt, c.flags, textOut, textErr, c.cwd};
  const int code = Dispatch(j, cmd);
  auto lines = [](const std::string& t) {
    std::vector<std::string> v;
    size_t at = 0;
    while (at < t.size()) {
      size_t nl = t.find('\n', at);
      if (nl == std::string::npos) nl = t.size();
      std::string l = t.substr(at, nl - at);
      if (!l.empty() && l.back() == '\r') l.pop_back();
      if (!l.empty()) v.push_back(l);
      at = nl + 1;
    }
    return v;
  };
  yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
  yyjson_mut_val* root = yyjson_mut_obj(doc);
  yyjson_mut_doc_set_root(doc, root);
  yyjson_mut_obj_add_bool(doc, root, "ok", code == 0);
  yyjson_mut_obj_add_int(doc, root, "exit", code);
  yyjson_mut_obj_add_strcpy(doc, root, "command", cmd.c_str());
  yyjson_mut_val* arr = yyjson_mut_arr(doc);
  for (const std::string& l : lines(textOut)) yyjson_mut_arr_add_strcpy(doc, arr, l.c_str());
  yyjson_mut_obj_add_val(doc, root, "output", arr);
  if (code != 0 || !textErr.empty()) {
    std::string message, hint;
    std::vector<std::string> rest;
    for (const std::string& l : lines(textErr)) {
      if (message.empty() && l.rfind("오류: ", 0) == 0) message = l.substr(std::string("오류: ").size());
      else if (hint.empty() && (l.find("→") != std::string::npos || l.rfind("힌트", 0) == 0)) hint = l;
      else rest.push_back(l);
    }
    if (const size_t arrow = message.find(" → "); arrow != std::string::npos && hint.empty()) {
      hint = message.substr(arrow + std::string(" → ").size());
      message = message.substr(0, arrow);
    }
    if (message.empty() && !rest.empty()) { message = rest.front(); rest.erase(rest.begin()); }
    yyjson_mut_val* e = yyjson_mut_obj(doc);
    yyjson_mut_obj_add_strcpy(doc, e, "code", code == 2 ? "usage" : code == 0 ? "warning" : "failed");
    yyjson_mut_obj_add_strcpy(doc, e, "message", message.c_str());
    if (!hint.empty()) yyjson_mut_obj_add_strcpy(doc, e, "hint", hint.c_str());
    yyjson_mut_val* d = yyjson_mut_arr(doc);
    for (const std::string& l : rest) yyjson_mut_arr_add_strcpy(doc, d, l.c_str());
    yyjson_mut_obj_add_val(doc, e, "details", d);
    yyjson_mut_obj_add_val(doc, root, "error", e);
  }
  size_t len = 0;
  char* json = yyjson_mut_write(doc, 0, &len);
  if (json) {
    out += std::string(json, len) + "\n";
    std::free(json);
  }
  yyjson_mut_doc_free(doc);
  return code;
}

static int Dispatch(Ctx& c, const std::string& cmd) {
  std::string& out = c.out;
  std::string& err = c.err;
  if (cmd == "view") return CmdView(c);
  if (cmd == "outline") return CmdOutline(c);
  if (cmd == "query") return CmdQuery(c);
  if (cmd == "schema") return CmdSchema(c);
  if (cmd == "set") return CmdSet(c);
  if (cmd == "add") return CmdAdd(c);
  if (cmd == "del" || cmd == "addcomp" || cmd == "rmcomp") return CmdSimple(c, cmd.c_str());
  if (cmd == "validate") return CmdValidate(c);
  if (cmd == "doctor") return CmdDoctor(c);
  if (cmd == "refs") return CmdRefs(c, false);
  if (cmd == "unused") return CmdRefs(c, true);
  if (cmd == "new") {
    const int r = CmdNew(c);
    if (r == 0 && !c.pos.empty()) { // the project records the engine that made it (§2)
      const fs::path dir = U8(c.pos[0]).is_absolute() ? U8(c.pos[0]) : c.cwd / U8(c.pos[0]);
      WriteProjectFile(Utf8(dir), c.Opt("name"), CurrentEngineVersion());
    }
    return r;
  }
  if (cmd == "engine") return CmdEngine(c);
  if (cmd == "open") return CmdOpen(c);
  if (cmd == "nodes") return CmdNodes(c);
  if (cmd == "vfx") return CmdVfx(c);
  if (cmd == "call") return CmdCall(c);
  if (cmd == "csharp-bindings") return CmdCSharpBindings(c);
  if (cmd == "table") return CmdTable(c);
  if (cmd == "build") return CmdBuild(c);
  if (cmd == "pkg") return CmdPkg(c);
  if (cmd == "sdk") return CmdSdk(c);
  if (cmd == "native") return CmdNative(c);
  if (cmd == "serve") return CmdServe(c);
  if (cmd == "shot") return CmdShot(c);
  if (cmd == "check") return CmdCheck(c);
  err += std::format("오류: 모르는 명령 '{}'\n", cmd);
  out += kHelp;
  return 2;
}

int RunCliLive(const std::vector<std::string>& args, Scene& scene, CommandBus& bus, const std::string& sceneName, const std::string& scenePath,
               std::string& out, std::string& err, const fs::path& root) {
  std::vector<std::string> a = args;
  const bool dry = std::find(a.begin(), a.end(), "--dry-run") != a.end();
  const bool otherScene = std::find(a.begin(), a.end(), "--scene") != a.end();
  a.insert(a.end(), {"--project", Utf8(root), "--json"});
  if (otherScene) return RunCli(a, out, err, root); // another scene: its file
  Scene copy;
  CommandBus copyBus(copy);
  Live live{&scene, &bus, sceneName, scenePath};
  if (dry) { // a dry run changes a copy of the open scene
    ReadSceneText(copy, WriteSceneText(scene, sceneName));
    live.scene = &copy;
    live.bus = &copyBus;
  }
  g_live = &live;
  const int code = RunCli(a, out, err, root);
  g_live = nullptr;
  return code;
}

} // namespace bdg

void bdg_reflect_register_BidulgiEngine(); // generated by bdg_reflect() (CMakeLists.txt)

extern "C" int bdg_cli_main(int argc, const char* const* argv) {
  static bool registered = false;
  if (!registered) {
    bdg::SetLogForCommandLine(true); // stdout is the command's output; no Bidulgi.log in the project
    bdg_reflect_register_BidulgiEngine();
    registered = true;
  }
  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) args.emplace_back(argv[i] ? argv[i] : "");
  if (!args.empty() && args[0] == "mcp") return bdg::RunMcp(args, std::filesystem::current_path()); // stdout = protocol only
  std::string out, err;
  const int code = bdg::RunCli(args, out, err, std::filesystem::current_path());
  if (!out.empty()) std::fwrite(out.data(), 1, out.size(), stdout);
  if (!err.empty()) std::fwrite(err.data(), 1, err.size(), stderr);
  std::fflush(stdout);
  return code;
}

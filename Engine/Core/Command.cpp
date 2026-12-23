#include "Tasks/GameTasks.h"
#include "Core/Command.h"
#include "Spline/SplineCurve.h"
#include "Scene/Prefab.h"
#include "Core/Utf8Path.h"
#include "Scene/Components.h"
#define GLM_ENABLE_EXPERIMENTAL
#include <glm/gtx/matrix_decompose.hpp>
#include <yyjson.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <map>

namespace bdg {
namespace {
struct Registered { CommandBus::Handler apply; CommandBus::Labeler label; };
std::map<std::string, Registered>& Handlers() { // commands added by other modules (CommandBus::RegisterHandler)
  static std::map<std::string, Registered> handlers;
  return handlers;
}
std::string Q(const std::string& s) { return Registry::ToJson(&s, reflect::ValueTypeOf<std::string>()); }
bool Fail(std::string* error, std::string msg) {
  if (error) *error = std::move(msg);
  return false;
}

// Small reader over a command's args object.
struct Args {
  yyjson_doc* doc = nullptr;
  yyjson_val* root = nullptr;
  explicit Args(const std::string& json) {
    doc = yyjson_read(json.data(), json.size(), 0);
    root = doc ? yyjson_doc_get_root(doc) : nullptr;
    if (root && !yyjson_is_obj(root)) root = nullptr;
  }
  ~Args() { yyjson_doc_free(doc); }
  Args(const Args&) = delete;
  Args& operator=(const Args&) = delete;
  bool Ok() const { return root != nullptr; }
  yyjson_val* Get(const char* k) const { return root ? yyjson_obj_get(root, k) : nullptr; }
  std::string Str(const char* k, std::string fallback = {}) const {
    const char* s = yyjson_get_str(Get(k));
    return s ? s : fallback;
  }
  int Int(const char* k, int fallback) const {
    yyjson_val* v = Get(k);
    return yyjson_is_int(v) ? (int)yyjson_get_int(v) : fallback;
  }
  std::string Raw(const char* k) const { // JSON text of a member ("" if missing)
    yyjson_val* v = Get(k);
    if (!v) return {};
    char* s = yyjson_val_write(v, 0, nullptr);
    std::string out = s ? s : "";
    std::free(s);
    return out;
  }
};

std::string ComponentNames(const SceneObject& o) {
  std::string s;
  for (auto& c : o.components) s += (s.empty() ? "" : ", ") + c.type->name;
  return s.empty() ? "none" : s;
}
}

std::string Command::ToJson() const {
  std::string s = std::format("{{\"cmd\":{}", Q(name));
  if (!target.empty()) s += ",\"target\":" + Q(target);
  s += ",\"args\":" + (args.empty() ? std::string("{}") : args);
  s += ",\"source\":" + Q(source);
  if (time >= 0) s += std::format(",\"t\":{:.3f}", time);
  return s + "}";
}

double CommandBus::Now() const {
  if (clock) return clock();
  static const auto t0 = std::chrono::steady_clock::now();
  return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

// ---- The operations -------------------------------------------------------------------------
bool CommandBus::Apply(Command& cmd, Command& inv, std::string* error) {
  Args a(cmd.args.empty() ? "{}" : cmd.args);
  if (!a.Ok()) return Fail(error, std::format("{}: args must be a JSON object, got {}", cmd.name, cmd.args));
  inv = {};
  inv.source = cmd.source;
  inv.target = cmd.target;
  const std::string& n = cmd.name;

  if (n == "add") {
    if (yyjson_val* snap = a.Get("snapshot")) { // undo of del: recreate the whole subtree
      std::string json = a.Raw("snapshot");
      if (!scene_.Restore(json, error)) return false;
      cmd.target = yyjson_get_str(yyjson_obj_get(snap, "id")) ? yyjson_get_str(yyjson_obj_get(snap, "id")) : "";
    } else {
      std::string id = a.Str("id", cmd.target);
      std::string parent = a.Str("parent");
      if (!parent.empty() && !scene_.Find(parent)) return Fail(error, std::format("add: no parent object \"{}\"", parent));
      if (!id.empty() && scene_.Find(id)) return Fail(error, std::format("add: id \"{}\" is already used", id));
      SceneObject* o = scene_.Create(id, a.Str("name", "GameObject"), parent, a.Int("index", -1));
      if (!o) return Fail(error, "add: could not create the object");
      cmd.target = o->id;
      scene_.AddComponent(o->id, Transform::StaticType()); // every object has a place in the scene (queue 2-1)
      // Logged with the id it got, so a replay creates the same ids.
      cmd.args = std::format("{{\"name\":{},\"parent\":{},\"index\":{},\"id\":{}}}", Q(o->name), Q(parent),
                             scene_.IndexInParent(o->id), Q(o->id));
    }
    inv.name = "del";
    inv.target = cmd.target;
    return true;
  }

  if (n == "addprefab") { // a prefab instance (6-1); logged with its id and the prefab's canonical reference
    std::string ref = a.Str("prefab"), canonical;
    if (ref.empty()) return Fail(error, "addprefab: needs {\"prefab\": \"Prefabs/Enemy.prefab\"}");
    std::string err;
    if (!ResolvePrefab(ref, canonical, nullptr, nullptr, &err)) return Fail(error, "addprefab: " + err);
    std::string id = a.Str("id", cmd.target), parent = a.Str("parent");
    if (id.empty()) id = scene_.NewId();
    if (!InstantiatePrefab(scene_, canonical, id, parent, a.Int("index", -1), &err)) return Fail(error, "addprefab: " + err);
    SceneObject* o = scene_.Find(id);
    const std::string name = a.Str("name");
    if (!name.empty()) o->name = name;
    std::string pos = a.Raw("pos");
    if (!pos.empty())
      if (Component* tc = o->Find("Transform")) Registry::FromJson(&static_cast<Transform*>(tc->data)->position, reflect::ValueTypeOf<Vec3>(), pos, nullptr);
    cmd.target = id;
    cmd.args = std::format("{{\"prefab\":{},\"id\":{},\"parent\":{},\"index\":{}{}{}}}", Q(canonical), Q(id), Q(parent),
                           scene_.IndexInParent(id), name.empty() ? "" : ",\"name\":" + Q(name), pos.empty() ? "" : ",\"pos\":" + pos);
    inv.name = "del";
    inv.target = id;
    return true;
  }

  // a registered command with no target works on something that is not a scene object (graph documents 5-2, animation assets lane C)
  if (cmd.target.empty())
    if (auto h = Handlers().find(n); h != Handlers().end()) return h->second.apply(scene_, cmd, inv, error);
  SceneObject* o = scene_.Find(cmd.target);
  if (!o) return Fail(error, std::format("{}: no object \"{}\" (ids look like \"g1\")", n, cmd.target));

  if (n == "set") {
    std::string path = a.Str("path"), value = a.Raw("value");
    size_t dot = path.find('.');
    if (path.empty() || value.empty()) return Fail(error, "set: needs {\"path\": \"Component.field\", \"value\": ...}");
    std::string compName = path.substr(0, dot), field = dot == std::string::npos ? "" : path.substr(dot + 1);
    Component* c = o->Find(compName);
    if (!c) return Fail(error, std::format("set: \"{}\" has no component \"{}\" (components: {})", o->name, compName, ComponentNames(*o)));
    if (field.empty()) return Fail(error, std::format("set: path needs a field after the component, e.g. \"{}.{}\"", compName,
                                                     c->type->fields.empty() ? "field" : c->type->fields[0].name));
    std::string old;
    if (!Registry::Get(c->data, *c->type, field, old, error)) return false;
    if (!Registry::Set(c->data, *c->type, field, value, error)) return false;
    inv.name = "set";
    inv.args = std::format("{{\"path\":{},\"value\":{}}}", Q(path), old);
    return true;
  }
  if (n == "rename") {
    std::string name = a.Str("name");
    if (name.empty()) return Fail(error, "rename: needs {\"name\": \"New Name\"}");
    inv.name = "rename";
    inv.args = std::format("{{\"name\":{}}}", Q(o->name));
    o->name = name;
    return true;
  }
  if (n == "del") {
    inv.name = "add";
    inv.args = "{\"snapshot\":" + scene_.Snapshot(o->id) + "}";
    scene_.Destroy(o->id);
    return true;
  }
  if (n == "mv") {
    // {"keepWorld": true}: the object stays where it is on screen; the new local Transform is computed once and
    // logged as "transform", so replays and the inverse apply exact values instead of recomputing them.
    std::string oldParent = o->parent, newParent = a.Str("parent");
    int oldIndex = scene_.IndexInParent(o->id);
    Component* tc = o->Find("Transform");
    ValueType tvt;
    tvt.type = FieldType::Struct;
    tvt.structType = &Transform::StaticType();
    std::string oldTransform = tc ? Registry::ToJson(tc->data, tvt) : "", newTransform = a.Raw("transform");
    bool keepWorld = yyjson_get_bool(a.Get("keepWorld"));
    glm::mat4 world = scene_.WorldMatrix(o->id);
    if (!scene_.Reparent(o->id, newParent, a.Int("index", -1), error)) {
      if (error) *error = "mv: " + *error;
      return false;
    }
    if (keepWorld && tc && newTransform.empty()) {
      glm::mat4 local = (newParent.empty() ? glm::mat4(1) : glm::inverse(scene_.WorldMatrix(newParent))) * world;
      glm::vec3 scale, pos, skew;
      glm::vec4 persp;
      glm::quat rot;
      glm::decompose(local, scale, rot, pos, skew, persp);
      Transform t;
      t.position = space::FromGlm(pos);
      t.rotation = space::QuatToEulerDegrees(rot);
      t.scale = space::FromGlm(scale);
      newTransform = Registry::ToJson(&t, tvt);
    }
    if (!newTransform.empty() && tc && !Registry::FromJson(tc->data, tvt, newTransform, error)) {
      scene_.Reparent(o->id, oldParent, oldIndex);
      return false;
    }
    cmd.args = std::format("{{\"parent\":{},\"index\":{}{}}}", Q(newParent), scene_.IndexInParent(o->id),
                           newTransform.empty() ? "" : ",\"transform\":" + newTransform);
    inv.name = "mv";
    inv.args = std::format("{{\"parent\":{},\"index\":{}{}}}", Q(oldParent), oldIndex,
                           newTransform.empty() ? "" : ",\"transform\":" + oldTransform);
    return true;
  }
  if (n == "call" || n == "setcomp") {
    // call    {"type":"Health","function":"Revive","args":[...]}: runs a reflected function; undo puts the
    //         component's values back (the function may change any of them)
    // setcomp {"type":"Health","value":{...}}: sets every given field at once (the inverse of call)
    std::string typeName = a.Str("type");
    Component* c = o->Find(typeName);
    if (!c) return Fail(error, std::format("{}: \"{}\" has no component \"{}\" (components: {})", n, o->name, typeName, ComponentNames(*o)));
    ValueType vt;
    vt.type = FieldType::Struct;
    vt.structType = c->type;
    std::string before = Registry::ToJson(c->data, vt);
    if (n == "setcomp") {
      if (!Registry::FromJson(c->data, vt, a.Raw("value"), error)) { Registry::FromJson(c->data, vt, before, nullptr); return false; }
    } else {
      std::vector<std::string> args;
      if (yyjson_val* arr = a.Get("args")) {
        size_t i, cnt;
        yyjson_val* v;
        yyjson_arr_foreach(arr, i, cnt, v) {
          char* s = yyjson_val_write(v, 0, nullptr);
          args.push_back(s ? s : "null");
          std::free(s);
        }
      }
      lastResult_.clear();
      CallWorldScope world(scene_.WorldMatrix(o->id)); // splines answer in world space (6-5c)
      if (!Registry::Call(c->data, *c->type, a.Str("function"), args, &lastResult_, error)) return false;
      if (Registry::ToJson(c->data, vt) == before) { /* nothing changed: still a command (it ran) */ }
    }
    inv.name = "setcomp";
    inv.args = std::format("{{\"type\":{},\"value\":{}}}", Q(typeName), before);
    return true;
  }
  if (n == "addcomp") {
    std::string typeName = a.Str("type");
    const TypeInfo* t = Registry::Instance().Find(typeName);
    if (!t) return Fail(error, std::format("addcomp: unknown component type \"{}\"", typeName));
    if (!scene_.AddComponent(o->id, *t, a.Raw("value"), error)) return false;
    int index = a.Int("index", -1);
    if (index >= 0 && index < (int)o->components.size() - 1) // put it back where it was (undo of rmcomp)
      std::rotate(o->components.begin() + index, o->components.end() - 1, o->components.end());
    inv.name = "rmcomp";
    inv.args = std::format("{{\"type\":{}}}", Q(typeName));
    return true;
  }
  if (n == "rmcomp") {
    std::string typeName = a.Str("type");
    Component* c = o->Find(typeName);
    if (!c) return Fail(error, std::format("rmcomp: \"{}\" has no component \"{}\" (components: {})", o->name, typeName, ComponentNames(*o)));
    if (typeName == "Transform")
      return Fail(error, std::format("rmcomp: every object keeps its Transform (it places \"{}\" in the scene); delete the object instead", o->name));
    ValueType vt;
    vt.type = FieldType::Struct;
    vt.structType = c->type;
    int index = (int)(c - o->components.data());
    inv.name = "addcomp";
    inv.args = std::format("{{\"type\":{},\"value\":{},\"index\":{}}}", Q(typeName), Registry::ToJson(c->data, vt), index);
    scene_.RemoveComponent(o->id, typeName);
    return true;
  }
  if (auto h = Handlers().find(n); h != Handlers().end()) return h->second.apply(scene_, cmd, inv, error); // registered (terrain, ...)
  return Fail(error, std::format("unknown command \"{}\" (set, rename, add, addprefab, del, mv, addcomp, rmcomp, call, setcomp)", n));
}

void CommandBus::RegisterHandler(const std::string& name, Handler apply, Labeler label) { Handlers()[name] = {std::move(apply), std::move(label)}; }

// ---- History ---------------------------------------------------------------------------------
void CommandBus::Push(Entry e) {
  if (groupDepth_ > 0) { // the redo history goes when the group is committed (EndGroup), not if it is cancelled
    group_.forward.insert(group_.forward.end(), e.forward.begin(), e.forward.end());
    group_.inverse.insert(group_.inverse.begin(), e.inverse.begin(), e.inverse.end());
    return;
  }
  redo_.clear();
  undo_.push_back(std::move(e));
}

std::string CommandBus::Label(const Command& cmd) const {
  Args a(cmd.args.empty() ? "{}" : cmd.args);
  const SceneObject* o = scene_.Find(cmd.target);
  std::string who = o ? o->name : cmd.target;
  const std::string& n = cmd.name;
  if (n == "set") {
    std::string v = a.Raw("value");
    if (v.size() > 24) v = v.substr(0, 21) + "...";
    return std::format("{}: {} = {}", who, a.Str("path"), v);
  }
  if (n == "rename") return std::format("Rename {} to {}", who, a.Str("name"));
  if (n == "add") return a.Get("snapshot") ? "Restore object" : "Add " + a.Str("name", "GameObject");
  if (n == "addprefab") return "Add " + (o ? o->name : a.Str("prefab"));
  if (n == "del") return "Delete " + who;
  if (n == "mv") return "Move " + who;
  if (n == "addcomp") return std::format("Add {} to {}", a.Str("type"), who);
  if (n == "rmcomp") return std::format("Remove {} from {}", a.Str("type"), who);
  if (n == "call") return std::format("{}: {}.{}()", who, a.Str("type"), a.Str("function"));
  if (n == "setcomp") return std::format("{}: {} values", who, a.Str("type"));
  if (auto h = Handlers().find(n); h != Handlers().end() && h->second.label) return h->second.label(scene_, cmd);
  return n;
}

std::vector<CommandBus::HistoryEntry> CommandBus::History() const {
  std::vector<HistoryEntry> out;
  for (auto& e : undo_) out.push_back({e.label, e.source, e.forward.size(), false});
  for (auto it = redo_.rbegin(); it != redo_.rend(); ++it) out.push_back({it->label, it->source, it->forward.size(), true});
  return out;
}

bool CommandBus::JumpTo(size_t depth, std::string* error) {
  if (depth > undo_.size() + redo_.size()) return Fail(error, std::format("no history step {}", depth));
  while (undo_.size() > depth) if (!Undo(error)) return false;
  while (undo_.size() < depth) if (!Redo(error)) return false;
  return true;
}

bool CommandBus::Execute(Command cmd, std::string* error) {
  if (!CheckGameThread("CommandBus.Execute (scene edits: set, add, del ...)")) // 4-6c: a worker must not edit the scene
    return Fail(error, "game-thread-only: the scene is edited on the game thread (not from a worker)");
  if (cmd.time < 0) cmd.time = Now();
  std::string label = Label(cmd); // before applying: a deleted object still has its name
  Command inv;
  if (!Apply(cmd, inv, error)) return false;
  // Play mode (a layer is open): what game scripts change is game state, not an edit. It is applied the same way
  // but leaves no undo step or log line: the played world is thrown away at Stop, and a script writing every frame
  // would otherwise grow both for as long as the game runs (4-2).
  if (cmd.source == "script" && !layers_.empty()) {
    if (onChanged) onChanged(cmd);
    return true;
  }
  if (yyjson_doc* d = yyjson_read(cmd.args.data(), cmd.args.size(), 0)) { // canonical (minified) args in the log
    if (char* s = yyjson_write(d, 0, nullptr)) { cmd.args = s; std::free(s); }
    yyjson_doc_free(d);
  }
  log_.push_back(cmd.ToJson());
  if (layers_.empty()) ++revision_;
  Entry e;
  e.forward = {cmd};
  e.inverse = {inv};
  e.label = cmd.name == "add" && label == "Add GameObject" ? Label(cmd) : label;
  e.source = cmd.source;
  e.time = cmd.time;
  if (cmd.name == "set") {
    Args a(cmd.args);
    e.mergeKey = cmd.target + "|" + a.Str("path");
  }
  // A drag sends many sets to one field: fold them into one undo step (keep the first inverse).
  if (groupDepth_ == 0 && !e.mergeKey.empty() && cmd.source == "ui" && !undo_.empty() && redo_.empty()) {
    Entry& top = undo_.back();
    if (top.mergeKey == e.mergeKey && top.forward.size() == 1 && cmd.time - top.time <= mergeWindow) {
      top.forward[0] = cmd;
      top.time = cmd.time;
      top.label = label; // shows the latest value
      if (onChanged) onChanged(cmd);
      return true;
    }
  }
  Push(std::move(e));
  if (onChanged) onChanged(cmd);
  return true;
}

bool CommandBus::Undo(std::string* error) {
  if (undo_.empty()) return Fail(error, "nothing to undo");
  Entry e = std::move(undo_.back());
  undo_.pop_back();
  for (Command& c : e.inverse) {
    Command ignored;
    if (!Apply(c, ignored, error)) { undo_.push_back(std::move(e)); return false; }
    if (onChanged) onChanged(c);
  }
  log_.push_back("{\"cmd\":\"undo\"}");
  if (layers_.empty()) ++revision_;
  redo_.push_back(std::move(e));
  return true;
}

bool CommandBus::Redo(std::string* error) {
  if (redo_.empty()) return Fail(error, "nothing to redo");
  Entry e = std::move(redo_.back());
  redo_.pop_back();
  for (Command& c : e.forward) {
    Command ignored;
    if (!Apply(c, ignored, error)) { redo_.push_back(std::move(e)); return false; }
    if (onChanged) onChanged(c);
  }
  log_.push_back("{\"cmd\":\"redo\"}");
  if (layers_.empty()) ++revision_;
  undo_.push_back(std::move(e));
  return true;
}

void CommandBus::BeginGroup(std::string label, std::string source) {
  if (groupDepth_++ == 0) group_ = Entry{{}, {}, label, {}, source, Now()};
  log_.push_back(std::format("{{\"cmd\":\"begin\",\"label\":{},\"source\":{}}}", Q(label), Q(source)));
}

void CommandBus::EndGroup() {
  if (groupDepth_ == 0) return;
  log_.push_back("{\"cmd\":\"end\"}");
  if (--groupDepth_ > 0) return; // a nested group belongs to the outer one: only the outermost End closes it
  if (!group_.forward.empty()) {
    redo_.clear();
    undo_.push_back(std::move(group_));
  }
  group_ = {};
}

bool CommandBus::CancelGroup(std::string* error) {
  if (groupDepth_ == 0) return true;
  if (groupDepth_ > 1 || group_.forward.empty()) { EndGroup(); return true; } // nested or empty: nothing of its own
  std::vector<Entry> keepRedo = std::move(redo_);
  EndGroup();
  bool ok = Undo(error);
  redo_ = std::move(keepRedo); // the cancelled edit is not offered for redo
  return ok;
}

// ---- Log / replay ------------------------------------------------------------------------------
void CommandBus::PushLayer() {
  layers_.push_back({std::move(undo_), std::move(redo_), log_.size()});
  undo_.clear();
  redo_.clear();
}

bool CommandBus::PopLayer() {
  if (layers_.empty()) return false;
  Layer l = std::move(layers_.back());
  layers_.pop_back();
  undo_ = std::move(l.undo);
  redo_ = std::move(l.redo);
  if (log_.size() > l.log) log_.resize(l.log);
  groupDepth_ = 0;
  group_ = {};
  return true;
}

std::vector<Command> CommandBus::LayerCommands() const {
  std::vector<Command> out;
  for (const Entry& e : undo_) out.insert(out.end(), e.forward.begin(), e.forward.end());
  return out;
}

void CommandBus::Reset() {
  undo_.clear();
  redo_.clear();
  layers_.clear();
  log_.clear();
  groupDepth_ = 0;
  group_ = {};
}

bool CommandBus::SaveLog(const std::string& path) const {
  std::FILE* f = OpenU8(path, "w");
  if (!f) return false;
  for (auto& line : log_) std::fprintf(f, "%s\n", line.c_str());
  std::fclose(f);
  return true;
}

bool CommandBus::ExecuteLine(std::string_view line, std::string* error) {
  Args a{std::string(line)};
  if (!a.Ok()) return Fail(error, std::format("not a command line: {}", line));
  std::string name = a.Str("cmd");
  if (name == "undo") return Undo(error);
  if (name == "redo") return Redo(error);
  if (name == "begin") { BeginGroup(a.Str("label"), a.Str("source", "ai")); return true; }
  if (name == "end") { EndGroup(); return true; }
  Command c;
  c.name = name;
  c.target = a.Str("target");
  c.args = a.Raw("args");
  if (c.args.empty()) c.args = "{}";
  c.source = a.Str("source", "replay");
  yyjson_val* t = a.Get("t");
  c.time = yyjson_is_num(t) ? yyjson_get_num(t) : -1;
  return Execute(std::move(c), error);
}

bool CommandBus::Replay(const std::string& path, std::string* error, size_t* count) {
  std::FILE* f = OpenU8(path, "rb");
  if (!f) return Fail(error, std::format("cannot open {}", path));
  std::string line;
  size_t n = 0, lineNo = 0;
  bool ok = true;
  for (int ch; ok;) {
    ch = std::fgetc(f);
    if (ch != EOF && ch != '\n') { if (ch != '\r') line += (char)ch; continue; }
    ++lineNo;
    if (!line.empty()) {
      std::string err;
      if (!ExecuteLine(line, &err)) { ok = Fail(error, std::format("{}({}): {}", path, lineNo, err)); break; }
      ++n;
    }
    line.clear();
    if (ch == EOF) break;
  }
  std::fclose(f);
  if (count) *count = n;
  return ok;
}
}

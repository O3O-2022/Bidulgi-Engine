#include "UI/EditorNames.h"
#include "Runtime/EditorModel.h"
#include <chrono>
#include "Core/Utf8Path.h"
#include "UI/Dock.h"
#include "Core/Expr.h"
#include "UI/Theme.h"
#include <fstream>
#include "Core/Log.h"
#include "Scene/Components.h"
#include "Scene/SampleComponents.h"
#include "Scene/SceneFile.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/Prefab.h"
#include <yyjson.h>
#include <cctype>
#include <format>
#include <algorithm>
#include <map>
#include <set>
#include <sstream>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>

namespace bdg {
namespace {
std::string Q(const std::string& s) { return Registry::ToJson(&s, reflect::ValueTypeOf<std::string>()); }

// "jumpHeight" -> "Jump Height", "MeshRenderer" -> "Mesh Renderer", "UIElement" -> "UI Element", "fov" -> "FOV",
// "dofBlur" -> "DOF Blur" (UI review U14: acronyms stay together and upper case)
std::string Pretty(const std::string& s) {
  std::string spaced;
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (i == 0) c = (char)std::toupper((unsigned char)c);
    else if (std::isupper((unsigned char)c) &&
             (std::islower((unsigned char)s[i - 1]) || (i + 1 < s.size() && std::isupper((unsigned char)s[i - 1]) && std::islower((unsigned char)s[i + 1]))))
      spaced += ' '; // a new word: after a lower-case letter, or the last capital of an acronym before a lower-case one
    spaced += c;
  }
  static const std::map<std::string, std::string> acronyms = {{"Fov", "FOV"}, {"Lod", "LOD"}, {"Ik", "IK"}, {"Ui", "UI"}, {"Lut", "LUT"},
                                                             {"Dof", "DOF"}, {"Hdr", "HDR"}, {"Ev", "EV"}, {"Id", "ID"}, {"Ssr", "SSR"}};
  std::string out, word;
  auto flush = [&] { auto it = acronyms.find(word); out += it != acronyms.end() ? it->second : word; word.clear(); };
  for (char c : spaced) {
    if (c == ' ') { flush(); out += ' '; }
    else word += c;
  }
  flush();
  return out;
}

// A colour field's text -> r, g, b, a: "#RRGGBB", "#RRGGBBAA" or "r, g, b[, a]" (U15)
bool ColorFromText(const std::string& text, double rgba[4]) {
  rgba[3] = 1;
  if (!text.empty() && text[0] == '#') {
    const std::string h = text.substr(1);
    if (h.size() != 6 && h.size() != 8) return false;
    for (char c : h)
      if (!std::isxdigit((unsigned char)c)) return false;
    for (size_t k = 0; k < h.size() / 2; ++k) rgba[k] = std::stoi(h.substr(k * 2, 2), nullptr, 16) / 255.0;
    return true;
  }
  return sscanf_s(text.c_str(), "%lf , %lf , %lf , %lf", &rgba[0], &rgba[1], &rgba[2], &rgba[3]) >= 3;
}

const char* LanguageBadge(const TypeInfo& t) {
  for (auto& tag : t.tags) {
    if (tag == "CSharp") return "C#";
    if (tag == "Cpp") return "C++";
    if (tag == "Lua") return "Lua";
    if (tag == "Python") return "Python";
  }
  return "";
}

std::string Trim(const std::string& s) {
  size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

Widget& AddSearchBox(Widget& row, const std::string& id, const std::string& text, std::function<void(const std::string&)> changed); // B8

bool IsVectorLike(FieldType t) {
  return t == FieldType::Vec2 || t == FieldType::Vec3 || t == FieldType::Vec4 || t == FieldType::Quat || t == FieldType::Color;
}

template <class T> T& Add(Scene& s, const std::string& id) {
  return *static_cast<T*>(s.AddComponent(id, T::StaticType()));
}
}

EditorModel::EditorModel() {
  collapsed_["QuestLogic"] = true;
  BuildSampleScene();
  bus.onChanged = [this](const Command& c) {
    if (CommandBus::IsStructural(c.name)) needRebuild_ = true;
    else needRefresh_ = true;
  };
}

void EditorModel::BuildSampleScene() {
  // Loading a scene is not an edit: the sample is built directly, then every change goes through the bus.
  auto obj = [&](const char* id, const char* name, const char* parent = "") { return scene.Create(id, name, parent); };
  obj("g1", "Main Camera");
  Transform& camT = Add<Transform>(scene, "g1");
  camT.position = {0, 2, -6};
  camT.rotation = {-12, 180, 0}; // objects look along -Z: turn around to face the scene, a little down (Game view, 3-6)
  Add<Camera>(scene, "g1");
  obj("g2", "Sun");
  Add<Transform>(scene, "g2").rotation = {-50, -30, 0}; // pitch -50: shining down (positive pitch looks up)
  Light& sun = Add<Light>(scene, "g2");
  sun.type = LightType::Directional;
  sun.intensity = 3;
  obj("g3", "Sky");
  Add<Transform>(scene, "g3");
  Add<Sky>(scene, "g3");
  obj("g4", "World Settings");
  Add<Transform>(scene, "g4");
  obj("g5", "Ground");
  Add<Transform>(scene, "g5").scale = {20, 1, 20};
  MeshRenderer& ground = Add<MeshRenderer>(scene, "g5");
  ground.mesh = "Plane.glb"; ground.material = "M_Ground";
  obj("g6", "Player")->prefab = true;
  Transform& pt = Add<Transform>(scene, "g6");
  pt.position = {0, 1, 0}; pt.rotation = {0, 90, 0};
  MeshRenderer& knight = Add<MeshRenderer>(scene, "g6");
  knight.mesh = "Knight.glb"; knight.material = "M_Knight";
  Add<PlayerMove>(scene, "g6");
  Add<Health>(scene, "g6");
  Add<QuestLogic>(scene, "g6");
  obj("g7", "Weapon", "g6");
  Add<Transform>(scene, "g7").position = {0.4f, 0.9f, 0.2f};
  MeshRenderer& sword = Add<MeshRenderer>(scene, "g7");
  sword.mesh = "Sword.glb"; sword.material = "M_Steel";
  obj("g8", "Crystal")->prefab = true;
  Add<Transform>(scene, "g8").position = {3, 0.5f, 2};
  MeshRenderer& crystal = Add<MeshRenderer>(scene, "g8");
  crystal.mesh = "Crystal.glb"; crystal.material = "M_Gold";
  obj("g9", "Lantern Light");
  Add<Transform>(scene, "g9").position = {-2, 2.5f, 1};
  Light& lantern = Add<Light>(scene, "g9");
  lantern.color = {1, 0.75f, 0.45f, 1};
  lantern.intensity = 6;
  lantern.range = 8;
  selected_ = "g6";
  selection_ = {"g6"};
}

void EditorModel::Attach(UIContext& ui, Widget& hierarchy, Widget& inspector, Widget* history) {
  ui_ = &ui;
  hierarchy_ = &hierarchy;
  inspector_ = &inspector;
  inspector_->onDrop = [this](Widget& w) { // a script from the Project panel dropped on the Inspector: a component on the selected object
    if (w.id.starts_with("p.item.") && (w.id.ends_with(".lua") || w.id.ends_with(".cs")) && !selected_.empty()) DropScript(w.id.substr(7), selected_);
  };
  history_ = history;
  Rebuild();
}

void EditorModel::Select(const std::string& id) {
  pendingSelect_ = id;
  pendingSelectMode_ = 0;
}

bool EditorModel::OpenScene(const std::string& path) {
  Scene loaded;
  std::string name, err;
  std::vector<std::string> warnings;
  if (!LoadSceneFile(loaded, path, &name, &warnings, &err)) { LogError("scene: {}", err); return false; }
  for (auto& w : warnings) LogWarn("scene: {}: {}", path, w);
  // Swap the contents into the live scene (other code holds references to it).
  scene.Clear();
  std::string text = WriteSceneText(loaded, name);
  ReadSceneText(scene, text);
  bus.Reset();
  scenePath = path;
  sceneName = name.empty() ? "Main" : name;
  selected_ = scene.Roots().empty() ? "" : scene.Roots().front();
  selection_ = selected_.empty() ? std::vector<std::string>{} : std::vector<std::string>{selected_};
  needRebuild_ = true;
  savedRevision_ = bus.Revision();
  LogInfo("scene: opened {} ({} objects)", path, scene.ObjectCount());
  LoadFolds();
  return true;
}

int EditorModel::RetargetAssetPath(const std::string& from, const std::string& to) {
  std::vector<Command> sets;
  std::vector<std::string> stack(scene.Roots().begin(), scene.Roots().end());
  while (!stack.empty()) {
    const SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    for (const Component& c : o->components)
      for (const TypeInfo* t = c.type; t; t = t->base)
        for (const FieldInfo& f : t->fields)
          if (f.value.type == FieldType::String && *reinterpret_cast<const std::string*>(static_cast<const char*>(c.data) + f.offset) == from) {
            Command set;
            set.name = "set";
            set.target = o->id;
            set.args = std::format("{{\"path\":{},\"value\":{}}}", Q(c.type->name + "." + f.name), Q(to));
            sets.push_back(set);
          }
    for (auto& k : o->children) stack.push_back(k);
  }
  if (sets.empty()) return 0;
  bus.BeginGroup("에셋 이동: " + from + " → " + to, "ui");
  int n = 0;
  for (auto& c : sets) n += bus.Execute(c) ? 1 : 0;
  bus.EndGroup();
  LogInfo("assets: {} -> {}: {} reference(s) updated", from, to, n);
  return n;
}

bool EditorModel::SaveScene() {
  std::string err;
  if (scenePath.empty()) { LogWarn("save: no scene file path"); return false; }
  if (beforeSave) beforeSave(); // 7-2: no Sequencer preview values in the file
  const bool saved = SaveSceneFile(scene, sceneName, scenePath, &err);
  if (afterSave) afterSave();
  if (!saved) { LogError("save: {}", err); return false; }
  LogInfo("scene: saved {} ({} objects)", scenePath, scene.ObjectCount());
  savedRevision_ = bus.Revision();
  DeleteBackup(); // the file has everything now
  if (assets) { // asset rules (2-5d): warn, never block the save
    const std::vector<AssetIssue> issues = CheckAssetRules();
    lastRuleIssues = issues.size();
    if (!issues.empty()) {
      LogWarn("asset rules: {} problem(s) (Project > 규칙)", issues.size());
      for (size_t i = 0; i < issues.size() && i < 20; ++i) LogWarn("  {}: {}", issues[i].path, issues[i].message);
    }
  }
  return true;
}

void EditorModel::NewScene(SceneTemplate t) {
  namespace fs = std::filesystem;
  BuildDefaultScene(scene, t);
  bus.Reset();
  savedRevision_ = bus.Revision() - 1; // a new scene is not on disk yet
  const fs::path dir = scenePath.empty() ? fs::current_path() / "Scenes" : fs::path(std::u8string((const char8_t*)scenePath.c_str())).parent_path();
  std::error_code ec;
  std::string file = "New Scene.scene";
  for (int n = 1; fs::exists(dir / fs::path(std::u8string((const char8_t*)file.c_str())), ec); ++n) file = std::format("New Scene {}.scene", n);
  const std::u8string full = (dir / fs::path(std::u8string((const char8_t*)file.c_str()))).generic_u8string();
  scenePath.assign((const char*)full.data(), full.size());
  sceneName = file.substr(0, file.size() - 6);
  selected_ = "cam";
  selection_ = {"cam"};
  needRebuild_ = true;
  LogInfo("scene: new {} scene ({} objects), saves to {}", SceneTemplateName(t), scene.ObjectCount(), scenePath);
  LoadFolds();
}

void EditorModel::SetFolded(const std::string& id, bool folded, bool withChildren) {
  std::vector<std::string> ids{id};
  for (size_t i = 0; withChildren && i < ids.size(); ++i)
    if (const SceneObject* o = scene.Find(ids[i])) ids.insert(ids.end(), o->children.begin(), o->children.end());
  for (const std::string& k : ids) {
    const SceneObject* o = scene.Find(k);
    if (!o || o->children.empty()) continue;
    if (folded) folded_.insert(k);
    else folded_.erase(k);
  }
  needRebuild_ = true;
  SaveFolds();
}

// One line per scene: {"scene":"<path>","folded":["g6","g12"]}
void EditorModel::LoadFolds() {
  folded_.clear();
  if (foldsPath.empty()) return;
  std::ifstream in(std::filesystem::path(std::u8string((const char8_t*)foldsPath.c_str())), std::ios::binary);
  const std::string key = FoldKey();
  for (std::string line; std::getline(in, line);) {
    yyjson_doc* doc = yyjson_read(line.data(), line.size(), 0);
    if (!doc) continue;
    yyjson_val* r = yyjson_doc_get_root(doc);
    const char* sc = yyjson_get_str(yyjson_obj_get(r, "scene"));
    if (sc && key == sc) {
      size_t i, n;
      yyjson_val* v;
      yyjson_arr_foreach(yyjson_obj_get(r, "folded"), i, n, v)
        if (yyjson_is_str(v)) folded_.insert(yyjson_get_str(v));
    }
    yyjson_doc_free(doc);
  }
}

void EditorModel::SaveFolds() const {
  if (foldsPath.empty()) return;
  namespace fs = std::filesystem;
  const fs::path p(std::u8string((const char8_t*)foldsPath.c_str()));
  std::vector<std::string> keep; // the other scenes' lines
  {
    std::ifstream in(p, std::ios::binary);
    for (std::string line; std::getline(in, line);) {
      yyjson_doc* doc = yyjson_read(line.data(), line.size(), 0);
      if (!doc) continue;
      const char* sc = yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(doc), "scene"));
      if (sc && FoldKey() != sc) keep.push_back(line);
      yyjson_doc_free(doc);
    }
  }
  std::string mine = "{\"scene\":" + Q(FoldKey()) + ",\"folded\":[";
  bool first = true;
  for (const std::string& id : folded_) {
    mine += (first ? "" : ",") + Q(id);
    first = false;
  }
  mine += "]}";
  if (!folded_.empty()) keep.push_back(mine);
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  std::ofstream out(p, std::ios::binary);
  for (const std::string& l : keep) out << l << '\n';
}

bool EditorModel::HierarchyKey(Key k) {
  if (k != Key::Up && k != Key::Down && k != Key::Left && k != Key::Right) return false;
  std::vector<std::string> rows; // the visible rows in order
  std::function<void(const std::string&)> walk = [&](const std::string& id) {
    rows.push_back(id);
    if (folded_.count(id)) return;
    if (const SceneObject* o = scene.Find(id))
      for (const std::string& c : o->children) walk(c);
  };
  for (const std::string& r : scene.Roots()) walk(r);
  if (rows.empty()) return false;
  const auto at = std::find(rows.begin(), rows.end(), selected_);
  if (at == rows.end()) { Select(rows.front()); return true; }
  const SceneObject* o = scene.Find(selected_);
  switch (k) {
    case Key::Up: if (at != rows.begin()) Select(*(at - 1)); break;
    case Key::Down: if (at + 1 != rows.end()) Select(*(at + 1)); break;
    case Key::Left:
      if (o && !o->children.empty() && !folded_.count(selected_)) SetFolded(selected_, true);
      else if (o && !o->parent.empty()) Select(o->parent);
      break;
    default: // Right
      if (o && !o->children.empty() && folded_.count(selected_)) SetFolded(selected_, false);
      else if (o && !o->children.empty()) Select(o->children.front());
      break;
  }
  return true;
}

std::string EditorModel::BackupPath() const {
  namespace fs = std::filesystem;
  const std::string file = scenePath.empty() ? std::string("Untitled.scene") : [&] {
    const std::u8string u = PathU8(scenePath).filename().u8string();
    return std::string(u.begin(), u.end());
  }();
  const std::u8string dir = (fs::current_path() / ".cache" / "autosave").u8string();
  return std::string(dir.begin(), dir.end()) + "/" + file;
}

bool EditorModel::WriteBackup() {
  std::error_code ec;
  std::filesystem::create_directories(PathU8(BackupPath()).parent_path(), ec);
  std::string err;
  if (!SaveSceneFile(scene, sceneName, BackupPath(), &err)) { LogWarn("autosave: {}", err); return false; }
  LogInfo("autosave: {} ({} objects)", BackupPath(), scene.ObjectCount());
  return true;
}

void EditorModel::DeleteBackup() {
  std::error_code ec;
  std::filesystem::remove(PathU8(BackupPath()), ec);
}

bool EditorModel::BackupNewerThanScene() const {
  std::error_code e1, e2;
  const auto backup = std::filesystem::last_write_time(PathU8(BackupPath()), e1);
  if (e1) return false;
  const auto file = std::filesystem::last_write_time(PathU8(scenePath), e2);
  return e2 || backup > file; // no scene file: any backup is newer
}

bool EditorModel::RecoverBackup() {
  const std::string original = scenePath;
  if (!OpenScene(BackupPath())) return false;
  scenePath = original; // Save writes the real file
  MarkDirty();
  LogInfo("autosave: recovered {} from {}", original, BackupPath());
  return true;
}

bool EditorModel::Autosave() {
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::path dir = fs::current_path() / ".cache" / "autosave";
  fs::create_directories(dir, ec);
  std::string dump = scene.Dump();
  std::FILE* f = _wfopen((dir / "scene.jsonl").c_str(), L"wb");
  bool ok = f && std::fwrite(dump.data(), 1, dump.size(), f) == dump.size();
  if (f) std::fclose(f);
  ok = bus.SaveLog((dir / "commands.jsonl").string()) && ok;
  if (ok) LogInfo("autosave: {} ({} objects, {} commands)", dir.string(), scene.ObjectCount(), bus.Log().size());
  else LogError("autosave failed: {}", dir.string());
  return ok;
}

const char* const EditorModel::kMixed = "—";

void EditorModel::ApplySelection(const std::string& id, int mode) {
  auto it = std::find(selection_.begin(), selection_.end(), id);
  if (mode == 1) { // Ctrl: toggle
    if (it != selection_.end()) { selection_.erase(it); selected_ = selection_.empty() ? "" : selection_.back(); return; }
    selection_.push_back(id);
  } else if (mode == 2 && !selected_.empty() && scene.Find(selected_)) { // Shift: range in Hierarchy order
    std::vector<std::string> order, stack(scene.Roots().rbegin(), scene.Roots().rend());
    while (!stack.empty()) {
      std::string x = stack.back(); stack.pop_back();
      order.push_back(x);
      const SceneObject* o = scene.Find(x);
      for (auto k = o->children.rbegin(); k != o->children.rend(); ++k) stack.push_back(*k);
    }
    auto a = std::find(order.begin(), order.end(), selected_), b = std::find(order.begin(), order.end(), id);
    if (a > b) std::swap(a, b);
    selection_.assign(a, b + 1);
  } else {
    selection_ = {id};
  }
  selected_ = id;
}

void EditorModel::SetSelection(std::vector<std::string> ids) {
  selection_.clear();
  for (auto& id : ids) if (scene.Find(id)) selection_.push_back(id);
  selected_ = selection_.empty() ? "" : selection_.back();
  needRebuild_ = true;
}

std::string EditorModel::DisplayFor(const std::vector<std::string>& targets, const std::string& path, FieldType type) const {
  size_t dot = path.find('.');
  std::string shown;
  bool first = true;
  for (auto& id : targets) {
    const SceneObject* o = scene.Find(id);
    Component* c = o ? const_cast<SceneObject*>(o)->Find(path.substr(0, dot)) : nullptr;
    std::string json;
    if (!c || !Registry::Get(c->data, *c->type, path.substr(dot + 1), json)) continue;
    std::string d = ToDisplay(json, type);
    if (first) { shown = d; first = false; }
    else if (d != shown) return kMixed; // values differ
  }
  return shown;
}

Command EditorModel::SetComp(const std::string& id, const std::string& type, const std::string& value) {
  Command cmd;
  cmd.name = "setcomp";
  cmd.target = id;
  cmd.args = std::format("{{\"type\":{},\"value\":{}}}", Q(type), value);
  return cmd;
}

bool EditorModel::CopyComponent(const std::string& type) {
  const SceneObject* o = scene.Find(selected_);
  Component* c = o ? const_cast<SceneObject*>(o)->Find(type) : nullptr;
  if (!c) return false;
  ValueType vt;
  vt.type = FieldType::Struct;
  vt.structType = c->type;
  clipType_ = type;
  clipValue_ = Registry::ToJson(c->data, vt);
  if (ui_ && ui_->GetWindow()) // also on the system clipboard, as text an AI or the terminal can use
    ui_->GetWindow()->SetClipboardText(std::format("{{\"bdgComponent\":{},\"value\":{}}}", Q(type), clipValue_));
  LogInfo("copy: {} values of {}", type, o->name);
  needRebuild_ = true; // "paste as new component" may appear
  return true;
}

std::string EditorModel::PresetPath(const std::string& type) const {
  return bdg::PathToU8(((presetDir.empty() ? std::filesystem::current_path() : bdg::PathU8(presetDir)) / (type + ".preset")));
}

bool EditorModel::SavePreset(const std::string& type) {
  const SceneObject* o = scene.Find(selected_);
  Component* c = o ? const_cast<SceneObject*>(o)->Find(type) : nullptr;
  if (!c) return false;
  ValueType vt;
  vt.type = FieldType::Struct;
  vt.structType = c->type;
  std::string path = PresetPath(type), text = std::format("{{\"preset\":1,\"type\":{},\"value\":{}}}\n", Q(type), Registry::ToJson(c->data, vt));
  std::error_code ec;
  std::filesystem::create_directories(PathU8(path).parent_path(), ec);
  std::FILE* f = OpenU8(path, "wb");
  if (!f) { LogError("preset: cannot write {}", path); return false; }
  std::fwrite(text.data(), 1, text.size(), f);
  std::fclose(f);
  LogInfo("preset: saved {}", path);
  return true;
}

bool EditorModel::LoadPreset(const std::string& type, std::string& value) const {
  std::string path = PresetPath(type), text;
  std::FILE* f = OpenU8(path, "rb");
  if (!f) { LogInfo("preset: no {} preset yet ({})", type, path); return false; }
  char buf[4096];
  for (size_t n; (n = std::fread(buf, 1, sizeof buf, f)) > 0;) text.append(buf, n);
  std::fclose(f);
  yyjson_doc* d = yyjson_read(text.data(), text.size(), 0);
  yyjson_val* r = d ? yyjson_doc_get_root(d) : nullptr;
  const char* t = yyjson_get_str(yyjson_obj_get(r, "type"));
  yyjson_val* v = yyjson_obj_get(r, "value");
  bool ok = t && type == t && yyjson_is_obj(v);
  if (ok) { char* s = yyjson_val_write(v, 0, nullptr); value = s ? s : "{}"; std::free(s); }
  else LogWarn("preset: {} is not a {} preset", path, type);
  yyjson_doc_free(d);
  return ok;
}

bool EditorModel::Duplicate() {
  const SceneObject* o = scene.Find(selected_);
  if (!o) return false;
  std::string id = scene.NewId(), name = o->name + " (1)", source = o->id;
  bus.BeginGroup("복제: " + o->name, "ui");
  Command add;
  add.name = "add";
  add.args = std::format("{{\"name\":{},\"parent\":{},\"index\":{},\"id\":{}}}", Q(name), Q(o->parent),
                         scene.IndexInParent(o->id) + 1, Q(id));
  std::string err;
  bool ok = bus.Execute(add, &err);
  for (const Component& c : scene.Find(source)->components) {
    if (!ok) break;
    ValueType vt;
    vt.type = FieldType::Struct;
    vt.structType = c.type;
    if (scene.Find(id)->Find(c.type->name)) { // the new object already has it (Transform): copy the values
      for (const FieldInfo& f : c.type->fields) {
        std::string v;
        Registry::Get(c.data, *c.type, f.name, v);
        Command set;
        set.name = "set";
        set.target = id;
        set.args = std::format("{{\"path\":{},\"value\":{}}}", Q(c.type->name + "." + f.name), v);
        ok = bus.Execute(set, &err);
        if (!ok) break;
      }
      continue;
    }
    Command comp;
    comp.name = "addcomp";
    comp.target = id;
    comp.args = std::format("{{\"type\":{},\"value\":{}}}", Q(c.type->name), Registry::ToJson(c.data, vt));
    ok = bus.Execute(comp, &err);
  }
  bus.EndGroup();
  if (!ok) { LogWarn("duplicate: {}", err); return false; }
  pendingSelect_ = id;
  return true;
}

bool EditorModel::DeleteSelected() {
  if (selected_.empty()) return false;
  Command del;
  del.name = "del";
  del.target = selected_;
  std::string err;
  if (!bus.Execute(del, &err)) { LogWarn("delete: {}", err); return false; }
  return true;
}

void EditorModel::RefreshGit() {
  gitAt_ = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
  if (assets && git.Refresh(assets->Root())) needProject_ = true;
}

void EditorModel::Update() {
  if (assets && std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count() - gitAt_ > 8.0) RefreshGit();
  // Field-level change records (Registry::Set) are the replication feed later (queue N-2); until a network
  // layer consumes them, drain them every frame so they do not pile up for the whole session.
  fieldChanges += Registry::Instance().TakeChanges().size();
  if (!pendingSelect_.empty()) {
    if (scene.Find(pendingSelect_)) ApplySelection(pendingSelect_, pendingSelectMode_);
    inspectAsset_.clear(); // back to the objects (E-1)
    bool opened = false;   // picked in the Scene view under a folded parent: open the way to it (E-2)
    for (const SceneObject* o = scene.Find(pendingSelect_); o && !o->parent.empty(); o = scene.Find(o->parent))
      opened = folded_.erase(o->parent) > 0 || opened;
    if (opened) SaveFolds();
    pendingSelect_.clear();
    pendingSelectMode_ = 0;
    needRebuild_ = true;
  }
  size_t before = selection_.size(); // objects deleted: drop them from the selection
  selection_.erase(std::remove_if(selection_.begin(), selection_.end(), [&](const std::string& id) { return !scene.Find(id); }), selection_.end());
  if (!selected_.empty() && !scene.Find(selected_)) selected_ = selection_.empty() ? "" : selection_.back();
  if (selection_.size() != before) needRebuild_ = true;
  if (!pendingLua_.first.empty()) { // a Lua script dropped on an object: add a LuaBehaviour that runs it (one undo step)
    const auto drop = std::move(pendingLua_);
    pendingLua_ = {};
    if (scene.Find(drop.second)) {
      const bool cs = drop.first.ends_with(".cs");
      const size_t slash = drop.first.find_last_of('/'), dot = drop.first.find_last_of('.');
      const std::string stem = drop.first.substr(slash == std::string::npos ? 0 : slash + 1, dot - (slash == std::string::npos ? 0 : slash + 1));
      if (cs && !Registry::Instance().Find(stem)) { // a C# script is a component named like its class: it exists once the scripts are built
        LogWarn("attach script: no component {} yet (is the class named like the file? build the scripts first)", stem);
      } else {
        bus.BeginGroup("Attach " + drop.first, "ui");
        Command add;
        add.name = "addcomp";
        add.target = drop.second;
        add.args = cs ? "{\"type\":" + Q(stem) + "}" : R"({"type":"LuaBehaviour"})";
        std::string err;
        bool ok = bus.Execute(add, &err);
        if (ok && !cs) {
          Command set;
          set.name = "set";
          set.target = drop.second;
          set.args = "{\"path\":\"LuaBehaviour.script\",\"value\":" + Q(drop.first) + "}";
          ok = bus.Execute(set, &err);
        }
        if (!ok) LogWarn("attach script: {}", err);
        bus.EndGroup();
        Select(drop.second);
      }
    }
  }
  if (!pendingPrefab_.first.empty()) { // a prefab dropped on the Hierarchy (never inside the drop itself: it rebuilds the rows)
    const auto drop = std::move(pendingPrefab_);
    pendingPrefab_ = {};
    AddPrefabInstance(drop.first, drop.second);
  }
  if (pendingMove_) { // Hierarchy drop: reparent and keep the object where it is in the world (Unity's default)
    pendingMove_ = false;
    Command mv;
    mv.name = "mv";
    mv.target = moveSource_;
    mv.args = std::format("{{\"parent\":{},\"keepWorld\":true}}", Q(moveTarget_));
    std::string err;
    if (!bus.Execute(mv, &err)) LogWarn("move: {}", err);
  }
  if (pendingJump_ >= 0) {
    std::string err;
    if (!bus.JumpTo((size_t)pendingJump_, &err)) LogWarn("history: {}", err);
    pendingJump_ = -1;
  }
  if (project_ && projectTiles && project_->w > 1 && std::abs(project_->w - lastProjectW_) > 1) { // tiles per row
    lastProjectW_ = project_->w;
    needProject_ = true;
  }
  if (!pendingFold_.empty()) {
    SetFolded(pendingFold_, !folded_.count(pendingFold_), pendingFoldAll_);
    pendingFold_.clear();
  }
  if (project_ && projectTiles && projectFirstRow_ >= 0) { // a tile grid built for the visible rows: scrolled to others -> rebuild
    const float baseW = 56.f + (float)std::max(1, projectThumb) * 1.12f;
    const float rowH = ((projectBig ? std::max(128.f, baseW) : baseW) - 20.f) + 32.f + (projectBig ? 4.f : 0.f) + 6.f;
    if ((int)(project_->scrollY / rowH) != projectFirstRow_) needProject_ = true;
  }
  if (project_ && !projectTiles && projectListFrom_ >= 0) { // the list built for the rows in view: scrolled out of them -> rebuild
    const float listRowH = ui_ ? ui_->Tokens().N("size-row", 22) : 22.f;
    float viewH = 600;
    if (Widget* dw = ui_ ? ui_->Find("dock") : nullptr)
      if (dw->dock) viewH = std::max(200.f, dw->dock->bodyRects["project"].h);
    const int firstShown = (int)(project_->scrollY / listRowH), lastShown = (int)((project_->scrollY + viewH) / listRowH);
    if (firstShown < projectListFrom_ + 1 && projectListFrom_ > 0) needProject_ = true;
    else if (lastShown + 1 > projectListTo_ && projectListTo_ < projectListCount_) needProject_ = true;
  }
  if (needProject_) RebuildProject();
  bool historyChanged = needRebuild_ || needRefresh_;
  if (needRebuild_) Rebuild();
  else if (needRefresh_) Refresh();
  if (historyChanged) {
    UpdateOverrides();
    for (Binding& b : bindings_) { // changed while playing (3-6b), differs from the prefab (6-1)
      b.field->marked = false;
      b.field->overridden = false;
      for (const std::string& id : b.targets) {
        b.field->marked = b.field->marked || playChanged_.count(id + "|" + b.path) > 0;
        b.field->overridden = b.field->overridden || overridden_.count(id + "|" + b.path) > 0;
      }
    }
    RebuildHistory();
  }
}

void EditorModel::RebuildHistory() {
  if (!history_) return;
  history_->children.clear();
  auto entries = bus.History();
  size_t depth = bus.UndoDepth();
  auto& start = history_->Add(MakeListRow("history.0", "장면 열림", ""));
  start.selected = depth == 0;
  start.onClick = [this](Widget&) { pendingJump_ = 0; };
  for (size_t i = 0; i < entries.size(); ++i) {
    const auto& e = entries[i];
    std::string who = e.source == "ai" ? "AI" : e.source == "script" ? "Script" : e.source == "terminal" ? "Terminal"
                    : e.source == "replay" ? "Replay" : "";
    std::string label = e.commands > 1 ? std::format("{}  ({} edits)", e.label, e.commands) : e.label; // groups stay one row
    auto& row = history_->Add(MakeListRow("history." + std::to_string(i + 1), label, who, 0));
    row.selected = i + 1 == depth;
    row.variant = e.future ? 1 : 0;
    size_t target = i + 1;
    row.onClick = [this, target](Widget&) { pendingJump_ = (long long)target; };
  }
  if (ui_) ui_->ForgetRemovedWidgets();
}

std::string EditorModel::ToDisplay(const std::string& json, FieldType type) {
  if (type == FieldType::String || type == FieldType::Enum) {
    yyjson_doc* d = yyjson_read(json.data(), json.size(), 0);
    const char* s = d ? yyjson_get_str(yyjson_doc_get_root(d)) : nullptr;
    std::string out = s ? s : json;
    yyjson_doc_free(d);
    return out;
  }
  if (type == FieldType::Color && json.size() >= 2 && json.front() == '[') { // U15: #RRGGBB, #RRGGBBAA when see-through
    double v[4] = {0, 0, 0, 1};
    const int n = sscanf_s(json.c_str(), "[%lf,%lf,%lf,%lf]", &v[0], &v[1], &v[2], &v[3]);
    bool unit = n >= 3;
    for (double x : v) unit = unit && x >= 0 && x <= 1;
    if (unit) {
      auto byte = [](double x) { return (int)std::lround(x * 255); };
      std::string out = std::format("#{:02X}{:02X}{:02X}", byte(v[0]), byte(v[1]), byte(v[2]));
      if (byte(v[3]) != 255) out += std::format("{:02X}", byte(v[3]));
      return out;
    }
  }
  if (IsVectorLike(type) && json.size() >= 2 && json.front() == '[') {
    std::string out;
    for (char c : json.substr(1, json.size() - 2)) out += c == ',' ? std::string(", ") : std::string(1, c);
    return out;
  }
  return json;
}

bool EditorModel::UIFieldShown(const Component& c, const std::string& field) {
  if (c.type->name != "UIElement") return true;
  auto value = [&](const char* name) { std::string v; Registry::Get(c.data, *c.type, name, v); return ToDisplay(v, FieldType::Enum); };
  const std::string kind = value("kind"), layout = value("layout");
  static const std::set<std::string> common = {"kind", "anchor", "position", "size", "visible", "interactable"};
  static const std::map<std::string, std::set<std::string>> byKind = {
      {"Text", {"text", "fontSize", "align", "textColor"}},
      {"Image", {"image", "slice", "color", "cornerRadius"}},
      {"Button", {"text", "fontSize", "align", "textColor", "color", "image", "slice", "cornerRadius"}},
      {"ProgressBar", {"value", "fillColor", "color", "cornerRadius"}},
      {"Slider", {"value", "fillColor", "color"}},
      {"Toggle", {"value", "text", "fontSize", "textColor", "color"}},
      {"InputField", {"text", "placeholder", "fontSize", "align", "textColor", "color", "cornerRadius"}},
      {"Dropdown", {"options", "value", "fontSize", "textColor", "color", "cornerRadius"}},
      {"ScrollView", {"scroll", "color", "layout", "spacing", "padding", "cellSize"}},
      {"Panel", {"color", "image", "slice", "cornerRadius", "layout", "spacing", "padding", "cellSize"}},
  };
  if (common.count(field)) return true;
  auto it = byKind.find(kind);
  if (it == byKind.end() || !it->second.count(field)) return it == byKind.end(); // an unknown kind: everything
  if ((field == "spacing" || field == "padding") && layout == "None") return false;
  if (field == "cellSize" && layout != "Grid") return false;
  return true;
}

bool EditorModel::ShowIfPasses(const Component& c, const std::string& condition) {
  std::string cond = Trim(condition);
  if (cond.empty()) return true;
  size_t op = cond.find("==");
  bool notEqual = false;
  if (op == std::string::npos) { op = cond.find("!="); notEqual = op != std::string::npos; }
  std::string name, want;
  bool negate = false;
  if (op == std::string::npos) {
    negate = cond[0] == '!';
    name = Trim(negate ? cond.substr(1) : cond);
  } else {
    name = Trim(cond.substr(0, op));
    want = Trim(cond.substr(op + 2));
    if (want.size() >= 2 && want.front() == '"' && want.back() == '"') want = want.substr(1, want.size() - 2);
  }
  const FieldInfo* f = c.type->FindField(name);
  std::string json;
  if (!f || !Registry::Get(c.data, *c.type, name, json)) return true; // unknown field: show rather than hide
  if (op == std::string::npos) {
    bool truthy = json != "false" && json != "0" && json != "\"\"" && json != "[]";
    return truthy != negate;
  }
  bool equal = ToDisplay(json, f->value.type) == want;
  return equal != notEqual;
}

std::string EditorModel::ShowIfState() const {
  std::string s;
  const SceneObject* o = scene.Find(selected_);
  if (!o) return s;
  for (const Component& c : o->components)
    for (const TypeInfo* t = c.type; t; t = t->base)
      for (const FieldInfo& f : t->fields)
        if (!f.meta.showIf.empty()) s += ShowIfPasses(c, f.meta.showIf) ? '1' : '0';
  for (const Component& c : o->components) // B15: a UI element's fields follow its kind and layout
    if (c.type->name == "UIElement")
      for (const FieldInfo& f : c.type->fields) s += UIFieldShown(c, f.name) ? 'u' : '-';
  return s;
}

std::string EditorModel::FromDisplay(const std::string& text, FieldType type) {
  if (type == FieldType::Color && !text.empty() && text.find_first_not_of(" ") != std::string::npos && Trim(text)[0] == '#') { // U15
    double v[4];
    if (ColorFromText(Trim(text), v)) return std::format("[{:.4g},{:.4g},{:.4g},{:.4g}]", v[0], v[1], v[2], v[3]);
  }
  std::string t = Trim(text);
  if (type == FieldType::String) return Q(text);
  // Arithmetic (E-4): "2*3" in a number, or in each part of a vector ("1+1, 0, 90/2")
  auto eval = [](const std::string& part, bool integer) {
    double v = 0;
    if (!EvalExpression(part, v)) return Trim(part);
    if (integer) return std::to_string((long long)std::llround(v));
    std::string s = std::format("{}", (float)v);
    return s;
  };
  if (type == FieldType::Int32 || type == FieldType::Float || type == FieldType::Double) return eval(t, type == FieldType::Int32);
  if (IsVectorLike(type) && !t.empty() && t[0] != '[' && t[0] != '{' && t[0] != '"') {
    std::string out = "[";
    size_t start = 0;
    for (size_t k = 0; k <= t.size(); ++k)
      if (k == t.size() || t[k] == ',') {
        out += (start ? "," : "") + eval(t.substr(start, k - start), false);
        start = k + 1;
      }
    return out + "]";
  }
  if (type == FieldType::Enum) return !t.empty() && t[0] == '"' ? t : Q(t);
  if (IsVectorLike(type) && !t.empty() && t[0] != '[' && t[0] != '{' && t[0] != '"') return "[" + t + "]";
  return t;
}

namespace {
// 7-1: Inspector rows of a playing Animator: row -1 the state ("Run  ← 40%" while cross-fading), else a variable.
std::string AnimLiveText(const Animator& a, int row) {
  if (row < 0) { // with the blend space weights when the state mixes clips (7-1, part 2)
    std::string s = a.liveFade > 0.f ? std::format("상태  {}  (전환 {}%)", a.liveState, (int)std::lround(a.liveFade * 100.f))
                                     : std::format("상태  {}", a.liveState.empty() ? std::string("—") : a.liveState);
    if (!a.liveBlend.empty()) s += "  [" + a.liveBlend + "]";
    return s;
  }
  if (row >= (int)a.liveParams.size()) return {};
  return std::format("{}  {:.2f}", a.liveParams[row].first, a.liveParams[row].second);
}
}

void EditorModel::Rebuild() {
  needRebuild_ = needRefresh_ = false;
  animLive_.clear();
  animLiveId_.clear();
  if (!hierarchy_ || !inspector_) return;
  for (auto& c : inspector_->children) // keep fold state across rebuilds
    if (c->kind == WidgetKind::Card && c->id.rfind("c.", 0) == 0) collapsed_[c->id.substr(2)] = c->collapsed;
  bindings_.clear();

  // Hierarchy: the scene tree in order, under a small tool row ("+": make an object). Right-click on a row: its menu;
  // on the empty space below the rows: the make menu.
  hierarchy_->children.clear();
  hierarchy_->onContext = [this](Widget&, float x, float y) { OpenCreateMenu(x, y, {}); };
  auto& hierTools = hierarchy_->Add(MakeBox(Axis::Row, 4));
  hierTools.padL = 6; hierTools.padT = 4; hierTools.padB = 2;
  auto& create = hierTools.Add(MakeButton("h.create", "+"));
  create.width = Length::Px(28);
  create.tooltip = shortcuts && !shortcuts->KeysOf("edit.createEmpty").empty()
                       ? std::format("만들기 (빈 오브젝트: {})", shortcuts->KeysOf("edit.createEmpty")) : std::string("만들기");
  create.onClick = [this](Widget& w) { OpenCreateMenu(w.x, w.y + w.h + 2, selected_); };
  hierTools.crossAlign = Align::Center;
  hierTools.padR = 6;
  auto& hs = AddSearchBox(hierTools, "h.search", hierarchySearch, [this](const std::string& q) {
    if (q != hierarchySearch) { hierarchySearch = q; needRebuild_ = true; }
  });
  hs.tooltip = "이름으로 찾기, t:Light 처럼 컴포넌트로 찾기 (여러 낱말은 모두 맞아야 함)";
  auto& sceneRow = hierarchy_->Add(MakeListRow("h.scene", "Main", "Scene"));
  sceneRow.tooltip = "Scene"; // the type is the icon (design A: no type column), spelled out in the tooltip
  sceneRow.onDrop = [this](Widget& w) { // drop on the scene row: back to the top level
    if (w.id.rfind("h.", 0) == 0) { moveSource_ = w.id.substr(2); moveTarget_.clear(); pendingMove_ = true; }
    else if (w.id.starts_with("p.item.") && w.id.ends_with(".prefab")) pendingPrefab_ = {w.id.substr(7), {}}; // a prefab from the Project panel
  };
  std::function<void(const std::string&, int, const std::vector<uint8_t>&, bool)> addRow = [&](const std::string& id, int depth,
                                                                                              const std::vector<uint8_t>& lines, bool last) {
    const SceneObject* o = scene.Find(id);
    std::string kind = o->prefab ? "Prefab" : "";
    if (kind.empty())
      for (auto& c : o->components) {
        if (c.type->name == "Camera") kind = "Camera";
        else if (c.type->name == "Light") kind = "Light";
        else if (c.type->name == "MeshRenderer" && kind.empty()) kind = "Mesh";
      }
    auto& row = hierarchy_->Add(MakeListRow("h." + id, o->name, kind, depth));
    std::vector<std::string> types;
    for (auto& c : o->components) types.push_back(c.type->name);
    row.icon = o->prefab ? "obj-prefab" : ObjectIconName(types, !o->children.empty());
    for (auto& c : o->components)
      if (kind == "Light" && c.type->name == "Light") {
        const Light& l = *static_cast<const Light*>(c.data);
        row.icon = l.type == LightType::Directional ? "comp-sun" : l.type == LightType::Spot ? "comp-spot" : "comp-light";
      }
    if (!kind.empty()) row.tooltip = kind;
    row.selected = std::find(selection_.begin(), selection_.end(), id) != selection_.end();
    row.tree = lines;
    row.tree.push_back(last ? 3 : 2);
    row.fold = o->children.empty() ? -1 : folded_.count(id) ? 1 : 0;
    row.onClick = [this, id](Widget& w) { // applied in Update (never rebuild inside a click); Ctrl toggles, Shift extends
      if (ui_ && ui_->OnTreeArrow(w, ui_->ClickX())) { // the arrow: fold / open (Alt: everything under it)
        pendingFold_ = id;
        pendingFoldAll_ = ui_->ClickAlt();
        return;
      }
      pendingSelect_ = id;
      pendingSelectMode_ = ui_ && ui_->ClickCtrl() ? 1 : ui_ && ui_->ClickShift() ? 2 : 0;
    };
    row.draggable = true;
    row.onDrop = [this, id](Widget& w) {
      if (w.id.rfind("h.", 0) == 0) { moveSource_ = w.id.substr(2); moveTarget_ = id; pendingMove_ = true; }
      else if (w.id.starts_with("p.item.") && w.id.ends_with(".prefab")) pendingPrefab_ = {w.id.substr(7), id}; // dropped on an object: its child
      else if (w.id.starts_with("p.item.") && (w.id.ends_with(".lua") || w.id.ends_with(".cs"))) pendingLua_ = {w.id.substr(7), id}; // a script: becomes a component
    };
    row.onContext = [this, id](Widget&, float x, float y) { OpenHierarchyMenu(id, x, y); };
    if (folded_.count(id)) return;
    std::vector<uint8_t> next = lines;
    next.push_back(last ? 0 : 1);
    for (size_t i = 0; i < o->children.size(); ++i) addRow(o->children[i], depth + 1, next, i + 1 == o->children.size());
  };
  if (Trim(hierarchySearch).empty()) {
    for (size_t i = 0; i < scene.Roots().size(); ++i) addRow(scene.Roots()[i], 1, {}, i + 1 == scene.Roots().size());
    if (scene.Roots().empty()) { // an empty scene: say what to do next (UI polish)
      auto& hint = hierarchy_->Add(MakeLabel("장면이 비어 있습니다"));
      hint.variant = 1, hint.padL = 12, hint.padT = 6;
      auto& next = hierarchy_->Add(MakeBox(Axis::Row, 8));
      next.padT = 8; next.padL = 12;
      next.Add(MakeButton("h.empty.object", "빈 오브젝트")).onClick = [this](Widget&) { CreateObject("empty"); };
      next.Add(MakeButton("h.empty.cube", "큐브")).onClick = [this](Widget&) { CreateObject("cube"); };
    }
  } else { // searching: every matching object as one flat row (its parent path at the right), in tree order
    std::vector<std::string> words, comps; // "t:Light" asks for a component
    std::istringstream in(hierarchySearch);
    for (std::string w; in >> w;) (w.rfind("t:", 0) == 0 && w.size() > 2 ? comps : words).push_back(w.rfind("t:", 0) == 0 ? w.substr(2) : w);
    std::string nameQuery;
    for (const std::string& w : words) nameQuery += w + " ";
    std::function<void(const std::string&, const std::string&)> visit = [&](const std::string& id, const std::string& path) {
      SceneObject* o = scene.Find(id);
      if (!o) return;
      bool hit = SearchMatches(nameQuery, {o->name, o->id});
      for (const std::string& c : comps) {
        bool any = false;
        for (const Component& comp : o->components) any = any || SearchMatches(c, {comp.type->name});
        hit = hit && any;
      }
      if (hit) {
        auto& row = hierarchy_->Add(MakeListRow("h." + id, o->name, path.empty() ? std::string() : path, 0));
        row.selected = std::find(selection_.begin(), selection_.end(), id) != selection_.end();
        row.onClick = [this, id](Widget&) { pendingSelect_ = id; pendingSelectMode_ = ui_ && ui_->ClickCtrl() ? 1 : ui_ && ui_->ClickShift() ? 2 : 0; };
        row.onContext = [this, id](Widget&, float x, float y) { OpenHierarchyMenu(id, x, y); };
        row.draggable = true;
      }
      for (const std::string& c : o->children) visit(c, path.empty() ? o->name : path + "/" + o->name);
    };
    for (const std::string& r : scene.Roots()) visit(r, {});
    if (hierarchy_->children.size() == 2) hierarchy_->Add(MakeLabel("맞는 오브젝트가 없습니다")).Pad(12).variant = 1; // tools + scene row only
  }

  // Inspector: one card per component, one field per editable property. With several objects selected only
  // the components they all have are shown; a field whose values differ shows "—"; an edit sets it on every
  // object as one undo step.
  inspector_->children.clear();
  std::vector<std::string> targets;
  for (auto& id : selection_) if (scene.Find(id)) targets.push_back(id);
  const SceneObject* o = scene.Find(selected_);
  if (!inspectAsset_.empty() && assets && assets->ByPath(inspectAsset_)) {
    BuildAssetInspector();
  } else if (!o || targets.empty()) {
    auto& hint = inspector_->Add(MakeLabel("선택한 것이 없습니다"));
    hint.padL = 12, hint.padT = 10;
    auto& how = inspector_->Add(MakeLabel("Hierarchy나 Scene에서 오브젝트를 누르면 속성이 여기에 보입니다"));
    how.variant = 1, how.padL = 12;
    auto& next = inspector_->Add(MakeBox(Axis::Row, 8)); // the next step as buttons (UI polish: empty states say what to do)
    next.padT = 8; next.padL = 12;
    next.Add(MakeButton("insp.empty.object", "빈 오브젝트 만들기")).onClick = [this](Widget&) { CreateObject("empty"); };
    next.Add(MakeButton("insp.empty.cube", "큐브 만들기")).onClick = [this](Widget&) { CreateObject("cube"); };
  } else {
    bool multi = targets.size() > 1;
    auto& searchRow = inspector_->Add(MakeBox(Axis::Row, 8));
    searchRow.padR = 10; searchRow.padT = 4; searchRow.padL = 2;
    auto& is = AddSearchBox(searchRow, "insp.search", inspectorSearch, [this](const std::string& q) {
      if (q != inspectorSearch) { inspectorSearch = q; needRebuild_ = true; }
    });
    is.tooltip = "필드 찾기: 영어 이름이나 한국어 이름 (컴포넌트 이름이면 그 컴포넌트 전체)";
    auto& nameRow = inspector_->Add(MakeBox(Axis::Row, 8));
    nameRow.padR = 10; nameRow.padT = 2; nameRow.padB = 2;
    nameRow.crossAlign = Align::Center;
    if (multi) { // batch rename (2-5b): '#' numbers, '*' the current name
      auto& name = nameRow.Add(MakeField("insp.name", std::format("{}개 이름", targets.size()), kMixed));
      name.width = Length::Fill();
      name.onCommit = [this](Widget& w) {
        if (w.text2.empty() || w.text2 == kMixed) { needRebuild_ = true; return; }
        RenameSelection(w.text2);
      };
    } else {
      auto& name = nameRow.Add(MakeField("insp.name", "Name", o->name)); // F2 focuses it; Enter renames (command)
      name.width = Length::Fill();
      std::string id = o->id;
      name.onCommit = [this, id](Widget& w) {
        if (w.text2.empty() || !scene.Find(id) || scene.Find(id)->name == w.text2) { needRebuild_ = true; return; }
        Command cmd;
        cmd.name = "rename";
        cmd.target = id;
        cmd.args = std::format("{{\"name\":{}}}", Q(w.text2));
        std::string err;
        if (!bus.Execute(cmd, &err)) LogWarn("rename: {}", err);
      };
      if (o->prefab) nameRow.Add(MakeBadge("Prefab"));
      // Prefab instance (6-1): which prefab, revert every override, apply them to the prefab
      if (const std::string root = InstanceRootOf(scene, o->id); !root.empty()) {
        std::string canonical, path;
        ResolvePrefab(scene.Find(root)->prefabRef, canonical, nullptr, &path);
        auto& pr = inspector_->Add(MakeBox(Axis::Row, 6));
        pr.padL = 10; pr.padR = 10; pr.padB = 4;
        pr.crossAlign = Align::Center;
        pr.wrap = true; // U7
        auto& label = pr.Add(MakeLabel("프리팹  " + (path.empty() ? canonical : path) + (root != o->id ? "  (" + scene.Find(root)->name + ")" : "")));
        label.variant = 1;
        label.width = Length::Fill();
        const size_t count = PrefabOverrides(scene, root).size();
        pr.Add(MakeButton("insp.prefab.revert", std::format("되돌리기 ({})", count))).onClick = [this, root](Widget&) { RevertPrefab(root, ""); };
        pr.Add(MakeButton("insp.prefab.apply", "프리팹에 적용")).onClick = [this, root](Widget&) { ApplyPrefab(root); };
      }
    }
    // ---- Details views (UX-3): 자주 쓰는 값 / 바꾼 값 N / 전체 ----
    const std::vector<ChangedField> changed = ComputeChanged(const_cast<SceneObject*>(o));
    changedKey_.clear();
    for (const ChangedField& c : changed) changedKey_ += c.path + "=" + c.after + ";";
    std::set<std::string> frequent; // the fields edited most; the Transform's three until the user has edited a few
    {
      std::vector<std::pair<int, std::string>> byUse;
      for (auto& [p, n] : fieldUse_) byUse.push_back({-n, p});
      std::sort(byUse.begin(), byUse.end());
      for (size_t i = 0; i < byUse.size() && i < 8; ++i) frequent.insert(byUse[i].second);
      if (frequent.size() < 4)
        for (const char* p : {"Transform.position", "Transform.rotation", "Transform.scale"}) frequent.insert(p);
    }
    {
      auto& views = inspector_->Add(MakeBox(Axis::Row, 4));
      views.id = "insp.views";
      views.padL = 8; views.padR = 10; views.padT = 2; views.padB = 4;
      const std::pair<int, std::string> tabs[] = {{0, "자주 쓰는 값"}, {1, changed.empty() ? std::string("바꾼 값") : std::format("바꾼 값 {}", changed.size())}, {2, "전체"}};
      for (auto& [v, label] : tabs) {
        auto& b = views.Add(MakeButton(v == 0 ? "insp.view.frequent" : v == 1 ? "insp.view.changed" : "insp.view.all", label));
        b.variant = 4;
        b.selected = inspectorView == v;
        b.onClick = [this, v](Widget&) { inspectorView = v; needRebuild_ = true; };
      }
    }
    if (inspectorView == 1 && !multi) {
      if (changed.empty()) inspector_->Add(MakeLabel("기본값에서 바꾼 값이 없습니다")).Pad(12).variant = 1;
      int n = 0;
      for (const ChangedField& ch : changed) {
        auto& row = inspector_->Add(MakeBox(Axis::Row, 8));
        row.id = std::format("insp.chg.{}", n);
        row.padL = 10; row.padR = 10; row.padT = 2; row.padB = 2;
        row.crossAlign = Align::Center;
        auto& label = row.Add(MakeLabel(ch.label));
        label.width = Length::Px(110);
        auto& value = row.Add(MakeLabel(ch.before + "  →  " + ch.after));
        value.width = Length::Fill();
        value.variant = 1;
        row.Add(MakeButton(std::format("insp.chg.revert.{}", n), "되돌리기")).onClick = [fn = ch.revert](Widget&) { fn(); };
        ++n;
      }
      if (!changed.empty()) {
        auto& all = inspector_->Add(MakeBox(Axis::Row));
        all.padL = 10; all.padT = 8;
        std::vector<std::function<void()>> fns;
        for (const ChangedField& ch : changed) fns.push_back(ch.revert);
        all.Add(MakeButton("insp.chg.all", "모두 되돌리기")).onClick = [this, fns](Widget&) {
          bus.BeginGroup("바꾼 값 모두 되돌리기", "ui");
          for (const auto& fn : fns) fn();
          bus.EndGroup();
          needRebuild_ = true;
        };
      }
    }
    if (inspectorView == 0 && !multi) inspector_->Add(MakeLabel("자주 고치는 값이 여기에 모입니다")).Pad(12).variant = 1;
    // Runs one command per target; several targets = one undo group.
    auto runAll = [this, targets](const std::string& label, const std::function<Command(const std::string&)>& make) {
      if (targets.size() > 1) bus.BeginGroup(label + std::format(" ({}개)", targets.size()), "ui");
      for (auto& t : targets) {
        Command c = make(t);
        if (c.name.empty()) continue;
        std::string err;
        if (!bus.Execute(c, &err)) LogWarn("{}: {}", label, err);
      }
      if (targets.size() > 1) bus.EndGroup();
      needRefresh_ = true;
    };
    for (const Component& c : o->components) {
      if (inspectorView == 1 && !multi) break; // the changed-values list replaces the cards
      const TypeInfo& t = *c.type;
      bool everywhere = true;
      for (auto& id : targets) everywhere = everywhere && scene.Find(id)->Find(t.name);
      if (!everywhere) continue; // not common to the whole selection
      if (t.name == "Transform" && const_cast<SceneObject*>(o)->Find("UIElement")) continue; // B15 (D7): a UI element is placed by its UIElement, not in 3D
      const bool searching = !Trim(inspectorSearch).empty();
      const bool wholeCard = !searching || SearchMatches(inspectorSearch, {t.name, Pretty(t.name), KoreanName(t.name)});
      if (searching && !wholeCard) { // only cards with a matching field
        bool any = false;
        for (const TypeInfo* x = &t; x && !any; x = x->base)
          for (const FieldInfo& f : x->fields)
            any = any || ((f.flags & kEdit) && SearchMatches(inspectorSearch, {f.name, Pretty(f.name), KoreanName(t.name + "." + f.name)}));
        if (!any) continue;
      }
      if (inspectorView == 0 && !multi) { // 자주 쓰는 값: a card shows up only when one of its fields is a busy one
        bool any = false;
        for (const TypeInfo* x = &t; x && !any; x = x->base)
          for (const FieldInfo& f : x->fields) any = any || ((f.flags & kEdit) && frequent.count(t.name + "." + f.name));
        if (!any) continue;
      }
      auto& card = inspector_->Add(MakeCard("c." + t.name, Pretty(t.name), LanguageBadge(t)));
      card.collapsed = searching ? false : collapsed_.count(t.name) ? collapsed_[t.name] : false;
      card.tooltip = TermTooltip(t.name, {}); // the Korean name (U12: the title stays the engine term)
      std::vector<const TypeInfo*> chain;
      for (const TypeInfo* x = &t; x; x = x->base) chain.insert(chain.begin(), x);
      for (const TypeInfo* x : chain)
        for (const FieldInfo& f : x->fields) {
          if (!(f.flags & kEdit)) continue;
          if (t.name == "MorphTargets" && targets.size() == 1 && (f.name == "names" || f.name == "values")) continue; // sliders below (ANIM-8)
          if (!UIFieldShown(c, f.name)) continue; // B15: a UI element shows what its kind uses
          if (!wholeCard && !SearchMatches(inspectorSearch, {f.name, Pretty(f.name), KoreanName(t.name + "." + f.name)})) continue; // searching
          if (!f.meta.header.empty() && wholeCard) card.Add(MakeLabel(f.meta.header)).variant = 3; // section caption
          if (!ShowIfPasses(c, f.meta.showIf)) continue;                                // hidden until its condition holds
          std::string path = t.name + "." + f.name;
          if (inspectorView == 0 && !multi && !frequent.count(path)) continue;           // 자주 쓰는 값: only the busy fields
          FieldType type = f.value.type;
          // Pick instead of type: an enum becomes segmented buttons (few short names) or a combo box, a bool a switch
          const std::string shown = DisplayFor(targets, path, type);
          std::unique_ptr<Widget> made;
          if (type == FieldType::Enum && f.value.enumType) {
            std::vector<std::string> names;
            for (auto& [n, v] : f.value.enumType->values) names.push_back(n);
            made = MakeChoice("f." + path, Pretty(f.name), std::move(names), shown);
          } else if (type == FieldType::Bool) {
            made = MakeToggle("f." + path, Pretty(f.name), shown == "true");
            if (shown != "true" && shown != "false") made->text2 = shown; // several objects disagree: "—"
          } else {
            made = MakeField("f." + path, Pretty(f.name), shown);
            if (type == FieldType::Int32 || type == FieldType::Float || type == FieldType::Double || IsVectorLike(type)) {
              const std::string shortText = RoundNumbers(shown); // at most 4 decimals while nobody types; the full value stays in `full`
              if (shortText != shown) made->full = shown, made->text2 = shortText;
            }
          }
          auto& field = card.Add(std::move(made));
          field.tooltip = TermTooltip(t.name + "." + f.name, f.meta.tooltip); // first line: the Korean name (U12)
          bool numeric = type == FieldType::Int32 || type == FieldType::Float || type == FieldType::Double;
          // E-4b: drag the label to change a number; vectors get one box per axis (drag the X / Y / Z tag)
          field.scrub = (numeric || (IsVectorLike(type) && type != FieldType::Color)) && !multi;
          field.sliderInteger = type == FieldType::Int32;
          field.axes = multi ? 0 : type == FieldType::Vec2 ? 2 : type == FieldType::Vec3 ? 3 : type == FieldType::Vec4 || type == FieldType::Quat ? 4 : 0;
          if (f.meta.hasRange && numeric && !multi) { // Range -> slider (drag edits merge into one undo step)
            field.slider = true;
            field.sliderInteger = type == FieldType::Int32;
            field.sliderMin = f.meta.rangeMin;
            field.sliderMax = f.meta.rangeMax;
          }
          auto set = [this, targets, path, type, runAll](Widget& w) {
            if (w.text2 == kMixed) return; // untouched "—"
            std::string value = FromDisplay(w.text2, type);
            runAll("값 바꾸기: " + path, [&](const std::string& id) {
              Command cmd;
              cmd.name = "set";
              cmd.target = id;
              cmd.args = std::format("{{\"path\":{},\"value\":{}}}", Q(path), value);
              return cmd;
            });
          };
          field.onChange = set;
          field.onCommit = [this, set, path](Widget& w) {
            if (w.text2 != kMixed) ++fieldUse_[path];
            set(w);
          };
          if (type == FieldType::Color && !multi) { // colour box + HSV picker under the field (E-4b)
            field.swatch = true;
            double rgba[4] = {0, 0, 0, 1};
            ColorFromText(field.text2, rgba);
            field.swatchColor = {(float)rgba[0], (float)rgba[1], (float)rgba[2], 1};
            field.onSwatch = [this, path](Widget&) {
              openColor_ = openColor_ == path ? std::string() : path;
              needRebuild_ = true;
            };
          }
          if (type == FieldType::String) // a Project item dropped on a text field puts its path there (E-4b)
            field.onDrop = [set, fp = &field](Widget& dropped) {
              if (dropped.id.rfind("p.item.", 0) != 0) return;
              fp->text2 = dropped.id.substr(7);
              set(*fp);
            };
          // Right-click (E-4): back to the type's default, copy the value, paste one (Unity's field menu)
          field.onContext = [this, t = &t, fieldName = f.name, path, type, set](Widget& w, float x, float y) {
            if (!ui_) return;
            std::string def;
            if (t->create) {
              void* fresh = t->create();
              Registry::Get(fresh, *t, fieldName, def);
              if (t->destroy) t->destroy(fresh);
            }
            Widget* wp = &w;
            std::vector<UIContext::MenuItem> items;
            items.push_back({"기본값으로" + (def.empty() ? std::string() : "  (" + ToDisplay(def, type) + ")"), [this, wp, def, type, set] {
                               wp->text2 = ToDisplay(def, type);
                               set(*wp);
                             }, !def.empty()});
            items.push_back({"값 복사", [this, wp] { ui_->SetClipboard(wp->text2); }, wp->text2 != kMixed});
            if (wp->overridden) // 6-1: this field differs from the prefab
              items.push_back({"프리팹 값으로 되돌리기", [this, path, targets = selection_] {
                                 bus.BeginGroup("되돌리기: " + path, "ui");
                                 for (const std::string& id : targets) RevertPrefab(id, path);
                                 bus.EndGroup();
                               }, true});
            items.push_back({"값 붙여넣기", [this, wp, set] {
                               const std::string clip = ui_->Clipboard();
                               if (clip.empty()) return;
                               wp->text2 = clip;
                               set(*wp);
                             }, true});
            ui_->OpenMenu(x, y, std::move(items));
          };
          bindings_.push_back({&field, targets, path, type});
          if (type == FieldType::Color && openColor_ == path && !multi) { // the open picker: hue, saturation, value, alpha
            double rgba[4] = {0, 0, 0, 1};
            ColorFromText(field.text2, rgba);
            float h, sv, vv;
            Theme::ToHSV({(float)rgba[0], (float)rgba[1], (float)rgba[2], 1}, h, sv, vv);
            if (sv > 0.001f) pickerHue_ = h;
            auto& picker = card.Add(MakeBox(Axis::Column, 2));
            picker.id = "pick." + path;
            picker.padL = 18; picker.padB = 4;
            Widget* colorField = &field;
            const struct { const char* id; const char* label; double max; double value; } rows[] = {
                {"h", "색상", 359, pickerHue_}, {"s", "채도", 100, sv * 100}, {"v", "밝기", 100, vv * 100}, {"a", "불투명도", 100, rgba[3] * 100}};
            for (auto& r : rows) {
              auto& sl = picker.Add(MakeField("pick." + path + "." + r.id, r.label, std::format("{}", (int)std::lround(r.value))));
              sl.slider = sl.sliderInteger = true;
              sl.sliderMin = 0;
              sl.sliderMax = r.max;
              auto apply = [this, path, colorField, set](Widget&) {
                auto num = [&](const char* k) {
                  Widget* w = ui_ ? ui_->Find("pick." + path + "." + k) : nullptr;
                  return w ? (float)std::strtod(w->text2.c_str(), nullptr) : 0.f;
                };
                pickerHue_ = num("h");
                const Color col = Theme::FromHSV(num("h"), num("s") / 100, num("v") / 100, num("a") / 100);
                colorField->text2 = std::format("{}, {}, {}, {}", col.r, col.g, col.b, col.a);
                colorField->swatchColor = {col.r, col.g, col.b, 1};
                set(*colorField);
              };
              sl.onChange = apply;
              sl.onCommit = apply;
            }
          }
        }
      if (t.name == "MorphTargets" && targets.size() == 1) { // ANIM-8: one slider per blend shape of the model
        MorphTargets* mt = static_cast<MorphTargets*>(c.data);
        if (mt->names.empty()) card.Add(MakeLabel("모델의 블렌드 셰이프(모프 타깃)가 여기에 나열됩니다. MeshRenderer가 모프가 있는 glTF를 가리켜야 합니다")).variant = 1;
        const std::vector<float> before = mt->values;
        for (size_t i = 0; i < mt->names.size(); ++i) {
          const float v = i < mt->values.size() ? mt->values[i] : 0.f;
          auto& sl = card.Add(MakeField("morph." + std::to_string(i), mt->names[i], std::format("{:.2f}", v)));
          sl.slider = true;
          sl.sliderMin = 0;
          sl.sliderMax = 1;
          const std::string objectId = o->id;
          sl.onChange = [this, objectId, i](Widget& w) { // live: the picture follows the slider, no undo step yet
            if (SceneObject* so = scene.Find(objectId))
              if (Component* mc = so->Find("MorphTargets")) {
                MorphTargets& m = *static_cast<MorphTargets*>(mc->data);
                if (m.values.size() <= i) m.values.resize(i + 1, 0.f);
                m.values[i] = std::clamp((float)std::strtod(w.text2.c_str(), nullptr), 0.f, 1.f);
              }
          };
          sl.onCommit = [this, objectId, i, before](Widget& w) { // the end of the drag: one "set" command, one undo step
            SceneObject* so = scene.Find(objectId);
            Component* mc = so ? so->Find("MorphTargets") : nullptr;
            if (!mc) return;
            MorphTargets& m = *static_cast<MorphTargets*>(mc->data);
            std::vector<float> after = m.values;
            if (after.size() <= i) after.resize(i + 1, 0.f);
            after[i] = std::clamp((float)std::strtod(w.text2.c_str(), nullptr), 0.f, 1.f);
            m.values = before; // back to what the command will replace (so undo restores exactly this)
            if (after == before) return;
            std::string json = "[";
            for (size_t k = 0; k < after.size(); ++k) json += std::format("{}{}", k ? "," : "", after[k]);
            Command cmd;
            cmd.name = "set";
            cmd.target = objectId;
            cmd.args = std::format("{{\"path\":\"MorphTargets.values\",\"value\":{}}}", json + "]");
            std::string err;
            if (!bus.Execute(cmd, &err)) LogWarn("morph: {}", err);
            needRefresh_ = true;
          };
        }
      }
      if (t.name == "Animator" && playing && targets.size() == 1) { // 7-1: what it plays right now, and its variables
        const Animator& a = *static_cast<const Animator*>(c.data);
        card.Add(MakeLabel("실행 중")).variant = 3;
        animLiveId_ = o->id;
        auto& st = card.Add(MakeLabel(AnimLiveText(a, -1)));
        st.id = "anim.live.state";
        animLive_.push_back(&st);
        for (size_t i = 0; i < a.liveParams.size(); ++i) {
          auto& p = card.Add(MakeLabel(AnimLiveText(a, (int)i)));
          p.id = "anim.live." + a.liveParams[i].first;
          animLive_.push_back(&p);
        }
        animLiveParams_ = a.liveParams.size();
      }
      for (const TypeInfo* x : chain) // BFUNCTION(Button): one button per function, run as an undoable "call"
        for (const FunctionInfo& fn : x->functions) {
          if (!(fn.flags & kButton) || !fn.params.empty()) continue;
          auto& row = card.Add(MakeBox(Axis::Row));
          row.padL = 12; row.padT = 4; row.padB = 4;
          auto& btn = row.Add(MakeButton("b." + t.name + "." + fn.name, Pretty(fn.name)));
          std::string type = t.name, func = fn.name;
          btn.onClick = [runAll, type, func](Widget&) {
            runAll(type + "." + func, [&](const std::string& id) {
              Command cmd;
              cmd.name = "call";
              cmd.target = id;
              cmd.args = std::format("{{\"type\":{},\"function\":{}}}", Q(type), Q(func));
              return cmd;
            });
          };
        }
      // Component tools (UI review B7, U13): the ⋯ button in the card header and a right-click on it open one menu:
      // copy / paste values, save / apply the type's preset, back to defaults, remove
      card.onContext = [this, type = t.name](Widget&, float x, float y) { OpenComponentMenu(type, x, y); };
    }
    auto& addRow2 = inspector_->Add(MakeBox(Axis::Row, 6));
    addRow2.padL = 8; addRow2.padT = 6;
    addRow2.wrap = true; // U7
    addRow2.crossAlign = Align::Center;
    auto& addComp = addRow2.Add(MakeButton("insp.add", "+  컴포넌트 추가"));
    addComp.tooltip = "컴포넌트 추가: 목록에서 고르거나 이름을 입력";
    addComp.onClick = [this](Widget& w) { OpenAddComponentMenu(w.x, w.y + w.h + 2); };
    if (!multi && assets && InstanceRootOf(scene, o->id).empty()) // 6-1: this object becomes a prefab (also: drag it to the Project panel)
      addRow2.Add(MakeButton("insp.prefab.create", "+  프리팹 만들기")).onClick = [this, id = o->id](Widget&) {
        CreatePrefab(id, projectFolder_.empty() ? std::string("Prefabs") : projectFolder_); // the open Project folder, else Prefabs/
      };
    bool needPhysics = false; // 6-2: Rigidbody + Auto Collider in one click (one undo step)
    for (auto& id : targets) // not for game UI (UI review B15: a UI element has no 3D body)
      if (SceneObject* to = scene.Find(id); to && !to->Find("UIElement") && !to->Find("UICanvas"))
        needPhysics = needPhysics || !PhysicsWorld::AddPhysicsCommands(scene, id).empty();
    if (needPhysics)
      addRow2.Add(MakeButton("insp.physics", "+  물리 추가")).onClick = [this, targets](Widget&) {
        bus.BeginGroup("물리 추가", "ui");
        for (const std::string& id : targets)
          for (const Command& c : PhysicsWorld::AddPhysicsCommands(scene, id)) {
            std::string err;
            if (!bus.Execute(c, &err)) LogWarn("add physics: {}", err);
          }
        bus.EndGroup();
      };
    bool missing = false; // "paste as new component" when some selected object does not have the copied type yet
    for (auto& id : targets) missing = missing || (!clipType_.empty() && !scene.Find(id)->Find(clipType_));
    if (missing) {
      std::string type = clipType_, value = clipValue_;
      addRow2.Add(MakeButton("insp.pastenew", "+  붙여넣기: " + Pretty(type))).onClick = [this, type, value, runAll](Widget&) {
        runAll("새 컴포넌트로 붙여넣기: " + type, [&](const std::string& id) {
          Command cmd;
          if (scene.Find(id) && scene.Find(id)->Find(type)) return cmd; // already there: skip
          cmd.name = "addcomp";
          cmd.target = id;
          cmd.args = std::format("{{\"type\":{},\"value\":{}}}", Q(type), value);
          return cmd;
        });
      };
    }
  }
  showIfState_ = ShowIfState();
  if (ui_) ui_->ForgetRemovedWidgets();
  RebuildHistory();
}

// ---- Component menu (UI review B7) --------------------------------------------------------------------------------
bool EditorModel::ForSelection(const std::string& label, const std::function<Command(const std::string& id)>& make) {
  std::vector<Command> cmds;
  for (const std::string& id : selection_)
    if (scene.Find(id)) {
      Command c = make(id);
      if (!c.name.empty()) cmds.push_back(std::move(c));
    }
  if (cmds.empty()) return false;
  bus.BeginGroup(label + (cmds.size() > 1 ? std::format(" ({}개)", cmds.size()) : std::string()), "ui");
  bool ok = true;
  std::string err;
  for (const Command& c : cmds) ok = bus.Execute(c, &err) && ok;
  bus.EndGroup();
  if (!ok) LogWarn("{}: {}", label, err);
  return ok;
}

bool EditorModel::PasteComponent(const std::string& type) {
  if (clipType_ != type) { LogInfo("paste: the copied values are a {}, not a {}", clipType_.empty() ? "nothing" : clipType_, type); return false; }
  const std::string value = clipValue_;
  return ForSelection("값 붙여넣기: " + type, [&](const std::string& id) { return SetComp(id, type, value); });
}

bool EditorModel::ApplyPreset(const std::string& type) {
  std::string value;
  if (!LoadPreset(type, value)) return false;
  return ForSelection("프리셋 적용: " + type, [&](const std::string& id) { return SetComp(id, type, value); });
}

bool EditorModel::ResetComponent(const std::string& type) {
  const TypeInfo* t = Registry::Instance().Find(type);
  if (!t || !t->create) return false;
  void* fresh = t->create();
  ValueType vt;
  vt.type = FieldType::Struct;
  vt.structType = t;
  const std::string value = Registry::ToJson(fresh, vt);
  if (t->destroy) t->destroy(fresh);
  return ForSelection("기본값으로: " + type, [&](const std::string& id) { return SetComp(id, type, value); });
}

bool EditorModel::RemoveComponent(const std::string& type) {
  if (type == "Transform") return false;
  return ForSelection("컴포넌트 제거: " + type, [&](const std::string& id) {
    Command c;
    if (!scene.Find(id) || !scene.Find(id)->Find(type)) return c;
    c.name = "rmcomp";
    c.target = id;
    c.args = std::format(R"({{"type":{}}})", Q(type));
    return c;
  });
}

void EditorModel::OpenComponentMenu(const std::string& type, float x, float y) {
  if (!ui_) return;
  std::vector<UIContext::MenuItem> items;
  items.push_back({"값 복사", [this, type] { CopyComponent(type); }});
  UIContext::MenuItem paste{"값 붙여넣기", [this, type] { PasteComponent(type); }, clipType_ == type};
  if (clipType_ != type) paste.keys = clipType_.empty() ? "복사한 값 없음" : clipType_ + "의 값";
  items.push_back(std::move(paste));
  items.push_back({"프리셋 저장", [this, type] { SavePreset(type); }});
  std::string preset;
  const bool hasPreset = std::filesystem::exists(PathU8(PresetPath(type)));
  UIContext::MenuItem apply{"프리셋 적용", [this, type] { ApplyPreset(type); }, hasPreset};
  if (!hasPreset) apply.keys = "저장한 프리셋 없음";
  items.push_back(std::move(apply));
  items.push_back({"기본값으로", [this, type] { ResetComponent(type); }});
  if (type != "Transform") items.push_back({"컴포넌트 제거", [this, type] { RemoveComponent(type); }});
  ui_->OpenMenu(x, y, std::move(items));
}

// ---- Search (UI review B8) -----------------------------------------------------------------------------------------
bool EditorModel::SearchMatches(const std::string& query, std::initializer_list<std::string_view> texts) {
  auto lower = [](std::string_view v) { std::string o(v); for (char& c : o) c = (char)std::tolower((unsigned char)c); return o; };
  std::string all;
  for (std::string_view t : texts) all += lower(t) + "\n";
  std::istringstream words(lower(query));
  for (std::string w; words >> w;)
    if (all.find(w) == std::string::npos) return false;
  return true;
}

namespace {
// A search box for a panel: the text stays while typing (the panel rebuilds around it; the cursor stays at the end).
Widget& AddSearchBox(Widget& row, const std::string& id, const std::string& text, std::function<void(const std::string&)> changed) {
  auto& f = row.Add(MakeField(id, "", text));
  f.placeholder = "검색…";
  f.width = Length::Fill();
  f.cursor = f.anchor = text.size();
  f.tooltip = "이름으로 거르기 (여러 낱말은 모두 맞아야 함)";
  f.onEdit = [changed](Widget& w) { changed(w.text2); };
  f.onCommit = [changed](Widget& w) { changed(w.text2); };
  return f;
}
} // namespace

// ---- Making objects, adding components (UI review B1) ---------------------------------------------------------
const std::vector<EditorModel::CreateKind>& EditorModel::CreateKinds() {
  static const std::vector<CreateKind> k = {
      {"empty", "빈 오브젝트", ""},
      {"cube", "큐브", "3D 도형"}, {"sphere", "구", "3D 도형"}, {"plane", "평면", "3D 도형"}, {"cylinder", "원기둥", "3D 도형"}, {"cone", "원뿔", "3D 도형"},
      {"light.directional", "방향광", "라이트"}, {"light.point", "점광", "라이트"}, {"light.spot", "스포트라이트", "라이트"}, {"light.rect", "사각 조명", "라이트"}, {"light.tube", "튜브 조명", "라이트"},
      {"camera", "카메라", "렌더링"}, {"postvolume", "포스트 프로세스 볼륨", "렌더링"}, {"reflectionprobe", "반사 프로브", "렌더링"},
      {"water", "물", "렌더링"}, {"audio", "오디오 소스", "오디오·효과"}, {"particles", "파티클", "오디오·효과"},
      {"canvas", "UI 캔버스", "UI"}, {"ui.text", "UI 텍스트", "UI"}, {"ui.button", "UI 버튼", "UI"},
  };
  return k;
}

std::string EditorModel::ComponentGroup(const std::string& type) {
  static const std::vector<std::pair<const char*, std::vector<std::string>>> groups = {
      {"렌더링", {"MeshRenderer", "Light", "Camera", "Sky", "PostProcessVolume", "ColorGrading", "ReflectionProbe", "LightProbeVolume", "Blockout",
                  "CameraBookmark", "CameraShakeSource"}},
      {"물리", {"Rigidbody", "Collider", "PhysicsMaterial", "Rigidbody2D", "Collider2D", "Ragdoll"}},
      {"애니메이션", {"Animator", "AnimatorIK", "SpringBones", "MorphTargets"}},
      {"오디오", {"AudioSource", "AudioListener"}},
      {"UI", {"UICanvas", "UIElement", "UILook", "UIMotion", "UIFit", "UIRange", "UIPress", "UIList", "UIHint"}},
      {"효과", {"ParticleSystem"}},
      {"월드", {"Terrain", "Water", "WorldSettings"}},
      {"네트워크", {"NetworkObject", "NetworkTransform", "GameMode", "PlayerStart"}},
  };
  for (const auto& [group, types] : groups)
    if (std::find(types.begin(), types.end(), type) != types.end()) return group;
  return "스크립트"; // game components (C++ BCLASS, C# behaviours)
}

std::string EditorModel::CreateObject(const std::string& kind, const std::string& parentIn) {
  const CreateKind* ck = nullptr;
  for (const CreateKind& k : CreateKinds())
    if (kind == k.key) ck = &k;
  if (!ck) { LogWarn("create: unknown kind {}", kind); return {}; }
  std::string parent = parentIn;
  if (!parent.empty() && !scene.Find(parent)) parent.clear();
  struct Spec { const char* name; const char* comp; const char* value; const char* rot; const char* pos; };
  static const std::map<std::string, Spec> specs = {
      {"empty", {"GameObject", nullptr, nullptr, nullptr, nullptr}},
      {"cube", {"Cube", "MeshRenderer", R"({"mesh":"Cube"})", nullptr, nullptr}},
      {"sphere", {"Sphere", "MeshRenderer", R"({"mesh":"Sphere"})", nullptr, nullptr}},
      {"plane", {"Plane", "MeshRenderer", R"({"mesh":"Plane"})", nullptr, nullptr}},
      {"cylinder", {"Cylinder", "MeshRenderer", R"({"mesh":"Cylinder"})", nullptr, nullptr}},
      {"cone", {"Cone", "MeshRenderer", R"({"mesh":"Cone"})", nullptr, nullptr}},
      {"light.directional", {"Directional Light", "Light", R"({"type":"Directional"})", "[-45,-30,0]", nullptr}},
      {"light.point", {"Point Light", "Light", R"({"type":"Point"})", nullptr, "[0,2,0]"}},
      {"light.spot", {"Spot Light", "Light", R"({"type":"Spot"})", "[-90,0,0]", "[0,3,0]"}},
      {"light.rect", {"Rect Light", "Light", R"({"type":"Rect"})", "[-90,0,0]", "[0,3,0]"}},
      {"light.tube", {"Tube Light", "Light", R"({"type":"Tube"})", nullptr, "[0,2,0]"}},
      {"camera", {"Camera", "Camera", nullptr, nullptr, "[0,1,-5]"}},
      {"postvolume", {"Post Process Volume", "PostProcessVolume", nullptr, nullptr, nullptr}},
      {"reflectionprobe", {"Reflection Probe", "ReflectionProbe", nullptr, nullptr, "[0,1,0]"}},
      {"water", {"Water", "Water", nullptr, nullptr, nullptr}},
      {"audio", {"Audio Source", "AudioSource", nullptr, nullptr, nullptr}},
      {"particles", {"Particle System", "ParticleSystem", nullptr, nullptr, nullptr}},
      {"canvas", {"Canvas", "UICanvas", nullptr, nullptr, nullptr}},
      {"ui.text", {"Text", "UIElement", R"({"kind":"Text","text":"Text","size":[300,60]})", nullptr, nullptr}},
      {"ui.button", {"Button", "UIElement", R"({"kind":"Button","text":"Button","size":[240,64]})", nullptr, nullptr}},
  };
  const Spec& sp = specs.at(kind);
  bus.BeginGroup(std::string("만들기: ") + sp.name, "ui");
  std::string err;
  bool ok = true;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    if (!ok) return;
    Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    ok = bus.Execute(c, &err);
  };
  if (kind.rfind("ui.", 0) == 0) { // a UI element lives under a canvas: the parent's, else the first one, else a new one
    std::string canvas;
    for (SceneObject* p = parent.empty() ? nullptr : scene.Find(parent); p && canvas.empty(); p = p->parent.empty() ? nullptr : scene.Find(p->parent))
      if (p->Find("UICanvas")) canvas = p->id;
    if (canvas.empty())
      for (const std::string& r : scene.Roots())
        if (SceneObject* o = scene.Find(r); o && o->Find("UICanvas") && canvas.empty()) canvas = r;
    if (canvas.empty()) {
      canvas = scene.NewId();
      run("add", "", std::format(R"({{"id":{},"name":"Canvas"}})", Q(canvas)));
      run("addcomp", canvas, R"({"type":"UICanvas"})");
    }
    if (parent.empty() || !scene.Find(parent) || (!scene.Find(parent)->Find("UICanvas") && !scene.Find(parent)->Find("UIElement"))) parent = canvas;
  }
  auto taken = [&](const std::string& name) { // a free name among the new object's siblings: "Cube", "Cube (1)", ...
    const std::vector<std::string>& sib = parent.empty() ? scene.Roots() : scene.Find(parent)->children;
    for (const std::string& s : sib)
      if (SceneObject* o = scene.Find(s); o && o->name == name) return true;
    return false;
  };
  std::string name = sp.name;
  for (int n = 1; taken(name); ++n) name = std::format("{} ({})", sp.name, n);
  const std::string id = scene.NewId();
  run("add", "", std::format(R"({{"id":{},"name":{},"parent":{}}})", Q(id), Q(name), Q(parent)));
  if (sp.comp) run("addcomp", id, sp.value ? std::format(R"({{"type":"{}","value":{}}})", sp.comp, sp.value) : std::format(R"({{"type":"{}"}})", sp.comp));
  if (sp.rot) run("set", id, std::format(R"({{"path":"Transform.rotation","value":{}}})", sp.rot));
  if (sp.pos) run("set", id, std::format(R"({{"path":"Transform.position","value":{}}})", sp.pos));
  bus.EndGroup();
  if (!ok) {
    LogWarn("create {}: {}", kind, err);
    std::string undoErr;
    bus.Undo(&undoErr); // the half-made group goes away
    return {};
  }
  if (!parent.empty()) folded_.erase(parent); // the new child is visible
  pendingSelect_ = id;
  pendingSelectMode_ = 0;
  return id;
}

bool EditorModel::AddComponentToSelection(const std::string& type) {
  std::vector<std::string> targets;
  for (const std::string& id : selection_)
    if (SceneObject* o = scene.Find(id); o && !o->Find(type)) targets.push_back(id);
  if (targets.empty()) return false;
  bus.BeginGroup("컴포넌트 추가: " + type, "ui");
  bool ok = true;
  std::string err;
  for (const std::string& id : targets) {
    Command c;
    c.name = "addcomp";
    c.target = id;
    c.args = std::format(R"({{"type":{}}})", Q(type));
    ok = ok && bus.Execute(c, &err);
  }
  bus.EndGroup();
  if (!ok) LogWarn("add component {}: {}", type, err);
  return ok;
}

void EditorModel::OpenCreateMenu(float x, float y, const std::string& parent) {
  if (!ui_) return;
  std::vector<UIContext::MenuItem> items;
  std::string group = "-";
  for (const CreateKind& k : CreateKinds()) {
    if (group != k.group && *k.group) items.push_back({k.group, nullptr, false, false, {}, true});
    group = k.group;
    std::string key = k.key;
    UIContext::MenuItem it{k.label, [this, key, parent] { CreateObject(key, parent); }};
    if (key == "empty" && shortcuts) it.keys = shortcuts->KeysOf("edit.createEmpty");
    static const std::map<std::string, const char*> icons = {{"empty", "obj-object"}, {"light.directional", "comp-sun"}, {"light.point", "comp-light"},
        {"light.spot", "comp-spot"}, {"camera", "comp-camera"}, {"postvolume", "comp-post-process"}, {"reflectionprobe", "comp-reflection-probe"},
        {"water", "comp-water"}, {"audio", "comp-audio"}, {"particles", "comp-particles"}, {"canvas", "comp-ui-canvas"}, {"ui.text", "comp-subtitle"},
        {"ui.button", "comp-ui-element"}, {"sprite", "comp-sprite"}, {"camera2d", "comp-camera"}, {"tilemap", "comp-tilemap"}, {"spline", "comp-spline"}, {"terrain", "comp-terrain"}};
    auto icon = icons.find(key);
    it.icon = icon != icons.end() ? icon->second : "comp-mesh"; // the rest are shapes
    items.push_back(std::move(it));
  }
  ui_->OpenMenu(x, y, std::move(items), true);
}

void EditorModel::OpenAddComponentMenu(float x, float y) {
  if (!ui_ || selection_.empty()) return;
  std::map<std::string, std::vector<std::string>> byGroup; // group -> component types, in a fixed group order below
  for (const TypeInfo* t : Registry::Instance().Types()) {
    if (std::find(t->tags.begin(), t->tags.end(), "Component") == t->tags.end() || t->name == "Transform") continue;
    byGroup[ComponentGroup(t->name)].push_back(t->name);
  }
  std::vector<UIContext::MenuItem> items;
  for (const char* g : {"렌더링", "물리", "애니메이션", "오디오", "UI", "효과", "월드", "네트워크", "스크립트"}) {
    auto it = byGroup.find(g);
    if (it == byGroup.end()) continue;
    std::sort(it->second.begin(), it->second.end(), [](const std::string& a, const std::string& b) { return Pretty(a) < Pretty(b); });
    items.push_back({g, nullptr, false, false, {}, true});
    for (const std::string& type : it->second) {
      bool missing = false; // some selected object can still take it
      for (const std::string& id : selection_)
        if (SceneObject* o = scene.Find(id); o && !o->Find(type)) missing = true;
      UIContext::MenuItem item{Pretty(type), [this, type] { AddComponentToSelection(type); }, missing};
      item.keys = missing ? KoreanName(type) : std::string("이미 있음"); // the Korean name: shown and searched
      item.icon = ComponentIconName(type);
      if (item.icon == "comp-component") {
        const TypeInfo* info = Registry::Instance().Find(type);
        if (info && *LanguageBadge(*info)) item.icon = std::string_view(LanguageBadge(*info)) == "Lua" ? "comp-lua" : "comp-script";
      }
      items.push_back(std::move(item));
    }
  }
  ui_->OpenMenu(x, y, std::move(items), true);
}

void EditorModel::OpenHierarchyMenu(const std::string& id, float x, float y) {
  if (!ui_ || !scene.Find(id)) return;
  if (std::find(selection_.begin(), selection_.end(), id) == selection_.end()) ApplySelection(id, 0); // right-click selects (Unity)
  SceneObject* o = scene.Find(id);
  auto keys = [this](const char* action) { return shortcuts ? shortcuts->KeysOf(action) : std::string(); };
  std::vector<UIContext::MenuItem> items;
  items.push_back({"자식 만들기…", [this, id, x, y] { OpenCreateMenu(x, y, id); }});
  items.push_back({"복제", [this] { Duplicate(); }, true, false, keys("edit.duplicate")});
  items.push_back({"이름 바꾸기", [this] {
                     if (Widget* f = ui_ ? ui_->Find("insp.name") : nullptr) { ui_->Focus(f); f->anchor = 0; f->cursor = f->text2.size(); }
                   }, true, false, keys("edit.rename")});
  items.push_back({"삭제", [this] { DeleteSelected(); }, true, false, keys("edit.delete")});
  if (assets && InstanceRootOf(scene, id).empty())
    items.push_back({"프리팹 만들기", [this, id] { CreatePrefab(id, projectFolder_.empty() ? std::string("Prefabs") : projectFolder_); }});
  if (!o->parent.empty())
    items.push_back({"부모에서 빼기", [this, id] { moveSource_ = id; moveTarget_.clear(); pendingMove_ = true; }});
  ui_->OpenGroupedMenu(x, y, std::move(items), {"복제", "이름 바꾸기", "삭제", "부모에서 빼기"});
}

// ---- Prefabs (6-1) ----------------------------------------------------------------------------------------------
void EditorModel::UpdateOverrides() {
  overridden_.clear();
  std::set<std::string> roots;
  for (const std::string& id : selection_)
    if (std::string r = InstanceRootOf(scene, id); !r.empty()) roots.insert(r);
  for (const std::string& r : roots)
    for (const PrefabOverride& ov : PrefabOverrides(scene, r)) overridden_.insert(ov.object + "|" + ov.path);
}

std::string EditorModel::CreatePrefab(const std::string& id, const std::string& folder, const std::string& ext) {
  SceneObject* o = scene.Find(id);
  if (!o || !assets) { LogWarn("prefab: {}", !o ? "no object " + id : std::string("no project is open")); return ""; }
  if (!InstanceRootOf(scene, id).empty()) { LogWarn("prefab: {} is already part of a prefab instance", o->name); return ""; }
  std::string base;
  for (char ch : o->name) base += (std::isalnum((unsigned char)ch) || ch == ' ' || ch == '_' || ch == '-' || (unsigned char)ch >= 0x80) ? ch : '_';
  if (base.empty()) base = "Prefab";
  const std::string dir = folder.empty() ? "" : folder + "/";
  std::string path = dir + base + ext;
  for (int k = 1; assets->ByPath(path); ++k) path = std::format("{}{} {}{}", dir, base, k, ext);
  const std::filesystem::path full = PathU8(assets->Root()) / PathU8(path);
  const std::u8string fu = full.u8string();
  std::string err;
  if (!SaveTextFile(std::string(fu.begin(), fu.end()), WritePrefabText(scene, id), &err)) { LogWarn("prefab: {}", err); return ""; }
  assets->Refresh();
  const AssetRecord* rec = assets->ByPath(path);
  if (!rec) { LogWarn("prefab: {} was written but is not in the project", path); return ""; }
  // the object becomes an instance of it, where it stood: one undo step (the file stays)
  const std::string parent = o->parent;
  const int index = scene.IndexInParent(id);
  std::string pos = "[0,0,0]", rot = "[0,0,0]";
  if (const Component* tc = o->Find("Transform")) {
    Registry::Get(tc->data, *tc->type, "position", pos);
    Registry::Get(tc->data, *tc->type, "rotation", rot);
  }
  bus.BeginGroup("프리팹 만들기: " + base, "ui");
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    if (!bus.Execute(c, &err)) LogWarn("prefab: {}", err);
  };
  run("del", id, "{}");
  run("addprefab", "", std::format(R"({{"prefab":"guid:{}","id":{},"parent":{},"index":{}}})", rec->guid, Q(id), Q(parent), index));
  run("set", id, std::format(R"({{"path":"Transform.position","value":{}}})", pos));
  run("set", id, std::format(R"({{"path":"Transform.rotation","value":{}}})", rot));
  bus.EndGroup();
  LogInfo("prefab: created {} from {}", path, id);
  Select(id);
  ProjectChanged();
  return path;
}

std::string EditorModel::AddPrefabInstance(const std::string& prefab, const std::string& parent, const Vec3* position) {
  const std::string id = scene.NewId();
  Command c;
  c.name = "addprefab";
  c.args = std::format(R"({{"prefab":{},"id":{},"parent":{}{}}})", Q(prefab), Q(id), Q(parent),
                       position ? std::format(R"(,"pos":[{},{},{}])", position->x, position->y, position->z) : std::string());
  std::string err;
  if (!bus.Execute(c, &err)) { LogWarn("prefab: {}", err); return ""; }
  Select(id);
  return id;
}

bool EditorModel::ApplyPrefab(const std::string& id) {
  const std::string root = InstanceRootOf(scene, id);
  if (root.empty()) return false;
  const std::string ref = scene.Find(root)->prefabRef, text = WritePrefabText(scene, root);
  std::string err;
  if (!SavePrefabFile(ref, text, &err)) { LogWarn("prefab: apply: {}", err); return false; }
  const int n = ReloadPrefab(scene, ref, &text);
  LogInfo("prefab: applied {} to its prefab ({} instance(s) follow)", root, n);
  needRebuild_ = true;
  return true;
}

bool EditorModel::RevertPrefab(const std::string& id, const std::string& path) {
  const std::vector<Command> cmds = RevertPrefabCommands(scene, path.empty() ? InstanceRootOf(scene, id) : id, path);
  if (cmds.empty()) return false;
  bus.BeginGroup(path.empty() ? "프리팹 값으로 되돌리기" : "되돌리기: " + path, "ui");
  for (const Command& c : cmds) {
    std::string err;
    if (!bus.Execute(c, &err)) LogWarn("prefab: revert: {}", err);
  }
  bus.EndGroup();
  return true;
}

void EditorModel::PrefabFilesChanged(const std::vector<std::string>& paths) {
  if (!assets) return;
  int rebuilt = 0;
  for (const std::string& p : paths)
    if (p.ends_with(".prefab") || p.ends_with(".ui"))
      if (const AssetRecord* r = assets->ByPath(p)) rebuilt += ReloadPrefab(scene, "guid:" + r->guid);
  if (rebuilt > 0) needRebuild_ = true;
}

// UX-3: the fields of `o` that differ from the default (a plain object) or from the prefab (an instance), with the
// action that puts the old value back.
std::vector<EditorModel::ChangedField> EditorModel::ComputeChanged(SceneObject* op) {
  SceneObject* o = op;
  std::vector<ChangedField> changed;
    {
      const std::string root = InstanceRootOf(scene, o->id);
      if (!root.empty()) { // a prefab instance: what differs from the prefab, back to the prefab's value
        Scene ref; // the prefab as it is, to show the value the revert brings back
        const bool haveRef = InstantiatePrefab(ref, scene.Find(root)->prefabRef, root, "", -1);
        for (const PrefabOverride& ov : PrefabOverrides(scene, root)) {
          if (ov.object != o->id) continue;
          const std::string path = ov.path, id = o->id;
          const std::string type = path.substr(0, path.find('.')), field = path.substr(path.find('.') + 1);
          std::string cur;
          const FieldInfo* fi = nullptr;
          if (const Component* c = const_cast<SceneObject*>(o)->Find(type)) {
            Registry::Get(c->data, *c->type, field, cur);
            fi = c->type->FindField(field);
          }
          std::string was = "프리팹";
          if (haveRef && fi)
            if (const SceneObject* ro = ref.Find(ov.object))
              if (const Component* rc = const_cast<SceneObject*>(ro)->Find(type)) {
                std::string pv;
                if (Registry::Get(rc->data, *rc->type, field, pv)) was = ToDisplay(pv, fi->value.type);
              }
          changed.push_back({path, Pretty(field), was, fi ? ToDisplay(cur, fi->value.type) : cur, [this, id, path] {
            bus.BeginGroup("프리팹 값으로 되돌리기: " + path, "ui");
            RevertPrefab(id, path);
            bus.EndGroup();
          }});
        }
      } else { // a plain object: what differs from a fresh component's defaults
        for (const Component& c : o->components) {
          const TypeInfo& t = *c.type;
          if (!t.create) continue;
          void* fresh = t.create();
          for (const TypeInfo* x = &t; x; x = x->base)
            for (const FieldInfo& f : x->fields) {
              if (!(f.flags & kEdit) || !UIFieldShown(c, f.name)) continue;
              std::string cur, def;
              Registry::Get(c.data, t, f.name, cur);
              Registry::Get(fresh, t, f.name, def);
              if (cur == def) continue;
              const std::string path = t.name + "." + f.name, id = o->id;
              const FieldType ft = f.value.type;
              const std::string defText = ToDisplay(def, ft);
              changed.push_back({path, Pretty(f.name), defText, ToDisplay(cur, ft), [this, id, path, ft, defText] {
                                   Command cmd;
                                   cmd.name = "set";
                                   cmd.target = id;
                                   cmd.args = std::format("{{\"path\":{},\"value\":{}}}", Q(path), FromDisplay(defText, ft));
                                   std::string err;
                                   bus.BeginGroup("값 되돌리기: " + path, "ui"); // its own undo step, never merged into the edit before it
                                   if (!bus.Execute(cmd, &err)) LogWarn("revert {}: {}", path, err);
                                   bus.EndGroup();
                                 }});
            }
          if (t.destroy) t.destroy(fresh);
        }
      }
    }
  return changed;
}

void EditorModel::Refresh() {
  needRefresh_ = false;
  if (ShowIfState() != showIfState_) { Rebuild(); return; } // a ShowIf condition flipped: fields appear or go away
  if (inspector_ && selection_.size() == 1 && inspectAsset_.empty() && scene.Find(selection_[0])) { // UX-3: the 바꾼 값 count follows edits
    const std::vector<ChangedField> now = ComputeChanged(scene.Find(selection_[0]));
    std::string key;
    for (const ChangedField& c : now) key += c.path + "=" + c.after + ";";
    if (key != changedKey_) {
      changedKey_ = key;
      if (Widget* tab = ui_ ? ui_->Find("insp.view.changed") : nullptr) tab->text = now.empty() ? std::string("바꾼 값") : std::format("바꾼 값 {}", now.size()); // in place: no rebuild while typing
      bool typing = false;
      for (const Binding& b : bindings_) typing = typing || b.field->edited;
      if (inspectorView == 1 && !typing) { Rebuild(); return; }
    }
  }
  if (inspector_) { // 7-1: a playing Animator shows its state and variables (rows appear with play, follow each frame)
    SceneObject* so = playing && selection_.size() == 1 ? scene.Find(selection_[0]) : nullptr;
    Component* ac = so ? so->Find("Animator") : nullptr;
    const Animator* a = ac ? static_cast<const Animator*>(ac->data) : nullptr;
    if ((a != nullptr) != !animLive_.empty() || (a && (animLiveId_ != so->id || a->liveParams.size() != animLiveParams_))) { Rebuild(); return; }
    for (size_t i = 0; a && i < animLive_.size(); ++i) animLive_[i]->text = AnimLiveText(*a, (int)i - 1);
  }
  for (Binding& b : bindings_) {
    if (b.field->edited) continue; // the user is typing: do not overwrite
    b.field->text2 = DisplayFor(b.targets, b.path, b.type);
    b.field->cursor = std::min(b.field->cursor, b.field->text2.size());
    b.field->anchor = std::min(b.field->anchor, b.field->text2.size());
  }
}
}

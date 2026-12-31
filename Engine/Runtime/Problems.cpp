#include "Runtime/Problems.h"
#include "Assets/AssetDatabase.h"
#include "Assets/AssetRefs.h"
#include "Core/Utf8Path.h"
#include "Graph/Graph.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphDoc.h"
#include "Scene/Components.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <luacode.h>
#include <yyjson.h>

namespace bdg {
namespace fs = std::filesystem;

namespace {
std::string Q(const std::string& s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"') o += "\\\"";
    else if (c == '\\') o += "\\\\";
    else if (c == '\n') o += "\\n";
    else if (c == '\r') o += "\\r";
    else if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
    else o += (char)c;
  }
  return o + "\"";
}
std::string Lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}

bool IsPlayer(const SceneObject& o) {
  if (!o.name.empty() && (o.name[0] == 'p' || o.name[0] == 'P') && o.name.size() <= 12) {
    const std::string n = Lower(o.name);
    if (n.rfind("player", 0) == 0) { // "Player", "Player 2", "player1"
      size_t i = 6;
      while (i < n.size() && n[i] == ' ') ++i;
      while (i < n.size() && std::isdigit((unsigned char)n[i])) ++i;
    if (i == n.size()) return true;
    }
  }
  for (const Component& c : o.components)
    if (c.type && c.type->name.size() > 10 && c.type->name.ends_with("Controller")) return true;
  return false;
}

bool IsBuiltinMesh(const std::string& m) { // "Cube", "cube": no allocation (this runs for every object)
  auto ieq = [&](std::string_view b) {
    if (m.size() != b.size()) return false;
    for (size_t i = 0; i < m.size(); ++i)
      if (std::tolower((unsigned char)m[i]) != b[i]) return false;
    return true;
  };
  return ieq("cube") || ieq("plane") || ieq("sphere") || ieq("cylinder") || ieq("cone");
}

bool HasBody(const SceneObject& o) {
  for (const Component& c : o.components)
    if (c.type && (c.type->name == "Collider" || c.type->name == "Collider2D" || c.type->name == "Rigidbody" || c.type->name == "Rigidbody2D"))
      return true;
  return false;
}

// "graphfix" {key, file, text}: the whole graph file becomes `text`; the inverse holds what it was. An open graph
// document follows (and counts as saved: the file is what it shows).
bool ApplyGraphFix(Scene&, Command& cmd, Command& inv, std::string* error) {
  std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(cmd.args.data(), cmd.args.size(), 0), yyjson_doc_free);
  yyjson_val* a = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
  auto str = [&](const char* k) {
    const char* s = a ? yyjson_get_str(yyjson_obj_get(a, k)) : nullptr;
    return std::string(s ? s : "");
  };
  const std::string key = str("key"), file = str("file"), text = str("text");
  if (file.empty()) {
    if (error) *error = "graphfix: needs {\"key\", \"file\", \"text\"}";
    return false;
  }
  std::string old;
  if (!ReadTextU8(file, old)) {
    if (error) *error = "graphfix: cannot read " + file;
    return false;
  }
  {
    std::ofstream o(PathU8(file), std::ios::binary | std::ios::trunc);
    o.write(text.data(), (std::streamsize)text.size());
    if (!o) {
      if (error) *error = "graphfix: cannot write " + file;
      return false;
    }
  }
  if (GraphDoc* d = GraphDocs::Instance().Get(key)) {
    d->graph = Graph::Parse(text);
    d->savedRev = ++d->rev;
  }
  inv.name = "graphfix";
  inv.target = cmd.target;
  inv.args = std::format(R"({{"key":{},"file":{},"text":{}}})", Q(key), Q(file), Q(old));
  return true;
}
std::string LabelGraphFix(const Scene&, const Command& cmd) {
  std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(cmd.args.data(), cmd.args.size(), 0), yyjson_doc_free);
  const char* k = doc ? yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(doc.get()), "key")) : nullptr;
  return std::format("Repair {}", k ? k : "graph");
}
void RegisterGraphFix() {
  static const bool once = [] {
    CommandBus::RegisterHandler("graphfix", ApplyGraphFix, LabelGraphFix);
    return true;
  }();
  (void)once;
}

// The commands of one fix (run inside a group by the callers).
bool RunFix(const Problem& p, CommandBus& bus, std::string& note, std::string* error) {
  auto exec = [&](const char* name, const std::string& target, std::string args) {
    Command c;
    c.name = name;
    c.target = target;
    c.args = std::move(args);
    return bus.Execute(c, error);
  };
  if (p.kind == "material") {
    if (!exec("set", p.target, R"({"path":"MeshRenderer.material","value":""})")) return false;
    note = std::format("{}에 기본 머티리얼을 넣었습니다", p.data);
    return true;
  }
  if (p.kind == "asset" && !p.fix.empty()) {
    if (!exec("set", p.target, R"({"path":"MeshRenderer.mesh","value":"Cube"})")) return false;
    note = std::format("{}의 메시를 Cube로 바꿨습니다", p.data);
    return true;
  }
  if (p.kind == "collider") {
    const bool twoD = p.line == 2; // FindProblems marks a 2D scene
    if (!exec("addcomp", p.target, twoD ? R"({"type":"Collider2D","value":{"shape":"Capsule","radius":0.35,"height":1.8}})"
                                         : R"({"type":"Collider","value":{"shape":"Capsule","radius":0.35,"height":1.8}})"))
      return false;
    note = std::format("{}에 Capsule Collider를 넣었습니다", p.data);
    return true;
  }
  if (p.kind == "camera" && p.target.empty()) { // none: a Main Camera looking at the origin
    Command add;
    add.name = "add";
    add.args = R"({"name":"Main Camera"})";
    const size_t before = bus.Log().size();
    if (!bus.Execute(add, error)) return false;
    // the id it got is in the logged line
    std::string id;
    for (size_t i = before; i < bus.Log().size() && id.empty(); ++i)
      if (yyjson_doc* d = yyjson_read(bus.Log()[i].data(), bus.Log()[i].size(), 0)) {
        if (const char* t = yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(d), "target"))) id = t;
        yyjson_doc_free(d);
      }
    if (id.empty() || !exec("addcomp", id, R"({"type":"Camera"})") || !exec("set", id, R"({"path":"Transform.position","value":[0,2,-8]})"))
      return false;
    note = "Main Camera를 넣었습니다";
    return true;
  }
  if (p.kind == "camera") { // several: only the one play uses keeps its Camera
    std::vector<std::string> others;
    std::string keep;
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(p.data.data(), p.data.size(), 0), yyjson_doc_free);
    yyjson_val* arr = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
    for (size_t i = 0, n = yyjson_arr_size(arr); i < n; ++i)
      if (const char* s = yyjson_get_str(yyjson_arr_get(arr, i))) (i == 0 ? keep : others.emplace_back()) = s;
    for (const std::string& id : others)
      if (!exec("rmcomp", id, R"({"type":"Camera"})")) return false;
    note = std::format("다른 카메라 {}개에서 Camera를 뺐습니다", others.size());
    return true;
  }
  if (p.kind == "graph" && !p.fix.empty()) {
    std::string text;
    if (!ReadTextU8(p.data, text)) {
      if (error) *error = "cannot read " + p.data;
      return false;
    }
    auto g = Graph::Parse(text);
    const std::vector<std::string> log = g->Repair();
    if (log.empty()) {
      if (error) *error = "nothing to repair in " + p.target;
      return false;
    }
    RegisterGraphFix();
    if (!exec("graphfix", "", std::format(R"({{"key":{},"file":{},"text":{}}})", Q(p.target), Q(p.data), Q(g->Write())))) return false;
    note = std::format("{}에서 {}곳을 고쳤습니다", p.target, log.size());
    return true;
  }
  if (error) *error = "this problem has no fix here";
  return false;
}
} // namespace

bool FindGraphProblem(const ProblemInputs::GraphFile& gf, Problem& p) {
  auto g = Graph::Parse(gf.text);
  if (g->problems.empty() && g->warnings.empty()) return false;
  if (g->problems.empty()) { // runs, but a function has a line that stops its caller (or calls run too deep)
    p = {"graph", gf.key, std::format("{}에 주의할 곳 {}개가 있습니다", PathToU8(PathU8(gf.key).filename()), g->warnings.size()), g->warnings.front(), "", false, gf.file};
    return true;
  }
  auto copy = Graph::Parse(gf.text);
  const bool repairable = !copy->Repair().empty();
  int left = 0;
  for (const GraphNode& n : copy->nodes) left += !n.error.empty();
  p = {"graph", gf.key, std::format("{}에 문제 {}개가 있습니다", PathToU8(PathU8(gf.key).filename()), g->problems.size()), g->problems.front(),
       repairable ? "고치기" : "", repairable && left == 0, gf.file};
  const std::string& first = g->problems.front();
  if (first.rfind("line ", 0) == 0) p.line = std::atoi(first.c_str() + 5);
  return true;
}

void ProblemScan::Begin(const Scene& scene) {
  stack_.assign(scene.Roots().rbegin(), scene.Roots().rend());
  out_.clear();
  cameras_.clear();
  players_.clear();
  twoD_ = false;
  objects = 0;
}

bool ProblemScan::Step(const Scene& scene, const ProblemInputs& in, size_t budget) {
  static const std::set<std::string> builtinMeshes = {"plane", "cube", "sphere", "cylinder", "cone"};
  const TypeInfo* camT = &Camera::StaticType();
  const TypeInfo* mrT = &MeshRenderer::StaticType();
  const TypeInfo* gbT = &GraphBehaviour::StaticType();
  for (size_t n = 0; n < budget && !stack_.empty(); ++n) {
    const SceneObject* found = scene.Find(stack_.back());
    stack_.pop_back();
    if (!found) continue; // gone since the scan began
    const SceneObject& o = *found;
    ++objects;
    for (auto c = o.children.rbegin(); c != o.children.rend(); ++c) stack_.push_back(*c);
    const MeshRenderer* mr = nullptr;
    const GraphBehaviour* gb = nullptr;
    for (const Component& c : o.components) {
      if (c.type == camT) cameras_.push_back({o.id, o.name});
      else if (c.type == mrT) mr = static_cast<const MeshRenderer*>(c.data);
      else if (c.type == gbT) gb = static_cast<const GraphBehaviour*>(c.data);
      else if (c.type && (c.type->name == "Collider2D" || c.type->name == "Rigidbody2D")) twoD_ = true;
    }
    if (mr && in.assetNames) {
      const std::string& mesh = mr->mesh;
      const std::string& mat = mr->material;
      if (!mesh.empty() && !in.assetNames->count(mesh) && !IsBuiltinMesh(mesh) && !builtinMeshes.count(Lower(PathToU8(PathU8(mesh).stem()))))
        out_.push_back({"asset", o.id, std::format("{}의 메시 '{}'가 프로젝트에 없습니다", o.name, mesh), "회색 상자로 대신 그려집니다",
                        "Cube로 바꾸기", false, o.name});
      if (!mat.empty() && mat.rfind("bdg:", 0) != 0 && !in.assetNames->count(mat))
        out_.push_back({"material", o.id, std::format("{}의 머티리얼 '{}'가 없습니다", o.name, mat), "이름 규칙 색으로 그려집니다",
                        "기본 머티리얼 넣기", true, o.name});
    }
    if (gb && in.assetNames && !gb->graph.empty() && !in.assetNames->count(gb->graph))
      out_.push_back({"asset", o.id, std::format("{}의 그래프 '{}'가 프로젝트에 없습니다", o.name, gb->graph), "이 오브젝트의 그래프가 실행되지 않습니다", "",
                      false, o.name});
    if (IsPlayer(o) && !HasBody(o)) players_.push_back({o.id, o.name});
  }
  return stack_.empty();
}

std::vector<Problem> ProblemScan::Finish(const ProblemInputs& in) {
  std::vector<Problem> out = std::move(out_);
  out_.clear();
  for (const auto& [id, name] : players_) { // after the walk: a 2D scene gets a 2D collider
    Problem p{"collider", id, std::format("{}에 충돌이 없습니다", name), "벽과 바닥을 뚫고 지나갑니다", "Capsule Collider 넣기", true, name};
    p.line = twoD_ ? 2 : 3;
    out.push_back(p);
  }
  if (cameras_.empty())
    out.push_back({"camera", "", "켜진 카메라가 없습니다", "플레이하면 게임 화면에 아무것도 보이지 않습니다", "Main Camera 넣기", true, ""});
  else if (cameras_.size() > 1) {
    std::string ids = "[";
    for (const auto& c : cameras_) ids += (ids.size() > 1 ? "," : "") + Q(c.first);
    out.push_back({"camera", cameras_[0].first, std::format("카메라가 {}개 켜져 있습니다", cameras_.size()),
                   std::format("플레이하면 {}만 보입니다", cameras_[0].second), std::format("{}만 남기기", cameras_[0].second), false, ids + "]"});
  }
  for (const ScriptError& e : in.scriptErrors)
    out.push_back({"script", e.file, std::format("{}가 컴파일되지 않습니다", PathToU8(PathU8(e.file).filename())),
                   std::format("{}줄: {}", e.line, e.message), "", false, e.file, e.line});
  for (const ProblemInputs::GraphFile& gf : in.graphs) {
    Problem p;
    if (FindGraphProblem(gf, p)) out.push_back(p);
  }
  return out;
}

std::vector<Problem> FindProblems(const Scene& scene, const ProblemInputs& in) {
  ProblemScan scan;
  scan.Begin(scene);
  scan.Step(scene, in, SIZE_MAX);
  return scan.Finish(in);
}

bool FixProblem(const Problem& p, CommandBus& bus, std::string* note, std::string* error) {
  std::string n;
  bus.BeginGroup(p.fix.empty() ? "Fix problem" : p.fix, "ui");
  const bool ok = RunFix(p, bus, n, error);
  if (!ok) {
    bus.CancelGroup();
    return false;
  }
  bus.EndGroup();
  if (note) *note = n;
  return true;
}

std::vector<std::string> FixAllProblems(const std::vector<Problem>& problems, CommandBus& bus) {
  std::vector<std::string> done;
  bus.BeginGroup("모두 고치기", "ui");
  for (const Problem& p : problems) {
    if (!p.sure) continue;
    std::string note, err;
    if (RunFix(p, bus, note, &err)) done.push_back(note);
  }
  if (done.empty()) bus.CancelGroup();
  else bus.EndGroup();
  return done;
}

std::vector<ScriptError> ParseDotnetErrors(const std::string& log) {
  std::vector<ScriptError> out;
  std::set<std::string> seen;
  size_t start = 0;
  while (start < log.size()) {
    size_t end = log.find('\n', start);
    if (end == std::string::npos) end = log.size();
    std::string l = log.substr(start, end - start);
    start = end + 1;
    if (!l.empty() && l.back() == '\r') l.pop_back();
    const size_t err = l.find("): error ");
    if (err == std::string::npos) continue;
    const size_t open = l.rfind('(', err);
    if (open == std::string::npos) continue;
    ScriptError e;
    e.file = l.substr(0, open);
    while (!e.file.empty() && e.file.front() == ' ') e.file.erase(0, 1);
    e.line = std::atoi(l.c_str() + open + 1);
    e.message = l.substr(err + 9);
    if (const size_t proj = e.message.rfind(" ["); proj != std::string::npos && e.message.back() == ']') e.message.resize(proj);
    if (seen.insert(e.file + "|" + std::to_string(e.line) + "|" + e.message).second) out.push_back(e);
  }
  return out;
}

std::string CompileLuaError(const std::string& source, int* line) {
  size_t size = 0;
  char* bc = luau_compile(source.data(), source.size(), nullptr, &size);
  std::string msg;
  if (bc && size > 0 && bc[0] == 0) { // a failed compile: 0 then ":<line>: <message>"
    msg.assign(bc + 1, size - 1);
    if (!msg.empty() && msg[0] == ':') {
      const int ln = std::atoi(msg.c_str() + 1);
      if (line) *line = ln;
      if (const size_t c = msg.find(':', 1); c != std::string::npos) msg = msg.substr(c + 1);
      while (!msg.empty() && msg.front() == ' ') msg.erase(0, 1);
    }
  }
  std::free(bc);
  return msg;
}

bool ProblemWatcher::Update(const Scene& scene, uint64_t revision, const AssetDatabase* db, const std::string& root, double now) {
  // a run that costs more waits longer: checking never takes more than about 2% of the time
  if (!scanning_ && now - last_ < std::max(interval, lastMs * 0.05) && !force_) return false;
  const bool sceneChanged = revision != revision_;
  // files: looked at every second (their hashes come from the asset database's own scan)
  bool filesChanged = false;
  if (!scanning_ && (now - filesChecked_ >= 1.0 || force_)) {
    filesChecked_ = now;
    uint64_t key = 1469598103934665603ull;
    if (db)
      for (const AssetRecord* r : db->All()) key = (key ^ r->hash ^ std::hash<std::string>{}(r->path)) * 1099511628211ull;
    if (key != namesKey_) {
      namesKey_ = key;
      names_.clear();
      std::map<std::string, Cached> keep;
      if (db)
        for (const AssetRecord* r : db->All()) {
          for (const std::string& t : RefTokens(*r)) names_.insert(t);
          const std::string ext = Lower(PathToU8(PathU8(r->path).extension()));
          if (ext != ".graph" && ext != ".lua" && ext != ".luau") continue;
          auto it = files_.find(r->path);
          if (it != files_.end() && it->second.hash == r->hash) { keep[r->path] = std::move(it->second); continue; }
          Cached c;
          c.hash = r->hash;
          ReadTextU8(PathToU8(PathU8(db->Root()) / PathU8(r->path)), c.text);
          if (ext == ".graph") {
            Problem gp;
            if (FindGraphProblem({r->path, PathToU8(PathU8(db->Root()) / PathU8(r->path)), c.text}, gp)) c.problems.push_back(gp);
          } else {
            int ln = 0;
            const std::string msg = CompileLuaError(c.text, &ln);
            if (!msg.empty()) c.errors.push_back({"Assets/" + r->path, ln, msg});
          }
          c.text.clear();
          keep[r->path] = std::move(c);
        }
      files_ = std::move(keep);
      filesChanged = true;
    }
    if (!root.empty()) { // C#: what the last dotnet build wrote
      std::error_code ec;
      const fs::path log = PathU8(root) / ".cache" / "Scripts" / "build.log";
      const auto t = fs::last_write_time(log, ec);
      const long long stamp = ec ? 0 : (long long)t.time_since_epoch().count();
      if (stamp != logTime_) {
        logTime_ = stamp;
        std::string text;
        csErrors_ = stamp && ReadTextU8(PathToU8(log), text) ? ParseDotnetErrors(text) : std::vector<ScriptError>{};
        filesChanged = true;
      }
    }
  }
  if (scanning_) { // the pass in progress goes on (what changed meanwhile is seen by the next pass)
    const auto t0 = std::chrono::steady_clock::now();
    const bool done = scan_.Step(scene, inputs_, budget);
    stepMs_ += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (!done) return false;
    problems_ = scan_.Finish(inputs_);
    for (const auto& [path, c] : files_) problems_.insert(problems_.end(), c.problems.begin(), c.problems.end());
    lastMs = stepMs_;
    scanning_ = false;
    ++runs;
    return true;
  }
  if (!sceneChanged && !filesChanged && !force_) return false;
  inputs_ = {};
  if (db) inputs_.assetNames = &names_;
  for (const auto& [path, c] : files_)
    if (!c.errors.empty()) inputs_.scriptErrors.insert(inputs_.scriptErrors.end(), c.errors.begin(), c.errors.end());
  inputs_.scriptErrors.insert(inputs_.scriptErrors.end(), csErrors_.begin(), csErrors_.end());
  scan_.Begin(scene);
  scanning_ = true;
  stepMs_ = 0;
  revision_ = revision;
  last_ = now;
  force_ = false;
  return Update(scene, revision, db, root, now); // the first slice now
}

} // namespace bdg

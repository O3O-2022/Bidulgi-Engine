#include "Runtime/PyTools.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Runtime/EditorModel.h"
#include <yyjson.h>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <format>
#include <fstream>
#include <mutex>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#endif

namespace bdg {
namespace fs = std::filesystem;
namespace {
double Clock() { return std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
std::string Quoted(const std::string& s) {
  yyjson_mut_doc* d = yyjson_mut_doc_new(nullptr);
  yyjson_mut_doc_set_root(d, yyjson_mut_strn(d, s.data(), s.size()));
  char* w = yyjson_mut_write(d, YYJSON_WRITE_ALLOW_INVALID_UNICODE, nullptr);
  std::string out = w ? w : "\"\"";
  std::free(w);
  yyjson_mut_doc_free(d);
  return out;
}
std::string Env(const char* name) {
#pragma warning(push)
#pragma warning(disable : 4996) // getenv
  const char* v = std::getenv(name);
#pragma warning(pop)
  return v ? v : "";
}
// "allow<tab>path" / "deny<tab>path" lines, outside every project folder.
fs::path TrustFile() {
  if (const std::string f = Env("BDG_PY_TRUST"); !f.empty()) return PathU8(f);
  const std::string local = Env("LOCALAPPDATA");
  return local.empty() ? fs::path() : PathU8(local) / "Bidulgi" / "python-trust.txt";
}
std::string TrustKey(const fs::path& root) {
  std::error_code ec;
  std::string s = PathToU8(fs::weakly_canonical(root, ec));
  std::replace(s.begin(), s.end(), '\\', '/');
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
int ReadTrust(const fs::path& root) { // 1 allowed, 0 refused, -1 never asked
  std::ifstream in(TrustFile(), std::ios::binary);
  const std::string key = TrustKey(root);
  int answer = -1;
  for (std::string line; std::getline(in, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (const size_t tab = line.find('\t'); tab != std::string::npos && line.substr(tab + 1) == key) answer = line.substr(0, tab) == "allow";
  }
  return answer;
}
bool WildMatch(const char* p, const char* s) {
  if (!*p) return !*s;
  if (*p == '*') return WildMatch(p + 1, s) || (*s && WildMatch(p, s + 1));
  return *s && (*p == '?' || std::tolower((unsigned char)*p) == std::tolower((unsigned char)*s)) && WildMatch(p + 1, s + 1);
}
} // namespace

// The process and its two pipe threads. Lines from the child queue up in `in`; `out` is written by its own thread, so
// a child that stops reading cannot block the editor. The job object ends everything the script started.
struct PyTools::Child {
  std::mutex mutex;
  std::condition_variable wake;
  std::deque<std::string> in;
  std::string out;
  bool closing = false, ended = false;
  std::thread reader, writer;
#ifdef _WIN32
  HANDLE process = nullptr, job = nullptr, readEnd = nullptr, writeEnd = nullptr;
  bool Open(std::wstring cmdline) {
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    HANDLE childOut = nullptr, childIn = nullptr;
    if (!CreatePipe(&readEnd, &childOut, &sa, 0) || !CreatePipe(&childIn, &writeEnd, &sa, 0)) return false;
    SetHandleInformation(readEnd, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(writeEnd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = childIn, si.hStdOutput = childOut, si.hStdError = childOut;
    PROCESS_INFORMATION pi{};
    job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
      JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
      li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
      SetInformationJobObject(job, JobObjectExtendedLimitInformation, &li, sizeof(li));
    }
    const BOOL ok = CreateProcessW(nullptr, cmdline.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi);
    CloseHandle(childOut);
    CloseHandle(childIn);
    if (!ok) return false;
    if (job) AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    process = pi.hProcess;
    reader = std::thread([this] {
      std::string buffer;
      char chunk[4096];
      DWORD got = 0;
      while (ReadFile(readEnd, chunk, sizeof(chunk), &got, nullptr) && got) {
        buffer.append(chunk, got);
        std::lock_guard lock(mutex);
        size_t from = 0;
        for (size_t nl; (nl = buffer.find('\n', from)) != std::string::npos; from = nl + 1) in.push_back(buffer.substr(from, nl - from));
        buffer.erase(0, from);
        if (buffer.size() > (16u << 20) || in.size() > 100000) break; // a runaway print: the time limit ends it
      }
      std::lock_guard lock(mutex);
      if (!buffer.empty()) in.push_back(buffer);
      ended = true;
    });
    writer = std::thread([this] {
      for (;;) {
        std::string data;
        {
          std::unique_lock lock(mutex);
          wake.wait(lock, [this] { return closing || !out.empty(); });
          if (closing) return;
          data.swap(out);
        }
        DWORD done = 0;
        if (!WriteFile(writeEnd, data.data(), (DWORD)data.size(), &done, nullptr)) return;
      }
    });
    return true;
  }
  ~Child() {
    if (job) TerminateJobObject(job, 124);
    else if (process) TerminateProcess(process, 124);
    {
      std::lock_guard lock(mutex);
      closing = true;
    }
    wake.notify_all();
    if (writer.joinable()) writer.join(); // the dead process broke its pipes, so neither thread stays blocked
    if (reader.joinable()) reader.join();
    for (HANDLE h : {process, job, readEnd, writeEnd})
      if (h) CloseHandle(h);
  }
#else
  bool Open(const std::wstring&) { return false; }
#endif
  void Send(const std::string& line) {
    {
      std::lock_guard lock(mutex);
      out += line;
      out += '\n';
    }
    wake.notify_all();
  }
};

PyTools::PyTools() = default;
PyTools::~PyTools() = default;

bool PyTools::Busy() const { return job_ != Job::None; }

void PyTools::SetPython(const std::string& exe) {
  python_ = exe;
  pythonArgs_.clear();
  pythonState_ = exe.empty() ? -1 : exe == "none" ? 0 : 1;
}

bool PyTools::PythonFound() {
  if (pythonState_ >= 0) return pythonState_ == 1;
  pythonState_ = 0;
#ifdef _WIN32
  std::vector<std::pair<std::string, std::string>> candidates;
  if (const std::string env = Env("BDG_PYTHON"); !env.empty()) {
    if (env == "none") return false;
    candidates.push_back({env, ""});
  } else {
    for (const auto& [name, args] : {std::pair{L"python.exe", ""}, {L"python3.exe", ""}, {L"py.exe", "-3"}}) {
      wchar_t found[MAX_PATH * 4];
      if (SearchPathW(nullptr, name, nullptr, (DWORD)std::size(found), found, nullptr)) candidates.push_back({PathToU8(fs::path(found)), args});
    }
  }
  // the Microsoft Store's placeholder python.exe is on PATH without being a Python: ask it for its version
  for (const auto& [exe, args] : candidates) {
    Child probe;
    const std::wstring cmd = L"\"" + PathU8(exe).wstring() + L"\" " + std::wstring(args.begin(), args.end()) + L" -c \"import sys;print('bdg-python',sys.version_info[0])\"";
    if (!probe.Open(cmd)) continue;
    WaitForSingleObject(probe.process, 5000);
    for (int i = 0; i < 100; ++i) {
      {
        std::lock_guard lock(probe.mutex);
        if (probe.ended) break;
      }
      Sleep(10);
    }
    std::lock_guard lock(probe.mutex);
    for (const std::string& line : probe.in)
      if (line.starts_with("bdg-python 3")) {
        python_ = exe, pythonArgs_ = args, pythonState_ = 1;
        return true;
      }
  }
#endif
  return false;
}

uint64_t PyTools::Scan() const {
  if (root_.empty()) return 0;
  uint64_t hash = 0;
  std::error_code ec;
  for (const auto& f : fs::directory_iterator(root_ / "Tools", ec)) {
    if (f.path().extension() != ".py") continue;
    std::ifstream in(f.path(), std::ios::binary);
    bool uses = false;
    for (std::string line; !uses && std::getline(in, line);) {
      const size_t at = line.find_first_not_of(" \t\xEF\xBB\xBF");
      uses = at != std::string::npos && (line.compare(at, 10, "import bdg") == 0 || line.compare(at, 8, "from bdg") == 0);
    }
    const uint64_t stamp = (uint64_t)f.last_write_time(ec).time_since_epoch().count() ^ ((uint64_t)f.file_size(ec) << 1);
    const uint64_t one = std::hash<std::string>{}(PathToU8(f.path().filename())) * 31 + stamp;
    if (uses) hash = (hash * 1099511628211ull) ^ one ^ 1;
  }
  return hash;
}

void PyTools::Answer(bool allow) {
  if (trust_ == Trust::NoScripts) return;
  const fs::path file = TrustFile();
  if (!file.empty()) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    std::ofstream(file, std::ios::binary | std::ios::app) << (allow ? "allow\t" : "deny\t") << TrustKey(root_) << "\n";
  }
  trust_ = allow ? Trust::Allowed : Trust::Refused;
  listedFiles_ = 0, nextScan_ = 0;
  if (!allow) {
    Finish(nullptr);
    menus_.clear(), problems_.clear(), ++problemsRev_, validators_ = 0;
  }
}

bool PyTools::Start(Job job, const std::string& label) {
#ifdef _WIN32
  if (trust_ != Trust::Allowed || !PythonFound() || !model_) return false;
  wchar_t exe[MAX_PATH * 4];
  const DWORD n = GetModuleFileNameW(nullptr, exe, (DWORD)std::size(exe));
  const fs::path host = fs::path(std::wstring(exe, n)).parent_path() / "python" / "bdg.py";
  const wchar_t* mode = job == Job::List ? L"list" : job == Job::Run ? L"run" : L"validate";
  std::wstring cmd = L"\"" + PathU8(python_).wstring() + L"\" " + std::wstring(pythonArgs_.begin(), pythonArgs_.end()) + L" -X utf8 -u \"" +
                     host.wstring() + L"\" " + mode + L" \"" + (root_ / "Tools").wstring() + L"\"";
  if (job == Job::Run) {
    std::wstring arg = PathU8(label).wstring();
    std::erase(arg, L'"');
    cmd += L" \"" + arg + L"\"";
  }
  auto child = std::make_unique<Child>();
  if (!child->Open(cmd)) {
    LogError("python: could not start {}", python_);
    return false;
  }
  child_ = std::move(child);
  job_ = job;
  started_ = Clock();
  undoDepth_ = 0;
  running_ = job == Job::Run ? label : "";
  newMenus_.clear(), newProblems_.clear();
  return true;
#else
  (void)job; (void)label;
  return false;
#endif
}

bool PyTools::Run(const std::string& label) {
  if (job_ == Job::Run) return false;
  if (job_ != Job::None) Finish(nullptr); // the validators or the listing make way
  if (!Start(Job::Run, label)) return false;
  LogInfo("python: {}", label);
  return true;
}

void PyTools::Stop() {
  if (job_ != Job::None) Finish("중지했습니다");
}

void PyTools::Finish(const char* why) {
  if (job_ == Job::None) return;
  const Job job = job_;
  job_ = Job::None;
  child_.reset();
  while (undoDepth_ > 0 && model_) model_->bus.EndGroup(), --undoDepth_; // what it did stays one undo step
  if (why) LogError("python: {}{}{}", running_.empty() ? "" : running_, running_.empty() ? "" : ": ", why);
  running_.clear();
  if (job == Job::List) menus_ = std::move(newMenus_), listedFiles_ = files_, sceneSeen_ = ~0ull;
  if (job == Job::Validate) problems_ = std::move(newProblems_), ++problemsRev_;
}

void PyTools::Tick(EditorModel& model, const std::string& projectRoot, double now) {
  now_ = now;
  model_ = &model;
  const fs::path root = projectRoot.empty() ? fs::path() : PathU8(projectRoot);
  if (root != root_) {
    Finish(nullptr);
    root_ = root;
    trust_ = Trust::NoScripts;
    menus_.clear(), problems_.clear(), ++problemsRev_;
    files_ = listedFiles_ = 0, validators_ = 0, nextScan_ = 0;
  }
  if (now >= nextScan_) { // reload on change: a look once a second
    nextScan_ = now + 1;
    files_ = Scan();
    if (!files_) {
      if (trust_ != Trust::NoScripts) {
        Finish(nullptr);
        trust_ = Trust::NoScripts;
        menus_.clear(), problems_.clear(), ++problemsRev_, validators_ = 0;
      }
    } else if (trust_ == Trust::NoScripts) {
      const int answer = ReadTrust(root_);
      trust_ = answer < 0 ? Trust::Ask : answer ? Trust::Allowed : Trust::Refused;
    }
  }
  if (child_) {
    std::deque<std::string> lines;
    bool ended = false;
    {
      std::lock_guard lock(child_->mutex);
      for (int i = 0; i < 500 && !child_->in.empty(); ++i) lines.push_back(std::move(child_->in.front())), child_->in.pop_front();
      ended = child_->ended && child_->in.empty();
    }
    for (const std::string& line : lines) {
      Message(line);
      if (!child_) break;
    }
    const int limit = job_ == Job::Run ? runLimitMs_ : 10000;
    if (child_ && ended) Finish("Python이 끝났습니다 (비정상 종료)");
    else if (child_ && (Clock() - started_) * 1000 > limit) Finish(std::format("시간 제한 {}초를 넘어 중지했습니다", limit / 1000.0).c_str());
  }
  if (job_ != Job::None || trust_ != Trust::Allowed || !files_) return;
  if (listedFiles_ != files_) {
    if (PythonFound() && !Start(Job::List, "")) listedFiles_ = files_;
    return;
  }
  if (validators_ > 0 && !model.playing) { // after the scene settles for a moment
    if (sceneSeen_ != model.bus.Revision()) sceneSeen_ = model.bus.Revision(), validateAt_ = now + 0.5;
    if (validateAt_ > 0 && now >= validateAt_) validateAt_ = 0, Start(Job::Validate, "");
  }
}

void PyTools::Message(const std::string& text) {
  std::string line = text;
  if (!line.empty() && line.back() == '\r') line.pop_back();
  yyjson_doc* d = line.empty() || line[0] != '{' ? nullptr : yyjson_read(line.data(), line.size(), 0);
  yyjson_val* r = d ? yyjson_doc_get_root(d) : nullptr;
  const char* m = yyjson_get_str(yyjson_obj_get(r, "method"));
  if (!m) { // something printed past the module (the interpreter itself)
    if (!line.empty()) LogWarn("python: {}", line);
    if (d) yyjson_doc_free(d);
    return;
  }
  const std::string method = m;
  auto str = [&](const char* key) { const char* s = yyjson_get_str(yyjson_obj_get(r, key)); return std::string(s ? s : ""); };
  if (yyjson_val* id = yyjson_obj_get(r, "id")) {
    std::string result = "null", error;
    const bool ok = model_ && Answer(*model_, method, r, result, error);
    child_->Send(ok ? std::format("{{\"id\":{},\"result\":{}}}", yyjson_get_uint(id), result)
                    : std::format("{{\"id\":{},\"error\":{}}}", yyjson_get_uint(id), Quoted(error)));
  } else if (method == "log") {
    if (str("level") == "error") LogError("python: {}", str("text"));
    else LogInfo("python: {}", str("text"));
  } else if (method == "error") {
    LogError("python: {}", str("text"));
  } else if (method == "menu") {
    newMenus_.push_back({str("label"), str("file")});
  } else if (method == "validators") {
    validators_ = (int)yyjson_get_int(yyjson_obj_get(r, "count"));
    if (!validators_ && !problems_.empty()) problems_.clear(), ++problemsRev_;
  } else if (method == "problem") {
    Problem p;
    p.kind = "python";
    p.what = str("what");
    p.effect = str("effect").empty() ? str("file") : str("effect") + " (" + str("file") + ")";
    p.target = str("target");
    if (newProblems_.size() < 500) newProblems_.push_back(std::move(p));
  } else if (method == "done") {
    Finish(nullptr);
  }
  yyjson_doc_free(d);
}

bool PyTools::Answer(EditorModel& model, const std::string& method, const void* request, std::string& result, std::string& error) {
  yyjson_val* r = (yyjson_val*)request;
  auto str = [&](const char* key) { const char* s = yyjson_get_str(yyjson_obj_get(r, key)); return std::string(s ? s : ""); };
  auto value = [&](const char* key) {
    char* w = yyjson_val_write(yyjson_obj_get(r, key), 0, nullptr);
    std::string s = w ? w : "null";
    std::free(w);
    return s;
  };
  auto object = [](const SceneObject& o) {
    std::string comps;
    for (const Component& c : o.components) comps += (comps.empty() ? "" : ",") + Quoted(c.type->name);
    return std::format("{{\"id\":{},\"name\":{},\"components\":[{}]}}", Quoted(o.id), Quoted(o.name), comps);
  };
  const bool reads = method == "find" || method == "selection" || method == "get";
  if (!reads && job_ != Job::Run) {
    error = "only a menu item may change the scene";
    return false;
  }
  auto run = [&](const char* name, const std::string& target, const std::string& args) { return model.bus.Execute({name, target, args, "script"}, &error); };
  std::string path = str("path");
  if (path == "pos") path = "Transform.position";
  if (path == "rot") path = "Transform.rotation";
  if (path == "scale") path = "Transform.scale";

  if (method == "find") {
    const std::string name = str("name"), comp = str("component");
    std::string list;
    std::vector<std::string> stack(model.scene.Roots().rbegin(), model.scene.Roots().rend());
    while (!stack.empty()) {
      const std::string id = stack.back();
      stack.pop_back();
      SceneObject* o = model.scene.Find(id);
      if (!o) continue;
      stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
      if (!name.empty() && !WildMatch(name.c_str(), o->name.c_str())) continue;
      if (!comp.empty() && !o->Find(comp)) continue;
      list += (list.empty() ? "" : ",") + object(*o);
    }
    result = "[" + list + "]";
    return true;
  }
  if (method == "selection") {
    std::string list;
    for (const std::string& id : model.Selection())
      if (SceneObject* o = model.scene.Find(id)) list += (list.empty() ? "" : ",") + object(*o);
    result = "[" + list + "]";
    return true;
  }
  if (method == "undo.begin") {
    model.bus.BeginGroup(str("label").substr(0, 200), "script");
    ++undoDepth_;
    return true;
  }
  if (method == "undo.end") {
    if (undoDepth_ > 0) model.bus.EndGroup(), --undoDepth_;
    return true;
  }
  if (method == "spawn") {
    const std::string what = str("what");
    std::string id;
    for (int i = 1; id.empty() || model.scene.Find(id); ++i) id = std::format("py{}", i);
    yyjson_val* pos = yyjson_obj_get(r, "position");
    const std::string at = yyjson_is_arr(pos) ? value("position") : "";
    const bool prefab = what.ends_with(".prefab") || what.starts_with("guid:");
    model.bus.BeginGroup("spawn " + what, "script");
    bool ok = prefab ? run("addprefab", "", std::format("{{\"prefab\":{},\"id\":{}}}", Quoted(what), Quoted(id)))
                     : run("add", "", std::format("{{\"id\":{},\"name\":{}}}", Quoted(id), Quoted(what)));
    if (ok && !at.empty()) ok = run("set", id, std::format("{{\"path\":\"Transform.position\",\"value\":{}}}", at));
    model.bus.EndGroup();
    SceneObject* o = ok ? model.scene.Find(id) : nullptr;
    if (o) result = object(*o);
    else if (error.empty()) error = "could not spawn " + what;
    return o != nullptr;
  }
  const std::string target = str("target");
  SceneObject* o = model.scene.Find(target);
  if (!o) {
    error = "no object " + target;
    return false;
  }
  if (method == "get") {
    if (path == "name") {
      result = Quoted(o->name);
      return true;
    }
    const size_t dot = path.find('.');
    Component* c = dot == std::string::npos ? nullptr : o->Find(path.substr(0, dot));
    std::string json;
    if (!c || !Registry::Get(c->data, *c->type, path.substr(dot + 1), json)) {
      error = target + " has no " + str("path");
      return false;
    }
    result = json;
    return true;
  }
  if (method == "set")
    return path == "name" ? run("rename", target, std::format("{{\"name\":{}}}", value("value")))
                          : run("set", target, std::format("{{\"path\":{},\"value\":{}}}", Quoted(path), value("value")));
  if (method == "addcomp") return run("addcomp", target, std::format("{{\"type\":{}}}", Quoted(str("type"))));
  if (method == "del") return run("del", target, "{}");
  error = "unknown request " + method;
  return false;
}
} // namespace bdg

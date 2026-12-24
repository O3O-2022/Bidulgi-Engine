#include "Project/EngineVersions.h"
#include "Core/Utf8Path.h"
#include <bdg/bdg_api.h>
#include <yyjson.h>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <set>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

namespace bdg {
namespace fs = std::filesystem;
namespace {
std::string Quote(std::string_view s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    if (c == '"' || c == '\\') o += '\\', o += (char)c;
    else if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
    else o += (char)c;
  }
  return o + "\"";
}
std::string ReadAll(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::string t((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (t.size() >= 3 && (unsigned char)t[0] == 0xEF && (unsigned char)t[1] == 0xBB && (unsigned char)t[2] == 0xBF) t.erase(0, 3);
  return t;
}
fs::path RunningExe() {
  wchar_t buf[MAX_PATH] = {};
  return GetModuleFileNameW(nullptr, buf, MAX_PATH) ? fs::path(buf) : fs::path();
}
// BidulgiEditor.exe next to a running bdg.exe / the editor itself
fs::path EditorIn(const fs::path& dir) { return dir / "BidulgiEditor.exe"; }
} // namespace

EngineVer EngineVer::Parse(const std::string& in) {
  EngineVer v;
  std::string s = in;
  if (!s.empty() && (s[0] == 'v' || s[0] == 'V')) s.erase(0, 1);
  if (const size_t dash = s.find_first_of("-+"); dash != std::string::npos) s.resize(dash);
  int parts[3] = {0, 0, 0}, n = 0;
  size_t at = 0;
  while (n < 3 && at < s.size()) {
    size_t used = 0;
    if (!std::isdigit((unsigned char)s[at])) return v;
    try { parts[n++] = std::stoi(s.substr(at), &used); } catch (...) { return v; }
    at += used;
    if (at < s.size() && s[at] == '.') ++at;
    else if (at < s.size()) return v;
  }
  if (n == 0 || at < s.size()) return v;
  v.major = parts[0], v.minor = parts[1], v.patch = parts[2];
  v.ok = true;
  return v;
}
std::string EngineVer::Str() const { return std::format("{}.{}.{}", major, minor, patch); }
int EngineVer::Compare(const EngineVer& o) const {
  if (major != o.major) return major < o.major ? -1 : 1;
  if (minor != o.minor) return minor < o.minor ? -1 : 1;
  if (patch != o.patch) return patch < o.patch ? -1 : 1;
  return 0;
}
std::string CurrentEngineVersion() {
  if (const char* o = std::getenv("BDG_ENGINE_VERSION"); o && *o) return o; // checks: pretend to be another version
  return std::format("{}.{}.{}", BDG_VERSION_MAJOR, BDG_VERSION_MINOR, BDG_VERSION_PATCH);
}

// ---- the registry ----
std::string EngineRegistry::DefaultRoot() {
  if (const char* e = std::getenv("BDG_ENGINES"); e && *e) return e;
  if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA")) return PathToU8(fs::path(local) / "Bidulgi" / "Engines");
  return {};
}
std::string EngineRegistry::RegisteredFile() const { return PathToU8(PathU8(root_) / "registered.jsonl"); }

std::vector<InstalledEngine> EngineRegistry::List() const {
  std::vector<InstalledEngine> out;
  std::error_code ec;
  auto add = [&](InstalledEngine e) {
    const EngineVer v = EngineVer::Parse(e.version);
    if (!v.ok) return;
    e.version = v.Str();
    for (InstalledEngine& x : out)
      if (x.version == e.version) { // the same engine seen twice: the running one wins, then a registered one
        if (e.current && !x.current) x = e;
        else if (e.registered && !x.registered && !x.current) x = e;
        return;
      }
    out.push_back(std::move(e));
  };
  if (!root_.empty() && fs::is_directory(PathU8(root_), ec))
    for (const auto& d : fs::directory_iterator(PathU8(root_), ec))
      if (d.is_directory(ec) && fs::exists(EditorIn(d.path()), ec)) add({PathToU8(d.path().filename()), PathToU8(d.path()), PathToU8(EditorIn(d.path())), false, false});
  const std::string text = root_.empty() ? std::string() : ReadAll(PathU8(RegisteredFile()));
  size_t at = 0;
  while (at < text.size()) { // one registration a line: {"version","folder"}
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) nl = text.size();
    const std::string line = text.substr(at, nl - at);
    at = nl + 1;
    if (line.find('{') == std::string::npos) continue;
    yyjson_doc* d = yyjson_read(line.data(), line.size(), 0);
    if (!d) continue;
    yyjson_val* r = yyjson_doc_get_root(d);
    const char* ver = yyjson_get_str(yyjson_obj_get(r, "version"));
    const char* folder = yyjson_get_str(yyjson_obj_get(r, "folder"));
    if (ver && folder && fs::exists(EditorIn(PathU8(folder)), ec)) add({ver, folder, PathToU8(EditorIn(PathU8(folder))), false, true});
    yyjson_doc_free(d);
  }
  const fs::path exe = RunningExe();
  if (!exe.empty()) { // the running engine (BidulgiEditor.exe, or bdg.exe next to it)
    const fs::path ed = exe.filename() == "BidulgiEditor.exe" ? exe : EditorIn(exe.parent_path());
    add({CurrentEngineVersion(), PathToU8(exe.parent_path()), PathToU8(ed), true, false});
  }
  std::sort(out.begin(), out.end(), [](const InstalledEngine& a, const InstalledEngine& b) { return EngineVer::Parse(a.version).Compare(EngineVer::Parse(b.version)) > 0; });
  return out;
}

bool EngineRegistry::Find(const std::string& version, InstalledEngine& out) const {
  const EngineVer want = EngineVer::Parse(version);
  if (!want.ok) return false;
  for (const InstalledEngine& e : List())
    if (EngineVer::Parse(e.version).Compare(want) == 0) { out = e; return true; }
  return false;
}

bool EngineRegistry::Add(const std::string& folder, const std::string& version, std::string* error) {
  auto fail = [&](std::string m) { if (error) *error = std::move(m); return false; };
  std::error_code ec;
  const fs::path dir = fs::absolute(PathU8(folder), ec);
  if (!fs::exists(EditorIn(dir), ec)) return fail(std::format("{}에 BidulgiEditor.exe가 없습니다", PathToU8(dir)));
  std::string ver = version.empty() ? PathToU8(dir.filename()) : version;
  const EngineVer v = EngineVer::Parse(ver);
  if (!v.ok) return fail("버전을 알 수 없습니다 (--version 1.2.3 으로 정하세요): " + ver);
  if (root_.empty()) return fail("엔진을 모아 두는 폴더를 정할 수 없습니다 (LOCALAPPDATA)");
  fs::create_directories(PathU8(root_), ec);
  // the same version again: replaced
  std::vector<std::string> keep;
  const std::string text = ReadAll(PathU8(RegisteredFile()));
  size_t at = 0;
  while (at < text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) nl = text.size();
    const std::string line = text.substr(at, nl - at);
    at = nl + 1;
    if (line.empty()) continue;
    yyjson_doc* d = yyjson_read(line.data(), line.size(), 0);
    const char* lv = d ? yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(d), "version")) : nullptr;
    const bool same = lv && EngineVer::Parse(lv).Compare(v) == 0;
    if (d) yyjson_doc_free(d);
    if (!same) keep.push_back(line);
  }
  keep.push_back(std::format("{{\"version\":{},\"folder\":{}}}", Quote(v.Str()), Quote(PathToU8(dir))));
  std::ofstream f(PathU8(RegisteredFile()), std::ios::binary | std::ios::trunc);
  for (const std::string& l : keep) f << l << "\n";
  return f.good() ? true : fail("Engines 목록을 쓸 수 없습니다");
}

bool EngineRegistry::Remove(const std::string& version, std::string* error) {
  const EngineVer v = EngineVer::Parse(version);
  std::vector<std::string> keep;
  bool found = false;
  const std::string text = ReadAll(PathU8(RegisteredFile()));
  size_t at = 0;
  while (at < text.size()) {
    size_t nl = text.find('\n', at);
    if (nl == std::string::npos) nl = text.size();
    const std::string line = text.substr(at, nl - at);
    at = nl + 1;
    if (line.empty()) continue;
    yyjson_doc* d = yyjson_read(line.data(), line.size(), 0);
    const char* lv = d ? yyjson_get_str(yyjson_obj_get(yyjson_doc_get_root(d), "version")) : nullptr;
    const bool same = lv && v.ok && EngineVer::Parse(lv).Compare(v) == 0;
    if (d) yyjson_doc_free(d);
    if (same) found = true;
    else keep.push_back(line);
  }
  if (!found) {
    if (error) *error = "등록된 엔진이 아닙니다 (Engines 폴더의 엔진은 폴더를 지워 주세요): " + version;
    return false;
  }
  std::ofstream f(PathU8(RegisteredFile()), std::ios::binary | std::ios::trunc);
  for (const std::string& l : keep) f << l << "\n";
  return true;
}

// ---- the project file ----
bool ReadProjectFile(const std::string& dir, ProjectFile& out) {
  std::error_code ec;
  if (!fs::is_directory(PathU8(dir), ec)) return false;
  std::vector<fs::path> files;
  for (const auto& e : fs::directory_iterator(PathU8(dir), ec))
    if (e.is_regular_file(ec) && e.path().extension() == ".bdgproject") files.push_back(e.path());
  if (files.empty()) return false;
  std::sort(files.begin(), files.end());
  out = {};
  out.path = PathToU8(files.front());
  out.name = PathToU8(files.front().stem());
  const std::string text = ReadAll(files.front());
  if (yyjson_doc* d = yyjson_read(text.data(), text.size(), 0)) {
    yyjson_val* r = yyjson_doc_get_root(d);
    if (const char* v = yyjson_get_str(yyjson_obj_get(r, "engine"))) out.engine = v;
    if (const char* n = yyjson_get_str(yyjson_obj_get(r, "name")); n && *n) out.name = n;
    yyjson_doc_free(d);
  }
  return true;
}

bool WriteProjectFile(const std::string& dir, const std::string& name, const std::string& engine, std::string* error) {
  ProjectFile cur;
  const bool had = ReadProjectFile(dir, cur);
  std::string shown = had ? cur.name : name;
  if (shown.empty()) shown = PathToU8(fs::absolute(PathU8(dir)).filename());
  std::string stem;
  for (char c : shown) stem += (std::string("\\/:*?\"<>|").find(c) != std::string::npos) ? '_' : c;
  const fs::path file = had ? PathU8(cur.path) : PathU8(dir) / PathU8(stem + ".bdgproject");
  std::ofstream f(file, std::ios::binary | std::ios::trunc);
  f << std::format("{{\n  \"name\": {},\n  \"engine\": {}\n}}\n", Quote(shown), Quote(engine));
  if (!f.good()) {
    if (error) *error = "프로젝트 파일을 쓸 수 없습니다: " + PathToU8(file);
    return false;
  }
  return true;
}

// ---- what to do ----
OpenDecision DecideOpen(const std::string& projectVersion, const std::string& current, const std::vector<InstalledEngine>& installed) {
  OpenDecision d;
  const EngineVer pv = EngineVer::Parse(projectVersion), cv = EngineVer::Parse(current);
  d.version = pv.ok ? pv.Str() : projectVersion;
  if (!pv.ok || !cv.ok) return d; // no version (or one nobody can read): as it always was
  const int cmp = pv.Compare(cv);
  if (cmp == 0) return d;
  for (const InstalledEngine& e : installed)
    if (!e.current && EngineVer::Parse(e.version).Compare(pv) == 0) {
      d.kind = OpenDecision::Kind::Launch;
      d.editor = e.editor;
      d.message = std::format("엔진 {}로 엽니다 (이 프로젝트가 쓰는 버전)", d.version);
      return d;
    }
  const bool sameFormat = pv.major == cv.major && pv.minor == cv.minor; // only the patch differs
  if (cmp < 0) {
    if (sameFormat) { d.message = std::format("패치 버전이 다릅니다 ({} → {}): 그냥 엽니다", d.version, cv.Str()); return d; }
    d.kind = OpenDecision::Kind::Choose;
    d.message = std::format("이 프로젝트는 엔진 {}로 만들었고 그 엔진은 설치되어 있지 않습니다. 이 엔진({})으로 열 수는 있지만 프로젝트를 새 버전으로 바꾸는 변환 도구는 아직 없습니다. (엔진을 내려받으려면 서버가 필요해 아직 지원하지 않습니다. 다른 곳에 있는 엔진은 bdg engine add로 등록하세요.)",
                            d.version, cv.Str());
    return d;
  }
  if (sameFormat) {
    d.kind = OpenDecision::Kind::Choose;
    d.message = std::format("이 프로젝트는 더 높은 패치 버전({})으로 저장했습니다. 이 엔진({})으로 열면 새 버전에서 쓴 값을 놓칠 수 있습니다.", d.version, cv.Str());
    return d;
  }
  d.kind = OpenDecision::Kind::Blocked;
  d.message = std::format("이 프로젝트는 엔진 {}로 만들었습니다. 이 엔진({})보다 높은 버전이고 설치되어 있지 않아 열지 않습니다. (엔진을 내려받으려면 서버가 필요해 아직 지원하지 않습니다. 가진 엔진은 bdg engine add로 등록하세요.)",
                          d.version, cv.Str());
  return d;
}
} // namespace bdg

#include "Packages/Packages.h"
#include "Assets/AssetDatabase.h"
#include "Assets/TextureCooker.h"
#include "Build/Pak.h"
#include "Packages/ContentHash.h"
#include <bdg/bdg_api.h>
#include <yyjson.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <sstream>

namespace bdg {
namespace fs = std::filesystem;
namespace {
constexpr const char* kMarker = ".bdgpkg-installed"; // in an installed (not embedded) copy: name, version, hash

fs::path U8(const std::string& s) { return fs::path(std::u8string((const char8_t*)s.c_str())); }
std::string Str(const fs::path& p) {
  const std::u8string u = p.generic_u8string();
  return std::string((const char*)u.data(), u.size());
}
bool ReadAll(const fs::path& p, std::string& out) {
  std::ifstream f(p, std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}
bool WriteAll(const fs::path& p, const std::string& text, std::string* error) {
  std::error_code ec;
  fs::create_directories(p.parent_path(), ec);
  const fs::path tmp = p.string() + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary);
    if (!f || !(f << text)) {
      if (error) *error = "cannot write " + Str(p);
      return false;
    }
  }
  fs::rename(tmp, p, ec);
  if (ec) {
    if (error) *error = "cannot write " + Str(p) + ": " + ec.message();
    return false;
  }
  return true;
}
std::string J(const std::string& s) { // a JSON string
  std::string o = "\"";
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\', o += c;
    else if (c == '\n') o += "\\n";
    else if ((unsigned char)c < 0x20) o += std::format("\\u{:04x}", (int)c);
    else o += c;
  }
  return o + "\"";
}
std::string ObjOfStrings(const std::map<std::string, std::string>& m, const std::string& indent) {
  if (m.empty()) return "{}";
  std::string o = "{\n";
  size_t i = 0;
  for (const auto& [k, v] : m) o += indent + "  " + J(k) + ": " + J(v) + (++i < m.size() ? ",\n" : "\n");
  return o + indent + "}";
}
std::string GetStr(yyjson_val* obj, const char* key) {
  yyjson_val* v = yyjson_obj_get(obj, key);
  return yyjson_is_str(v) ? std::string(yyjson_get_str(v), yyjson_get_len(v)) : std::string();
}
void GetMap(yyjson_val* obj, const char* key, std::map<std::string, std::string>& out) {
  yyjson_val* m = yyjson_obj_get(obj, key);
  if (!yyjson_is_obj(m)) return;
  yyjson_val *k, *v;
  yyjson_obj_iter it = yyjson_obj_iter_with(m);
  while ((k = yyjson_obj_iter_next(&it)) != nullptr) {
    v = yyjson_obj_iter_get_val(k);
    if (yyjson_is_str(v)) out[yyjson_get_str(k)] = yyjson_get_str(v);
  }
}
struct Doc { // owns a parsed file
  yyjson_doc* d = nullptr;
  ~Doc() { if (d) yyjson_doc_free(d); }
  yyjson_val* Root() const { return d ? yyjson_doc_get_root(d) : nullptr; }
};
bool ParseFile(const fs::path& p, Doc& doc, std::string* error) {
  std::string text;
  if (!ReadAll(p, text)) {
    if (error) *error = "cannot read " + Str(p);
    return false;
  }
  yyjson_read_err e{};
  doc.d = yyjson_read_opts(text.data(), text.size(), YYJSON_READ_ALLOW_TRAILING_COMMAS | YYJSON_READ_ALLOW_COMMENTS, nullptr, &e);
  if (!doc.d || !yyjson_is_obj(doc.Root())) {
    if (error) *error = std::format("{}: not a JSON object ({} at byte {})", Str(p), e.msg ? e.msg : "empty", e.pos);
    return false;
  }
  return true;
}

// Clears read-only flags first: git checks object files out read-only, which remove_all cannot delete on Windows.
void RemoveTree(const fs::path& p) {
  std::error_code ec;
  if (!fs::exists(p, ec)) return;
  for (fs::recursive_directory_iterator it(p, ec), end; !ec && it != end; it.increment(ec))
    fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add, ec);
  fs::remove_all(p, ec);
}
// Copies a package's files (hidden names such as .git left out); false + error on failure.
bool CopyTree(const fs::path& from, const fs::path& to, std::string* error) {
  std::error_code ec;
  fs::create_directories(to, ec);
  for (fs::recursive_directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)) {
    const std::u8string leaf = it->path().filename().u8string();
    if (!leaf.empty() && leaf[0] == u8'.') {
      if (it->is_directory(ec)) it.disable_recursion_pending();
      continue;
    }
    const fs::path dst = to / fs::relative(it->path(), from, ec);
    if (it->is_directory(ec)) fs::create_directories(dst, ec);
    else if (it->is_regular_file(ec)) fs::copy_file(it->path(), dst, fs::copy_options::overwrite_existing, ec);
    if (ec) break;
  }
  if (ec) {
    if (error) *error = std::format("cannot copy {} to {}: {}", Str(from), Str(to), ec.message());
    return false;
  }
  return true;
}
std::string TempName() {
  static std::atomic<unsigned> n{0};
  return std::format("tmp-{:x}-{}", (unsigned long long)std::chrono::steady_clock::now().time_since_epoch().count(), n++);
}
std::string Hex16(const std::string& hash) { return hash.substr(hash.find('-') + 1, 16); }
bool IsUrl(const std::string& s) { return s.rfind("http://", 0) == 0 || s.rfind("https://", 0) == 0; }
std::string Join(const std::vector<std::string>& v, const char* sep) {
  std::string o;
  for (const std::string& s : v) o += (o.empty() ? "" : sep) + s;
  return o;
}

#ifdef _WIN32
std::wstring W(const std::string& s) {
  if (s.empty()) return {};
  const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring w((size_t)n, L'\0');
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
  return w;
}
std::wstring QuoteArg(const std::wstring& a) { // CommandLineToArgvW rules
  if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
  std::wstring o = L"\"";
  size_t slashes = 0;
  for (wchar_t c : a) {
    if (c == L'\\') { ++slashes; continue; }
    if (c == L'"') o.append(slashes * 2 + 1, L'\\');
    else o.append(slashes, L'\\');
    slashes = 0;
    o += c;
  }
  o.append(slashes * 2, L'\\');
  return o + L"\"";
}
#endif
} // namespace

int RunProgram(const std::vector<std::string>& args, const std::string& cwd, std::string* output) {
  if (args.empty()) return -1;
#ifdef _WIN32
  std::wstring cmd;
  for (const std::string& a : args) cmd += (cmd.empty() ? L"" : L" ") + QuoteArg(W(a));
  SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
  HANDLE rd = nullptr, wr = nullptr;
  if (!CreatePipe(&rd, &wr, &sa, 0)) return -1;
  SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  si.dwFlags = STARTF_USESTDHANDLES;
  si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
  si.hStdOutput = wr;
  si.hStdError = wr;
  PROCESS_INFORMATION pi{};
  const std::wstring dir = W(cwd);
  const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, dir.empty() ? nullptr : dir.c_str(), &si, &pi);
  CloseHandle(wr);
  if (!ok) {
    CloseHandle(rd);
    return -1;
  }
  char buf[4096];
  DWORD got = 0;
  while (ReadFile(rd, buf, sizeof(buf), &got, nullptr) && got > 0)
    if (output) output->append(buf, got);
  CloseHandle(rd);
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hProcess);
  CloseHandle(pi.hThread);
  return (int)code;
#else
  std::string cmd = cwd.empty() ? "" : "cd '" + cwd + "' && ";
  for (const std::string& a : args) cmd += "'" + a + "' ";
  cmd += "2>&1";
  FILE* p = popen(cmd.c_str(), "r");
  if (!p) return -1;
  char buf[4096];
  size_t n;
  while ((n = fread(buf, 1, sizeof(buf), p)) > 0)
    if (output) output->append(buf, n);
  const int st = pclose(p);
  return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
#endif
}

bool ValidPackageName(const std::string& name) {
  if (name.empty() || name.size() > 128 || name[0] == '.' || name[0] == '-') return false;
  for (char c : name)
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_')) return false;
  return name.find("..") == std::string::npos;
}

bool ReadPackageInfo(const std::string& dir, PackageInfo& out, std::string* error) {
  Doc doc;
  const fs::path file = U8(dir) / "bdgpkg.json";
  std::error_code ec;
  if (!fs::exists(file, ec)) {
    if (error) *error = std::format("{}에 bdgpkg.json이 없음 (패키지 폴더가 아님)", dir);
    return false;
  }
  if (!ParseFile(file, doc, error)) return false;
  yyjson_val* r = doc.Root();
  out = {};
  out.name = GetStr(r, "name");
  out.version = GetStr(r, "version");
  out.description = GetStr(r, "description");
  out.engine = GetStr(r, "engine");
  out.license = GetStr(r, "license");
  GetMap(r, "dependencies", out.dependencies);
  if (!ValidPackageName(out.name)) {
    if (error) *error = std::format("{}: name \"{}\"이 패키지 이름이 아님 (소문자·숫자·'.'·'-'·'_', 예: com.studio.props)", Str(file), out.name);
    return false;
  }
  if (!Semver::Parse(out.version)) {
    if (error) *error = std::format("{}: version \"{}\"이 semver가 아님 (예: 1.2.0)", Str(file), out.version);
    return false;
  }
  if (!out.engine.empty() && !SemverRange::Parse(out.engine, error)) return false;
  return true;
}

bool LoadPackageManifest(const std::string& projectRoot, PackageManifest& m, std::string* error) {
  m = {};
  const fs::path file = U8(projectRoot) / "Packages" / "manifest.json";
  std::error_code ec;
  if (!fs::exists(file, ec)) return true;
  Doc doc;
  if (!ParseFile(file, doc, error)) return false;
  GetMap(doc.Root(), "dependencies", m.dependencies);
  yyjson_val* regs = yyjson_obj_get(doc.Root(), "registries");
  size_t i, n;
  yyjson_val* v;
  yyjson_arr_foreach(regs, i, n, v) if (yyjson_is_str(v)) m.registries.push_back(yyjson_get_str(v));
  return true;
}

bool SavePackageManifest(const std::string& projectRoot, const PackageManifest& m, std::string* error) {
  std::string o = "{\n  \"dependencies\": " + ObjOfStrings(m.dependencies, "  ");
  if (!m.registries.empty()) {
    o += ",\n  \"registries\": [";
    for (size_t i = 0; i < m.registries.size(); ++i) o += (i ? ", " : "") + J(m.registries[i]);
    o += "]";
  }
  return WriteAll(U8(projectRoot) / "Packages" / "manifest.json", o + "\n}\n", error);
}

bool LoadPackageLock(const std::string& projectRoot, PackageLock& l, std::string* error) {
  l = {};
  const fs::path file = U8(projectRoot) / "Packages" / "lock.json";
  std::error_code ec;
  if (!fs::exists(file, ec)) return true;
  Doc doc;
  if (!ParseFile(file, doc, error)) return false;
  yyjson_val* pkgs = yyjson_obj_get(doc.Root(), "packages");
  if (!yyjson_is_obj(pkgs)) return true;
  yyjson_val* k;
  yyjson_obj_iter it = yyjson_obj_iter_with(pkgs);
  while ((k = yyjson_obj_iter_next(&it)) != nullptr) {
    yyjson_val* v = yyjson_obj_iter_get_val(k);
    PackageLockEntry& e = l.packages[yyjson_get_str(k)];
    e.version = GetStr(v, "version");
    e.source = GetStr(v, "source");
    e.resolved = GetStr(v, "resolved");
    e.hash = GetStr(v, "hash");
    e.embedded = yyjson_get_bool(yyjson_obj_get(v, "embedded"));
    GetMap(v, "dependencies", e.dependencies);
  }
  return true;
}

bool SavePackageLock(const std::string& projectRoot, const PackageLock& l, std::string* error) {
  std::string o = "{\n  \"lock\": 1,\n  \"packages\": {";
  size_t i = 0;
  for (const auto& [name, e] : l.packages) {
    o += std::string(i++ ? "," : "") + "\n    " + J(name) + ": {\n";
    o += "      \"version\": " + J(e.version) + ",\n      \"source\": " + J(e.source) + ",\n";
    if (!e.resolved.empty()) o += "      \"resolved\": " + J(e.resolved) + ",\n";
    o += "      \"hash\": " + J(e.hash) + ",\n";
    if (e.embedded) o += "      \"embedded\": true,\n";
    o += "      \"dependencies\": " + ObjOfStrings(e.dependencies, "      ") + "\n    }";
  }
  o += l.packages.empty() ? "}\n}\n" : "\n  }\n}\n";
  return WriteAll(U8(projectRoot) / "Packages" / "lock.json", o, error);
}

bool ParsePackageSource(const std::string& rawSpec, const std::string& baseDir, PackageSource& out, std::string* error) {
  out = {};
  std::string spec = rawSpec;
  while (!spec.empty() && (spec.back() == ' ' || spec.back() == '\t')) spec.pop_back();
  if (spec.empty()) {
    if (error) *error = "빈 출처";
    return false;
  }
  auto splitRef = [&](std::string s) {
    if (const size_t hash = s.rfind('#'); hash != std::string::npos) {
      out.ref = s.substr(hash + 1);
      s = s.substr(0, hash);
    }
    return s;
  };
  auto local = [&](const std::string& p) {
    fs::path path = U8(p);
    if (path.is_relative()) path = U8(baseDir) / path;
    return Str(path.lexically_normal());
  };
  if (spec.rfind("git+", 0) == 0) {
    out.kind = PackageSource::Kind::Git;
    out.location = splitRef(spec.substr(4));
    if (out.location.rfind("file:", 0) == 0) out.location = local(out.location.substr(5));
    return true;
  }
  const std::string noRef = spec.substr(0, spec.rfind('#'));
  const bool gitLike = noRef.size() > 4 && noRef.compare(noRef.size() - 4, 4, ".git") == 0;
  if (IsUrl(spec) || spec.rfind("ssh://", 0) == 0 || spec.rfind("git@", 0) == 0) {
    if (gitLike || spec.rfind("git@", 0) == 0) {
      out.kind = PackageSource::Kind::Git;
      out.location = splitRef(spec);
    } else {
      out.kind = PackageSource::Kind::Archive;
      out.location = spec;
    }
    return true;
  }
  std::string path = spec;
  bool explicitFile = false;
  if (path.rfind("file:", 0) == 0) {
    path = path.substr(5);
    explicitFile = true;
  }
  const bool looksLikePath = explicitFile || path.find_first_of("/\\:") != std::string::npos || path[0] == '.';
  if (!looksLikePath) {
    std::string why;
    if (SemverRange::Parse(spec, &why)) {
      out.kind = PackageSource::Kind::Registry;
      out.range = spec;
      return true;
    }
    if (error) *error = why;
    return false;
  }
  out.location = local(path);
  out.kind = path.ends_with(".bdgpkg") ? PackageSource::Kind::Archive : PackageSource::Kind::Folder;
  return true;
}

PackageManager::PackageManager(std::string projectRoot, PackageOptions o) : root_(std::move(projectRoot)), opt_(std::move(o)) {
  cache_ = opt_.cacheDir;
  if (cache_.empty())
    if (const char* env = std::getenv("BDG_PKG_CACHE"); env && *env) cache_ = env;
  if (cache_.empty()) {
#ifdef _WIN32
    if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA")) cache_ = Str(fs::path(local) / "Bidulgi" / "PackageCache");
#else
    if (const char* home = std::getenv("HOME")) cache_ = std::string(home) + "/.cache/bidulgi/packages";
#endif
  }
  if (cache_.empty()) cache_ = Str(U8(root_) / ".cache" / "packages");
}

std::string PackageManager::EngineVersion() const {
  if (!opt_.engineVersion.empty()) return opt_.engineVersion;
  return std::format("{}.{}.{}", BDG_VERSION_MAJOR, BDG_VERSION_MINOR, BDG_VERSION_PATCH);
}

bool PackageManager::ToCache(const std::string& from, const PackageInfo& info, const std::string& hash, std::string& dir, std::string* error) {
  const fs::path dst = U8(cache_) / info.name / Hex16(hash);
  std::error_code ec;
  if (fs::exists(dst / ".complete", ec)) {
    dir = Str(dst);
    return true;
  }
  const fs::path tmp = U8(cache_) / info.name / TempName();
  if (!CopyTree(U8(from), tmp, error)) {
    RemoveTree(tmp);
    return false;
  }
  std::ofstream(tmp / ".complete", std::ios::binary) << info.name << " " << info.version << " " << hash << "\n";
  RemoveTree(dst); // a half-written entry from a crash
  fs::rename(tmp, dst, ec);
  if (ec) {
    RemoveTree(tmp);
    if (!fs::exists(dst / ".complete")) {
      if (error) *error = std::format("cannot write the package cache {}: {}", Str(dst), ec.message());
      return false;
    }
  }
  dir = Str(dst);
  return true;
}

bool PackageManager::Fetch(const PackageSource& src, const std::string& expectName, const PackageLockEntry* locked, Fetched& out, std::string* error,
                           std::vector<std::string>& lines) {
  out = {};
  const std::string expectHash = locked ? locked->hash : std::string();
  // 1. a locked package already in the cache: no network (checked against the lock hash)
  if (src.kind != PackageSource::Kind::Folder && !expectName.empty() && !expectHash.empty()) {
    const fs::path hit = U8(cache_) / expectName / Hex16(expectHash);
    std::error_code ec;
    if (fs::exists(hit / ".complete", ec)) {
      if (FolderContentHash(Str(hit)) == expectHash && ReadPackageInfo(Str(hit), out.info, nullptr)) {
        out.dir = Str(hit);
        out.hash = expectHash;
        out.resolved = locked->resolved;
        return true;
      }
      lines.push_back(std::format("캐시가 손상됨, 다시 받음: {}", Str(hit)));
      RemoveTree(hit);
    }
  }
  auto offline = [&](const std::string& what) {
    if (error) *error = std::format("오프라인: {}을(를) 받을 수 없고 캐시에도 없음 ({}) → 네트워크를 켜고 bdg pkg install", what, cache_);
    return false;
  };
  const fs::path tmp = U8(cache_) / "tmp" / TempName();
  struct Cleanup {
    fs::path p;
    ~Cleanup() { RemoveTree(p); }
  } cleanup{tmp};
  std::string contentDir;
  if (src.kind == PackageSource::Kind::Folder) {
    contentDir = src.location;
  } else if (src.kind == PackageSource::Kind::Archive) {
    fs::path file = U8(src.location);
    std::error_code ec;
    fs::create_directories(tmp, ec);
    if (IsUrl(src.location)) {
      if (opt_.offline) return offline(src.location);
      file = tmp / "download.bdgpkg";
      std::string log;
      if (RunProgram({"curl", "-fsSL", "-o", Str(file), src.location}, "", &log) != 0) {
        if (error) *error = std::format("{}을(를) 받지 못함: {}", src.location, log.substr(0, 300));
        return false;
      }
    }
    PakReader pak;
    std::string why;
    if (!pak.Open(Str(file), &why) || !pak.ExtractAll(Str(tmp / "content"), &why)) {
      if (error) *error = std::format("패키지 파일 {}을(를) 풀지 못함: {}", src.location, why);
      return false;
    }
    contentDir = Str(tmp / "content");
    out.resolved = src.location;
  } else if (src.kind == PackageSource::Kind::Git) {
    if (opt_.offline && !(src.location.size() > 1 && (src.location[1] == ':' || src.location[0] == '/'))) return offline(src.location);
    // the locked commit, unless updating; else the tag / branch / commit the spec names
    const std::string ref = locked && !locked->resolved.empty() ? locked->resolved : src.ref;
    std::string log;
    const fs::path repo = tmp / "repo";
    std::error_code ec;
    fs::create_directories(tmp, ec);
    if (RunProgram({"git", "clone", "--quiet", "--no-checkout", src.location, Str(repo)}, "", &log) != 0) {
      if (error) *error = std::format("git clone {} 실패: {}", src.location, log.substr(0, 400));
      if (log.empty() && error) *error += "(git이 설치되어 있고 PATH에 있는지 확인하세요)";
      return false;
    }
    log.clear();
    if (RunProgram({"git", "-c", "advice.detachedHead=false", "checkout", "--quiet", ref.empty() ? "HEAD" : ref}, Str(repo), &log) != 0) {
      if (error) *error = std::format("git checkout {} 실패 ({}): {}", ref, src.location, log.substr(0, 300));
      return false;
    }
    std::string head;
    RunProgram({"git", "rev-parse", "HEAD"}, Str(repo), &head);
    while (!head.empty() && (head.back() == '\n' || head.back() == '\r')) head.pop_back();
    out.resolved = head;
    contentDir = Str(repo);
  } else {
    if (error) *error = "registry sources are resolved to a concrete source first";
    return false;
  }
  if (!ReadPackageInfo(contentDir, out.info, error)) return false;
  if (!expectName.empty() && out.info.name != expectName) {
    if (error) *error = std::format("{}의 패키지 이름이 {}임 ({}을(를) 기대함) → manifest.json의 이름을 bdgpkg.json의 name과 맞추세요", src.location, out.info.name, expectName);
    return false;
  }
  out.hash = FolderContentHash(contentDir);
  if (out.hash.empty()) {
    if (error) *error = "cannot read " + contentDir;
    return false;
  }
  if (!expectHash.empty() && out.hash != expectHash) {
    if (src.kind == PackageSource::Kind::Folder) lines.push_back(std::format("로컬 폴더 내용이 바뀜: {} (lock 갱신)", out.info.name));
    else {
      if (error)
        *error = std::format("무결성 오류: {} {}의 내용이 lock.json과 다름 (lock {}, 받은 것 {}) → 출처가 바뀌었는지 확인하고, 맞으면 bdg pkg update {}", out.info.name,
                             out.info.version, expectHash, out.hash, out.info.name);
      return false;
    }
  }
  if (src.kind == PackageSource::Kind::Folder) {
    out.dir = contentDir; // a package under development: used where it is
    return true;
  }
  return ToCache(contentDir, out.info, out.hash, out.dir, error);
}

bool PackageManager::RegistryVersions(const std::vector<std::string>& registries, const std::string& name,
                                      std::map<std::string, std::pair<std::string, std::string>>& out, std::string* error) {
  if (registries.empty()) {
    if (error) *error = std::format("{}: 버전 범위만 있는데 레지스트리가 없음 → manifest.json에 \"registries\"를 넣거나 폴더·git 출처를 쓰세요", name);
    return false;
  }
  for (const std::string& reg : registries) {
    fs::path file = U8(reg);
    std::string base;
    if (IsUrl(reg)) {
      file = U8(cache_) / "registry" / (Sha256Hex(reg).substr(0, 16) + ".json");
      std::error_code ec;
      fs::create_directories(file.parent_path(), ec);
      std::string log;
      if (!opt_.offline && RunProgram({"curl", "-fsSL", "-o", Str(file), reg}, "", &log) != 0 && !fs::exists(file, ec)) {
        if (error) *error = std::format("레지스트리 {}를 받지 못함: {}", reg, log.substr(0, 300));
        return false;
      }
      base = reg.substr(0, reg.rfind('/') + 1);
    } else {
      if (file.is_relative()) file = U8(root_) / file;
      base = Str(file.parent_path());
    }
    Doc doc;
    if (!ParseFile(file, doc, error)) return false;
    // {"packages":{"<name>":{"<version>":{"source":"...","hash":"sha256-..."}}}}
    yyjson_val* versions = yyjson_obj_get(yyjson_obj_get(doc.Root(), "packages"), name.c_str());
    if (!yyjson_is_obj(versions)) continue;
    yyjson_val* k;
    yyjson_obj_iter it = yyjson_obj_iter_with(versions);
    while ((k = yyjson_obj_iter_next(&it)) != nullptr) {
      yyjson_val* v = yyjson_obj_iter_get_val(k);
      std::string source = GetStr(v, "source");
      // relative sources are relative to the index
      if (!source.empty() && !IsUrl(source) && source.rfind("git+", 0) != 0 && !U8(source.rfind("file:", 0) == 0 ? source.substr(5) : source).is_absolute()) {
        const std::string rel = source.rfind("file:", 0) == 0 ? source.substr(5) : source;
        source = IsUrl(base) ? base + rel : "file:" + Str(U8(base) / U8(rel));
      }
      out.try_emplace(yyjson_get_str(k), source, GetStr(v, "hash"));
    }
  }
  return true;
}

PackageResult PackageManager::Resolve(const PackageManifest& m, const PackageLock& lock, const std::vector<std::string>& update) {
  PackageResult r;
  auto updating = [&](const std::string& n) { return std::find(update.begin(), update.end(), n) != update.end() || std::find(update.begin(), update.end(), "*") != update.end(); };
  struct Req {
    std::string spec, by, base;
  };
  struct Chosen {
    std::string key, spec, source, base;
    Fetched f;
    bool embedded = false;
  };
  std::map<std::string, Chosen> chosen;
  std::map<std::string, std::map<std::string, std::pair<std::string, std::string>>> registryCache;
  const fs::path installRoot = U8(root_) / "Assets" / "Packages";
  for (int round = 0; round < 32; ++round) {
    std::map<std::string, std::vector<Req>> reqs;
    for (const auto& [n, spec] : m.dependencies) reqs[n].push_back({spec, "project", root_});
    for (const auto& [n, c] : chosen)
      for (const auto& [dn, spec] : c.f.info.dependencies) reqs[dn].push_back({spec, n + " " + c.f.info.version, c.base});
    bool changed = false;
    for (auto it = chosen.begin(); it != chosen.end();) { // no longer wanted by anything
      if (!reqs.count(it->first)) {
        it = chosen.erase(it);
        changed = true;
      } else ++it;
    }
    for (const auto& [name, rs] : reqs) {
      if (!ValidPackageName(name)) {
        r.error = std::format("\"{}\"은(는) 패키지 이름이 아님 (요구: {})", name, rs[0].by);
        return r;
      }
      std::vector<std::pair<SemverRange, const Req*>> ranges;
      const Req* direct = nullptr;
      PackageSource directSrc;
      for (const Req& q : rs) {
        PackageSource s;
        std::string why;
        if (!ParsePackageSource(q.spec, q.base, s, &why)) {
          r.error = std::format("{}의 출처 \"{}\"을(를) 읽을 수 없음 (요구: {}): {}", name, q.spec, q.by, why);
          return r;
        }
        if (s.kind == PackageSource::Kind::Registry) ranges.emplace_back(*SemverRange::Parse(s.range), &q);
        else if (!direct) {
          direct = &q;
          directSrc = s;
        } else if (s.location != directSrc.location || s.ref != directSrc.ref) {
          r.error = std::format("출처 충돌: {} — {}는 \"{}\", {}는 \"{}\"", name, direct->by, direct->spec, q.by, q.spec);
          r.hint = "→ manifest.json에서 이 패키지의 출처를 하나로 정하세요 (프로젝트의 출처가 이깁니다)";
          return r;
        }
      }
      const PackageLockEntry* locked = nullptr;
      if (auto l = lock.packages.find(name); l != lock.packages.end() && !updating(name)) locked = &l->second;
      std::string key, spec, base, source;
      PackageSource src;
      bool embedded = false;
      PackageLockEntry pin; // what the fetch must match
      bool usePin = false;
      std::error_code ec;
      const fs::path inProject = installRoot / U8(name);
      if (fs::exists(inProject / "bdgpkg.json", ec) && !fs::exists(inProject / kMarker, ec)) { // embedded: the project's own copy wins
        embedded = true;
        src.kind = PackageSource::Kind::Folder;
        src.location = Str(inProject);
        key = "embedded";
        spec = direct ? direct->spec : rs[0].spec;
        source = spec;
      } else if (direct) {
        src = directSrc;
        key = "direct:" + src.location + "#" + src.ref;
        spec = direct->spec;
        source = spec;
        base = direct->base;
        if (locked && locked->source == spec) {
          pin = *locked;
          usePin = true;
        }
      } else {
        auto& versions = registryCache[name];
        if (versions.empty() && !RegistryVersions(m.registries, name, versions, &r.error)) return r;
        std::vector<Semver> list;
        for (const auto& [v, s] : versions)
          if (auto sv = Semver::Parse(v)) list.push_back(*sv);
        std::sort(list.begin(), list.end());
        auto fits = [&](const Semver& v) {
          return std::all_of(ranges.begin(), ranges.end(), [&](const auto& q) { return q.first.Satisfies(v); });
        };
        std::optional<Semver> pick;
        if (locked)
          if (auto lv = Semver::Parse(locked->version); lv && fits(*lv) && versions.count(locked->version)) pick = lv;
        if (!pick)
          for (const Semver& v : list)
            if (fits(v) && (!pick || *pick < v)) pick = v;
        if (!pick) {
          std::vector<std::string> wants, have;
          for (const auto& q : ranges) wants.push_back(q.second->by + " " + q.second->spec);
          for (const Semver& v : list) have.push_back(v.ToString());
          r.error = std::format("버전 충돌: {} — 요구 [{}]를 모두 만족하는 버전이 없음 (레지스트리에 있는 버전: {})", name, Join(wants, ", "),
                                have.empty() ? std::string("없음") : Join(have, ", "));
          r.hint = std::format("→ 한쪽 범위를 넓히거나, 요구하는 패키지를 업데이트하세요 (bdg pkg update)");
          return r;
        }
        const auto& entry = versions[pick->ToString()];
        if (!ParsePackageSource(entry.first, root_, src, &r.error) || src.kind == PackageSource::Kind::Registry) {
          r.error = std::format("레지스트리의 {} {} 출처 \"{}\"이(가) 잘못됨", name, pick->ToString(), entry.first);
          return r;
        }
        key = "registry:" + pick->ToString();
        std::vector<std::string> specs;
        for (const auto& q : ranges) specs.push_back(q.second->spec);
        spec = Join(specs, " ");
        source = spec;
        pin.hash = entry.second;
        pin.resolved = locked && locked->version == pick->ToString() ? locked->resolved : std::string();
        if (locked && locked->version == pick->ToString() && !locked->hash.empty()) {
          if (!pin.hash.empty() && pin.hash != locked->hash) {
            r.error = std::format("무결성 오류: {} {}의 레지스트리 해시({})가 lock.json({})과 다름", name, pick->ToString(), pin.hash, locked->hash);
            return r;
          }
          pin.hash = locked->hash;
        }
        usePin = !pin.hash.empty() || !pin.resolved.empty();
      }
      auto c = chosen.find(name);
      if (c == chosen.end() || c->second.key != key) {
        Chosen nc;
        nc.key = key;
        nc.spec = spec;
        nc.source = source;
        nc.embedded = embedded;
        if (!Fetch(src, name, usePin ? &pin : nullptr, nc.f, &r.error, r.lines)) {
          if (r.hint.empty() && r.error.find(" → ") == std::string::npos) r.hint = std::format("(요구: {})", rs[0].by);
          return r;
        }
        nc.base = src.kind == PackageSource::Kind::Folder ? src.location : nc.f.dir;
        chosen[name] = std::move(nc);
        changed = true;
      }
      const Chosen& got = chosen[name];
      const Semver gv = *Semver::Parse(got.f.info.version);
      for (const auto& q : ranges)
        if (!q.first.Satisfies(gv)) {
          r.error = std::format("버전 충돌: {} {} ({})이(가) {}의 요구 {}에 맞지 않음", name, got.f.info.version, got.spec, q.second->by, q.second->spec);
          r.hint = "→ 출처를 맞는 버전으로 바꾸거나, 요구하는 쪽의 범위를 넓히세요";
          return r;
        }
      if (!got.f.info.engine.empty())
        if (auto er = SemverRange::Parse(got.f.info.engine); er && !er->Satisfies(*Semver::Parse(EngineVersion()))) {
          r.error = std::format("{} {}은(는) 엔진 {}이(가) 필요함 (이 엔진: {})", name, got.f.info.version, got.f.info.engine, EngineVersion());
          r.hint = "→ 이 엔진 버전에 맞는 패키지 버전을 고르세요";
          return r;
        }
    }
    if (!changed) {
      for (auto& [name, c] : chosen) {
        ResolvedPackage p;
        p.name = name;
        p.version = c.f.info.version;
        p.spec = c.source;
        p.resolved = c.f.resolved;
        p.hash = c.f.hash;
        p.cacheDir = c.f.dir;
        p.info = c.f.info;
        p.embedded = c.embedded;
        for (const Req& q : reqs[name]) p.requiredBy.push_back(q.by);
        r.packages.push_back(std::move(p));
      }
      r.ok = true;
      return r;
    }
  }
  r.error = "의존성이 정해지지 않음 (32번 반복) — 패키지끼리 서로 다른 출처를 번갈아 요구하는지 확인하세요";
  return r;
}

bool PackageManager::InstallAll(const std::vector<ResolvedPackage>& pkgs, std::vector<std::string>& lines, std::string* error) {
  const fs::path dir = U8(root_) / "Assets" / "Packages";
  std::error_code ec;
  std::set<std::string> keep;
  for (const ResolvedPackage& p : pkgs) {
    keep.insert(p.name);
    if (p.embedded) continue;
    const fs::path dst = dir / U8(p.name);
    std::string marker;
    if (ReadAll(dst / kMarker, marker) && marker.find(p.hash) != std::string::npos) continue; // already this content
    if (fs::exists(dst, ec) && !fs::exists(dst / kMarker, ec) && !fs::is_empty(dst, ec)) {
      if (error) *error = std::format("Assets/Packages/{}에 설치하지 않은 파일이 있음 → 옮기거나 지운 뒤 다시 하세요", p.name);
      return false;
    }
    RemoveTree(dst);
    if (!CopyTree(U8(p.cacheDir), dst, error)) return false;
    // fixed GUIDs from the package name and path, so references into a package survive reinstalling on any machine
    for (fs::recursive_directory_iterator it(dst, ec), end; !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      const fs::path f = it->path();
      const std::string rel = Str(fs::relative(f, dst, ec));
      if (rel.ends_with(".meta") || fs::exists(f.string() + ".meta", ec)) continue;
      const std::string assetPath = "Packages/" + p.name + "/" + rel;
      const std::string importer = AssetDatabase::ImporterFor(assetPath);
      const std::string extra = importer == "texture" ? TextureMetaFields(DefaultTextureSettings(assetPath)) : std::string();
      std::ofstream(fs::path(f.native() + L".meta"), std::ios::binary)
          << "{\"guid\":\"" << Sha256Hex(p.name + ":" + rel).substr(0, 16) << "\",\"importer\":\"" << importer << "\"" << extra << "}\n";
    }
    std::ofstream(dst / ".gitignore", std::ios::binary) << "# installed by bdg pkg from Packages/lock.json\n*\n";
    std::ofstream(dst / kMarker, std::ios::binary) << "{\"name\":" << J(p.name) << ",\"version\":" << J(p.version) << ",\"hash\":" << J(p.hash) << "}\n";
    lines.push_back(std::format("설치: {} {} ({})", p.name, p.version, p.spec));
  }
  if (fs::is_directory(dir, ec))
    for (const fs::directory_entry& e : fs::directory_iterator(dir, ec)) {
      const std::string name = Str(e.path().filename());
      if (e.is_directory() && !keep.count(name) && fs::exists(e.path() / kMarker, ec)) {
        RemoveTree(e.path());
        fs::remove(fs::path(e.path().native() + L".meta"), ec);
        lines.push_back("제거: " + name);
      }
    }
  return true;
}

PackageResult PackageManager::Run(PackageManifest m, const std::vector<std::string>& update, bool saveManifest) {
  PackageLock lock;
  PackageResult r;
  if (!LoadPackageLock(root_, lock, &r.error)) return r;
  const PackageLock before = lock;
  r = Resolve(m, lock, update);
  if (!r.ok) return r;
  if (!InstallAll(r.packages, r.lines, &r.error)) {
    r.ok = false;
    return r;
  }
  lock.packages.clear();
  for (const ResolvedPackage& p : r.packages) {
    PackageLockEntry& e = lock.packages[p.name];
    e.version = p.version;
    e.source = p.spec;
    e.resolved = p.resolved;
    e.hash = p.hash;
    e.embedded = p.embedded;
    e.dependencies = p.info.dependencies;
    auto b = before.packages.find(p.name);
    if (b != before.packages.end() && b->second.version != p.version) r.lines.push_back(std::format("버전 변경: {} {} → {}", p.name, b->second.version, p.version));
  }
  if (!SavePackageLock(root_, lock, &r.error) || (saveManifest && !SavePackageManifest(root_, m, &r.error))) {
    r.ok = false;
    return r;
  }
  if (r.lines.empty()) r.lines.push_back(std::format("변경 없음: 패키지 {}개가 lock.json과 같음", r.packages.size()));
  return r;
}

PackageResult PackageManager::Add(const std::string& spec, const std::string& registry) {
  PackageResult r;
  PackageManifest m;
  if (!LoadPackageManifest(root_, m, &r.error)) return r;
  if (!registry.empty() && std::find(m.registries.begin(), m.registries.end(), registry) == m.registries.end()) m.registries.push_back(registry);
  std::string name, stored = spec;
  bool any = false;
  const size_t at = spec.find('@');
  std::error_code ec;
  if (at != std::string::npos && at > 0 && spec.find("://") == std::string::npos && ValidPackageName(spec.substr(0, at))) { // name@range
    name = spec.substr(0, at);
    stored = spec.substr(at + 1);
    if (!SemverRange::Parse(stored, &r.error)) return r;
  } else if (ValidPackageName(spec) && !fs::exists(U8(root_) / U8(spec), ec) && spec.find('/') == std::string::npos) { // a registry name
    name = spec;
    stored = "*";
    any = true;
  } else {
    PackageSource src;
    if (!ParsePackageSource(spec, root_, src, &r.error)) return r;
    if (src.kind == PackageSource::Kind::Registry) {
      r.error = std::format("\"{}\"은(는) 범위만 있음 → 이름@범위로 쓰세요 (예: com.bdg.tween@^1.0.0)", spec);
      return r;
    }
    Fetched f;
    if (!Fetch(src, "", nullptr, f, &r.error, r.lines)) return r;
    name = f.info.name;
    if (src.kind == PackageSource::Kind::Folder || (src.kind == PackageSource::Kind::Archive && !IsUrl(src.location))) {
      // a local path is kept relative to the project, so the manifest works in any checkout
      const fs::path rel = U8(src.location).lexically_relative(U8(root_));
      stored = "file:" + (rel.empty() ? src.location : Str(rel));
    } else if (src.kind == PackageSource::Kind::Git && spec.rfind("git+", 0) != 0)
      stored = "git+" + spec;
  }
  const bool had = m.dependencies.count(name) > 0;
  m.dependencies[name] = stored;
  r = Run(m, {name}, true);
  if (r.ok && any) // "add name": remember a compatible range, as npm does
    for (const ResolvedPackage& p : r.packages)
      if (p.name == name) {
        m.dependencies[name] = "^" + p.version;
        SavePackageManifest(root_, m, nullptr);
        PackageLock l;
        if (LoadPackageLock(root_, l, nullptr) && l.packages.count(name)) {
          l.packages[name].source = m.dependencies[name];
          SavePackageLock(root_, l, nullptr);
        }
      }
  if (r.ok) r.lines.insert(r.lines.begin(), std::format("{}: {} = {}", had ? "manifest 변경" : "manifest 추가", name, m.dependencies[name]));
  return r;
}

PackageResult PackageManager::Remove(const std::string& name) {
  PackageResult r;
  PackageManifest m;
  if (!LoadPackageManifest(root_, m, &r.error)) return r;
  if (!m.dependencies.erase(name)) {
    PackageLock l;
    LoadPackageLock(root_, l, nullptr);
    r.error = std::format("{}은(는) manifest.json에 없음", name);
    for (const auto& [n, e] : l.packages)
      if (e.dependencies.count(name)) r.hint = std::format("→ {}이(가) 필요로 하는 패키지입니다. {}을(를) 지우면 함께 지워집니다", n, n);
    return r;
  }
  r = Run(m, {}, true);
  if (r.ok) r.lines.insert(r.lines.begin(), "manifest에서 뺌: " + name);
  return r;
}

PackageResult PackageManager::Update(const std::vector<std::string>& names) {
  PackageResult r;
  PackageManifest m;
  if (!LoadPackageManifest(root_, m, &r.error)) return r;
  PackageLock l;
  LoadPackageLock(root_, l, nullptr);
  for (const std::string& n : names)
    if (!m.dependencies.count(n) && !l.packages.count(n)) {
      r.error = std::format("{}은(는) 이 프로젝트의 패키지가 아님 (bdg pkg list)", n);
      return r;
    }
  return Run(m, names.empty() ? std::vector<std::string>{"*"} : names, false);
}

PackageResult PackageManager::Install() {
  PackageResult r;
  PackageManifest m;
  if (!LoadPackageManifest(root_, m, &r.error)) return r;
  return Run(m, {}, false);
}

PackageResult PackageManager::List() const {
  PackageResult r;
  PackageManifest m;
  PackageLock l;
  if (!LoadPackageManifest(root_, m, &r.error) || !LoadPackageLock(root_, l, &r.error)) return r;
  r.ok = true;
  const fs::path dir = U8(root_) / "Assets" / "Packages";
  std::error_code ec;
  for (const auto& [name, e] : l.packages) {
    ResolvedPackage p;
    p.name = name;
    p.version = e.version;
    p.spec = e.source;
    p.resolved = e.resolved;
    p.hash = e.hash;
    p.embedded = fs::exists(dir / U8(name) / "bdgpkg.json", ec) && !fs::exists(dir / U8(name) / kMarker, ec);
    p.cacheDir = Str(dir / U8(name));
    ReadPackageInfo(p.cacheDir, p.info, nullptr);
    if (m.dependencies.count(name)) p.requiredBy.push_back("project");
    for (const auto& [n, o] : l.packages)
      if (o.dependencies.count(name)) p.requiredBy.push_back(n + " " + o.version);
    const bool installed = fs::exists(dir / U8(name) / "bdgpkg.json", ec);
    r.lines.push_back(std::format("{} {}  {}{}{}", name, e.version, e.source, p.embedded ? "  [embed]" : "", installed ? "" : "  [설치 안 됨 → bdg pkg install]"));
    r.packages.push_back(std::move(p));
  }
  for (const auto& [name, spec] : m.dependencies)
    if (!l.packages.count(name)) r.lines.push_back(std::format("{} (lock 없음: {})  → bdg pkg install", name, spec));
  if (r.lines.empty()) r.lines.push_back("패키지 없음 (bdg pkg add <폴더|git URL|이름@범위>)");
  return r;
}

PackageResult PackageManager::Embed(const std::string& name) {
  PackageResult r;
  const fs::path dst = U8(root_) / "Assets" / "Packages" / U8(name);
  std::error_code ec;
  if (!fs::exists(dst / kMarker, ec)) {
    r.error = fs::exists(dst / "bdgpkg.json", ec) ? std::format("{}은(는) 이미 프로젝트 안에 있음 (embed됨)", name)
                                                  : std::format("{}이(가) 설치되어 있지 않음 (bdg pkg list)", name);
    return r;
  }
  fs::remove(dst / kMarker, ec);
  fs::remove(dst / ".gitignore", ec);
  PackageLock l;
  if (LoadPackageLock(root_, l, nullptr) && l.packages.count(name)) {
    l.packages[name].embedded = true;
    SavePackageLock(root_, l, nullptr);
  }
  r.ok = true;
  r.lines.push_back(std::format("embed: Assets/Packages/{}는 이제 프로젝트의 파일 (편집 가능, git에 커밋)", name));
  return r;
}

PackageResult PackageManager::Pack(const std::string& dir, const std::string& outPath) {
  PackageResult r;
  PackageInfo info;
  if (!ReadPackageInfo(dir, info, &r.error)) return r;
  const fs::path root = U8(dir);
  const fs::path out = outPath.empty() ? root.parent_path() / U8(info.name + "-" + info.version + ".bdgpkg") : U8(outPath);
  PakWriter w;
  if (!w.Open(Str(out), &r.error)) return r;
  std::error_code ec;
  std::vector<fs::path> files;
  for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
    const std::u8string leaf = it->path().filename().u8string();
    if (!leaf.empty() && leaf[0] == u8'.') {
      if (it->is_directory(ec)) it.disable_recursion_pending();
      continue;
    }
    if (it->is_regular_file(ec) && it->path() != out) files.push_back(it->path());
  }
  std::sort(files.begin(), files.end());
  for (const fs::path& f : files) {
    std::string bytes;
    ReadAll(f, bytes);
    if (!w.Add(Str(fs::relative(f, root, ec)), std::vector<uint8_t>(bytes.begin(), bytes.end()), true, &r.error)) return r;
  }
  if (!w.Finish(&r.error)) return r;
  ResolvedPackage p;
  p.name = info.name;
  p.version = info.version;
  p.hash = FolderContentHash(dir);
  p.cacheDir = Str(out);
  p.info = info;
  r.lines.push_back(std::format("패키지 파일: {} ({} {}, 파일 {}개, {:.1f} KB)", Str(out), info.name, info.version, files.size(), w.BytesWritten() / 1024.0));
  r.lines.push_back("hash: " + p.hash);
  if (info.license.empty()) r.lines.push_back("경고: bdgpkg.json에 license가 없음 (설치할 때 보여 줍니다)");
  r.packages.push_back(std::move(p));
  r.ok = true;
  return r;
}

LayeredFs PackageManager::View() const {
  LayeredFs v;
  const fs::path assets = U8(root_) / "Assets";
  v.Mount({"project", Str(assets), "", false});
  std::error_code ec;
  const fs::path dir = assets / "Packages";
  if (fs::is_directory(dir, ec))
    for (const fs::directory_entry& e : fs::directory_iterator(dir, ec))
      if (e.is_directory() && fs::exists(e.path() / kMarker, ec)) {
        const std::string name = Str(e.path().filename());
        v.Mount({name, Str(e.path()), "Packages/" + name, true});
      }
  return v;
}

bool PackageManager::IsReadOnlyAsset(const std::string& assetsRoot, const std::string& path) {
  if (path.rfind("Packages/", 0) != 0) return false;
  const size_t slash = path.find('/', 9);
  const std::string name = path.substr(9, slash == std::string::npos ? std::string::npos : slash - 9);
  if (name.empty()) return false;
  std::error_code ec;
  return fs::exists(U8(assetsRoot) / "Packages" / U8(name) / kMarker, ec);
}

} // namespace bdg

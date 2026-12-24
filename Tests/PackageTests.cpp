// Packages (1.0 package system): semver, content hash, layered folders, lock file, resolver, `bdg pkg` with a local
// folder and a git repository.
#include "Packages/ContentHash.h"
#include "Packages/LayeredFs.h"
#include "Packages/Packages.h"
#include "Packages/Semver.h"
#include "Tools/Cli.h"
#include "bdg_test.h"
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
fs::path FreshDir(const char* name) {
  const fs::path d = fs::temp_directory_path() / name;
  std::error_code ec;
  for (fs::recursive_directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec)) // git objects are read-only
    fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add, ec);
  fs::remove_all(d, ec);
  fs::create_directories(d);
  return d;
}
std::string S(const fs::path& p) {
  const std::u8string u = p.generic_u8string();
  return std::string((const char*)u.data(), u.size());
}
void Put(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}
std::string Get(const fs::path& p) {
  std::ifstream f(p, std::ios::binary);
  std::ostringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
bool Has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }
void MakePackage(const fs::path& dir, const std::string& name, const std::string& version, const std::string& deps = "{}") {
  Put(dir / "bdgpkg.json", "{\"name\":\"" + name + "\",\"version\":\"" + version + "\",\"description\":\"test\",\"engine\":\">=0.0.1\",\"license\":\"MIT\","
                                "\"dependencies\":" + deps + "}\n");
  Put(dir / "Readme.md", name + " " + version + "\n");
}
bool Satisfies(const char* range, const char* version) { return SemverRange::Parse(range)->Satisfies(*Semver::Parse(version)); }
} // namespace

TEST_CASE("packages: semver versions and ranges") {
  CHECK(Semver::Parse("1.2.3")->ToString() == "1.2.3" && Semver::Parse("v2")->ToString() == "2.0.0" && Semver::Parse("1.0.0-beta.2")->pre == "beta.2");
  CHECK(!Semver::Parse("1.x") && !Semver::Parse("") && !Semver::Parse("1..2") && !Semver::Parse("a.b.c"));
  CHECK(*Semver::Parse("1.0.0-alpha") < *Semver::Parse("1.0.0-alpha.1") && *Semver::Parse("1.0.0-alpha.1") < *Semver::Parse("1.0.0-beta"));
  CHECK(*Semver::Parse("1.0.0-rc.1") < *Semver::Parse("1.0.0") && *Semver::Parse("1.9.0") < *Semver::Parse("1.10.0"));
  CHECK(Satisfies("^1.2.0", "1.9.9") && !Satisfies("^1.2.0", "2.0.0") && !Satisfies("^1.2.0", "1.1.9"));
  CHECK(Satisfies("^0.3.1", "0.3.9") && !Satisfies("^0.3.1", "0.4.0") && Satisfies("~1.2.0", "1.2.7") && !Satisfies("~1.2.0", "1.3.0"));
  CHECK(Satisfies(">=1.0 <2.0", "1.5.0") && !Satisfies(">=1.0 <2.0", "2.0.0") && Satisfies(">= 1.0", "3.0.0"));
  CHECK(Satisfies("1.x", "1.4.0") && !Satisfies("1.x", "2.0.0") && Satisfies("1.2.*", "1.2.9") && Satisfies("*", "9.9.9") && Satisfies("", "0.0.1"));
  CHECK(Satisfies("1.2.3", "1.2.3") && !Satisfies("=1.2.3", "1.2.4") && Satisfies("^1.0.0 || ^3.0.0", "3.1.0") && !Satisfies("^1.0.0 || ^3.0.0", "2.0.0"));
  CHECK(!Satisfies("^1.0.0", "1.5.0-beta") && Satisfies(">=1.5.0-beta <2.0.0", "1.5.0-beta.3")); // prereleases only when asked for
  std::string why;
  CHECK(!SemverRange::Parse(">>1.0", &why) && Has(why, "version range"));
  const auto best = SemverRange::Parse("^1.0.0")->Best({*Semver::Parse("1.0.0"), *Semver::Parse("1.4.0"), *Semver::Parse("2.0.0")});
  CHECK(best && best->ToString() == "1.4.0");
}

TEST_CASE("packages: SHA-256 and the folder content hash") {
  CHECK(Sha256Hex("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
  CHECK(Sha256Hex("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
  CHECK(Sha256Hex(std::string(1000, 'a')) == "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3");
  const fs::path a = FreshDir("bdg_pkg_hash_a"), b = FreshDir("bdg_pkg_hash_b");
  Put(a / "x.json", "{\n\"k\":1\n}\n");
  Put(a / "Sub/y.prefab", "line\n");
  Put(b / "Sub/y.prefab", "line\r\n");      // CRLF checkout of the same text
  Put(b / "x.json", "{\r\n\"k\":1\r\n}\r\n");
  Put(b / ".git/HEAD", "ref: refs/heads/main\n"); // hidden: not content
  size_t files = 0;
  const std::string ha = FolderContentHash(S(a), &files);
  CHECK(ha.rfind("sha256-", 0) == 0 && ha.size() == 71 && files == 2);
  CHECK(FolderContentHash(S(b)) == ha);
  Put(b / "Sub/y.prefab", "line2\n");
  CHECK(FolderContentHash(S(b)) != ha);
  Put(b / "Sub/y.prefab", "line\n");
  fs::rename(b / "Sub/y.prefab", b / "Sub/z.prefab"); // a rename is a change
  CHECK(FolderContentHash(S(b)) != ha);
  Put(a / "bin.png", std::string("\x89PNG\r\n", 6));
  Put(b / "Sub/y.prefab", "line\n");
  fs::remove(b / "Sub/z.prefab");
  Put(b / "bin.png", std::string("\x89PNG\n", 5)); // binary files are compared byte for byte
  CHECK(FolderContentHash(S(a)) != FolderContentHash(S(b)));
  CHECK(FolderContentHash(S(a / "missing")).empty());
}

TEST_CASE("packages: layered folders decide which file wins (packages now, mods later)") {
  const fs::path d = FreshDir("bdg_pkg_layers");
  Put(d / "game/Trees/Oak.prefab", "game oak");
  Put(d / "game/Trees/Pine.prefab", "game pine");
  Put(d / "game/Packages/com.x/Box.prefab", "copy in assets");
  Put(d / "pkg/Box.prefab", "package box");
  Put(d / "mod/Trees/Oak.prefab", "mod oak");
  Put(d / "mod/Trees/Birch.prefab", "mod birch");
  Put(d / "mod/.hidden", "never listed");
  LayeredFs v;
  v.Mount({"game", S(d / "game"), "", false});
  v.Mount({"com.x", S(d / "pkg"), "Packages/com.x/", true});
  v.Mount({"BetterTrees", S(d / "mod"), "", true});
  auto hit = v.Resolve("Trees/Oak.prefab");
  CHECK(hit && hit->layer == 2 && Get(hit->file) == "mod oak");
  hit = v.Resolve("Trees\\Pine.prefab");
  CHECK(hit && hit->layer == 0);
  hit = v.Resolve("Packages/com.x/Box.prefab");
  CHECK(hit && hit->layer == 1 && Get(hit->file) == "package box");
  CHECK(!v.Resolve("Trees/Missing.prefab"));
  CHECK(v.Writable("Trees/New.prefab") == false); // the mod layer (read-only, mounted at the root) is on top
  CHECK(v.Owner("Packages/com.x/Box.prefab") == 1u && !v.Writable("Packages/com.x/Box.prefab"));
  const auto all = v.List();
  size_t oak = 0, birch = 0, hidden = 0;
  for (const LayeredFs::Entry& e : all) {
    if (e.path == "Trees/Oak.prefab") oak = e.layer == 2 && e.shadowed.size() == 1 && e.shadowed[0] == 0;
    if (e.path == "Trees/Birch.prefab") birch = e.layer == 2 && e.shadowed.empty();
    if (Has(e.path, "hidden")) ++hidden;
  }
  CHECK(oak == 1 && birch == 1 && hidden == 0);
  CHECK(v.List("Trees").size() == 3);
  LayeredFs base;
  base.Mount({"game", S(d / "game"), "", false});
  CHECK(base.Writable("Trees/New.prefab"));
}

TEST_CASE("packages: manifest and lock files round-trip") {
  const fs::path d = FreshDir("bdg_pkg_lockfile");
  PackageManifest m;
  m.dependencies = {{"com.a", "^1.0.0"}, {"com.b", "file:../b"}};
  m.registries = {"https://example.com/index.json"};
  CHECK(SavePackageManifest(S(d), m, nullptr));
  PackageManifest m2;
  CHECK(LoadPackageManifest(S(d), m2, nullptr) && m2.dependencies == m.dependencies && m2.registries == m.registries);
  PackageLock l;
  l.packages["com.a"] = {"1.4.0", "^1.0.0", "abc123", "sha256-00ff", {{"com.c", "~2.0.0"}}, false};
  l.packages["com.b"] = {"0.1.0", "file:../b", "", "sha256-11ee", {}, true};
  CHECK(SavePackageLock(S(d), l, nullptr));
  const std::string text = Get(d / "Packages/lock.json");
  CHECK(Has(text, "\"lock\": 1") && Has(text, "\"embedded\": true") && text.find('\r') == std::string::npos);
  PackageLock l2;
  CHECK(LoadPackageLock(S(d), l2, nullptr) && l2.packages.size() == 2);
  CHECK(l2.packages["com.a"].version == "1.4.0" && l2.packages["com.a"].resolved == "abc123" && l2.packages["com.a"].dependencies["com.c"] == "~2.0.0");
  CHECK(l2.packages["com.b"].embedded && l2.packages["com.b"].hash == "sha256-11ee");
  PackageManifest none;
  CHECK(LoadPackageManifest(S(d / "nowhere"), none, nullptr) && none.dependencies.empty()); // a project without packages
  PackageSource s;
  CHECK(ParsePackageSource("git+https://h/x.git#v1.2.0", "", s, nullptr) && s.kind == PackageSource::Kind::Git && s.location == "https://h/x.git" && s.ref == "v1.2.0");
  CHECK(ParsePackageSource("https://h/y.git", "", s, nullptr) && s.kind == PackageSource::Kind::Git && s.ref.empty());
  CHECK(ParsePackageSource("https://h/y-1.0.0.bdgpkg", "", s, nullptr) && s.kind == PackageSource::Kind::Archive);
  CHECK(ParsePackageSource("file:../pkgs/z", "C:/proj", s, nullptr) && s.kind == PackageSource::Kind::Folder && s.location == "C:/pkgs/z");
  CHECK(ParsePackageSource("^1.0.0", "", s, nullptr) && s.kind == PackageSource::Kind::Registry && s.range == "^1.0.0");
  CHECK(!ParsePackageSource("not a range", "", s, nullptr));
  CHECK(ValidPackageName("com.studio.props") && !ValidPackageName("Com.X") && !ValidPackageName("../x") && !ValidPackageName(""));
}

TEST_CASE("packages: the resolver picks versions from a registry, keeps the lock, explains conflicts") {
  const fs::path d = FreshDir("bdg_pkg_resolve");
  const fs::path project = d / "game", reg = d / "registry", cache = d / "cache";
  fs::create_directories(project / "Assets");
  MakePackage(reg / "a-1.0.0", "com.test.a", "1.0.0", "{\"com.test.b\":\"^1.0.0\"}");
  MakePackage(reg / "b-1.0.0", "com.test.b", "1.0.0");
  MakePackage(reg / "b-1.5.0", "com.test.b", "1.5.0");
  MakePackage(reg / "b-2.0.0", "com.test.b", "2.0.0");
  MakePackage(reg / "c-1.0.0", "com.test.c", "1.0.0", "{\"com.test.b\":\"^2.0.0\"}");
  Put(reg / "b-1.5.0/Crate.prefab", "{}\n");
  PackageResult packed = PackageManager::Pack(S(reg / "b-1.5.0"), S(reg / "b-1.5.0.bdgpkg")); // one version as an archive
  CHECK(packed.ok && fs::exists(reg / "b-1.5.0.bdgpkg"));
  const std::string hb15 = packed.ok ? packed.packages[0].hash : "";
  auto writeIndex = [&](const std::string& b15hash, bool with16) {
    std::string idx = "{\"packages\":{\"com.test.a\":{\"1.0.0\":{\"source\":\"file:a-1.0.0\"}},\"com.test.b\":{"
                      "\"1.0.0\":{\"source\":\"file:b-1.0.0\"},\"1.5.0\":{\"source\":\"b-1.5.0.bdgpkg\",\"hash\":\"" + b15hash + "\"},";
    if (with16) idx += "\"1.6.0\":{\"source\":\"file:b-1.6.0\"},";
    idx += "\"2.0.0\":{\"source\":\"file:b-2.0.0\"}},\"com.test.c\":{\"1.0.0\":{\"source\":\"file:c-1.0.0\"}}}}";
    Put(reg / "index.json", idx);
  };
  writeIndex(hb15, false);
  PackageOptions o;
  o.cacheDir = S(cache);
  PackageManager pm(S(project), o);
  PackageResult r = pm.Add("com.test.a@^1.0.0", S(reg / "index.json"));
  CHECK(r.ok);
  if (!r.ok) std::printf("  add: %s %s\n", r.error.c_str(), r.hint.c_str());
  PackageLock lock;
  CHECK(LoadPackageLock(S(project), lock, nullptr) && lock.packages.size() == 2);
  CHECK(lock.packages["com.test.b"].version == "1.5.0" && lock.packages["com.test.b"].hash == hb15); // the newest ^1 version
  CHECK(fs::exists(project / "Assets/Packages/com.test.b/Crate.prefab") && fs::exists(project / "Assets/Packages/com.test.b/Crate.prefab.meta"));
  CHECK(Has(Get(project / "Assets/Packages/com.test.b/Crate.prefab.meta"), "\"importer\":\"prefab\""));
  CHECK(PackageManager::IsReadOnlyAsset(S(project / "Assets"), "Packages/com.test.b/Crate.prefab"));
  CHECK(!PackageManager::IsReadOnlyAsset(S(project / "Assets"), "Scenes/Crate.prefab"));
  CHECK(fs::exists(cache / "com.test.b")); // the archive went through the user's cache
  const LayeredFs view = pm.View();
  CHECK(view.Layers().size() == 3 && !view.Writable("Packages/com.test.b/Crate.prefab") && view.Writable("Props/Mine.prefab"));

  // a new version in the registry: install keeps the lock, update moves on
  MakePackage(reg / "b-1.6.0", "com.test.b", "1.6.0");
  writeIndex(hb15, true);
  CHECK(pm.Install().ok);
  CHECK(LoadPackageLock(S(project), lock, nullptr) && lock.packages["com.test.b"].version == "1.5.0");
  r = pm.Update({"com.test.b"});
  CHECK(r.ok && LoadPackageLock(S(project), lock, nullptr) && lock.packages["com.test.b"].version == "1.6.0");
  CHECK(!fs::exists(project / "Assets/Packages/com.test.b/Crate.prefab")); // 1.6.0 has no crate: the old copy was replaced

  // a conflict is explained: who wants what, which versions exist
  r = pm.Add("com.test.c@^1.0.0");
  CHECK(!r.ok && Has(r.error, "버전 충돌") && Has(r.error, "com.test.b") && Has(r.error, "com.test.c 1.0.0 ^2.0.0") && Has(r.error, "1.6.0"));
  PackageManifest m;
  CHECK(LoadPackageManifest(S(project), m, nullptr) && !m.dependencies.count("com.test.c")); // a failed add changes nothing

  // integrity: the lock says one thing, the download another
  CHECK(pm.Update({"com.test.b"}).ok);
  writeIndex("sha256-0000000000000000000000000000000000000000000000000000000000000000", true);
  {
    PackageManifest pin;
    LoadPackageManifest(S(project), pin, nullptr);
    pin.dependencies["com.test.b"] = "1.5.0";
    SavePackageManifest(S(project), pin, nullptr);
    std::error_code ec;
    fs::remove_all(cache, ec);
    r = pm.Install();
    CHECK(!r.ok && Has(r.error, "무결성 오류"));
  }

  // remove: the package and its now unused dependency go away
  writeIndex(hb15, true);
  PackageManifest back;
  LoadPackageManifest(S(project), back, nullptr);
  back.dependencies.erase("com.test.b");
  SavePackageManifest(S(project), back, nullptr);
  CHECK(pm.Install().ok);
  r = pm.Remove("com.test.a");
  CHECK(r.ok && !fs::exists(project / "Assets/Packages/com.test.a") && !fs::exists(project / "Assets/Packages/com.test.b"));
  CHECK(LoadPackageLock(S(project), lock, nullptr) && lock.packages.empty());
  r = pm.Remove("com.test.a");
  CHECK(!r.ok && Has(r.error, "manifest.json에 없음"));
}

TEST_CASE("packages: engine range, embed, a package's own folder dependency") {
  const fs::path d = FreshDir("bdg_pkg_embed");
  const fs::path project = d / "game";
  fs::create_directories(project / "Assets");
  MakePackage(d / "tools", "com.test.tools", "0.2.0", "{\"com.test.core\":\"file:../core\"}");
  MakePackage(d / "core", "com.test.core", "1.0.0");
  Put(d / "core/Prefabs/Core.prefab", "{}\n");
  Put(d / "future/bdgpkg.json", "{\"name\":\"com.test.future\",\"version\":\"1.0.0\",\"engine\":\">=9.0\"}");
  PackageOptions o;
  o.cacheDir = S(d / "cache");
  PackageManager pm(S(project), o);
  PackageResult r = pm.Add(S(d / "tools"));
  CHECK(r.ok && fs::exists(project / "Assets/Packages/com.test.core/Prefabs/Core.prefab")); // found next to the tools package
  PackageManifest m;
  CHECK(LoadPackageManifest(S(project), m, nullptr) && m.dependencies["com.test.tools"] == "file:../tools"); // relative to the project
  r = pm.Add(S(d / "future"));
  CHECK(!r.ok && Has(r.error, "엔진"));
  // embed: the project's own copy, editable, and what the resolver uses from then on
  CHECK(PackageManager::IsReadOnlyAsset(S(project / "Assets"), "Packages/com.test.core/Prefabs/Core.prefab"));
  r = pm.Embed("com.test.core");
  CHECK(r.ok && !PackageManager::IsReadOnlyAsset(S(project / "Assets"), "Packages/com.test.core/Prefabs/Core.prefab"));
  Put(project / "Assets/Packages/com.test.core/Prefabs/Core.prefab", "{\"edited\":true}\n");
  CHECK(pm.Install().ok);
  CHECK(Has(Get(project / "Assets/Packages/com.test.core/Prefabs/Core.prefab"), "edited")); // not overwritten
  PackageLock lock;
  CHECK(LoadPackageLock(S(project), lock, nullptr) && lock.packages["com.test.core"].embedded);
  r = pm.Embed("com.test.core");
  CHECK(!r.ok && Has(r.error, "이미"));
}

TEST_CASE("packages: bdg pkg adds a local folder and a git package (--json)") {
  const fs::path d = FreshDir("bdg_pkg_cli");
  const fs::path project = d / "game", repo = d / "repo";
  fs::create_directories(project / "Assets");
  _putenv_s("BDG_PKG_CACHE", S(d / "cache").c_str());
  MakePackage(d / "local", "com.test.local", "1.0.0");
  Put(d / "local/Props/Barrel.prefab", "{}\n");
  std::string out, err;
  CHECK(RunCli({"pkg", "add", "../local", "--project", S(project)}, out, err, project) == 0);
  CHECK(Has(out, "설치: com.test.local 1.0.0") && fs::exists(project / "Assets/Packages/com.test.local/Props/Barrel.prefab"));
  // git: a temporary repository with a tag
  std::string log;
  const bool git = RunProgram({"git", "--version"}, "", &log) == 0;
  CHECK(git);
  if (git) {
    MakePackage(repo, "com.test.git", "2.1.0");
    Put(repo / "Prefabs/Lamp.prefab", "{}\n");
    const std::vector<std::string> id = {"-c", "user.email=ci@example.com", "-c", "user.name=ci", "-c", "core.autocrlf=false"};
    auto g = [&](std::vector<std::string> a) {
      a.insert(a.begin(), id.begin(), id.end());
      a.insert(a.begin(), "git");
      return RunProgram(a, S(repo), &log);
    };
    CHECK(g({"init", "--quiet"}) == 0 && g({"add", "."}) == 0 && g({"commit", "--quiet", "-m", "v2.1.0"}) == 0 && g({"tag", "v2.1.0"}) == 0);
    Put(repo / "Prefabs/Lamp.prefab", "{\"later\":true}\n"); // a commit after the tag: not what the tag gives
    CHECK(g({"commit", "--quiet", "-am", "later"}) == 0);
    out.clear();
    err.clear();
    const int code = RunCli({"pkg", "add", "git+file:" + S(repo) + "#v2.1.0", "--project", S(project), "--json"}, out, err, project);
    CHECK(code == 0 && Has(out, "\"ok\":true") && Has(out, "com.test.git 2.1.0"));
    if (code != 0) std::printf("  git add: %s %s\n", out.c_str(), err.c_str());
    CHECK(Has(Get(project / "Assets/Packages/com.test.git/Prefabs/Lamp.prefab"), "{}")); // the tagged commit, not the later one
    PackageLock lock;
    CHECK(LoadPackageLock(S(project), lock, nullptr) && lock.packages["com.test.git"].resolved.size() == 40); // the tag's commit
    CHECK(!fs::exists(project / "Assets/Packages/com.test.git/.git"));
    out.clear();
    CHECK(RunCli({"pkg", "list", "--project", S(project), "--json"}, out, err, project) == 0 && Has(out, "com.test.git 2.1.0") && Has(out, "com.test.local 1.0.0"));
    // a fresh checkout: delete the installed copies, install from the lock (the cache answers, no clone needed)
    std::error_code ec;
    for (fs::recursive_directory_iterator it(project / "Assets/Packages", ec), end; !ec && it != end; it.increment(ec))
      fs::permissions(it->path(), fs::perms::owner_write, fs::perm_options::add, ec);
    fs::remove_all(project / "Assets/Packages", ec);
    out.clear();
    CHECK(RunCli({"pkg", "install", "--offline", "--project", S(project)}, out, err, project) == 0 && fs::exists(project / "Assets/Packages/com.test.git/Prefabs/Lamp.prefab"));
    out.clear();
    CHECK(RunCli({"pkg", "remove", "com.test.git", "--project", S(project)}, out, err, project) == 0 && !fs::exists(project / "Assets/Packages/com.test.git"));
  }
  out.clear();
  err.clear();
  CHECK(RunCli({"pkg", "pack", S(d / "local"), "--out", S(d / "local.bdgpkg")}, out, err, d) == 0 && fs::exists(d / "local.bdgpkg") && Has(out, "hash: sha256-"));
  out.clear();
  CHECK(RunCli({"pkg", "remove", "com.test.nothing", "--project", S(project), "--json"}, out, err, project) == 1 && Has(out, "\"ok\":false"));
  _putenv_s("BDG_PKG_CACHE", "");
}

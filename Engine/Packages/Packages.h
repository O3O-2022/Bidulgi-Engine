#pragma once
// Packages (1.0 package system, Docs/features/packages.md): reusable content (assets, C# / Lua / graph scripts,
// prefabs, templates, editor extensions) shared between projects, the Unity Package Manager way but plain text and git.
//
// A package is a folder with bdgpkg.json:
//   {"name":"com.studio.props","version":"1.2.0","description":"...","engine":">=0.0.1 <2.0",
//    "dependencies":{"com.bdg.tween":"^1.0.0"},"license":"MIT"}
// A project lists what it wants in Packages/manifest.json and the exact result in Packages/lock.json:
//   manifest: {"dependencies":{"com.studio.props":"file:../props", "com.bdg.tween":"^1.0.0",
//              "com.studio.ai":"git+https://host/ai.git#v2.1.0"}, "registries":["https://host/index.json"]}
//   lock:     {"lock":1,"packages":{"com.bdg.tween":{"version":"1.3.0","source":"^1.0.0 @ https://host/index.json",
//              "resolved":"<git commit>","hash":"sha256-...","dependencies":{...}}}}
// Sources: a local folder ("file:<path>", relative to the project), a packed archive ("file:x.bdgpkg" or an
// https URL, made by `bdg pkg pack`), git ("git+<url>#<tag|commit>", git is run as a program), or a version range
// looked up in the registries (static JSON index files: no server). One version per package; ranges are semver
// (Packages/Semver.h). Downloads are kept in the user's cache (BDG_PKG_CACHE, else %LOCALAPPDATA%/Bidulgi/PackageCache),
// so a locked project installs offline; a download whose content hash differs from the lock is refused.
//
// Installing copies each package to Assets/Packages/<name>/ (so every asset path works as before) with a .gitignore
// (the lock is what gets committed), a marker file and fixed .meta GUIDs; the files are read-only. Embed turns an
// installed package into the project's own folder (committed, editable); the resolver then uses that folder.
#include "Packages/LayeredFs.h"
#include "Packages/Semver.h"
#include <map>
#include <string>
#include <vector>

namespace bdg {

struct PackageInfo {
  std::string name, version, description, engine, license;
  std::map<std::string, std::string> dependencies; // name -> spec (a range, file:, git+)
};
// bdgpkg.json in dir; false + why when missing or invalid (name: lowercase letters, digits, '.', '-', '_')
bool ReadPackageInfo(const std::string& dir, PackageInfo& out, std::string* error);
bool ValidPackageName(const std::string& name);

struct PackageManifest {
  std::map<std::string, std::string> dependencies;
  std::vector<std::string> registries;
};
struct PackageLockEntry {
  std::string version, source, resolved, hash;
  std::map<std::string, std::string> dependencies;
  bool embedded = false;
};
struct PackageLock {
  std::map<std::string, PackageLockEntry> packages;
};
bool LoadPackageManifest(const std::string& projectRoot, PackageManifest& m, std::string* error); // missing = empty
bool SavePackageManifest(const std::string& projectRoot, const PackageManifest& m, std::string* error);
bool LoadPackageLock(const std::string& projectRoot, PackageLock& l, std::string* error);
bool SavePackageLock(const std::string& projectRoot, const PackageLock& l, std::string* error);

struct PackageSource {
  enum class Kind { Registry, Folder, Archive, Git } kind = Kind::Registry;
  std::string location; // folder / archive path or URL, git URL
  std::string ref;      // git tag, branch or commit ("" = the default branch)
  std::string range;    // Registry: the version range
};
// "file:../x", "../x", "C:/pkgs/x.bdgpkg", "https://h/x.bdgpkg", "git+https://h/x.git#v1", "https://h/x.git#v1",
// "^1.2.0". baseDir: what a relative path is relative to.
bool ParsePackageSource(const std::string& spec, const std::string& baseDir, PackageSource& out, std::string* error);

struct ResolvedPackage {
  std::string name, version, spec, resolved, hash;
  std::string cacheDir;               // the content (or the embedded folder)
  PackageInfo info;
  std::vector<std::string> requiredBy; // "project", "com.x 1.0.0"
  bool embedded = false;
};

struct PackageResult {
  bool ok = false;
  std::vector<ResolvedPackage> packages;
  std::vector<std::string> lines; // what happened, one line each (Korean, for the CLI and the editor)
  std::string error, hint;
};

struct PackageOptions {
  std::string cacheDir;      // "" = BDG_PKG_CACHE or %LOCALAPPDATA%/Bidulgi/PackageCache
  std::string engineVersion; // "" = this engine (BDG_VERSION_*)
  bool offline = false;      // no git / downloads: only the cache and local folders
};

class PackageManager {
public:
  explicit PackageManager(std::string projectRoot, PackageOptions o = {});

  // Adds spec (a folder, archive, git URL, or "name@range" / name + range for a registry) to the manifest, then
  // installs. The name comes from the package's bdgpkg.json (registry: from the spec).
  PackageResult Add(const std::string& spec, const std::string& registry = "");
  PackageResult Remove(const std::string& name);
  PackageResult Update(const std::vector<std::string>& names); // empty = every package: newest the ranges allow
  PackageResult Install();                                     // manifest + lock -> Assets/Packages (after a pull)
  PackageResult List() const;                                  // the lock and what is installed; no network
  PackageResult Embed(const std::string& name);                // Assets/Packages/<name> becomes the project's own
  // bdgpkg.json checked, the folder packed to <out> (default <name>-<version>.bdgpkg next to it); lines: name, hash
  static PackageResult Pack(const std::string& dir, const std::string& out = "");

  // The project's Assets (writable) with each installed package mounted read-only at Packages/<name>.
  LayeredFs View() const;
  // An asset path ("Packages/com.x/Crate.prefab", relative to Assets) inside an installed, unembedded package.
  static bool IsReadOnlyAsset(const std::string& assetsRoot, const std::string& path);

  const std::string& CacheDir() const { return cache_; }
  std::string EngineVersion() const;

private:
  struct Fetched {
    PackageInfo info;
    std::string dir, hash, resolved;
  };
  bool Fetch(const PackageSource& src, const std::string& expectName, const PackageLockEntry* locked, Fetched& out, std::string* error,
             std::vector<std::string>& lines);
  bool ToCache(const std::string& from, const PackageInfo& info, const std::string& hash, std::string& dir, std::string* error);
  bool RegistryVersions(const std::vector<std::string>& registries, const std::string& name, std::map<std::string, std::pair<std::string, std::string>>& out,
                        std::string* error); // version -> (source spec, hash)
  PackageResult Resolve(const PackageManifest& m, const PackageLock& lock, const std::vector<std::string>& update);
  bool InstallAll(const std::vector<ResolvedPackage>& pkgs, std::vector<std::string>& lines, std::string* error);
  PackageResult Run(PackageManifest m, const std::vector<std::string>& update, bool saveManifest);

  std::string root_, cache_;
  PackageOptions opt_;
};

// Runs a program (no shell), returns its exit code (-1: not started); output gets stdout + stderr.
int RunProgram(const std::vector<std::string>& args, const std::string& cwd, std::string* output);

} // namespace bdg

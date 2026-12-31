#include "Assets/AssetRefs.h"
#include "Assets/ModelImport.h"
#include <yyjson.h>
#include <algorithm>
#include <format>
#include <fstream>
#include <functional>
#include <mutex>
#include <unordered_map>

namespace bdg {
namespace fs = std::filesystem;
namespace {

std::string Lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
std::string Ext(const std::string& p) {
  size_t dot = p.find_last_of('.'), slash = p.find_last_of('/');
  return dot == std::string::npos || (slash != std::string::npos && dot < slash) ? std::string() : Lower(p.substr(dot));
}
std::string FileName(const std::string& p) {
  size_t slash = p.find_last_of('/');
  return slash == std::string::npos ? p : p.substr(slash + 1);
}
std::string Stem(const std::string& p) {
  std::string f = FileName(p);
  size_t dot = f.find_last_of('.');
  return dot == std::string::npos ? f : f.substr(0, dot);
}
bool IsJsonDoc(const std::string& e) { // documents ReplaceReferencesOnDisk rewrites
  return e == ".scene" || e == ".material" || e == ".matinst" || e == ".prefab" || e == ".json" || e == ".jsonl" || e == ".animgraph" || // 7-1: a graph names its skeleton
         e == ".terrain" || // round 6: a terrain names its height, splat and foliage maps and layer textures
         e == ".ui" || e == ".graph" || e == ".btree" || e == ".anim" || e == ".animedit" || e == ".vfx" || e == ".camshake" || e == ".widget";
}
bool IsScript(const std::string& e) { return e == ".cs" || e == ".lua" || e == ".py" || e == ".h" || e == ".hpp" || e == ".cpp" || e == ".c"; }
bool IsMaterial(const std::string& e) { return e == ".material" || e == ".matinst"; }

std::string ReadText(const fs::path& p) {
  std::ifstream in(p, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
fs::path Abs(const AssetDatabase& db, const std::string& rel) {
  return fs::path(std::u8string((const char8_t*)db.Root().c_str())) / fs::path(std::u8string((const char8_t*)rel.c_str()));
}

// How the engine may be given a name, folded so that writing it another way still counts: '/' separators, no
// "Assets/" in front, no "#part" behind, lower case (Windows does not care).
std::string Fold(std::string s) {
  for (char& c : s) c = c == '\\' ? '/' : (char)std::tolower((unsigned char)c);
  if (s.starts_with("./")) s.erase(0, 2);
  if (s.starts_with("assets/")) s.erase(0, 7);
  if (size_t hash = s.find('#'); hash != std::string::npos && hash > 0) s.erase(hash);
  return s;
}

// The files a model names, read once per content.
std::vector<std::string> ModelRefs(const AssetDatabase& db, const AssetRecord& r) {
  struct Entry { uint64_t hash; std::vector<std::string> files; };
  static std::unordered_map<std::string, Entry> cache;
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);
  const std::string key = db.Root() + "/" + r.path;
  if (auto it = cache.find(key); it != cache.end() && it->second.hash == r.hash) return it->second.files;
  Entry e{r.hash, {}};
  std::vector<fs::path> found;
  if (!ModelFiles(Abs(db, r.path), found)) return {}; // the engine cannot load it either; tried again next time
  const fs::path root = Abs(db, "").lexically_normal();
  for (const fs::path& f : found) {
    const std::u8string u = f.lexically_relative(root).generic_u8string();
    e.files.emplace_back(u.begin(), u.end());
  }
  cache[key] = e;
  return e.files;
}

// Project files outside Assets that are packed or compiled and may name assets.
std::vector<std::pair<std::string, fs::path>> ProjectDocuments(const AssetDatabase& db) {
  std::vector<std::pair<std::string, fs::path>> out;
  fs::path assets = Abs(db, "").lexically_normal();
  if (assets.filename().empty()) assets = assets.parent_path();
  if (Lower(assets.filename().string()) != "assets") return out;
  const fs::path root = assets.parent_path();
  std::error_code ec;
  auto add = [&](const fs::path& p) {
    const std::u8string u = p.lexically_relative(root).generic_u8string();
    out.emplace_back(std::string(u.begin(), u.end()), p);
  };
  for (const char* dir : {"Data", "ProjectSettings", "Input", "Native", "Scripts", "Source"})
    for (fs::recursive_directory_iterator it(root / dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
      if (it->is_regular_file(ec) && it->file_size(ec) < 16 * 1024 * 1024) add(it->path());
  for (fs::directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec))
    if (const std::string e = Lower(it->path().extension().string()); it->is_regular_file(ec) && (e == ".cs" || e == ".lua")) add(it->path());
  return out;
}

// Every string value of every JSON line, with a readable place: "g6 Player · MeshRenderer.mesh" for scene lines
// (id, name and the key path), the key path otherwise ("BaseColorMap" for a material's {"param":...,"value"}).
void JsonStrings(const std::string& text, const std::function<void(const std::string& value, const std::string& where)>& fn) {
  size_t pos = 0;
  int line = 0;
  yyjson_doc* whole = yyjson_read(text.data(), text.size(), 0); // indented JSON: one document over many lines
  while (pos < text.size()) {
    size_t eol = whole ? text.size() : text.find('\n', pos);
    if (eol == std::string::npos) eol = text.size();
    std::string_view l(text.data() + pos, eol - pos);
    pos = eol + 1;
    ++line;
    if (l.find('"') == std::string_view::npos) continue;
    yyjson_doc* doc = whole ? whole : yyjson_read(l.data(), l.size(), 0);
    if (!doc) continue;
    yyjson_val* root = yyjson_doc_get_root(doc);
    std::string who;
    if (yyjson_is_obj(root)) {
      const char* id = yyjson_get_str(yyjson_obj_get(root, "id"));
      const char* name = yyjson_get_str(yyjson_obj_get(root, "name"));
      const char* param = yyjson_get_str(yyjson_obj_get(root, "param"));
      if (id) who = std::string(id) + (name ? std::string(" ") + name : std::string());
      else if (param) who = param;
    }
    std::function<void(yyjson_val*, const std::string&)> walk = [&](yyjson_val* v, const std::string& key) {
      if (yyjson_is_str(v)) {
        std::string place = who.empty() ? (key.empty() ? std::format("line {}", line) : key) : (key.empty() ? who : who + " · " + key);
        fn(yyjson_get_str(v), place);
      } else if (yyjson_is_obj(v)) {
        size_t i, n;
        yyjson_val *k, *x;
        yyjson_obj_foreach(v, i, n, k, x) {
          std::string kn = yyjson_get_str(k);
          if (kn == "id" || kn == "name" || (kn == "parent" && yyjson_is_str(x) && std::string_view(yyjson_get_str(x)).starts_with("@"))) continue;
          walk(x, key.empty() ? kn : key + "." + kn);
        }
      } else if (yyjson_is_arr(v)) {
        size_t i, n;
        yyjson_val* x;
        yyjson_arr_foreach(v, i, n, x) walk(x, key);
      }
    };
    walk(root, "");
    yyjson_doc_free(doc);
  }
}

} // namespace

std::vector<std::string> RefTokens(const AssetRecord& r) {
  std::vector<std::string> t = {r.path};
  // an asset at the top of Assets has the same path and file name: each name once, or a use counts twice
  for (const std::string& n : {FileName(r.path), "guid:" + r.guid, r.guid, IsMaterial(Ext(r.path)) ? Stem(r.path) : std::string()})
    if (!n.empty() && std::find(t.begin(), t.end(), n) == t.end()) t.push_back(n);
  return t;
}

bool AssetRefIndex::IsRoot(const std::string& path) {
  const std::string e = Ext(path);
  // a .ui screen is opened by its name at run time (UI.Open, onClick "show:"), which no scan can follow: it ships
  return e == ".scene" || e == ".ui" || IsScript(e);
}

void AssetRefIndex::Build(const AssetDatabase& db, const std::vector<std::pair<std::string, std::string>>& extra) {
  refs_.clear();
  assets_.clear();
  roots_.clear();
  extraNames_.clear();
  documents_ = 0;
  std::unordered_map<std::string, std::vector<std::string>> byName; // folded name -> asset paths (a file name may be shared)
  std::unordered_map<std::string, std::string> byPath;              // folded path -> asset path
  const std::vector<const AssetRecord*> all = db.All();
  for (const AssetRecord* r : all) {
    assets_.insert(r->path);
    if (IsRoot(r->path) || Ext(r->path) == ".widget") roots_.insert(r->path); // custom nodes are found by scanning
    byPath[Fold(r->path)] = r->path;
    std::set<std::string> names;
    for (const std::string& t : RefTokens(*r)) names.insert(Fold(t));
    // loaded by name without the extension too (prefabs, effects, camera shakes)
    if (const std::string e = Ext(r->path); e == ".prefab" || e == ".ui" || e == ".vfx" || e == ".camshake") {
      names.insert(Fold(Stem(r->path)));
      names.insert(Fold(r->path.substr(0, r->path.size() - e.size())));
    }
    for (const std::string& n : names) byName[n].push_back(r->path);
  }
  auto match = [&](const std::string& from, const std::string& name, const std::string& where) {
    auto it = byName.find(Fold(name));
    if (it == byName.end()) return false;
    for (const std::string& a : it->second)
      if (a != from) refs_.push_back({a, from, where, name});
    return true;
  };
  // quoted names only: "Textures/grass.png", 'Knight.glb' (scripts, expressions inside JSON values)
  auto quoted = [&](const std::string& from, const std::string& text, const std::string& where) {
    std::string low = text;
    for (char& c : low) c = c == '\\' ? '/' : (char)std::tolower((unsigned char)c);
    if (low.find_first_of("\"'") == std::string::npos) return;
    for (const auto& [name, paths] : byName) {
      if (name.size() < 3) continue;
      for (char q : {'"', '\''})
        for (const char* before : {"", "assets/"}) {
          const std::string needle = std::string(1, q) + before + name + q;
          for (size_t at = low.find(needle); at != std::string::npos; at = low.find(needle, at + 1)) {
            const std::string at_line = where.empty() ? std::format("line {}", 1 + (int)std::count(low.begin(), low.begin() + (std::ptrdiff_t)at, '\n')) : where;
            for (const std::string& a : paths)
              if (a != from) refs_.push_back({a, from, at_line, text.substr(at + 1, needle.size() - 2)});
          }
        }
    }
  };
  auto scan = [&](const std::string& from, const std::string& text, const std::string& ext) {
    if (text.find('\0') != std::string::npos) return; // binary
    ++documents_;
    if (IsScript(ext)) return quoted(from, text, "");
    bool json = false;
    std::vector<std::string> models; // a clip or clip edit is found through the model it names
    JsonStrings(text, [&](const std::string& value, const std::string& where) {
      json = true;
      if (match(from, value, where)) {
        if (ext == ".anim" || ext == ".animedit")
          for (const std::string& a : byName[Fold(value)])
            if (IsModelFile(a)) models.push_back(a);
      } else if (value.find_first_of("\"'") != std::string::npos) quoted(from, value, where);
    });
    for (const std::string& m : models) refs_.push_back({from, m, "애니메이션의 모델", m});
    if (json) return;
    if (ext == ".csv" || ext == ".tsv" || ext == ".txt" || ext == ".table") { // unquoted fields
      int line = 1;
      for (size_t at = 0; at <= text.size();) {
        size_t end = text.find_first_of(",;\t\r\n", at);
        if (end == std::string::npos) end = text.size();
        std::string field = text.substr(at, end - at);
        while (!field.empty() && (field.front() == ' ' || field.front() == '"')) field.erase(0, 1);
        while (!field.empty() && (field.back() == ' ' || field.back() == '"')) field.pop_back();
        if (!field.empty()) match(from, field, std::format("line {}", line));
        if (end < text.size() && text[end] == '\n') ++line;
        at = end + 1;
      }
    }
    quoted(from, text, "");
  };
  for (const AssetRecord* r : all) {
    const std::string e = Ext(r->path);
    if (r->importer == "model") {
      for (const std::string& f : ModelRefs(db, *r))
        if (auto it = byPath.find(Fold(f)); it != byPath.end() && it->second != r->path)
          refs_.push_back({it->second, r->path, "모델 파일", FileName(f)});
    } else if (r->importer != "texture" && r->importer != "audio" && r->importer != "font") {
      scan(r->path, ReadText(Abs(db, r->path)), e);
    }
  }
  for (const auto& [name, file] : ProjectDocuments(db)) {
    roots_.insert(name);
    scan(name, ReadText(file), Ext(name));
  }
  for (const auto& [name, text] : extra) {
    extraNames_.insert(name);
    roots_.insert(name);
    scan(name, text, Ext(name) == ".scene" ? ".scene" : ".jsonl");
  }
  std::stable_sort(refs_.begin(), refs_.end(), [](const AssetRef& a, const AssetRef& b) {
    return std::tie(a.asset, a.from) < std::tie(b.asset, b.from);
  });
}

std::vector<AssetRef> AssetRefIndex::RefsTo(const std::string& assetPath) const {
  std::vector<AssetRef> out;
  for (const AssetRef& r : refs_)
    if (r.asset == assetPath) out.push_back(r);
  return out;
}

std::vector<std::string> AssetRefIndex::Unused() const {
  std::map<std::string, std::vector<std::string>> edges; // document -> assets it names
  for (const AssetRef& r : refs_) edges[r.from].push_back(r.asset);
  std::set<std::string> reached(roots_.begin(), roots_.end());
  std::vector<std::string> todo(roots_.begin(), roots_.end());
  while (!todo.empty()) {
    const std::string d = todo.back();
    todo.pop_back();
    for (const std::string& a : edges[d])
      if (reached.insert(a).second) todo.push_back(a);
  }
  std::vector<std::string> out;
  for (const std::string& a : assets_)
    if (!reached.count(a)) out.push_back(a);
  return out;
}

std::string MatchingToken(const AssetRecord& from, const AssetRecord& to, const std::string& token) {
  if (token == from.path) return to.path;
  if (token == "guid:" + from.guid) return "guid:" + to.guid;
  if (token == from.guid) return to.guid;
  if (token == FileName(from.path)) return FileName(to.path);
  if (token == Stem(from.path)) return Stem(to.path);
  return to.path;
}

std::vector<std::string> ReplaceReferencesOnDisk(const AssetDatabase& db, const std::string& fromPath, const std::string& toPath, int* count,
                                                 const std::set<std::string>& skip) {
  std::vector<std::string> changed;
  int total = 0;
  const AssetRecord* from = db.ByPath(fromPath);
  const AssetRecord* to = db.ByPath(toPath);
  if (!from || !to) {
    if (count) *count = 0;
    return changed;
  }
  for (const AssetRecord* r : db.All()) {
    const std::string e = Ext(r->path);
    if (!(IsJsonDoc(e) || IsScript(e)) || r->path == fromPath || skip.count(r->path)) continue;
    const fs::path file = Abs(db, r->path);
    std::string text = ReadText(file);
    int n = 0;
    for (const std::string& token : RefTokens(*from)) {
      const std::string with = MatchingToken(*from, *to, token);
      for (char q : {'"', '\''}) {
        if (IsJsonDoc(e) && q == '\'') continue;
        const std::string needle = std::string(1, q) + token + q, repl = std::string(1, q) + with + q;
        for (size_t at = text.find(needle); at != std::string::npos; at = text.find(needle, at + repl.size())) {
          text.replace(at, needle.size(), repl);
          ++n;
        }
      }
    }
    if (!n) continue;
    std::ofstream(file, std::ios::binary) << text;
    changed.push_back(r->path);
    total += n;
  }
  if (count) *count = total;
  return changed;
}

} // namespace bdg

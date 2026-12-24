#include "Packages/LayeredFs.h"
#include <algorithm>
#include <map>

namespace bdg {
namespace fs = std::filesystem;
namespace {
fs::path U8(const std::string& s) { return fs::path(std::u8string((const char8_t*)s.c_str())); }
std::string Norm(std::string p) {
  std::replace(p.begin(), p.end(), '\\', '/');
  while (!p.empty() && p.front() == '/') p.erase(p.begin());
  while (!p.empty() && p.back() == '/') p.pop_back();
  return p;
}
} // namespace

void LayeredFs::Mount(Layer l) {
  l.mount = Norm(l.mount);
  layers_.push_back(std::move(l));
}

bool LayeredFs::Covers(const Layer& l, const std::string& path, std::string* inside) {
  if (l.mount.empty()) {
    if (inside) *inside = path;
    return true;
  }
  if (path == l.mount) {
    if (inside) inside->clear();
    return true;
  }
  if (path.size() > l.mount.size() && path.compare(0, l.mount.size(), l.mount) == 0 && path[l.mount.size()] == '/') {
    if (inside) *inside = path.substr(l.mount.size() + 1);
    return true;
  }
  return false;
}

std::optional<LayeredFs::Hit> LayeredFs::Resolve(const std::string& rawPath) const {
  const std::string path = Norm(rawPath);
  std::error_code ec;
  for (size_t i = layers_.size(); i-- > 0;) {
    std::string inside;
    if (!Covers(layers_[i], path, &inside)) continue;
    const fs::path f = U8(layers_[i].dir) / U8(inside);
    if (fs::is_regular_file(f, ec)) return Hit{i, f};
  }
  return std::nullopt;
}

std::optional<size_t> LayeredFs::Owner(const std::string& rawPath) const {
  const std::string path = Norm(rawPath);
  // the most specific mount wins (a package mounted at "Packages/x" owns its folder even below a root layer)
  std::optional<size_t> best;
  size_t bestLen = 0;
  for (size_t i = layers_.size(); i-- > 0;)
    if (Covers(layers_[i], path, nullptr) && (!best || layers_[i].mount.size() > bestLen)) {
      best = i;
      bestLen = layers_[i].mount.size();
    }
  return best;
}

bool LayeredFs::Writable(const std::string& path) const {
  const std::optional<size_t> o = Owner(path);
  return o && !layers_[*o].readOnly;
}

std::vector<LayeredFs::Entry> LayeredFs::List(const std::string& rawUnder) const {
  const std::string under = Norm(rawUnder);
  std::map<std::string, Entry> out;
  std::error_code ec;
  for (size_t i = 0; i < layers_.size(); ++i) {
    const Layer& l = layers_[i];
    const fs::path root = U8(l.dir);
    if (!fs::is_directory(root, ec)) continue;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
      const std::string name = (const char*)it->path().filename().u8string().c_str();
      if (!name.empty() && name[0] == '.') { // hidden: .git, the installer's marker
        if (it->is_directory(ec)) it.disable_recursion_pending();
        continue;
      }
      if (!it->is_regular_file(ec)) continue;
      const std::u8string rel = fs::relative(it->path(), root, ec).generic_u8string();
      std::string path = std::string((const char*)rel.data(), rel.size());
      if (!l.mount.empty()) path = l.mount + "/" + path;
      if (!under.empty() && !(path.size() > under.size() && path.compare(0, under.size(), under) == 0 && path[under.size()] == '/')) continue;
      auto [e, fresh] = out.try_emplace(path, Entry{path, i, {}});
      if (!fresh) { // a later layer: it wins, the earlier one is shadowed
        e->second.shadowed.push_back(e->second.layer);
        e->second.layer = i;
      }
    }
  }
  std::vector<Entry> v;
  v.reserve(out.size());
  for (auto& [p, e] : out) v.push_back(std::move(e));
  return v;
}

} // namespace bdg

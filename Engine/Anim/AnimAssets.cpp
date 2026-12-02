#include "Anim/AnimAssets.h"
#include "Core/Command.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include <yyjson.h>
#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>

namespace bdg {
namespace fs = std::filesystem;
namespace {
std::string JsonString(std::string_view s) {
  std::string o = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': o += "\\\""; break;
      case '\\': o += "\\\\"; break;
      case '\n': o += "\\n"; break;
      case '\r': o += "\\r"; break;
      case '\t': o += "\\t"; break;
      default:
        if (c < 0x20) o += std::format("\\u{:04x}", (unsigned)c);
        else o += (char)c;
    }
  }
  return o + "\"";
}
std::string Ext(const std::string& path) {
  const size_t dot = path.find_last_of('.');
  return dot == std::string::npos ? std::string() : path.substr(dot);
}
std::string Stem(const std::string& path) {
  const size_t slash = path.find_last_of("/\\");
  std::string s = slash == std::string::npos ? path : path.substr(slash + 1);
  const size_t dot = s.find_last_of('.');
  return dot == std::string::npos ? s : s.substr(0, dot);
}
} // namespace

AnimAssets& AnimAssets::Instance() {
  static AnimAssets a;
  return a;
}

void AnimAssets::SetRoot(const std::string& root) {
  if (root == root_) {
    ++revision_; // files may have changed outside: list again
    return;
  }
  root_ = root;
  docs_.clear(); // documents of another project
  ++revision_;
}

void AnimAssets::Clear() {
  docs_.clear();
  listed_.clear();
  ++revision_;
}

AnimAssets::Doc* AnimAssets::Load(const std::string& path) {
  if (auto it = docs_.find(path); it != docs_.end()) return it->second.removed ? nullptr : &it->second;
  if (root_.empty()) return nullptr;
  std::string text;
  if (!ReadTextU8(PathToU8(PathU8(root_) / PathU8(path)), text)) return nullptr;
  Doc& d = docs_[path];
  d.text = std::move(text);
  return &d;
}

bool AnimAssets::Read(const std::string& path, std::string& text) {
  Doc* d = Load(path);
  if (!d) return false;
  text = d->text;
  return true;
}
bool AnimAssets::Exists(const std::string& path) { return Load(path) != nullptr; }

void AnimAssets::Remember(const std::string& path, const std::string& text) {
  Doc& d = docs_[path];
  d = {};
  d.text = text;
  ++revision_;
}

bool AnimAssets::Write(const std::string& path, const std::string& text, std::string* error) {
  Remember(path, text);
  if (root_.empty()) return true;
  std::error_code ec;
  const fs::path file = PathU8(root_) / PathU8(path);
  fs::create_directories(file.parent_path(), ec);
  std::ofstream f(file, std::ios::binary);
  if (!f) {
    if (error) *error = "cannot write " + path;
    return false;
  }
  f << text;
  return true;
}

bool AnimAssets::Remove(const std::string& path) {
  Doc& d = docs_[path];
  d = {};
  d.removed = true;
  ++revision_;
  std::error_code ec;
  if (!root_.empty()) fs::remove(PathU8(root_) / PathU8(path), ec);
  return true;
}

std::vector<std::string> AnimAssets::List(const std::string& ext) {
  if (listedAt_ != revision_) {
    listed_.clear();
    listedAt_ = revision_;
  }
  auto it = listed_.find(ext);
  if (it != listed_.end()) return it->second;
  std::vector<std::string> out;
  std::error_code ec;
  if (!root_.empty())
    for (fs::recursive_directory_iterator d(PathU8(root_), fs::directory_options::skip_permission_denied, ec), end; !ec && d != end; d.increment(ec)) {
      if (!d->is_regular_file(ec) || PathToU8(d->path().extension()) != ext) continue;
      std::string rel = PathToU8(fs::relative(d->path(), PathU8(root_), ec));
      std::replace(rel.begin(), rel.end(), '\\', '/');
      out.push_back(std::move(rel));
    }
  for (const auto& [p, doc] : docs_) // remembered (or just written) documents count too; removed ones do not
    if (Ext(p) == ext && !doc.removed && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
  std::erase_if(out, [&](const std::string& p) { auto d = docs_.find(p); return d != docs_.end() && d->second.removed; });
  std::sort(out.begin(), out.end());
  return listed_[ext] = out;
}

std::shared_ptr<const AnimClipEdit> AnimAssets::Edit(const std::string& model, const std::string& clip) {
  for (const std::string& p : List(".animedit")) {
    Doc* d = Load(p);
    if (!d) continue;
    if (!d->edit) {
      d->edit = std::make_shared<AnimClipEdit>();
      std::string err;
      if (!ParseAnimEdit(d->text, *d->edit, &err)) LogWarn("animation: {}: {}", p, err);
    }
    if (d->edit->model == model && d->edit->clip == clip) return d->edit;
  }
  return nullptr;
}

std::string AnimAssets::EditPath(const std::string& model, const std::string& clip) {
  for (const std::string& p : List(".animedit")) {
    Doc* d = Load(p);
    if (!d) continue;
    AnimClipEdit e;
    if (d->edit ? (d->edit->model == model && d->edit->clip == clip) : (ParseAnimEdit(d->text, e) && e.model == model && e.clip == clip)) return p;
  }
  std::string name = Stem(model) + "_" + clip;
  for (char& c : name)
    if (c == '/' || c == '\\' || c == ':' || c == '|' || c == ' ') c = '_';
  return "Anim/" + name + ".animedit";
}

std::shared_ptr<const MontageDef> AnimAssets::Montage(const std::string& path) {
  Doc* d = Load(path);
  if (!d) return nullptr;
  if (!d->montage) {
    auto m = std::make_shared<MontageDef>();
    std::string err;
    if (!ParseMontage(d->text, *m, &err)) {
      LogWarn("animation: montage {}: {}", path, err);
      return nullptr;
    }
    d->montage = m;
  }
  return d->montage;
}

std::vector<AnimClip> AnimAssets::ClipsFor(const std::string& model, const Skeleton& sk) {
  std::vector<AnimClip> out;
  for (const std::string& p : List(".anim")) {
    Doc* d = Load(p);
    if (!d) continue;
    AnimClip c;
    std::string m, err;
    if (!ParseAnimClipFile(d->text, sk, c, &m, &err)) LogWarn("animation: {}: {}", p, err);
    else if (m == model) {
      if (c.name.empty()) c.name = Stem(p);
      out.push_back(std::move(c));
    }
  }
  return out;
}

std::string AnimAssetCommandArgs(const std::string& path, const std::string* text, const std::string& label) {
  return std::format(R"({{"path":{},"text":{},"label":{}}})", JsonString(path), text ? JsonString(*text) : "null", JsonString(label));
}

void RegisterAnimAssetCommand() {
  static bool done = false;
  if (done) return;
  done = true;
  CommandBus::RegisterHandler(
      "animasset",
      [](Scene&, Command& cmd, Command& inv, std::string* error) {
        std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(yyjson_read(cmd.args.data(), cmd.args.size(), 0), yyjson_doc_free);
        yyjson_val* a = doc ? yyjson_doc_get_root(doc.get()) : nullptr;
        const char* path = yyjson_get_str(yyjson_obj_get(a, "path"));
        if (!path || !*path) {
          if (error) *error = "animasset: no \"path\"";
          return false;
        }
        yyjson_val* tv = yyjson_obj_get(a, "text");
        const char* label = yyjson_get_str(yyjson_obj_get(a, "label"));
        AnimAssets& store = AnimAssets::Instance();
        std::string before;
        const bool existed = store.Read(path, before);
        bool ok = true;
        if (yyjson_is_str(tv)) ok = store.Write(path, std::string(yyjson_get_str(tv), yyjson_get_len(tv)), error);
        else store.Remove(path);
        if (!ok) return false;
        inv.name = "animasset";
        inv.target = cmd.target;
        inv.args = std::format(R"({{"path":{},"text":{},"label":{}}})", JsonString(path), existed ? JsonString(before) : "null", JsonString(label ? label : ""));
        return true;
      },
      [](const Scene&, const Command& cmd) {
        const size_t at = cmd.args.find("\"label\":\"");
        std::string label = at == std::string::npos ? std::string() : cmd.args.substr(at + 9, cmd.args.find('"', at + 9) - at - 9);
        return "Animation: " + (label.empty() ? std::string("edit") : label);
      });
}
}

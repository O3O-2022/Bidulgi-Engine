#include "Project/Projects.h"
#include "Project/EngineVersions.h"
#include "Build/Templates.h"
#include "Core/Utf8Path.h"
#include "Scene/DefaultScene.h"
#include <yyjson.h>
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <format>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>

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
std::string Normal(std::string p) {
  for (char& c : p)
    if (c == '\\') c = '/';
  while (p.size() > 1 && p.back() == '/') p.pop_back();
  for (char& c : p) c = (char)std::tolower((unsigned char)c); // Windows paths ignore case
  return p;
}
} // namespace

std::string RecentProjects::DefaultFile() {
  if (const char* env = std::getenv("BDG_RECENTS")) return env;
#ifdef _WIN32
  if (const wchar_t* local = _wgetenv(L"LOCALAPPDATA")) return PathToU8(fs::path(local) / "Bidulgi" / "RecentProjects.jsonl");
#endif
  std::error_code ec;
  return PathToU8(fs::temp_directory_path(ec) / "Bidulgi" / "RecentProjects.jsonl");
}

int64_t RecentProjects::Now() {
  return std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

bool RecentProjects::SamePath(const std::string& a, const std::string& b) { return Normal(a) == Normal(b); }

bool RecentProjects::Load() {
  list_.clear();
  std::string text;
  if (!ReadTextU8(file_, text)) return true; // nothing yet
  size_t pos = text.starts_with("\xEF\xBB\xBF") ? 3 : 0; // a UTF-8 BOM (written by an editor or PowerShell)
  while (pos < text.size()) {
    size_t nl = text.find('\n', pos);
    if (nl == std::string::npos) nl = text.size();
    const std::string_view line(text.data() + pos, nl - pos);
    pos = nl + 1;
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> d(yyjson_read(line.data(), line.size(), 0), yyjson_doc_free);
    yyjson_val* o = d ? yyjson_doc_get_root(d.get()) : nullptr;
    if (!yyjson_is_obj(o)) continue; // a broken line is skipped, the rest still count
    RecentProject r;
    auto str = [&](const char* k) { const char* s = yyjson_get_str(yyjson_obj_get(o, k)); return std::string(s ? s : ""); };
    r.path = str("path");
    r.name = str("name");
    r.templ = str("template");
    r.lastOpened = (int64_t)yyjson_get_num(yyjson_obj_get(o, "opened"));
    if (!r.path.empty() && list_.size() < kMax) list_.push_back(std::move(r));
  }
  std::stable_sort(list_.begin(), list_.end(), [](const RecentProject& a, const RecentProject& b) { return a.lastOpened > b.lastOpened; });
  return true;
}

bool RecentProjects::Save() const {
  std::error_code ec;
  fs::create_directories(PathU8(file_).parent_path(), ec);
  std::string text;
  for (const RecentProject& r : list_)
    text += std::format("{{\"path\":{}, \"name\":{}, \"template\":{}, \"opened\":{}}}\n", Quote(r.path), Quote(r.name), Quote(r.templ), r.lastOpened);
  std::ofstream f(PathU8(file_), std::ios::binary);
  if (!f) return false;
  f << text;
  return (bool)f;
}

void RecentProjects::Touch(const std::string& path, const std::string& name, const std::string& templ, int64_t now) {
  RecentProject r{path, name, templ, now};
  for (auto it = list_.begin(); it != list_.end(); ++it)
    if (SamePath(it->path, path)) {
      if (r.templ.empty()) r.templ = it->templ;
      if (r.name.empty()) r.name = it->name;
      list_.erase(it);
      break;
    }
  list_.insert(list_.begin(), std::move(r));
  if (list_.size() > kMax) list_.resize(kMax);
}

bool RecentProjects::Remove(const std::string& path) {
  return std::erase_if(list_, [&](const RecentProject& r) { return SamePath(r.path, path); }) > 0;
}

std::string RecentProjects::Ago(int64_t then, int64_t now) {
  const int64_t s = std::max<int64_t>(now - then, 0);
  if (s < 60) return "방금";
  if (s < 3600) return std::format("{}분 전", s / 60);
  if (s < 86400) return std::format("{}시간 전", s / 3600);
  if (s < 2 * 86400) return "어제";
  if (s < 30 * 86400) return std::format("{}일 전", s / 86400);
  const std::time_t t = (std::time_t)then;
  std::tm tm{};
#ifdef _WIN32
  localtime_s(&tm, &t);
#else
  localtime_r(&t, &tm);
#endif
  return std::format("{:04}-{:02}-{:02}", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday);
}

// ---- templates ----
std::string TemplateThumbnailDir() { return PathToU8(PathU8(GameTemplatesDir()) / "thumbnails"); }

std::vector<HubTemplate> HubTemplates() {
  struct Known { const char* name; const char* title; const char* description; };
  static const Known kKnown[] = {
      {"empty", "빈 프로젝트", "카메라 하나만 있는 빈 장면에서 시작합니다"},
      {"basic3d", "기본 3D", "카메라, 해, 하늘, 땅이 있는 3D 장면"},
      {"basic2d", "기본 2D", "옆에서 보는 카메라와 바닥: 2D 게임의 출발점"},
      {"fps", "1인칭 슈팅", "걷기·달리기·점프, 마우스 시점, 총과 표적, 점수"},
      {"thirdperson", "3인칭 액션", "애니메이션 캐릭터(상태 머신·발 IK), 따라오는 카메라, 계단과 경사로"},
      {"platformer2d", "2D 플랫포머", "달리기·점프(코요테 타임), 동전, 체크포인트, 골"},
      {"pixelhop", "픽셀 점프 (2D, Lua)", "그림으로 된 2D 플랫폼 게임: 타일맵 레벨, 스프라이트 시트 비둘기, 도는 동전. Lua라서 브라우저(웹)로도 나감"},
      {"webrunner", "웹 러너 (Lua)", "달리기·점프, 동전, 저장되는 최고 점수. Lua라서 브라우저(웹)로도 나감"},
      {"arena", "멀티플레이 아레나", "2~4명이 밀치는 서버 권한 멀티플레이, 점수 복제"},
  };
  const std::string thumbs = TemplateThumbnailDir();
  auto thumb = [&](const std::string& name) {
    std::error_code ec;
    const fs::path p = PathU8(thumbs) / (name + ".png");
    return fs::exists(p, ec) ? PathToU8(p) : std::string();
  };
  std::vector<HubTemplate> out;
  for (const Known& k : kKnown) {
    const bool game = IsGameTemplate(k.name);
    if (!game && std::string_view(k.name) != "empty" && std::string_view(k.name) != "basic3d" && std::string_view(k.name) != "basic2d") continue;
    out.push_back({k.name, k.title, k.description, thumb(k.name), game});
  }
  for (const GameTemplateInfo& g : GameTemplates()) // templates added later still show (their own title)
    if (std::none_of(out.begin(), out.end(), [&](const HubTemplate& h) { return h.name == g.name; })) out.push_back({g.name, g.title, g.description, thumb(g.name), true});
  return out;
}

std::set<std::string> ProjectScriptNames(const std::string& projectRoot) {
  namespace fs = std::filesystem;
  std::set<std::string> names;
  std::error_code ec;
  for (const char* sub : {"Assets", "Scripts"}) {
    const fs::path dir = PathU8(projectRoot) / sub;
    if (!fs::exists(dir, ec)) continue;
    for (fs::recursive_directory_iterator it(dir, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)) {
      if (!it->is_regular_file(ec)) continue;
      const std::string ext = PathToU8(it->path().extension());
      if (ext == ".lua" || ext == ".graph") names.insert(PathToU8(it->path().stem()));
      else if (ext == ".cs") {
        std::ifstream in(it->path(), std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        for (size_t p = text.find("class "); p != std::string::npos; p = text.find("class ", p + 6)) {
          if (p > 0 && (std::isalnum((unsigned char)text[p - 1]) || text[p - 1] == '_')) continue; // "subclass "
          size_t b = p + 6, e = b;
          while (e < text.size() && (std::isalnum((unsigned char)text[e]) || text[e] == '_')) ++e;
          if (e > b) names.insert(text.substr(b, e - b));
        }
      }
    }
  }
  return names;
}

std::string UnknownComponentName(const std::string& w) {
  if (w.find("unknown component \"") == std::string::npos) return {};
  const size_t a = w.find('"'), b = a == std::string::npos ? a : w.find('"', a + 1);
  return b == std::string::npos ? std::string() : w.substr(a + 1, b - a - 1);
}

std::string ProjectName(const std::string& dir) {
  std::string text;
  if (ReadTextU8(PathToU8(PathU8(dir) / "ProjectSettings" / "Project.json"), text)) {
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> d(yyjson_read(text.data(), text.size(), 0), yyjson_doc_free);
    yyjson_val* root = d ? yyjson_doc_get_root(d.get()) : nullptr;
    const char* n = yyjson_get_str(yyjson_obj_get(yyjson_obj_get(root, "description"), "name"));
    if (!n) n = yyjson_get_str(yyjson_obj_get(root, "name"));
    if (n && *n && std::string_view(n).find("{{") == std::string_view::npos) return n;
  }
  return PathToU8(PathU8(dir).filename());
}

bool CreateProject(const std::string& templ, const std::string& dir, const std::string& name, bool buildScripts, std::string* error, std::string* note,
                   bool multiplayer) {
  auto fail = [&](std::string m) {
    if (error) *error = std::move(m);
    return false;
  };
  if (dir.empty()) return fail("폴더를 정하세요");
  const fs::path root = PathU8(dir);
  std::error_code ec;
  if (fs::exists(root / "Assets", ec) || fs::exists(root / "Scenes", ec) || fs::exists(root / "ProjectSettings", ec))
    return fail("그 폴더에는 이미 프로젝트가 있습니다: " + dir);
  if (multiplayer && IsGameTemplate(templ)) return fail("멀티플레이 기본은 기본 3D·기본 2D·빈 장면 템플릿에서 씁니다 (멀티플레이 게임은 arena 템플릿)");
  if (IsGameTemplate(templ)) {
    TemplateResult r;
    std::string err;
    if (!CreateFromTemplate(templ, dir, name, r, &err, buildScripts)) return fail(err);
    if (note) *note = r.scriptsBuilt ? "C# 스크립트를 빌드했습니다" : buildScripts ? "C# 스크립트를 빌드하지 못했습니다 (.NET SDK)" : "";
    WriteProjectFile(dir, name.empty() ? PathToU8(root.filename()) : name, CurrentEngineVersion()); // §2: the engine that made it
    return true;
  }
  SceneTemplate t = SceneTemplate::Basic3D;
  if (!ParseSceneTemplate(templ, t)) return fail("알 수 없는 템플릿: " + templ);
  for (const char* sub : {"Assets", "ProjectSettings", "Scenes"}) fs::create_directories(root / sub, ec);
  if (ec) return fail(std::format("폴더를 만들 수 없습니다: {} ({})", dir, ec.message()));
  std::string err;
  if (!WriteDefaultScene(PathToU8(root / "Scenes" / "Main.scene"), t, "Main", &err)) return fail(err);
  if (!fs::exists(root / ".gitignore", ec)) std::ofstream(root / ".gitignore", std::ios::binary) << ".cache/\nCaptures/\n";
  const std::string game = name.empty() ? PathToU8(root.filename()) : name;
  std::ofstream(root / "ProjectSettings" / "Project.json", std::ios::binary) << std::format("{{\n  \"description\": {{\n    \"name\": {},\n    \"version\": \"0.1.0\"\n  }}\n}}\n", Quote(game));
  if (note) note->clear();
  if (multiplayer) {
    TemplateResult r;
    if (!AddMultiplayerBasics(dir, game, r, &err, buildScripts)) return fail(err);
    if (note) *note = r.scriptsBuilt ? "멀티플레이 기본, C# 스크립트를 빌드했습니다" : buildScripts ? "멀티플레이 기본, C# 스크립트를 빌드하지 못했습니다 (.NET SDK)" : "멀티플레이 기본";
  }
  WriteProjectFile(dir, game, CurrentEngineVersion()); // §2: the engine that made it
  return true;
}
}

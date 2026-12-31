// Project panel (queue 2-5): the project's Assets folder as a folder tree and a list of the current folder.
// C++ classes show as one item ("Weapon · C++ class") with their .h and .cpp nested under it; renaming the
// item renames both files (GUIDs kept, references updated). Part of EditorModel.
#include "Assets/AssetDatabase.h"
#include "Assets/MaterialFile.h"
#include "Assets/TextureCooker.h"
#include "Packages/Packages.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Core/Reflection.h"
#include "Runtime/EditorModel.h"
#include "Render2D/Batch2D.h"
#include "UI/Theme.h"
#include "UI/Dock.h"
#include <fstream>
#include <sstream>
#include <yyjson.h>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <format>
#include <map>
#include <set>

#include "Scene/SceneFile.h"
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
namespace bdg {
namespace {
std::string Q(const std::string& s) { return Registry::ToJson(&s, reflect::ValueTypeOf<std::string>()); } // JSON string
std::string Folder(const std::string& path) { size_t s = path.rfind('/'); return s == std::string::npos ? "" : path.substr(0, s); }
std::string FileName(const std::string& path) { size_t s = path.rfind('/'); return s == std::string::npos ? path : path.substr(s + 1); }
std::string Stem(const std::string& name) { size_t d = name.rfind('.'); return d == std::string::npos ? name : name.substr(0, d); }
std::string Ext(const std::string& name) {
  size_t d = name.rfind('.');
  std::string e = d == std::string::npos ? "" : name.substr(d);
  for (char& c : e) c = (char)std::tolower((unsigned char)c);
  return e;
}
bool IsHeader(const std::string& e) { return e == ".h" || e == ".hpp"; }
bool IsSource(const std::string& e) { return e == ".cpp" || e == ".cc" || e == ".cxx"; }

std::string TypeLabel(const AssetRecord& r) {
  std::string e = Ext(r.path);
  if (r.importer == "script") return e == ".cs" ? "C# script" : e == ".lua" ? "Lua script" : e == ".py" ? "Python script" : "C++";
  static const std::map<std::string, std::string> names = {{"texture", "Texture"}, {"model", "Model"}, {"audio", "Audio"},
      {"font", "Font"}, {"scene", "Scene"}, {"prefab", "Prefab"}, {"material", "Material"}, {"graph", "Graph"}};
  auto it = names.find(r.importer);
  return it != names.end() ? it->second : "File";
}
// Editor icon for a Project item (Assets/Icons)
std::string IconFor(const AssetRecord* r, bool folder, bool cppClass) {
  if (folder) return "folder";
  if (cppClass) return "file-cpp";
  if (!r) return "file";
  if (const std::string own = FileIconName(r->path); own != "file" && own != "folder") return own;
  const std::string e = Ext(r->path);
  if (e == ".cs") return "file-cs";
  if (e == ".h" || e == ".hpp") return "file-h";
  if (IsSource(e)) return "file-cpp";
  if (e == ".matinst") return "file-matinst";
  if (e == ".cube") return "file-lut";
  if (e == ".json" || e == ".jsonl") return "file-json";
  if (e == ".glsl" || e == ".hlsl" || e == ".shader") return "file-shader";
  static const std::map<std::string, std::string> byImporter = {{"texture", "file-texture"}, {"model", "file-model"},
      {"audio", "file-audio"}, {"scene", "file-scene"}, {"prefab", "file-prefab"}, {"material", "file-material"}};
  auto it = byImporter.find(r->importer);
  return it != byImporter.end() ? it->second : "file";
}

// "a very long name.png" -> "a very lo…" to fit `maxW` at font size `fs`
std::string Ellipsize(UIContext& ui, float fs, const std::string& s, float maxW) {
  if (ui.Measure(fs, s) <= maxW) return s;
  std::string t = s;
  while (!t.empty() && ui.Measure(fs, t + "…") > maxW) {
    size_t cut = t.size() - 1;
    while (cut > 0 && ((unsigned char)t[cut] & 0xC0) == 0x80) --cut; // whole UTF-8 characters
    t.erase(cut);
  }
  return t + "…";
}
}

void EditorModel::AttachProject(Widget& panel, AssetDatabase* db) {
  project_ = &panel;
  assets = db;
  if (db) projectPrefsPath_ = PathToU8(PathU8(db->Root()).parent_path() / ".cache" / "ProjectPanel.json");
  LoadProjectPrefs();
  RebuildProject();
}

// ---- Unity-like Project panel: favourites and the thumbnail size, kept per project --------------------------
void EditorModel::LoadProjectPrefs() {
  projectFavFolders.clear();
  projectFavSearches.clear();
  std::string text;
  if (projectPrefsPath_.empty() || !ReadTextU8(projectPrefsPath_, text)) return;
  yyjson_doc* d = yyjson_read(text.data(), text.size(), 0);
  if (!d) return;
  yyjson_val* r = yyjson_doc_get_root(d);
  size_t i, n;
  yyjson_val* v;
  yyjson_arr_foreach(yyjson_obj_get(r, "folders"), i, n, v) if (yyjson_is_str(v)) projectFavFolders.push_back(yyjson_get_str(v));
  yyjson_arr_foreach(yyjson_obj_get(r, "searches"), i, n, v) if (yyjson_is_str(v)) projectFavSearches.push_back(yyjson_get_str(v));
  if (yyjson_val* t = yyjson_obj_get(r, "thumb"); yyjson_is_int(t)) projectThumb = std::clamp((int)yyjson_get_int(t), 0, 100);
  if (yyjson_val* t = yyjson_obj_get(r, "thumbLast"); yyjson_is_int(t)) projectThumbLast = std::clamp((int)yyjson_get_int(t), 1, 100);
  projectTiles = projectThumb > 0;
  yyjson_doc_free(d);
}

void EditorModel::SaveProjectPrefs() const {
  if (projectPrefsPath_.empty()) return;
  std::string out = "{\"folders\":[";
  for (size_t i = 0; i < projectFavFolders.size(); ++i) out += (i ? "," : "") + Q(projectFavFolders[i]);
  out += "],\"searches\":[";
  for (size_t i = 0; i < projectFavSearches.size(); ++i) out += (i ? "," : "") + Q(projectFavSearches[i]);
  out += std::format("],\"thumb\":{},\"thumbLast\":{}}}\n", projectThumb, projectThumbLast);
  std::error_code ec;
  std::filesystem::create_directories(PathU8(projectPrefsPath_).parent_path(), ec);
  std::ofstream f(PathU8(projectPrefsPath_), std::ios::binary);
  f << out;
}

bool EditorModel::ToggleFavFolder(const std::string& folder) {
  if (folder.empty()) return false;
  auto it = std::find(projectFavFolders.begin(), projectFavFolders.end(), folder);
  const bool added = it == projectFavFolders.end();
  if (added) projectFavFolders.push_back(folder);
  else projectFavFolders.erase(it);
  SaveProjectPrefs();
  needProject_ = true;
  return added;
}

bool EditorModel::SaveFavSearch(const std::string& text) {
  if (text.find_first_not_of(' ') == std::string::npos) return false;
  if (std::find(projectFavSearches.begin(), projectFavSearches.end(), text) != projectFavSearches.end()) return false;
  projectFavSearches.push_back(text);
  SaveProjectPrefs();
  needProject_ = true;
  return true;
}

void EditorModel::RemoveFav(const std::string& kind, const std::string& value) {
  auto& list = kind == "folder" ? projectFavFolders : projectFavSearches;
  list.erase(std::remove(list.begin(), list.end(), value), list.end());
  SaveProjectPrefs();
  needProject_ = true;
}

void EditorModel::SetProjectThumb(int v) {
  v = std::clamp(v, 0, 100);
  if (v == projectThumb) return;
  projectThumb = v;
  if (v > 0) projectThumbLast = v;
  projectTiles = v > 0;
  needProject_ = true;
  SaveProjectPrefs();
}

std::vector<std::string> EditorModel::ProjectItemFiles(const std::string& key) const {
  if (!assets) return {};
  if (assets->ByPath(key)) return {key};
  std::vector<std::string> out; // a C++ pair: "<folder>/<stem>"
  for (const AssetRecord* r : assets->All())
    if (Folder(r->path) == Folder(key) && Stem(FileName(r->path)) == FileName(key) && (IsHeader(Ext(r->path)) || IsSource(Ext(r->path))))
      out.push_back(r->path);
  return out;
}

void EditorModel::RebuildProject() {
  struct Timer {
    double& out;
    std::chrono::steady_clock::time_point t0 = std::chrono::steady_clock::now();
    ~Timer() { out = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count(); }
  } timer{projectRebuildMs};
  needProject_ = false;
  if (!project_ || !assets) return;
  if (projectView == ProjectView::References) shownRefs_ = projectSelected_.empty() ? std::vector<AssetRef>{} : FindReferences(projectSelected_);
  else if (deleteWarning_.empty()) shownRefs_.clear();
  if (projectView == ProjectView::Unused) shownUnused_ = FindUnused();
  if (projectView == ProjectView::Rules) shownIssues_ = CheckAssetRules();
  std::vector<std::unique_ptr<Widget>> keep; // the footer (and its slider) stay the same widgets, so a drag on the slider survives rebuilds
  for (auto& c : project_->children)
    if (c->id == "p.footer" || c->id == "p.size") keep.push_back(std::move(c));
  project_->children.clear();
  project_->axis = Axis::Row;
  project_->gap = 1;
  std::vector<const AssetRecord*> all = assets->All();

  // Left: folder tree
  std::set<std::string> folders;
  for (const AssetRecord* r : all)
    for (std::string f = Folder(r->path); !f.empty(); f = Folder(f)) folders.insert(f);
  if (!projectFolder_.empty() && !folders.count(projectFolder_)) projectFolder_.clear();
  auto& tree = project_->Add(MakeBox(Axis::Column));
  tree.width = Length::Px(220);
  tree.padT = 4;
  { // Favorites (Unity's): starred folders and saved searches, above the tree
    auto& headRow = tree.Add(MakeBox(Axis::Row));
    headRow.padL = 10;
    headRow.padB = 2;
    auto& head = headRow.Add(MakeLabel("즐겨찾기"));
    head.variant = 3;
    head.id = "p.fav.head";
    for (const std::string& f : projectFavFolders) {
      if (!folders.count(f)) continue; // a folder that is gone
      auto& row = tree.Add(MakeListRow("p.fav.f." + f, "★ " + FileName(f), "", 0));
      row.icon = "folder";
      row.selected = f == projectFolder_ && projectSearch.empty() && projectKind.empty();
      row.tooltip = "Assets/" + f;
      row.onClick = [this, f](Widget&) { projectFolder_ = f; projectSearch.clear(); projectKind.clear(); projectSelected_.clear(); needProject_ = true; };
      row.onContext = [this, f](Widget&, float x, float y) {
        if (ui_) ui_->OpenMenu(x, y, {{"즐겨찾기에서 빼기", [this, f] { RemoveFav("folder", f); }}});
      };
    }
    for (const std::string& s : projectFavSearches) {
      auto& row = tree.Add(MakeListRow("p.fav.s." + s, "검색: " + s, "", 0));
      row.icon = "tab-project"; // a saved search
      row.selected = projectSearch == s;
      row.onClick = [this, s](Widget&) { projectSearch = s; projectKind.clear(); projectSelected_.clear(); needProject_ = true; };
      row.onContext = [this, s](Widget&, float x, float y) {
        if (ui_) ui_->OpenMenu(x, y, {{"즐겨찾기에서 빼기", [this, s] { RemoveFav("search", s); }}});
      };
    }
    if (projectFavFolders.empty() && projectFavSearches.empty()) {
      auto& hintRow = tree.Add(MakeBox(Axis::Row));
      hintRow.padL = 10;
      auto& hint = hintRow.Add(MakeLabel("★ 로 폴더를 모아 두세요"));
      hint.variant = 1;
      hint.fontSize = 11;
    }
    auto& assetsRow = tree.Add(MakeBox(Axis::Row));
    assetsRow.padL = 10;
    assetsRow.padT = 8;
    assetsRow.padB = 2;
    assetsRow.Add(MakeLabel("폴더")).variant = 3;
  }
  auto& rootRow = tree.Add(MakeListRow("p.folder.", "Assets", "Folder"));
  rootRow.icon = "folder";
  rootRow.selected = projectFolder_.empty();
  rootRow.onClick = [this](Widget&) { projectFolder_.clear(); projectSelected_.clear(); needProject_ = true; };
  for (const std::string& f : folders) {
    int depth = (int)std::count(f.begin(), f.end(), '/') + 1;
    auto& row = tree.Add(MakeListRow("p.folder." + f, FileName(f), "", depth));
    row.icon = "folder";
    row.selected = f == projectFolder_;
    row.onClick = [this, f](Widget&) { projectFolder_ = f; projectSelected_.clear(); needProject_ = true; };
  }

  // Right: tools row + items of the current folder
  auto& right = project_->Add(MakeBox(Axis::Column));
  right.width = Length::Fill();
  auto& bar = right.Add(MakeBox(Axis::Row, 6));
  bar.padL = 8; bar.padT = 4; bar.padB = 4; bar.padR = 8;
  bar.crossAlign = Align::Center;
  // UI review B8 (U6): the folder, up, a search box that gets the room, and a ⋯ menu for the views; the selected
  // item's actions (rename, open, references, delete) on a second row while something is selected
  { // breadcrumb: Assets › Prefabs › Props, each part a button; a long path keeps the last three parts behind a "…"
    std::vector<std::string> parts{""}; // the folder path up to each crumb ("" = Assets)
    for (size_t i = 0; i < projectFolder_.size();) {
      const size_t s = projectFolder_.find('/', i), e = s == std::string::npos ? projectFolder_.size() : s;
      parts.push_back(projectFolder_.substr(0, e));
      i = e + 1;
    }
    const size_t keepFrom = parts.size() > 4 ? parts.size() - 3 : 0;
    auto crumb = [&](size_t i, const std::string& label) {
      auto& b = bar.Add(MakeButton(std::format("p.crumb.{}", i), label));
      b.variant = 2;
      b.selected = i + 1 == parts.size();
      b.onClick = [this, f = parts[i]](Widget&) { projectFolder_ = f; projectSelected_.clear(); needProject_ = true; };
      b.tooltip = "Assets/" + parts[i];
    };
    auto sep = [&] { bar.Add(MakeLabel("›")).variant = 1; };
    crumb(0, "Assets");
    if (keepFrom > 1) {
      sep();
      auto& more = bar.Add(MakeButton("p.crumb.more", "…"));
      more.variant = 2;
      more.onClick = [this, f = parts[keepFrom - 1]](Widget&) { projectFolder_ = f; projectSelected_.clear(); needProject_ = true; };
      more.tooltip = "Assets/" + parts[keepFrom - 1];
    }
    for (size_t i = std::max<size_t>(1, keepFrom); i < parts.size(); ++i) {
      sep();
      crumb(i, FileName(parts[i]));
    }
    auto& star = bar.Add(MakeButton("p.star", "★"));
    star.variant = 2;
    star.width = Length::Px(24);
    star.disabled = projectFolder_.empty();
    star.selected = std::find(projectFavFolders.begin(), projectFavFolders.end(), projectFolder_) != projectFavFolders.end();
    star.tooltip = star.selected ? "즐겨찾기에서 빼기" : "이 폴더를 즐겨찾기에 넣기";
    star.onClick = [this](Widget&) { ToggleFavFolder(projectFolder_); };
  }
  auto& search = bar.Add(MakeField("p.search", "", projectSearch));
  search.placeholder = "검색…";
  search.width = Length::Fill();
  search.cursor = search.anchor = projectSearch.size();
  search.tooltip = "모든 폴더에서 파일 이름으로 찾기, t:texture 처럼 종류로 찾기";
  search.onEdit = search.onCommit = [this](Widget& w) {
    if (w.text2 != projectSearch) { projectSearch = w.text2; needProject_ = true; }
  };
  if (!projectSearch.empty() && projectSearch.find_first_not_of(' ') != std::string::npos) {
    auto& save = bar.Add(MakeButton("p.savesearch", "검색 저장"));
    save.tooltip = "이 검색을 왼쪽 즐겨찾기에 넣기";
    save.disabled = std::find(projectFavSearches.begin(), projectFavSearches.end(), projectSearch) != projectFavSearches.end();
    save.onClick = [this](Widget&) { SaveFavSearch(projectSearch); };
  }
  auto& more = bar.Add(MakeButton("p.more", "⋯"));
  more.width = Length::Px(28);
  more.tooltip = "보기: 안 쓰는 것, 규칙, 목록/타일";
  more.onClick = [this](Widget& w) {
    if (!ui_) return;
    std::vector<UIContext::MenuItem> items;
    items.push_back({"안 쓰는 것", [this] { ShowProjectView(projectView == ProjectView::Unused ? ProjectView::Files : ProjectView::Unused); }, true,
                     projectView == ProjectView::Unused});
    items.push_back({"규칙", [this] { ShowProjectView(projectView == ProjectView::Rules ? ProjectView::Files : ProjectView::Rules); }, true,
                     projectView == ProjectView::Rules});
    items.push_back({projectTiles ? "목록으로 보기" : "타일로 보기", [this] { SetProjectTiles(!projectTiles); }}); // E-1
    ui_->OpenMenu(w.x, w.y + w.h + 2, std::move(items));
  };
  { // the drawer's filters (UX-3): kind chips, newest first, big previews
    auto& chips = right.Add(MakeBox(Axis::Row, 4));
    chips.id = "p.chips";
    chips.padL = 8; chips.padR = 8; chips.padB = 4;
    chips.crossAlign = Align::Center;
    const std::pair<const char*, const char*> kinds[] = {{"", "전체"}, {"prefab", "프리팹"}, {"model", "모델"}, {"material", "머티리얼"}, {"audio", "소리"}, {"graph", "Graph"}};
    for (auto& [kind, label] : kinds) {
      auto& c = chips.Add(MakeButton(std::string("p.kind.") + (*kind ? kind : "all"), label));
      c.variant = 4;
      c.selected = projectKind == kind;
      c.onClick = [this, k = std::string(kind)](Widget&) { projectKind = k; projectSelected_.clear(); projectFirstRow_ = -1; needProject_ = true; };
    }
    chips.Add(MakeBox(Axis::Row)).width = Length::Fill();
    auto& recent = chips.Add(MakeButton("p.recent", projectRecent ? "최근 쓴 순서" : "이름 순서"));
    recent.tooltip = "파일을 바꾼 시간 순서로 정렬";
    recent.onClick = [this](Widget&) { projectRecent = !projectRecent; projectFirstRow_ = -1; needProject_ = true; };
    auto& big = chips.Add(MakeButton("p.big", "크게"));
    big.tooltip = "큰 미리 보기";
    big.variant = 4;
    big.selected = projectBig;
    big.onClick = [this](Widget&) { projectBig = !projectBig; projectFirstRow_ = -1; needProject_ = true; };
  }
  if (!projectSelected_.empty()) { // the selected item: rename, open, where it is used (2-5b), delete with a warning
    auto& sel = right.Add(MakeBox(Axis::Row, 6));
    sel.padL = 8; sel.padB = 4; sel.padR = 8;
    sel.crossAlign = Align::Center;
    auto& name = sel.Add(MakeField("p.name", "이름", FileName(projectSelected_)));
    name.width = Length::Fill();
    name.onCommit = [this](Widget& w) { RenameProjectItem(w.text2); };
    sel.Add(MakeButton("p.open", "열기")).onClick = [this](Widget&) { OpenProjectItem(); };
    sel.Add(MakeButton("p.refs", "참조", projectView == ProjectView::References)).onClick = [this](Widget&) {
      ShowProjectView(projectView == ProjectView::References ? ProjectView::Files : ProjectView::References);
    };
    sel.Add(MakeButton("p.delete", deleteWarning_.empty() || deleteWarning_ != projectSelected_ ? "지우기" : "그래도 지우기",
                       !deleteWarning_.empty() && deleteWarning_ == projectSelected_))
        .onClick = [this](Widget&) { DeleteProjectItem(!deleteWarning_.empty() && deleteWarning_ == projectSelected_); };
  }
  if (!deleteWarning_.empty() && deleteWarning_ != projectSelected_) deleteWarning_.clear();
  // The footer (the selection's full path, the size slider) is pinned to the panel's bottom edge; the content keeps room for it.
  auto finish = [&] {
    tree.Add(MakeBox(Axis::Column)).height = Length::Px(30);
    right.Add(MakeBox(Axis::Column)).height = Length::Px(30);
    std::unique_ptr<Widget> foot, size;
    for (auto& k : keep) (k->id == "p.footer" ? foot : size) = std::move(k);
    keep.clear();
    if (!foot) {
      foot = MakeCustom("p.footer", [this](Widget& w, UIContext& ui) {
        const Theme& t = ui.Tokens();
        Batch2D& b = ui.Batch();
        b.Rect(w.x, w.y, w.w, w.h, t.C("win"));
        b.Rect(w.x, w.y, w.w, 1, t.C("line"));
        std::string text = projectSelected_.empty() ? "Assets" + (projectFolder_.empty() ? std::string() : "/" + projectFolder_) : "Assets/" + projectSelected_;
        if (!projectSelected_.empty() && git.Available())
          if (const std::string g = GitStatus::Describe(git.CodeFor(projectSelected_)); !g.empty()) text += "  ·  " + g;
        const float fs = 11, room = std::max(40.f, w.w - 160.f);
        ui.Text(w.x + 10, w.y + (w.h - fs) * 0.5f - 1, fs, t.C("fg-dim"), Ellipsize(ui, fs, text, room));
        const float cy = w.y + w.h * 0.5f, rx = w.x + w.w - 30.f; // the slider ends here; small and large thumbnail marks beside it
        b.Rect(rx - 110.f - 16.f, cy - 4, 8, 8, {0, 0, 0, 0}, 1.5f, 1.2f, t.C("fg-faint"));
        b.Rect(rx + 6.f, cy - 7, 14, 14, {0, 0, 0, 0}, 2.f, 1.2f, t.C("fg-faint"));
        b.Line(rx + 8.f, cy + 4, rx + 12.f, cy - 1, 1.2f, t.C("fg-faint"));
        b.Line(rx + 12.f, cy - 1, rx + 18.f, cy + 4, 1.2f, t.C("fg-faint"));
      });
      foot->floating = foot->pinBottom = true;
      foot->width = Length::Fill();
      foot->height = Length::Px(24);
    }
    if (!size) {
      size = MakeField("p.size", "", std::to_string(projectThumb));
      size->slider = size->sliderInteger = size->track = true;
      size->sliderMin = 0;
      size->sliderMax = 100;
      size->floating = size->pinBottom = true;
      size->floatR = 30;
      size->floatB = 2;
      size->width = Length::Px(110);
      size->height = Length::Px(20);
      size->tooltip = "미리 보기 크기 (맨 왼쪽: 목록)";
      size->onChange = [this](Widget& w) { SetProjectThumb(std::atoi(w.text2.c_str())); };
    }
    if (size->text2 != std::to_string(projectThumb) && !size->pressed) size->text2 = std::to_string(projectThumb);
    foot->prefW = 100;
    project_->Add(std::move(foot));
    project_->Add(std::move(size));
  };
  if (projectView == ProjectView::References && !projectSelected_.empty()) {
    auto& rep = right.Add(MakeBox(Axis::Row, 6));
    rep.padL = 8; rep.padR = 8; rep.padB = 4;
    auto& with = rep.Add(MakeField("p.replace", "다른 에셋으로 바꾸기", ""));
    with.width = Length::Fill();
    const std::string from = projectSelected_;
    with.onCommit = [this, from](Widget& w) { if (!w.text2.empty()) ReplaceReferences(from, w.text2); };
  }
  if (!deleteWarning_.empty() || projectView == ProjectView::References) { // the places that use the selected asset
    if (!deleteWarning_.empty())
      right.Add(MakeLabel(std::format("\"{}\"을(를) {}곳에서 쓰고 있습니다. 한 번 더 누르면 지웁니다.", FileName(deleteWarning_), shownRefs_.size()))).variant = 1;
    else if (projectSelected_.empty())
      right.Add(MakeLabel("에셋을 고르면 어디서 쓰는지 보여 줍니다.")).variant = 1;
    else
      right.Add(MakeLabel(std::format("\"{}\"을(를) 쓰는 곳 {}개", FileName(projectSelected_), shownRefs_.size()))).variant = 1;
    int i = 0;
    for (const AssetRef& r : shownRefs_) {
      auto& row = right.Add(MakeListRow(std::format("p.ref.{}", i++), r.from + "  ·  " + r.where, r.token));
      const std::string where = r.where, from = r.from;
      row.onClick = [this, where, from](Widget&) { // a place in the open scene: select that object
        const size_t sp = where.find(' ');
        const std::string id = where.substr(0, sp);
        if (from == "열린 장면" && scene.Find(id)) Select(id);
      };
    }
    finish();
    if (ui_) ui_->ForgetRemovedWidgets();
    return;
  }
  if (projectView == ProjectView::Rules) {
    right.Add(MakeLabel(shownIssues_.empty() ? std::string("규칙에 어긋나는 에셋이 없습니다 (ProjectSettings/AssetRules.json)")
                                             : std::format("규칙에 어긋나는 곳 {}개 (ProjectSettings/AssetRules.json)", shownIssues_.size())))
        .variant = 1;
    int i = 0;
    for (const AssetIssue& is : shownIssues_) {
      auto& row = right.Add(MakeListRow(std::format("p.issue.{}", i++), is.path + "  ·  " + is.message, is.rule));
      const std::string path = is.path;
      row.selected = path == projectSelected_;
      row.onClick = [this, path](Widget&) { projectSelected_ = path; needProject_ = true; };
    }
    finish();
    if (ui_) ui_->ForgetRemovedWidgets();
    return;
  }
  if (projectView == ProjectView::Unused) {
    right.Add(MakeLabel(std::format("어디서도 쓰지 않는 에셋 {}개 (장면·스크립트에서 닿지 않음)", shownUnused_.size()))).variant = 1;
    for (const std::string& path : shownUnused_) {
      auto& row = right.Add(MakeListRow("p.unused." + path, path, ""));
      row.selected = path == projectSelected_;
      row.onClick = [this, path](Widget&) { projectSelected_ = path; needProject_ = true; };
    }
    finish();
    if (ui_) ui_->ForgetRemovedWidgets();
    return;
  }

  // Subfolders, then files; .h + .cpp with the same name become one C++ class item. Tiles (E-1): a thumbnail or
  // the type icon over the name, as many per row as the panel is wide; list: one row each.
  struct Item { std::string key, name, type, icon; std::function<void()> click; int indent = 0; bool selected = false; };
  std::vector<Item> items;
  const bool searchText = !projectSearch.empty() && projectSearch.find_first_not_of(' ') != std::string::npos;
  const bool searching = searchText || !projectKind.empty(); // a kind filter, like a search, looks in every folder
  std::string nameQuery, typeQuery; // "t:texture" asks for a kind
  if (searching) {
    std::istringstream in(searchText ? projectSearch : std::string());
    for (std::string w; in >> w;) (w.rfind("t:", 0) == 0 ? typeQuery : nameQuery) += (w.rfind("t:", 0) == 0 ? w.substr(2) : w) + " ";
  }
  auto found = [&](const AssetRecord& r) {
    return (projectKind.empty() || r.importer == projectKind) && SearchMatches(nameQuery, {FileName(r.path)}) &&
           (typeQuery.empty() || SearchMatches(typeQuery, {r.importer, TypeLabel(r), Ext(r.path)}));
  };
  if (!searching)
    for (const std::string& f : folders)
      if (Folder(f) == projectFolder_)
        items.push_back({"p.item." + f, FileName(f), "Folder", "folder", [this, f] { projectFolder_ = f; projectSelected_.clear(); needProject_ = true; }});
  std::map<std::string, std::vector<const AssetRecord*>> pairs; // stem -> header/source files
  std::vector<const AssetRecord*> files;
  for (const AssetRecord* r : all) {
    if (searching ? !found(*r) : Folder(r->path) != projectFolder_) continue; // searching: every folder
    std::string e = Ext(r->path);
    if (IsHeader(e) || IsSource(e)) pairs[Stem(FileName(r->path))].push_back(r);
    else files.push_back(r);
  }
  auto pick = [this](const std::string& key) {
    return [this, key] { projectSelected_ = key; needProject_ = true; InspectAsset(assets && assets->ByPath(key) ? key : ""); };
  };
  for (auto& [stem, list] : pairs) {
    bool pair = list.size() >= 2;
    std::string key = pair ? (projectFolder_.empty() ? stem : projectFolder_ + "/" + stem) : list[0]->path;
    items.push_back({"p.item." + key, pair ? stem : FileName(list[0]->path), pair ? "C++ class" : "C++", IconFor(pair ? nullptr : list[0], false, pair),
                     pick(key), 0, key == projectSelected_});
    if (pair) // nested: the files of the class
      for (const AssetRecord* r : list)
        items.push_back({"p.item." + r->path, FileName(r->path), IsHeader(Ext(r->path)) ? "Header" : "Source", IconFor(r, false, false), pick(r->path), 1,
                         r->path == projectSelected_});
  }
  if (projectRecent) // newest first: the files changed last
    std::stable_sort(files.begin(), files.end(), [](const AssetRecord* a, const AssetRecord* b) { return a->mtime > b->mtime; });
  // The files are turned into items only when a row needs them (a 10,000-file folder builds the visible rows' items only).
  const size_t lead = items.size(), count = lead + files.size();
  auto itemAt = [&](size_t i) -> Item {
    if (i < lead) return items[i];
    const AssetRecord* r = files[i - lead]; // searching: the folder next to the type
    return {"p.item." + r->path, FileName(r->path), searching && !Folder(r->path).empty() ? TypeLabel(*r) + " · " + Folder(r->path) : TypeLabel(*r),
            IconFor(r, false, false), pick(r->path), 0, r->path == projectSelected_};
  };

  // 6-1: an object dragged here from the Hierarchy becomes a prefab in this folder
  auto takeObject = [this](Widget& dropped) {
    if (dropped.id.rfind("h.", 0) == 0) CreatePrefab(dropped.id.substr(2), projectFolder_);
  };
  right.onDrop = takeObject;
  if (!projectTiles) {
    // List mode is virtual like the tiles: rows are built for the part in view (and a few around); two spacers keep the height.
    const float listRowH = ui_ ? ui_->Tokens().N("size-row", 22) : 22.f;
    size_t from = 0, to = count;
    projectFirstRow_ = -1;
    if (count > 300) {
      float viewH = 600;
      if (Widget* dw = ui_ ? ui_->Find("dock") : nullptr)
        if (dw->dock) viewH = std::max(200.f, dw->dock->bodyRects["project"].h);
      from = (size_t)std::max(0, (int)(project_->scrollY / listRowH) - 3);
      to = std::min(count, (size_t)((project_->scrollY + viewH) / listRowH) + 4);
      projectListFrom_ = (int)from;
      projectListTo_ = (int)to;
      projectListCount_ = (int)count;
      if (from > 0) right.Add(MakeBox(Axis::Column)).height = Length::Px((float)from * listRowH);
    } else projectListFrom_ = projectListTo_ = -1;
    for (size_t i = from; i < to; ++i) {
      const Item it = itemAt(i);
      const std::string gitText = GitStatus::Describe(git.CodeFor(it.key.substr(7)));
      auto& row = right.Add(MakeListRow(it.key, it.name, gitText.empty() ? it.type : it.type + " · " + gitText, it.indent));
      row.onDrop = takeObject;
      row.icon = it.icon;
      row.selected = it.selected;
      row.onClick = [click = it.click](Widget&) { click(); };
    }
    if (to < count) right.Add(MakeBox(Axis::Column)).height = Length::Px((float)(count - to) * listRowH);
  } else {
    constexpr float kGap = 6;
    projectListFrom_ = projectListTo_ = -1;
    const float baseW = 56.f + (float)std::max(1, projectThumb) * 1.12f; // the slider: 25 = 84 (the old small tiles), 100 = 168
    const float kTileW = projectBig ? std::max(128.f, baseW) : baseW, kThumb = kTileW - 20.f, kTileH = kThumb + 32.f + (projectBig ? 4.f : 0.f);
    const float width = std::max(0.f, project_->w - 221 - 16);
    const int cols = std::max(1, (int)((width + kGap) / (kTileW + kGap)));
    // Many assets (a 10,000-item project): tiles are built for the rows in view (and a few around) only; two spacers
    // keep the content as tall as the whole grid, so the scroll bar and the wheel behave as with every tile.
    const float rowH = kTileH + kGap;
    const int totalRows = (int)((count + (size_t)cols - 1) / (size_t)cols);
    size_t from = 0, to = count;
    if (count > 300) {
      float viewH = 600;
      if (Widget* dw = ui_ ? ui_->Find("dock") : nullptr)
        if (dw->dock) viewH = std::max(200.f, dw->dock->bodyRects["project"].h);
      const int first = std::max(0, (int)(project_->scrollY / rowH) - 2), last = std::min(totalRows, (int)((project_->scrollY + viewH) / rowH) + 3);
      projectFirstRow_ = (int)(project_->scrollY / rowH);
      from = (size_t)first * (size_t)cols;
      to = std::min(count, (size_t)last * (size_t)cols);
      if (first > 0) right.Add(MakeBox(Axis::Column)).height = Length::Px(first * rowH);
    } else projectFirstRow_ = -1;
    Widget* rowBox = nullptr;
    for (size_t i = from; i < to; ++i) {
      if (i % (size_t)cols == 0) {
        rowBox = &right.Add(MakeBox(Axis::Row, kGap));
        rowBox->padL = 8;
        rowBox->width = Length::Fill(); // tiles from the left
        rowBox->padT = i == 0 ? 4.f : 0.f;
        rowBox->padB = kGap;
        rowBox->onDrop = takeObject;
      }
      const Item it = itemAt(i);
      const std::string path = it.key.substr(7), icon = it.icon;
      const char gitCode = git.CodeFor(path);
      auto& tile = rowBox->Add(MakeCustom(it.key, [this, path, icon, kThumb, gitCode](Widget& w, UIContext& ui) {
        const Theme& t = ui.Tokens();
        Batch2D& b = ui.Batch();
        if (w.selected) b.Rect(w.x, w.y, w.w, w.h, t.C("selection"), 4);
        else if (w.hovered) b.Rect(w.x, w.y, w.w, w.h, t.C("raise"), 4);
        const float ts = kThumb, tx = w.x + (w.w - ts) * 0.5f, ty = w.y + 4;
        const AssetRecord* r = assets ? assets->ByPath(path) : nullptr;
        TextureHandle tex = r && thumbnailFor ? thumbnailFor(*r) : TextureHandle{};
        if (tex.Valid()) {
          b.Rect(tx - 1, ty - 1, ts + 2, ts + 2, t.C("line"), 3);
          b.Image(tx, ty, ts, ts, tex);
        } else if (!ui.Icon(icon, tx + 8, ty + 8, ts - 16)) {
          b.Rect(tx + 12, ty + 12, ts - 24, ts - 24, t.C("raise"), 4);
        }
        const float fs = 11;
        const std::string name = Ellipsize(ui, fs, w.text, w.w - 6);
        ui.Text(w.x + (w.w - ui.Measure(fs, name)) * 0.5f, ty + ts + 6, fs, w.selected ? t.C("fg") : t.C("fg-dim"), name);
        if (w.indent > 0) b.Rect(w.x + 3, w.y + 3, 3, ts - 6, t.C("line-strong"), 1.5f); // a file of a C++ class
        if (gitCode) { // git state: a small badge in the tile's corner (M modified, + new, D deleted, ! conflict)
          const Color c = gitCode == '!' ? t.C("err") : gitCode == 'D' ? t.C("fg-faint") : gitCode == '+' ? t.C("ok") : t.C("warn");
          b.Rect(w.x + w.w - 18, w.y + 4, 14, 14, t.C("win"), 7, 1.2f, c);
          const std::string s(1, gitCode);
          ui.Text(w.x + w.w - 18 + (14 - ui.Measure(10, s)) * 0.5f, w.y + 4, 10, c, s);
        }
      }));
      tile.text = it.name;
      tile.text2 = it.type;
      tile.indent = it.indent;
      tile.selected = it.selected;
      tile.width = Length::Px(kTileW);
      tile.height = Length::Px(kTileH);
      tile.onClick = [click = it.click](Widget&) { click(); };
      tile.draggable = true; // onto an Inspector text field (E-4b), a .prefab onto the Scene view (6-1)
      tile.onDrop = it.type == "Folder" ? std::function<void(Widget&)>([this, path](Widget& dropped) { // into that folder
        if (dropped.id.rfind("h.", 0) == 0) CreatePrefab(dropped.id.substr(2), path);
      }) : std::function<void(Widget&)>(takeObject);
    }
  }
  if (projectTiles && projectFirstRow_ >= 0) { // the rows after the built ones
    const float baseW = 56.f + (float)std::max(1, projectThumb) * 1.12f;
    const float tileW = projectBig ? std::max(128.f, baseW) : baseW, kRowH = (tileW - 20.f) + 32.f + (projectBig ? 4.f : 0.f) + 6.f;
    const float width = std::max(0.f, project_->w - 221 - 16);
    const int cols = std::max(1, (int)((width + 6.f) / (tileW + 6.f)));
    const int totalRows = (int)((count + (size_t)cols - 1) / (size_t)cols);
    float viewH = 600;
    if (Widget* dw = ui_ ? ui_->Find("dock") : nullptr)
      if (dw->dock) viewH = std::max(200.f, dw->dock->bodyRects["project"].h);
    const int last = std::min(totalRows, (int)((project_->scrollY + viewH) / kRowH) + 3);
    if (totalRows > last) right.Add(MakeBox(Axis::Column)).height = Length::Px((totalRows - last) * kRowH);
  }
  auto& below = right.Add(MakeBox(Axis::Column)); // empty space under the items takes drops too
  below.height = Length::Fill();
  below.onDrop = takeObject;
  finish();
  if (ui_) ui_->ForgetRemovedWidgets();
}

// Files of an installed package are read-only until the package is embedded (Package Manager, `bdg pkg embed`).
bool EditorModel::PackageReadOnly(const std::vector<std::string>& files) const {
  for (const std::string& f : files)
    if (PackageManager::IsReadOnlyAsset(assets->Root(), f)) {
      LogWarn("project: {} is in an installed package (read-only) → Package Manager > Embed to edit it", f);
      return true;
    }
  return false;
}

bool EditorModel::RenameProjectItem(const std::string& newName) {
  if (!assets || projectSelected_.empty() || newName.empty()) return false;
  std::vector<std::string> files = ProjectItemFiles(projectSelected_);
  if (files.empty() || PackageReadOnly(files)) return false;
  std::string folder = Folder(files[0]);
  bool pair = files.size() > 1;
  std::vector<std::pair<std::string, std::string>> moves;
  for (const std::string& f : files) {
    std::string to = pair ? Stem(newName) + Ext(f)                            // a class: both files, extensions kept
                          : (Ext(newName).empty() ? newName + Ext(f) : newName); // a file: keep its extension if none given
    moves.emplace_back(f, folder.empty() ? to : folder + "/" + to);
  }
  for (auto& [from, to] : moves)
    if (from != to && assets->ByPath(to)) { LogWarn("rename: \"{}\" already exists", to); needProject_ = true; return false; }
  for (auto& [from, to] : moves) {
    if (from == to) continue;
    std::string err;
    if (!assets->Move(from, to, &err)) { LogWarn("rename: {}", err); needProject_ = true; return false; }
    RetargetAssetPath(from, to); // scene references follow (one undo group each)
    LogInfo("project: renamed {} -> {}", from, to);
  }
  projectSelected_ = pair ? (folder.empty() ? Stem(newName) : folder + "/" + Stem(newName)) : moves[0].second;
  needProject_ = true;
  return true;
}

std::vector<std::pair<std::string, std::string>> EditorModel::RefDocuments() {
  std::vector<std::pair<std::string, std::string>> docs = {{"열린 장면", WriteSceneText(scene, sceneName)}};
  const std::filesystem::path open = PathU8(scenePath).filename();
  std::error_code ec;
  for (std::filesystem::directory_iterator it(PathU8(assets->Root()).parent_path() / "Scenes", ec), end; !ec && it != end; it.increment(ec)) {
    if (it->path().extension() != ".scene" || it->path().filename() == open) continue;
    std::ifstream in(it->path(), std::ios::binary);
    docs.emplace_back("Scenes/" + PathToU8(it->path().filename()), std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>()));
  }
  return docs;
}

std::vector<AssetRef> EditorModel::FindReferences(const std::string& assetPath) {
  if (!assets) return {};
  AssetRefIndex index;
  index.Build(*assets, RefDocuments());
  std::vector<AssetRef> out;
  for (const std::string& f : ProjectItemFiles(assetPath)) { // a C++ class: both files
    std::vector<AssetRef> r = index.RefsTo(f);
    out.insert(out.end(), r.begin(), r.end());
  }
  return out;
}

// Inspector for a Project asset (E-1): what it is, where, how big, its GUID, and a preview (models and materials
// turn when dragged, wheel zooms; images show the picture).
void EditorModel::BuildAssetInspector() {
  const AssetRecord* r = assets->ByPath(inspectAsset_);
  auto& head = inspector_->Add(MakeLabel(FileName(r->path)));
  head.variant = 2;
  auto info = [&](const std::string& label, const std::string& value) {
    auto& f = inspector_->Add(MakeField("insp.asset." + label, label, value));
    f.onCommit = [](Widget&) {}; // read-only: shown, not applied
  };
  const double kb = (double)r->size / 1024.0;
  info("종류", TypeLabel(*r));
  info("경로", r->path);
  info("크기", kb < 1024 ? std::format("{:.1f} KB", kb) : std::format("{:.2f} MB", kb / 1024.0));
  info("GUID", r->guid);
  auto& preview = inspector_->Add(MakeCustom("insp.preview", [this, path = r->path](Widget& w, UIContext& ui) {
    const Theme& t = ui.Tokens();
    ui.Batch().Rect(w.x + 8, w.y, w.w - 16, w.h, t.C("sunk"), 4);
    if (drawPreview) drawPreview(w, ui, path);
  }));
  preview.height = Length::Px(260);
  const std::string e = Ext(r->path);
  if (r->importer == "model" || e == ".material" || e == ".matinst")
    inspector_->Add(MakeLabel("끌어서 돌리기 · 휠로 확대")).variant = 1;
  if (r->importer == "texture") { // 2D-1: how a Sprite draws this image when it is magnified (the .meta "preset")
    const std::filesystem::path meta = std::filesystem::path(std::u8string((const char8_t*)assets->Root().c_str())) /
                                       std::filesystem::path(std::u8string((const char8_t*)(r->path + ".meta").c_str()));
    std::string text;
    {
      std::ifstream in(meta, std::ios::binary);
      std::stringstream ss;
      ss << in.rdbuf();
      text = ss.str();
    }
    const TexturePreset shown = ParseTextureSettings(text, r->path).preset;
    const bool pixel = shown == TexturePreset::Pixel;
    if (shown == TexturePreset::Default || shown == TexturePreset::Pixel) { // (normal maps and masks keep their preset)
    auto& combo = inspector_->Add(MakeCombo("insp.texture.interp", "스프라이트 보간", {"부드럽게", "픽셀 아트"}, pixel ? "픽셀 아트" : "부드럽게"));
    combo.onCommit = [this, path = r->path, meta](Widget& w) {
      std::ifstream in(meta, std::ios::binary);
      std::stringstream ss;
      ss << in.rdbuf();
      in.close();
      const std::string out = RewriteTexturePreset(ss.str(), path, w.text2 == "픽셀 아트" ? TexturePreset::Pixel : TexturePreset::Default);
      if (out.empty()) return; // already that way
      std::ofstream f(meta, std::ios::binary | std::ios::trunc);
      f << out;
      f.close();
      assets->Refresh();
      if (textureImportChanged) textureImportChanged();
      LogInfo("texture: {}: {}", path, w.text2);
    };
    }
  }
  if (assetInspectorExtra) assetInspectorExtra(*inspector_, r->path);
  if (e == ".material" || e == ".matinst") BuildMaterialParams(*r);
}

// The parameters of a material (or an instance: its parent's, with its own overrides first): name and value, edited in place; the file is
// written (instances write only what they override) and the preview and the renderer follow (5-2b).
void EditorModel::BuildMaterialParams(const AssetRecord& r) {
  const std::filesystem::path root = std::filesystem::path(std::u8string((const char8_t*)assets->Root().c_str()));
  auto load = [root](const std::string& rel, MaterialDef& out) { // (by value: the field's commit runs later)
    std::ifstream f(root / std::filesystem::path(std::u8string((const char8_t*)rel.c_str())), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return f && ParseMaterial(ss.str(), out);
  };
  MaterialDef own;
  if (!load(r.path, own)) return;
  MaterialDef shown;
  auto lookup = [&](const std::string& ref) -> const MaterialDef* {
    static thread_local std::vector<std::unique_ptr<MaterialDef>> keep;
    const AssetRecord* a = assets->ByPath(ref);
    if (!a) a = assets->ByGuid(ref);
    auto d = std::make_unique<MaterialDef>();
    if (!a || !load(a->path, *d)) return nullptr;
    keep.push_back(std::move(d));
    if (keep.size() > 16) keep.erase(keep.begin());
    return keep.back().get();
  };
  if (!ResolveMaterial(own, lookup, shown)) shown = own;
  if (shown.params.empty()) return;
  inspector_->Add(MakeLabel("파라미터")).variant = 2;
  auto hex = [](float v) { // linear -> sRGB byte
    const float s = v <= 0.0031308f ? v * 12.92f : 1.055f * std::pow(v, 1.f / 2.4f) - 0.055f;
    return (int)std::lround(std::clamp(s, 0.f, 1.f) * 255.f);
  };
  for (const auto& [name, p] : shown.params) {
    if (p.type == MaterialParam::Type::Bool) continue;
    std::string value = p.type == MaterialParam::Type::Float ? std::format("{:g}", p.f)
                      : p.type == MaterialParam::Type::Color ? std::format("#{:02x}{:02x}{:02x}", hex(p.c.r), hex(p.c.g), hex(p.c.b))
                                                              : p.texture;
    auto& f = inspector_->Add(MakeField("insp.mp." + name, name, value));
    f.onCommit = [this, path = r.path, name, type = p.type, load](Widget& w) {
      MaterialDef d;
      if (!load(path, d)) return;
      MaterialParam np = d.params.count(name) ? d.params[name] : MaterialParam{};
      np.type = type;
      if (type == MaterialParam::Type::Float) {
        char* end = nullptr;
        const float v = std::strtof(w.text2.c_str(), &end);
        if (end == w.text2.c_str()) return;
        np.f = v;
      } else if (type == MaterialParam::Type::Color) {
        bool ok = false;
        const Color c = ParseColorValue(w.text2, ok);
        if (!ok) return;
        np.c = c;
      } else np.texture = w.text2;
      d.params[name] = np;
      const std::filesystem::path file = std::filesystem::path(std::u8string((const char8_t*)assets->Root().c_str())) / std::filesystem::path(std::u8string((const char8_t*)path.c_str()));
      std::ofstream out(file, std::ios::binary | std::ios::trunc);
      out << SaveMaterial(d);
      out.close();
      assets->Refresh();
      if (materialFileChanged) materialFileChanged();
      LogInfo("material: {}: {} = {}", path, name, w.text2);
    };
  }
}

std::vector<AssetIssue> EditorModel::CheckAssetRules(const std::vector<std::string>* only) {
  if (!assets) return {};
  std::string err;
  if (!assetRulesPath.empty() && !assetRules.Load(assetRulesPath, &err)) LogWarn("asset rules: {}", err);
  return ruleChecker_.Check(*assets, assetRules, only);
}

std::vector<std::string> EditorModel::FindUnused() {
  if (!assets) return {};
  AssetRefIndex index;
  index.Build(*assets, RefDocuments());
  return index.Unused();
}

bool EditorModel::DeleteProjectItem(bool force) {
  if (!assets || projectSelected_.empty()) return false;
  const std::vector<std::string> files = ProjectItemFiles(projectSelected_);
  if (files.empty() || PackageReadOnly(files)) return false;
  if (!force) {
    std::vector<AssetRef> refs = FindReferences(projectSelected_);
    if (!refs.empty()) { // in use: warn first, a second press deletes
      deleteWarning_ = projectSelected_;
      shownRefs_ = std::move(refs);
      needProject_ = true;
      LogWarn("project: {} is used in {} place(s); press again to delete", projectSelected_, shownRefs_.size());
      return false;
    }
  }
  int removed = 0;
  for (const std::string& f : files) {
    const std::filesystem::path abs = std::filesystem::path(std::u8string((const char8_t*)assets->Root().c_str())) /
                                      std::filesystem::path(std::u8string((const char8_t*)f.c_str()));
    for (const std::filesystem::path& p : {abs, std::filesystem::path(abs.wstring() + L".meta")}) {
      std::error_code ec;
      if (!std::filesystem::exists(p, ec)) continue;
      // To the recycle bin (undo there), not gone for good
      std::wstring from = p.wstring();
      from.push_back(L'\0'); // double-null-terminated list
      SHFILEOPSTRUCTW op{};
      op.wFunc = FO_DELETE;
      op.pFrom = from.c_str();
      op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
      if (SHFileOperationW(&op) == 0 && !op.fAnyOperationsAborted) removed += p.extension() == L".meta" ? 0 : 1;
      else LogWarn("project: could not move {} to the recycle bin", p.string());
    }
  }
  LogInfo("project: deleted {} ({} file(s) to the recycle bin)", projectSelected_, removed);
  deleteWarning_.clear();
  shownRefs_.clear();
  projectSelected_.clear();
  assets->Refresh();
  needProject_ = true;
  return removed > 0;
}

int EditorModel::ReplaceReferences(const std::string& from, const std::string& to) {
  if (!assets) return 0;
  const AssetRecord* a = assets->ByPath(from);
  const AssetRecord* b = assets->ByPath(to);
  if (!a || !b || a == b) { LogWarn("replace: {} -> {}: both must be project assets", from, to); return 0; }
  const std::vector<std::string> tokens = RefTokens(*a);
  // the open scene: every string field holding one of from's names, through commands (one undo step)
  std::vector<Command> sets;
  std::vector<std::string> stack(scene.Roots().begin(), scene.Roots().end());
  while (!stack.empty()) {
    const SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    for (const Component& c : o->components)
      for (const TypeInfo* t = c.type; t; t = t->base)
        for (const FieldInfo& f : t->fields) {
          if (f.value.type != FieldType::String) continue;
          const std::string& v = *reinterpret_cast<const std::string*>(static_cast<const char*>(c.data) + f.offset);
          if (std::find(tokens.begin(), tokens.end(), v) == tokens.end()) continue;
          Command set;
          set.name = "set";
          set.target = o->id;
          set.args = std::format("{{\"path\":{},\"value\":{}}}", Q(c.type->name + "." + f.name), Q(MatchingToken(*a, *b, v)));
          sets.push_back(set);
        }
    for (auto& k : o->children) stack.push_back(k);
  }
  int n = 0;
  if (!sets.empty()) {
    bus.BeginGroup(std::format("바꾸기: {} → {}", FileName(from), FileName(to)), "ui");
    for (auto& c : sets) n += bus.Execute(c) ? 1 : 0;
    bus.EndGroup();
  }
  // the other project files (the open scene's own file is left to Save)
  std::set<std::string> skip;
  const std::string root = std::filesystem::path(std::u8string((const char8_t*)assets->Root().c_str())).generic_string();
  const std::string sp = std::filesystem::path(scenePath).generic_string();
  if (sp.size() > root.size() + 1 && sp.compare(0, root.size(), root) == 0) skip.insert(sp.substr(root.size() + 1));
  int onDisk = 0;
  std::vector<std::string> files = ReplaceReferencesOnDisk(*assets, from, to, &onDisk, skip);
  LogInfo("replace: {} -> {}: {} in the open scene, {} in {} file(s)", from, to, n, onDisk, files.size());
  needProject_ = true;
  return n + onDisk;
}

std::string EditorModel::ApplyNamePattern(const std::string& pattern, const std::string& current, int number) {
  std::string out;
  for (size_t i = 0; i < pattern.size();) {
    if (pattern[i] == '#') {
      size_t run = 0;
      while (i + run < pattern.size() && pattern[i + run] == '#') ++run;
      std::string digits = std::to_string(number);
      if (digits.size() < run) digits.insert(0, run - digits.size(), '0');
      out += digits;
      i += run;
    } else if (pattern[i] == '*') {
      out += current;
      ++i;
    } else {
      out += pattern[i++];
    }
  }
  return out;
}

int EditorModel::RenameSelection(const std::string& pattern) {
  std::vector<Command> renames;
  int number = 0;
  for (const std::string& id : selection_) {
    const SceneObject* o = scene.Find(id);
    if (!o) continue;
    const std::string name = ApplyNamePattern(pattern, o->name, ++number);
    if (name.empty() || name == o->name) continue;
    Command c;
    c.name = "rename";
    c.target = id;
    c.args = std::format("{{\"name\":{}}}", Q(name));
    renames.push_back(c);
  }
  if (renames.empty()) { needRebuild_ = true; return 0; }
  bus.BeginGroup(std::format("이름 바꾸기: {}개", renames.size()), "ui");
  int n = 0;
  for (auto& c : renames) n += bus.Execute(c) ? 1 : 0;
  bus.EndGroup();
  needRebuild_ = true;
  return n;
}

bool EditorModel::OpenProjectItem() {
  std::vector<std::string> files = ProjectItemFiles(projectSelected_);
  if (files.empty() || !assets) return false;
  for (const std::string& f : files) { // a C++ class opens both files (the pair)
    std::string url = "file:///" + (std::filesystem::path(assets->Root()) / f).generic_string();
    if (ui_ && ui_->GetWindow()) ui_->GetWindow()->OpenURL(url);
    LogInfo("project: opened {}", f);
  }
  return true;
}
}

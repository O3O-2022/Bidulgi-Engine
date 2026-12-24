// Scripted check of packages in the editor (1.0 package system; BDG_PKG_TEST=1 with BDG_ASSETS=<a project's Assets>,
// --frames 40): a package folder with a prefab is made outside the project, Window > Package Manager opens the panel,
// the folder's path goes in its field and "추가" installs it. The asset database rescans: the prefab is in Project under
// Packages/com.test.crate, a scene can place it, and it is read-only (rename and prefab save refused). "Embed" makes it
// the project's own: editable.
#include "Packages/Packages.h"
#include "Scene/Prefab.h"
namespace pkgtest {
std::string panel = "-", installed = "-", project = "-", readonly = "-", instance = "-", embed = "-";
const char* kPrefab = "Packages/com.test.crate/Crate.prefab";
} // namespace pkgtest
void InjectPackagesTest(bdg_engine* e, int frame, float) {
  using namespace pkgtest;
  namespace fs = std::filesystem;
  bdg::EditorModel* m = e->model.get();
  bdg::Widget* dock = e->editor ? e->editor->Find("dock") : nullptr;
  if (!m || !dock || !m->assets) return;
  const fs::path src = fs::temp_directory_path() / "bdg_pkg_editor" / "crate";
  if (frame == 2) {
    std::error_code ec;
    fs::remove_all(src.parent_path(), ec);
    fs::create_directories(src, ec);
    _putenv_s("BDG_PKG_CACHE", bdg::PathToU8(src.parent_path() / "cache").c_str()); // not the user's cache
    m->scene.Create("crate", "Crate", "");
    m->scene.AddComponent("crate", bdg::Transform::StaticType());
    std::ofstream(src / "Crate.prefab", std::ios::binary) << bdg::WritePrefabText(m->scene, "crate");
    std::ofstream(src / "bdgpkg.json", std::ios::binary)
        << R"({"name":"com.test.crate","version":"1.0.0","description":"A crate prefab","engine":">=0.0.1","license":"MIT"})" << "\n";
    bdg::PackagesPanel::Open(*dock); // what Window > 패널 열기 > Package Manager does
  }
  if (frame == 5) { // the field and the button, as a user would
    bdg::Widget* field = e->editor->Find("pkg.spec");
    bdg::Widget* add = e->editor->Find("pkg.add");
    panel = field && add && e->packages.Shown() ? "1" : "0";
    if (field && add && add->onClick) {
      field->text2 = bdg::PathToU8(src);
      add->onClick(*add);
    }
  }
  if (frame == 8) {
    const auto& rows = e->packages.Rows();
    installed = rows.size() == 1 && rows[0] == "com.test.crate 1.0.0" && m->assets->ByPath(kPrefab) ? "1"
                : std::format("0(rows {} asset {} status {})", rows.size(), m->assets->ByPath(kPrefab) != nullptr, e->packages.Status());
    dock->dock->SelectPanel("project");
    m->SelectProjectFolder("Packages/com.test.crate");
  }
  if (frame == 11) {
    project = e->editor->Find(std::string("p.item.") + kPrefab) ? "1" : "0";
    std::string err;
    instance = bdg::InstantiatePrefab(m->scene, kPrefab, "crate1", "", -1, &err) && m->scene.Find("crate1") ? "1" : "0(" + err + ")";
    m->SelectProjectItem(kPrefab);
    const bool renamed = m->RenameProjectItem("Renamed.prefab");
    std::string why;
    const bool saved = bdg::SavePrefabFile(kPrefab, "{}\n", &why);
    readonly = !renamed && !saved && m->assets->ByPath(kPrefab) ? "1" : std::format("0(renamed {} saved {})", renamed, saved);
  }
  if (frame == 13) {
    const bool ok = e->packages.Embed("com.test.crate");
    embed = ok && !bdg::PackageManager::IsReadOnlyAsset(m->assets->Root(), kPrefab) ? "1" : "0(" + e->packages.Status() + ")";
    bdg::PackagesPanel::Open(*dock); // the last frame (BDG_SCREENSHOT) shows the panel
  }
  if (frame == 15) {
    bdg::LogInfo("packages test: panel={} installed={} project={} readonly={} instance={} embed={}", panel, installed, project, readonly, instance, embed);
    _putenv_s("BDG_PKG_CACHE", "");
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_PKG_TEST", InjectPackagesTest, nullptr)

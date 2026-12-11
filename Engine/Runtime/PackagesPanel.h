#pragma once
// The "Package Manager" panel (1.0 package system, Docs/features/packages.md): a tab beside Project, opened from
// Window > 패널 열기 > Package Manager (not in the default layout).
//
//   - top: a field for a folder, .bdgpkg file, git URL (#tag) or name@range, and "추가";
//   - the project's packages from Packages/lock.json (name, version, where from; [embed] for the project's own copy);
//   - for the selected row: "업데이트", "Embed" (copy into the project, editable) and "제거"; "모두 업데이트".
// Every action is the same PackageManager call as `bdg pkg`; afterwards the asset database rescans, so a package's
// prefabs appear in Project under Packages/<name> (read-only until embedded).
#include <functional>
#include <string>
#include <vector>

namespace bdg {
class UIContext;
struct Widget;

class PackagesPanel {
public:
  // projectRoot: the open project's folder ("" = none); changed: after files under Assets changed
  void Install(Widget& dock, std::function<std::string()> projectRoot, std::function<void()> changed);
  static void Open(Widget& dock); // adds the tab beside Project when missing, and selects it
  void Tick(UIContext& ui);
  bool Shown() const;

  // What the buttons do (also the test hooks)
  bool Add(const std::string& spec);
  bool Remove(const std::string& name);
  bool Update(const std::string& name); // "" = every package
  bool Embed(const std::string& name);
  void Select(const std::string& name) { selected_ = name; dirty_ = true; }
  const std::vector<std::string>& Rows() const { return rows_; } // "name version" per package
  const std::string& Status() const { return status_; }

private:
  Widget* panel_ = nullptr;
  Widget* field_ = nullptr;
  Widget* body_ = nullptr;
  std::function<std::string()> root_;
  std::function<void()> changed_;
  std::vector<std::string> rows_;
  std::string selected_, status_, signature_;
  bool dirty_ = true;
  template <class F> bool Act(const char* what, F&& op);
  void Rebuild(UIContext& ui);
};

} // namespace bdg

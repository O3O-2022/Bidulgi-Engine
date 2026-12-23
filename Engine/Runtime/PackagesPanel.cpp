#include "Runtime/PackagesPanel.h"
#include "Core/Log.h"
#include "Packages/Packages.h"
#include "UI/Dock.h"
#include "UI/UI.h"
#include <filesystem>
#include <format>

namespace bdg {
namespace fs = std::filesystem;

void PackagesPanel::Install(Widget& dock, std::function<std::string()> projectRoot, std::function<void()> changed) {
  root_ = std::move(projectRoot);
  changed_ = std::move(changed);
  if (dock.dock) { // known, so a layout saved with the tab open keeps it; menu-only, so other layouts do not gain it
    dock.dock->titles["packages"] = "Package Manager";
    dock.dock->menuOnly.insert("packages");
  }
  auto& p = dock.Add(MakeBox(Axis::Column, 4));
  p.id = "packages";
  p.padT = 6;
  auto bar = [&] {
    auto& b = p.Add(MakeBox(Axis::Row, 6));
    b.height = Length::Px(30);
    b.padL = 8;
    b.padR = 8;
    b.crossAlign = Align::Center;
    return &b;
  };
  Widget* top = bar();
  auto& spec = top->Add(MakeField("pkg.spec", "", ""));
  spec.width = Length::Fill();
  spec.placeholder = "폴더, .bdgpkg 파일, git URL#태그, 이름@범위";
  spec.tooltip = "패키지를 추가합니다 (bdg pkg add와 같음). 예: ../MyProps, https://host/props.git#v1.0.0, com.studio.props@^1.0.0";
  spec.onCommit = [this](Widget& w) { Add(w.text2); };
  auto& add = top->Add(MakeButton("pkg.add", "추가", true));
  add.tooltip = "Packages/manifest.json에 넣고 설치합니다";
  add.onClick = [this](Widget&) {
    if (field_) Add(field_->text2);
  };
  Widget* actions = bar();
  auto button = [&](const char* id, const char* text, const char* tip, std::function<void(Widget&)> click) {
    auto& b = actions->Add(MakeButton(id, text));
    b.tooltip = tip;
    b.onClick = std::move(click);
  };
  button("pkg.update", "업데이트", "고른 패키지를 범위 안의 최신 버전으로 (lock.json 갱신)", [this](Widget&) {
    if (!selected_.empty()) Update(selected_);
  });
  button("pkg.embed", "Embed", "프로젝트 안으로 복사: 편집할 수 있고 git에 커밋됩니다 (임베드)", [this](Widget&) {
    if (!selected_.empty()) Embed(selected_);
  });
  button("pkg.remove", "제거", "manifest.json에서 빼고 설치된 파일을 지웁니다", [this](Widget&) {
    if (!selected_.empty()) Remove(selected_);
  });
  button("pkg.updateAll", "모두 업데이트", "모든 패키지를 범위 안의 최신 버전으로", [this](Widget&) { Update(""); });
  auto& status = p.Add(MakeLabel(""));
  status.id = "pkg.status";
  status.variant = 1;
  status.padL = 10;
  auto& body = p.Add(MakeBox(Axis::Column, 1));
  body.id = "pkg.body";
  panel_ = &p;
  field_ = &spec;
  body_ = &body;
}

void PackagesPanel::Open(Widget& dock) {
  if (!dock.dock) return;
  DockState& d = *dock.dock;
  d.titles["packages"] = "Package Manager";
  if (d.FindLeaf("packages") < 0) {
    int leaf = d.FindLeaf("project");
    if (leaf < 0) leaf = d.FindLeaf("console");
    if (leaf >= 0) d.nodes[leaf].tabs.push_back("packages");
  }
  d.SelectPanel("packages");
}

bool PackagesPanel::Shown() const { return panel_ && !panel_->hidden && panel_->w > 10; }

template <class F> bool PackagesPanel::Act(const char* what, F&& op) {
  const std::string root = root_ ? root_() : std::string();
  if (root.empty()) {
    status_ = "프로젝트를 먼저 여세요";
    dirty_ = true;
    return false;
  }
  PackageManager pm(root);
  const PackageResult r = op(pm);
  if (r.ok) {
    status_ = r.lines.empty() ? std::string(what) : r.lines.back();
    for (const std::string& l : r.lines) LogInfo("packages: {}", l);
  } else {
    status_ = "오류: " + r.error + (r.hint.empty() ? "" : " " + r.hint);
    LogWarn("packages: {} failed: {}", what, status_);
  }
  dirty_ = true;
  signature_.clear();
  if (r.ok && changed_) changed_();
  return r.ok;
}

bool PackagesPanel::Add(const std::string& rawSpec) {
  std::string spec = rawSpec;
  while (!spec.empty() && spec.back() == ' ') spec.pop_back();
  while (!spec.empty() && spec.front() == ' ') spec.erase(spec.begin());
  if (spec.empty()) {
    status_ = "추가할 폴더, git URL 또는 이름@범위를 입력하세요";
    dirty_ = true;
    return false;
  }
  const bool ok = Act("add", [&](PackageManager& pm) { return pm.Add(spec); });
  if (ok && field_) {
    field_->text2.clear();
    field_->cursor = field_->anchor = 0;
  }
  return ok;
}
bool PackagesPanel::Remove(const std::string& name) {
  const bool ok = Act("remove", [&](PackageManager& pm) { return pm.Remove(name); });
  if (ok && selected_ == name) selected_.clear();
  return ok;
}
bool PackagesPanel::Update(const std::string& name) {
  return Act("update", [&](PackageManager& pm) { return pm.Update(name.empty() ? std::vector<std::string>{} : std::vector<std::string>{name}); });
}
bool PackagesPanel::Embed(const std::string& name) {
  return Act("embed", [&](PackageManager& pm) { return pm.Embed(name); });
}

void PackagesPanel::Tick(UIContext& ui) {
  if (!Shown()) return;
  const std::string root = root_ ? root_() : std::string();
  std::error_code ec;
  const auto lock = fs::path(std::u8string((const char8_t*)root.c_str())) / "Packages" / "lock.json";
  const std::string sig = root + "|" + (fs::exists(lock, ec) ? std::to_string(fs::last_write_time(lock, ec).time_since_epoch().count()) : "-");
  if (!dirty_ && sig == signature_) return;
  signature_ = sig;
  dirty_ = false;
  Rebuild(ui);
}

void PackagesPanel::Rebuild(UIContext& ui) {
  if (!body_) return;
  if (Widget* s = ui.Find("pkg.status")) s->text = status_;
  body_->children.clear();
  rows_.clear();
  const std::string root = root_ ? root_() : std::string();
  if (root.empty()) {
    body_->Add(MakeLabel("프로젝트가 열려 있지 않음")).variant = 1;
    return;
  }
  const PackageResult r = PackageManager(root).List();
  if (!r.ok) {
    body_->Add(MakeLabel("오류: " + r.error)).variant = 1;
    return;
  }
  if (r.packages.empty()) {
    auto& l = body_->Add(MakeLabel("패키지 없음 — 위 칸에 폴더나 git URL을 넣고 추가"));
    l.variant = 1;
    l.padL = 10;
  }
  for (const ResolvedPackage& p : r.packages) {
    rows_.push_back(p.name + " " + p.version);
    std::string where = p.spec;
    if (where.size() > 60) where = "…" + where.substr(where.size() - 59);
    auto& row = body_->Add(MakeListRow("pkg.row." + p.name, std::format("{}  {}{}", p.name, p.version, p.embedded ? "  [embed]" : ""), where, 1));
    row.selected = p.name == selected_;
    row.tooltip = std::format("{}{}{}", p.info.description, p.info.license.empty() ? "" : "\n라이선스: " + p.info.license,
                              p.requiredBy.empty() ? "" : "\n필요로 하는 곳: " + [&] {
                                std::string s;
                                for (const std::string& b : p.requiredBy) s += (s.empty() ? "" : ", ") + b;
                                return s;
                              }());
    row.onClick = [this, n = p.name](Widget&) { Select(n); };
  }
}

} // namespace bdg

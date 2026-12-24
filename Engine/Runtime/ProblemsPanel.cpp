#include "Runtime/ProblemsPanel.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Tools/Cli.h"
#include <filesystem>
#include "Runtime/EditorModel.h"
#include "UI/Dock.h"
#include "UI/UI.h"
#include <chrono>
#include <format>

namespace bdg {

void ProblemsPanel::Install(Widget& dock) {
  if (dock.dock) { // known before a saved layout loads: it keeps the tab where it was; an older layout gets it from Tick
    dock.dock->titles["problems"] = "문제";
    dock.dock->menuOnly.insert("problems");
  }
  auto& p = dock.Add(MakeBox(Axis::Column, 0));
  p.id = "problems";
  auto& bar = p.Add(MakeBox(Axis::Row, 6));
  bar.height = Length::Px(30);
  bar.padL = 10;
  bar.padR = 8;
  bar.crossAlign = Align::Center;
  auto& status = bar.Add(MakeLabel(""));
  status.id = "problems.status";
  status.variant = 1;
  status.width = Length::Fill();
  auto& scan = bar.Add(MakeButton("problems.scan", "프로젝트 전체 검사"));
  scan.tooltip = "bdg doctor와 같은 검사를 백그라운드로 돌립니다 (깨진 참조, 에셋 규칙, 안 쓰는 에셋)";
  auto& all = bar.Add(MakeButton("problems.fixall", "모두 고치기"));
  all.tooltip = "확실한 것만 고칩니다 (실행 취소 한 번으로 되돌립니다)";
  auto& body = p.Add(MakeBox(Axis::Column, 0));
  body.id = "problems.body";
  panel_ = &p;
  body_ = &body;
  statusLabel_ = &status;
  fixAll_ = &all;
  scanBtn_ = &scan;
  dirty_ = true;
}

void ProblemsPanel::SetExtra(const std::vector<Problem>& extra, uint64_t revision) {
  if (revision == extraRev_) return;
  extraRev_ = revision, extra_ = extra, dirty_ = true;
  Merge();
}

bool ProblemsPanel::FixAt(EditorModel& model, size_t index) {
  const std::vector<Problem>& ps = all_;
  if (index >= ps.size()) return false;
  std::string note, err;
  const bool ok = FixProblem(ps[index], model.bus, &note, &err);
  status_ = ok ? note : "고치지 못했습니다: " + err;
  if (!ok) LogWarn("problems: {}", err);
  watcher.Invalidate();
  dirty_ = true;
  return ok;
}

size_t ProblemsPanel::FixAll(EditorModel& model) {
  const std::vector<std::string> done = FixAllProblems(watcher.Problems(), model.bus);
  if (done.empty()) status_ = "확실히 고칠 수 있는 문제가 없습니다";
  else {
    status_ = std::format("{}개를 고쳤습니다: ", done.size());
    for (size_t i = 0; i < done.size(); ++i) status_ += (i ? ", " : "") + done[i];
  }
  for (const std::string& d : done) LogInfo("problems: {}", d);
  watcher.Invalidate();
  dirty_ = true;
  return done.size();
}

void ProblemsPanel::Rebuild(EditorModel& model) {
  body_->children.clear();
  const std::vector<Problem>& ps = all_;
  if (ps.empty()) {
    auto& row = body_->Add(MakeBox(Axis::Row, 0));
    row.padL = 10;
    row.padT = 6;
    row.Add(MakeLabel("문제가 없습니다")).variant = 1;
  }
  for (size_t i = 0; i < ps.size(); ++i) {
    const Problem& p = ps[i];
    auto& row = body_->Add(MakeBox(Axis::Row, 10));
    row.padL = 4;
    row.padR = 8;
    row.height = Length::Px(40);
    row.crossAlign = Align::Center;
    // what: a flat button, a click shows the thing
    auto& what = row.Add(MakeButton(std::format("problems.what.{}", i), p.what));
    what.variant = 2;
    what.tooltip = p.kind == "script" || p.kind == "graph" ? "파일을 Project에서 보여 줍니다" : "오브젝트를 고릅니다";
    const std::string kind = p.kind, target = p.target;
    what.onClick = [&model, kind, target](Widget&) {
      if (kind == "script" || kind == "graph") {
        std::string rel = target;
        if (rel.rfind("Assets/", 0) == 0) rel = rel.substr(7);
        model.SelectProjectItem(rel);
      } else if (!target.empty() && model.scene.Find(target)) model.Select(target);
    };
    auto& effect = row.Add(MakeLabel(p.effect));
    effect.variant = 1;
    effect.width = Length::Fill();
    if (!p.fix.empty()) {
      auto& fix = row.Add(MakeButton(std::format("problems.fix.{}", i), p.fix));
      fix.tooltip = p.sure ? "모두 고치기에도 들어갑니다" : "직접 확인하고 누르세요 (모두 고치기에는 안 들어갑니다)";
      fix.onClick = [this, &model, i](Widget&) { FixAt(model, i); };
    }
  }
  if (scanned_ || !scanItems_.empty()) { // the project-wide check, grouped as `bdg doctor` prints it
    auto& head = body_->Add(MakeBox(Axis::Row, 0));
    head.padL = 10, head.padT = 10, head.padB = 2;
    head.Add(MakeLabel("프로젝트 전체 검사: " + scanSummary_)).bold = true;
    std::string section;
    for (size_t i = 0; i < scanItems_.size(); ++i) {
      const ScanItem& it = scanItems_[i];
      if (it.section != section) {
        section = it.section;
        auto& sh = body_->Add(MakeBox(Axis::Row, 0));
        sh.padL = 10, sh.padT = 6;
        sh.Add(MakeLabel(section)).variant = 1;
      }
      auto& row = body_->Add(MakeBox(Axis::Row, 10));
      row.padL = 18, row.padR = 8;
      row.height = Length::Px(28);
      row.crossAlign = Align::Center;
      auto& text = row.Add(MakeLabel(it.text));
      text.width = Length::Fill();
      if (!it.fixKind.empty()) {
        auto& fix = row.Add(MakeButton(std::format("problems.scanfix.{}", i), "고치기"));
        fix.tooltip = "짝 잃은 .meta 파일을 지웁니다";
        fix.onClick = [this, i](Widget&) { FixScanItem(i); };
      }
    }
  }
  fixAll_->onClick = [this, &model](Widget&) { FixAll(model); };
  size_t sure = 0;
  for (const Problem& p : ps) sure += p.sure;
  fixAll_->disabled = sure == 0;
  fixAll_->tooltip = sure ? std::format("확실한 {}개를 고칩니다 (실행 취소 한 번으로 되돌립니다)", sure) : "확실히 고칠 수 있는 문제가 없습니다";
}

void ProblemsPanel::Tick(EditorModel& model, Widget& dock, const std::string& projectRoot, double now) {
  if (!panel_ || !dock.dock) return;
  DockState& d = *dock.dock;
  if (d.FindLeaf("anim.timeline") >= 0) return; // the Animation layout has its own bottom row
  if (d.FindLeaf("problems") < 0) {
    const int leaf = d.FindLeaf("project");
    if (leaf >= 0) {
      d.nodes[leaf].tabs.insert(d.nodes[leaf].tabs.begin(), "problems"); // first in the row, but Project stays in front (the user brings it forward)
      if (d.nodes[leaf].sel == 0) d.nodes[leaf].sel = 1; // a fresh layout keeps Project in front; a saved choice (sel > 0) is left as loaded
    }
  }
  root_ = projectRoot;
  if (scanBtn_) {
    scanBtn_->onClick = [this](Widget&) { StartScan(root_); };
    scanBtn_->disabled = scan_.valid() || projectRoot.empty();
    scanBtn_->text = scan_.valid() ? "검사 중…" : "프로젝트 전체 검사";
  }
  if (scan_.valid() && scan_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) FinishScan();
  if (!model.playing && watcher.Update(model.scene, model.bus.Revision(), model.assets, projectRoot, now)) dirty_ = true;
  if (watcher.runs != shownRuns_) dirty_ = true;
  if (dirty_) Merge();
  const size_t n = all_.size();
  d.titles["problems"] = n ? std::format("문제 {}", n) : "문제";
  if (dirty_ && body_) {
    shownRuns_ = watcher.runs;
    dirty_ = false;
    Rebuild(model);
  }
  statusLabel_->text = !status_.empty() ? status_ : n ? std::format("문제 {}개", n) : "";
}

void ProblemsPanel::StartScan(const std::string& projectRoot) {
  if (scan_.valid() || projectRoot.empty()) return;
  status_ = "프로젝트를 검사하는 중…";
  dirty_ = true;
  scan_ = std::async(std::launch::async, [projectRoot] {
    std::string out, err;
    const int rc = RunCli({"doctor", "--all", "--project", projectRoot}, out, err, PathU8(projectRoot));
    return std::pair<int, std::string>{rc, err.empty() ? out : err};
  });
}

void ProblemsPanel::FinishScan() {
  const auto [rc, text] = scan_.get();
  scanItems_.clear();
  scanSummary_.clear();
  std::string section;
  size_t pos = 0;
  while (pos < text.size()) {
    size_t nl = text.find('\n', pos);
    if (nl == std::string::npos) nl = text.size();
    std::string l = text.substr(pos, nl - pos);
    pos = nl + 1;
    if (!l.empty() && l.back() == '\r') l.pop_back();
    if (l.rfind("[", 0) == 0) {
      const size_t close = l.find(']');
      section = close == std::string::npos ? l : l.substr(1, close - 1);
      if (l.find("이상 없음") != std::string::npos) continue;
      if (l.find("안 쓰는 에셋") != std::string::npos) scanItems_.push_back({section, l.substr(close + 2), "", ""});
    } else if (l.rfind("  경고 ", 0) == 0 || l.rfind("  오류 ", 0) == 0) {
      ScanItem it{section, l.substr(2), "", ""};
      static const std::string orphan = " → 짝 잃은 .meta";
      if (const size_t k = l.find(orphan); k != std::string::npos && l.find("경고 Assets/") != std::string::npos) {
        it.fixKind = "meta";
        it.fixTarget = l.substr(l.find("Assets/") + 7, k - (l.find("Assets/") + 7));
      }
      scanItems_.push_back(std::move(it));
    } else if (l.rfind("결과: ", 0) == 0) scanSummary_ = l.substr(std::string("결과: ").size());
    else if (l.rfind("오류", 0) == 0 || l.rfind("실패", 0) == 0) scanSummary_ = l;
  }
  if (scanSummary_.empty()) scanSummary_ = rc ? "검사를 끝내지 못했습니다" : "이상 없음";
  scanned_ = true;
  status_ = "프로젝트 전체 검사: " + scanSummary_;
  dirty_ = true;
}

bool ProblemsPanel::FixScanItem(size_t index) {
  if (index >= scanItems_.size() || scanItems_[index].fixKind != "meta" || root_.empty()) return false;
  std::error_code ec;
  const std::filesystem::path f = PathU8(root_) / "Assets" / PathU8(scanItems_[index].fixTarget);
  const bool ok = f.extension() == ".meta" && std::filesystem::remove(f, ec);
  status_ = ok ? "짝 잃은 .meta를 지웠습니다: " + scanItems_[index].fixTarget : "고치지 못했습니다: " + scanItems_[index].fixTarget;
  if (ok) StartScan(root_);
  dirty_ = true;
  return ok;
}

} // namespace bdg

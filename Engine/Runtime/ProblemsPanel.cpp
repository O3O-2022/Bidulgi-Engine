#include "Runtime/ProblemsPanel.h"
#include "Core/Log.h"
#include "Runtime/EditorModel.h"
#include "UI/Dock.h"
#include "UI/UI.h"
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
  auto& all = bar.Add(MakeButton("problems.fixall", "모두 고치기"));
  all.tooltip = "확실한 것만 고칩니다 (실행 취소 한 번으로 되돌립니다)";
  auto& body = p.Add(MakeBox(Axis::Column, 0));
  body.id = "problems.body";
  panel_ = &p;
  body_ = &body;
  statusLabel_ = &status;
  fixAll_ = &all;
  dirty_ = true;
}

bool ProblemsPanel::FixAt(EditorModel& model, size_t index) {
  const std::vector<Problem>& ps = watcher.Problems();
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
  const std::vector<Problem>& ps = watcher.Problems();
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
  if (!model.playing && watcher.Update(model.scene, model.bus.Revision(), model.assets, projectRoot, now)) dirty_ = true;
  if (watcher.runs != shownRuns_) dirty_ = true;
  const size_t n = watcher.Problems().size();
  d.titles["problems"] = n ? std::format("문제 {}", n) : "문제";
  if (dirty_ && body_) {
    shownRuns_ = watcher.runs;
    dirty_ = false;
    Rebuild(model);
  }
  statusLabel_->text = !status_.empty() ? status_ : n ? std::format("문제 {}개", n) : "";
}

} // namespace bdg

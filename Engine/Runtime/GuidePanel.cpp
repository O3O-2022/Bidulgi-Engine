#include "Runtime/GuidePanel.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Runtime/Tutorial.h"
#include "UI/Dock.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <format>

namespace bdg {
namespace {
// Word wrap at spaces (Korean sentences have spaces between words).
std::vector<std::string> WrapWords(UIContext& ui, float size, const std::string& text, float maxW) {
  std::vector<std::string> lines;
  std::string line;
  size_t i = 0;
  while (i < text.size()) {
    const size_t sp = text.find(' ', i);
    const std::string word = text.substr(i, sp == std::string::npos ? std::string::npos : sp - i);
    const std::string tryLine = line.empty() ? word : line + " " + word;
    if (!line.empty() && ui.Measure(size, tryLine) > maxW) {
      lines.push_back(line);
      line = word;
    } else line = tryLine;
    if (sp == std::string::npos) break;
    i = sp + 1;
  }
  if (!line.empty()) lines.push_back(line);
  return lines;
}
}

void GuidePanel::Install(Widget& dock) {
  auto& p = dock.Add(MakeBox(Axis::Column, 6));
  p.id = "guide";
  p.padL = 14, p.padR = 14, p.padT = 14, p.padB = 12;
  auto& top = p.Add(MakeBox(Axis::Row, 6)); // the close button sits up here: at the bottom it is out of reach in a small window
  top.crossAlign = Align::Center;
  auto& title = top.Add(MakeLabel("첫 게임 만들기"));
  title.id = "guide.title";
  title.fontSize = 17;
  title.bold = true;
  title.width = Length::Fill();
  auto& close = top.Add(MakeButton("guide.close", "×")); // (a short label: the panel is 170 units wide in a small window)
  close.tooltip = "가이드 닫기: Help 메뉴의 가이드로 다시 열 수 있습니다";
  auto& progress = p.Add(MakeLabel(""));
  progress.id = "guide.progress";
  progress.variant = 1;
  auto& bar = p.Add(MakeCustom("guide.bar", [this](Widget& w, UIContext& ui) {
    const Theme& t = ui.Tokens();
    ui.Batch().Rect(w.x, w.y, w.w, w.h, t.C("sunk"), w.h * 0.5f);
    const float f = std::clamp(bar_, 0.f, 1.f);
    if (f > 0) ui.Batch().Rect(w.x, w.y, w.w * f, w.h, t.C("fg"), w.h * 0.5f);
  }));
  bar.height = Length::Px(3);
  bar.width = Length::Fill();
  p.Add(MakeBox(Axis::Column)).height = Length::Px(6);
  auto& steps = p.Add(MakeBox(Axis::Column, 2));
  steps.id = "guide.steps";
  p.Add(MakeBox(Axis::Column)).height = Length::Fill();
  auto& status = p.Add(MakeLabel(""));
  status.id = "guide.status";
  status.variant = 1;
  panel_ = &p;
  steps_ = &steps;
  progress_ = &progress;
  statusLabel_ = &status;
  if (dock.dock) {
    dock.dock->titles["guide"] = "가이드";
    dock.dock->menuOnly.insert("guide"); // a saved layout gets it only from Tick (when the guide is open)
  }
}

bool GuidePanel::Do(Tutorial& tutorial, EditorModel& model, const std::string& assetsDir) {
  if (tutorial.step >= Tutorial::Steps().size()) return false;
  std::string note, err;
  const bool ok = tutorial.DoStep(tutorial.step, model.scene, model.bus, assetsDir, &note, &err);
  status_ = ok ? note : "하지 못했습니다: " + err;
  tutorial.pointing = -1;
  return ok;
}

void GuidePanel::Rebuild(Tutorial& tutorial, EditorModel& model, const std::string& assetsDir) {
  steps_->children.clear();
  body_ = nullptr;
  const auto& all = Tutorial::Steps();
  for (size_t i = 0; i < all.size(); ++i) {
    const bool done = i < tutorial.done.size() && tutorial.done[i];
    const bool open = i == tutorial.step;
    auto& row = steps_->Add(MakeBox(Axis::Column, 6));
    row.padT = 6, row.padB = 6;
    auto& head = row.Add(MakeLabel(std::format("{}   {}", done ? "✓" : std::to_string(i + 1), all[i].title)));
    head.id = std::format("guide.step.{}", i);
    if (done) head.variant = 1;
    if (open) head.bold = true;
    if (!open) continue;
    // the buttons come first: in a small window the step's text is long and they would be scrolled out of sight
    auto& buttons = row.Add(MakeBox(Axis::Row, 6));
    buttons.wrap = true;
    auto& show = buttons.Add(MakeButton("guide.show", "위치 보기"));
    show.tooltip = "눌러야 할 곳에 테두리와 말풍선을 띄웁니다";
    show.onClick = [&tutorial, i](Widget&) { tutorial.Point((int)i); };
    auto& doIt = buttons.Add(MakeButton("guide.do", "대신 해 줘"));
    doIt.tooltip = i == 5 ? "빌드를 시작합니다" : "이 단계를 명령으로 합니다 (실행 취소 한 번으로 되돌립니다)";
    doIt.onClick = [this, &tutorial, &model, assetsDir](Widget&) { Do(tutorial, model, assetsDir); };
    auto& body = row.Add(MakeCustom("guide.body", [text = std::string(all[i].body)](Widget& w, UIContext& ui) {
      const Theme& t = ui.Tokens();
      const float size = t.FontSize("body", 13), lineH = size * 1.5f;
      float y = w.y;
      for (const std::string& l : WrapWords(ui, size, text, w.w)) {
        ui.Text(w.x, y, size, t.C("fg-dim"), l);
        y += lineH;
      }
    }));
    body.width = Length::Fill();
    body.padT = 4;
    body.text = all[i].body;
    body_ = &body;
  }
  if (tutorial.finished) {
    auto& end = steps_->Add(MakeLabel("다 만들었습니다! ▶ 플레이로 해 보세요."));
    end.id = "guide.end";
    end.padT = 8;
  }
}

void GuidePanel::Tick(Tutorial& tutorial, EditorModel& model, Widget& dock, UIContext& ui, const std::string& assetsDir) {
  if (!panel_ || !dock.dock) return;
  DockState& d = *dock.dock;
  if (d.FindLeaf("anim.timeline") >= 0) return; // the Animation layout
  const int leaf = d.FindLeaf("guide");
  if (tutorial.active && leaf < 0) { // opened: first tab of the Hierarchy's group, shown
    const int h = d.FindLeaf("hierarchy");
    if (h >= 0) {
      d.nodes[h].tabs.insert(d.nodes[h].tabs.begin(), "guide");
      d.SelectPanel("guide");
    }
  } else if (!tutorial.active && leaf >= 0) { // closed: the tab goes
    DockNode& n = d.nodes[leaf];
    std::erase(n.tabs, std::string("guide"));
    n.sel = std::clamp(n.sel, 0, std::max(0, (int)n.tabs.size() - 1));
    panel_->hidden = true;
  }
  if (!tutorial.active) return;
  if (tutorial.step != shownStep_ || tutorial.doneCount != shownDone_ || !steps_->children.size()) {
    shownStep_ = tutorial.step;
    shownDone_ = tutorial.doneCount;
    Rebuild(tutorial, model, assetsDir);
  }
  const size_t n = Tutorial::Steps().size();
  progress_->text = std::format("{}개 중 {}개 완료", n, tutorial.doneCount);
  bar_ = n ? (float)tutorial.doneCount / (float)n : 0.f;
  if (body_ && body_->w > 0) { // the open step's text: as tall as its lines at this width
    const Theme& t = ui.Tokens();
    const float size = t.FontSize("body", 13);
    body_->height = Length::Px(std::max<size_t>(1, WrapWords(ui, size, body_->text, body_->w).size()) * size * 1.5f);
  }
  statusLabel_->text = status_;
  if (Widget* close = ui.Find("guide.close"); close && !close->onClick)
    close->onClick = [&tutorial](Widget&) { tutorial.Skip(); };
}

} // namespace bdg

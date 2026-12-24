#pragma once
// The Console and Build Log panels (UI review B3 / U4): the real log, not sample lines.
//
//   - Lines come from the log history (Core/Log: the last 2000, any thread). The Build Log shows the lines written
//     while building (channel "build"); the Console shows all.
//   - Toolbar (widgets made in Screens.cpp, ids "<prefix>.*"): search box, 정보 / 경고 / 오류 toggles with their
//     counts, 지우기 (hides what is there now), 자동 스크롤 (follows new lines; scrolling up turns it off, scrolling
//     to the end turns it on).
//   - List ("<prefix>.list"): one row per line (size-row high, code type), errors on a faint red band, a scroll bar.
//     Wheel scrolls, a click selects, a double-click on a line naming "file.ext:line" opens that file, right-click:
//     복사 / 모두 복사 (the shown lines). Identical messages collapse into one row with a count badge ("묶기" toggles it);
//     a click on an error jumps to its source: "file.cs:12" / "quest.lua:12:" open in the configured editor (BDG_EDITOR, e.g.
//     "code --goto {path}:{line}", else the system's), a line naming a Graph node opens the Graph editor on it.
#include "Core/Log.h"
#include "Platform/Window.h"
#include <functional>
#include <string>
#include <vector>

namespace bdg {
class UIContext;
struct Widget;

class ConsoleView {
public:
  std::string prefix;  // widget ids: "console" / "buildlog"
  std::string channel; // "" = every line, else only that channel's
  std::string emptyText = "로그가 없습니다";
  // Opens a file at a line (double-click). Set by the editor; it decides how (the system's editor, or a log line in
  // automated runs).
  std::function<void(const std::string& path, int line)> open;
  // Turns the name found in a line into a file on disk ("" = not found): absolute, or under the project.
  std::function<std::string(const std::string& name)> resolve;
  // A line that names a Graph node ("graph Menus.graph on hero: node dmg (Health.Damage): ...", "graph X.graph: node broken: ..."):
  // opens that graph in the Graph editor with the node selected. Set by the editor.
  std::function<void(const std::string& graph, const std::string& node)> openGraphNode;
  // Right-click > "AI에게 설명": the line's text (set by the editor: it adds the source lines and asks the AI panel).
  std::function<void(const std::string& text)> explain;

  void Bind(UIContext& ui);                 // the toolbar's buttons and search box
  void Sync(UIContext& ui);                 // new log lines; the toolbar's counts and states
  void HandleEvents(std::vector<InputEvent>& events, UIContext& ui); // the list's mouse (before the UI's own)
  void Draw(Widget& list, UIContext& ui);

  // Test hooks
  std::vector<std::string> ShownTexts() const;
  bool RowRect(size_t shownIndex, float& x, float& y, float& w, float& h) const; // of the last Draw
  bool Following() const { return follow_; }
  float Scroll() const { return scroll_; }
  void ScrollTo(size_t shownIndex) { scroll_ = (float)shownIndex; follow_ = false; } // puts that row at the top of the list (tests, jumps)
  static bool FindSource(const std::string& text, std::string& name, int& line); // "Scripts/A.cs:12" in a line
  static bool FindGraphNode(const std::string& text, std::string& graph, std::string& node);
  // Errors logged after `seq` (a Play session's start) and a jump to the first of them: it is selected in the list and
  // its source / Graph node opens (the Game view's red toast).
  int ErrorsSince(uint64_t seq) const;
  bool JumpToFirstError(uint64_t seq);
  bool Collapsed() const { return collapse_; }
  std::vector<int> ShownCounts() const { return shownCount_; } // how many identical lines each shown row stands for

private:
  std::vector<LogLine> lines_; // this view's channel, oldest first
  uint64_t last_ = 0, clearedAt_ = 0, selected_ = 0, lastClickSeq_ = 0;
  double lastClick_ = 0;
  bool show_[3] = {true, true, true}; // info, warn, error
  bool follow_ = true;
  bool collapse_ = true;       // identical messages (same level and text) are one row with a count badge
  std::vector<int> shownCount_; // parallel to shown_
  std::string filter_;
  std::vector<size_t> shown_; // indices into lines_ after the toggles, the search and 지우기
  float scroll_ = 0;          // first shown row (fractional while scrolling)
  float listX_ = 0, listY_ = 0, listW_ = 0, listH_ = 0, rowH_ = 22;
  bool listVisible_ = false;
  int counts_[3] = {0, 0, 0};

  void Refilter();
  float MaxScroll() const;
  size_t RowAt(float y) const; // index into shown_, or npos
  void OpenLine(const LogLine& l);
};
} // namespace bdg

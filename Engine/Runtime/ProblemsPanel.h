#pragma once
// The Problems tab (UX-2, Docs/features/problems.md): beside Console, "문제 N". One row per problem: what is wrong
// (a click selects the object or the file), what that does, and its fix button; "모두 고치기" applies the sure fixes.
// The checks run in ProblemWatcher (a few objects a frame); this file only shows them. Built from the shared widgets.
#include "Runtime/Problems.h"
#include <future>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class UIContext;
struct Widget;

class ProblemsPanel {
public:
  void Install(Widget& dock);
  // Once a frame (editor window): runs the watcher, puts the tab beside Console, rebuilds the rows when they changed.
  void Tick(EditorModel& model, Widget& dock, const std::string& projectRoot, double now);
  const std::vector<Problem>& Problems() const { return all_; } // the watcher's, then the extra ones
  void SetExtra(const std::vector<Problem>& extra, uint64_t revision); // rows from the project's Python validators
  bool FixAt(EditorModel& model, size_t index); // the row's button (also for tests)
  size_t FixAll(EditorModel& model);            // the toolbar button: how many fixes were made
  const std::string& Status() const { return status_; }
  // "프로젝트 전체 검사": the same checks as `bdg doctor` (RunCli, so the editor and the CLI cannot disagree) on a worker thread;
  // the result is listed under the scene problems, grouped as in the CLI, with a fix button where one is safe (a stray .meta).
  struct ScanItem { std::string section, text, fixKind, fixTarget; };
  void StartScan(const std::string& projectRoot);
  bool Scanning() const { return scan_.valid(); }
  bool Scanned() const { return scanned_; }
  const std::vector<ScanItem>& ScanItems() const { return scanItems_; }
  const std::string& ScanSummary() const { return scanSummary_; }
  bool FixScanItem(size_t index); // the row's button; rescans afterwards

  ProblemWatcher watcher;

private:
  void Rebuild(EditorModel& model);
  void Merge() { all_ = watcher.Problems(), all_.insert(all_.end(), extra_.begin(), extra_.end()); }
  std::vector<Problem> extra_, all_;
  uint64_t extraRev_ = 0;
  Widget* panel_ = nullptr;
  Widget* body_ = nullptr;
  Widget* statusLabel_ = nullptr;
  Widget* fixAll_ = nullptr;
  std::string status_;
  void FinishScan();
  std::future<std::pair<int, std::string>> scan_;
  std::vector<ScanItem> scanItems_;
  std::string scanSummary_, root_;
  bool scanned_ = false;
  Widget* scanBtn_ = nullptr;
  bool dirty_ = true;
  int shownRuns_ = -1;
};

} // namespace bdg

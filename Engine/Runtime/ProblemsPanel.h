#pragma once
// The Problems tab (UX-2, Docs/features/problems.md): beside Console, "문제 N". One row per problem: what is wrong
// (a click selects the object or the file), what that does, and its fix button; "모두 고치기" applies the sure fixes.
// The checks run in ProblemWatcher (a few objects a frame); this file only shows them. Built from the shared widgets.
#include "Runtime/Problems.h"
#include <string>

namespace bdg {
class EditorModel;
class UIContext;
struct Widget;

class ProblemsPanel {
public:
  void Install(Widget& dock);
  // Once a frame (editor window): runs the watcher, puts the tab beside Console, rebuilds the rows when they changed.
  void Tick(EditorModel& model, Widget& dock, const std::string& projectRoot, double now);
  const std::vector<Problem>& Problems() const { return watcher.Problems(); }
  bool FixAt(EditorModel& model, size_t index); // the row's button (also for tests)
  size_t FixAll(EditorModel& model);            // the toolbar button: how many fixes were made
  const std::string& Status() const { return status_; }

  ProblemWatcher watcher;

private:
  void Rebuild(EditorModel& model);
  Widget* panel_ = nullptr;
  Widget* body_ = nullptr;
  Widget* statusLabel_ = nullptr;
  Widget* fixAll_ = nullptr;
  std::string status_;
  bool dirty_ = true;
  int shownRuns_ = -1;
};

} // namespace bdg

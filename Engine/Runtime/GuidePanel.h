#pragma once
// The 가이드 tab (UX-2, Docs/features/guide.md): the left tab beside Hierarchy that shows the Tutorial's six steps —
// done ones ticked, the first one not done open with what to do, 위치 보기 and 대신 해 줘 — and 가이드 닫기. Built from
// the shared widgets; the steps themselves (what counts as done, what 대신 해 줘 does) are in Tutorial.
#include <string>

namespace bdg {
class EditorModel;
class Tutorial;
class UIContext;
struct Widget;

class GuidePanel {
public:
  void Install(Widget& dock);
  // Once a frame (editor window): the tab comes and goes with tutorial.active, the rows follow the steps.
  void Tick(Tutorial& tutorial, EditorModel& model, Widget& dock, UIContext& ui, const std::string& assetsDir);
  bool Do(Tutorial& tutorial, EditorModel& model, const std::string& assetsDir); // 대신 해 줘 on the open step (also for tests)
  const std::string& Status() const { return status_; }

private:
  void Rebuild(Tutorial& tutorial, EditorModel& model, const std::string& assetsDir);
  Widget* panel_ = nullptr;
  Widget* steps_ = nullptr;
  Widget* progress_ = nullptr;
  Widget* statusLabel_ = nullptr;
  Widget* body_ = nullptr; // the open step's text (wrapped to the panel's width)
  std::string status_;
  size_t shownStep_ = (size_t)-1, shownDone_ = (size_t)-1;
  float bar_ = 0; // the progress bar (done / all)
};

} // namespace bdg

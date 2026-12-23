#pragma once
// GX-1 the "실행 기록" tab (Docs/features/graph-debug.md): beside Console. While playing it shows which object's graph
// is watched (the selected one if it has a GraphBehaviour, else the first), the frames the trace kept (newest first),
// and for the picked frame the nodes run and the values that flowed; a held breakpoint shows where and why, with
// 한 노드 (F10) and 계속 (F5). The graph editor reads Viewing() to draw that frame's values. Built from shared widgets.
#include <functional>
#include <string>

namespace bdg {
class EditorModel;
class GraphRunner;
class GraphTrace;
struct GraphTraceFrame;
struct Widget;

class GraphHistoryPanel {
public:
  void Install(Widget& dock);
  // Once a frame: picks the watched object, puts the tab beside Console (and shows it at a breakpoint), refreshes.
  void Tick(EditorModel& model, GraphRunner& runner, GraphTrace& trace, Widget& dock, double now);
  void Watch(EditorModel& model, GraphTrace& trace, const std::string& object); // also the "선택한 오브젝트 보기" button
  void Pick(int frame) { viewing_ = frame; dirty_ = true; } // a row; -1 = follow the newest
  int Viewing() const { return viewing_; }
  const GraphTraceFrame* Shown(const GraphTrace& trace) const;
  const std::string& Status() const { return status_; }

  std::function<void()> step, resume; // F10 / F5 (the editor runs the node or the game)

private:
  void Rebuild(EditorModel& model, GraphRunner& runner, GraphTrace& trace);
  Widget* panel_ = nullptr;
  Widget* watch_ = nullptr;
  Widget* stop_ = nullptr;
  Widget* stopRow_ = nullptr;
  Widget* list_ = nullptr;
  Widget* detail_ = nullptr;
  Widget* pick_ = nullptr;
  Widget* stepBtn_ = nullptr;
  Widget* contBtn_ = nullptr;
  std::string status_;
  int viewing_ = -1, shownFrame_ = -2, offset_ = 0;
  size_t shownHeld_ = 0;
  bool dirty_ = true, wasPlaying_ = false;
  double built_ = 0;
};

} // namespace bdg

#pragma once
// GX-3: the "문장으로 보기" tab (Docs/features/graph-sentences.md), at the bottom beside Console. It shows the open graph as
// sentences (Graph/GraphText.h). A chip is a value, a variable or a comparison kind: a click edits it where it stands (a value
// or variable name is typed, a kind is picked from a menu) and the same node edit the graph editor makes is applied, so the
// graph changes with it; a "그래프에서 보기" link and a click on a line show the node in the graph.
#include "Graph/GraphText.h"
#include "Platform/Window.h"
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class GraphEditor;
class UIContext;
struct Widget;

class GraphSentencePanel {
public:
  void Install(Widget& dock);
  void Tick(Widget& dock);                                                      // puts the tab beside Console (older layouts)
  void HandleEvents(std::vector<InputEvent>& events, UIContext& ui, EditorModel* model, GraphEditor& graph);
  void Draw(Widget& list, UIContext& ui, EditorModel* model, GraphEditor& graph);

  // Test hooks (UI units, the last Draw)
  int LineCount() const { return (int)lines_.size(); }
  std::string LineText(int i) const { return i >= 0 && i < (int)lines_.size() ? SentenceText(lines_[(size_t)i]) : std::string(); }
  bool ChipPos(const std::string& node, const std::string& pin, SentenceSeg::Kind kind, float& x, float& y) const; // a chip's centre
  void ScrollTo(float y) { scroll_ = y; } // (clamped at the next Draw)
  bool Editing() const { return editing_; }
  const std::string& EditText() const { return text_; }
  int LinkCount() const; // "그래프에서 보기" links shown

private:
  struct Chip { float x, y, w, h; int line, seg; };
  void StartEdit(int line, int seg);
  void Commit(EditorModel* model, GraphEditor& graph);
  std::vector<SentenceLine> lines_;
  std::vector<Chip> chips_;
  std::vector<float> lineY_, lineH_; // each line's top and height (UI units, last Draw; a long line wraps to more rows)
  float x_ = 0, y_ = 0, w_ = 0, h_ = 0, scroll_ = 0, content_ = 0;
  uint64_t rev_ = ~0ull;
  std::string doc_;
  bool editing_ = false;
  int editLine_ = -1, editSeg_ = -1;
  std::string text_;
  float mouseX_ = -1, mouseY_ = -1;
};

} // namespace bdg

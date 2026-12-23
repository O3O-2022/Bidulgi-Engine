#pragma once
// Graph editor (queue 5-2): the "Graph" workspace tab shows a .graph file as nodes and wires in the centre panel.
//
//   - Canvas: wheel zooms around the pointer, middle drag (or right drag, or Space + drag) pans, F / "맞추기" fits.
//   - Select: click a node, Ctrl / Shift adds, drag on the empty canvas draws a box, Ctrl+A all, Delete removes.
//   - Move: drag a node (all selected move together); one undo step per drag.
//   - Wires: drag from a right-hand dot (exec triangle or value dot) to a left-hand one. A value wire is just an input
//     whose text is the node's id ("dist" / "dist.pin"); an exec wire is the target's "after". Drag from a connected
//     left-hand dot to take the wire off or move it.
//   - Add: right-click the canvas: a node list with a search box (every built-in node and every reflected function).
//   - Edit an input: click its value, type, Enter (Esc cancels). Expressions: see Graph/Graph.h.
//   - A node that does not check out is red and says why; the rest still opens and runs (load safety, 5-1b).
//   - Every change is a "graph" command on the command bus: Ctrl+Z / Ctrl+Y, the History panel, the log. Save writes the file.
#include "Graph/GraphDoc.h"
#include "Graph/GraphRoute.h"
#include "Platform/Window.h"
#include "Scene/GraphLibrary.h"
#include <map>
#include <set>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class UIContext;
struct Widget;

class GraphEditor {
public:
  float zoom = 1;
  float panX = 0, panY = 0; // graph origin in the view (UI units)

  // Opens the graph asset `assetPath` (relative to the project's Assets, as the Project panel names it); create = a
  // missing or empty file becomes a new graph. false: it could not be read.
  bool Open(EditorModel& model, const std::string& assetPath, bool create = false);
  bool Save(EditorModel& model);
  // Opens the graph (an asset path or a file name) if another is open, selects the node and brings it into view; false: not found.
  bool FocusNode(EditorModel& model, const std::string& graph, const std::string& node);
  bool Dirty() const;
  const std::string& DocKey() const { return doc_; }
  GraphDoc* Doc() const { return doc_.empty() ? nullptr : GraphDocs::Instance().Get(doc_); }

  void HandleEvents(std::vector<InputEvent>& events, const Widget& view, EditorModel& model, UIContext& ui);
  void Draw(Widget& view, UIContext& ui, EditorModel& model);
  bool Animating() const { return false; }

  // What the pointer does is the same as the keys: these are what menus and tests call.
  // returns the new node's id; linkNode / linkPin: an input of that node that reads the new node (one undo step with the add)
  std::string AddNode(EditorModel& model, const std::string& op, float gx, float gy, const std::string& linkNode = {}, const std::string& linkPin = {});
  void DeleteSelected(EditorModel& model);
  void Arrange(EditorModel& model);                      // layers by exec depth; value nodes left of their reader
  void Fit(const Widget& view);
  bool fitPending_ = false; // 보기 > 화면에 맞추기 from the context menu, done on the next event pass
  bool SetInput(EditorModel& model, const std::string& id, const std::string& pin, const std::string& text);
  bool Connect(EditorModel& model, const std::string& from, const std::string& fromPin, const std::string& to, const std::string& toPin);
  bool ConnectExec(EditorModel& model, const std::string& from, const std::string& fromPin, const std::string& to);
  // boolOnly: only nodes with a bool output (a wire let go of a bool input on the empty canvas); link: where the new node plugs in
  void OpenAddMenu(UIContext& ui, EditorModel& model, float x, float y, bool boolOnly = false, const std::string& linkNode = {}, const std::string& linkPin = {});
  void OpenFileMenu(UIContext& ui, EditorModel& model, float x, float y);

  // Test hooks (UI units, the last Draw)
  bool NodeRect(const std::string& id, float& x, float& y, float& w, float& h) const;
  // kind: "in" (value in), "out" (value out), "exec-in", "exec-out" (pin = "then" / "true" / ...)
  bool PinPos(const std::string& id, const std::string& pin, const std::string& kind, float& x, float& y) const;
  bool FieldPos(const std::string& id, const std::string& pin, float& x, float& y) const; // the input's value box
  bool ControlCenter(const std::string& name, float& x, float& y) const;                   // "file", "save", "arrange", "fit"
  const std::set<std::string>& Selected() const { return selected_; }
  bool Editing() const { return edit_.active; }
  int VisibleNodes() const { return (int)vis_.size(); }
  int WireCount() const { return wires_; }
  int ErrorNodes() const;
  // Wires: routed once per change (Graph/GraphRoute: no two share a vertical run). dstPin "" = the exec wire into dst.
  int RouteCount() const { return (int)routes_.size(); }
  bool WireInfo(const std::string& dst, const std::string& dstPin, float& verticalX, float& midX, float& midY) const; // screen units
  std::string HoverWire() const; // "src->dst" of the wire under the pointer, "" = none
  const std::set<std::string>& HoverNodes() const { return hoverNodes_; } // nodes outlined by the hover (a wire's two ends)
  int HotWires() const;                                                     // wires drawn highlighted by the hover

private:
  struct Spec {
    std::string title, info; // info: the event's values ("dt  time"), shown dimmed
    int kind = 2;            // 0 event, 1 flow, 2 function, 3 value
    bool execIn = false, plus = false, compact = false; // compact: an operator node (small, the symbol in the middle)
    std::string symbol;
    std::vector<std::string> execOut, in, out;
  };
  struct NL { // one visible node, in UI units
    const GraphNode* node;
    const Spec* spec;
    float x, y, w, h;
    int rows;
  };
  struct Control { std::string name; float x, y, w, h; };
  struct Route {
    std::string src, srcPin, dst, dstPin; // dstPin "" = exec
    WirePath path;                        // graph units
  };
  enum class Drag { None, Pan, Nodes, Box, Wire };
  enum class PartKind { None, Body, Header, InDot, InField, OutDot, ExecIn, ExecOut, Plus };
  struct Hit { PartKind kind = PartKind::None; std::string node, pin; };
  struct Edit { bool active = false; std::string node, pin, text; };

  const Spec& SpecOf(const GraphNode& n);
  void Layout(const Widget& view);
  Hit HitTest(float x, float y) const;
  bool PinScreen(const NL& l, const std::string& pin, PartKind kind, float& x, float& y) const;
  void ApplyEdits(EditorModel& model, const std::string& label, const std::vector<std::pair<std::string, std::string>>& edits, int index = -1);
  void Commit(EditorModel& model);
  std::string NewId(const std::string& base) const;
  void Refresh();
  void RebuildRoutes();
  bool PinGraph(const GraphNode& n, const Spec& s, PartKind kind, const std::string& pin, float& x, float& y) const; // graph units
  float NodeHeight(const Spec& s, const GraphNode& n) const;                                                         // graph units
  bool PinIsBool(const std::string& node, const std::string& pin);

  std::string doc_;
  uint64_t seenRev_ = ~0ull;
  std::vector<GraphNodeDesc> lib_;
  std::map<std::string, Spec> specs_; // by node id, cleared when the document changes
  std::vector<NL> vis_;
  std::vector<Control> controls_;
  std::set<std::string> selected_;
  Drag drag_ = Drag::None;
  float mouseX_ = 0, mouseY_ = 0, downX_ = 0, downY_ = 0;
  float dragDx_ = 0, dragDy_ = 0; // graph units, while moving nodes
  bool spaceHeld_ = false, rightPan_ = false;
  Hit wireFrom_;                 // where a wire drag started (an output pin)
  Hit wireDetach_;               // the left-hand pin it was picked up from (removed when dropped)
  Edit edit_;
  float viewX_ = 0, viewY_ = 0, viewW_ = 0, viewH_ = 0;
  int wires_ = 0;
  std::string tipText_;
  bool fitted_ = false;
  std::string error_; // a failed open / save, shown in the toolbar
  std::vector<Route> routes_;
  bool routesDirty_ = true;
  int hoverRoute_ = -1;
  std::set<std::string> hoverNodes_, hotRoutes_; // hotRoutes_: "src|srcPin|dst|dstPin" keys drawn bright
  std::string hoverWire_;
};

} // namespace bdg

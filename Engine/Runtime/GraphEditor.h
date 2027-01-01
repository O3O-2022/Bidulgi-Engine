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
//   - Colours (design A, the user's pick): node bodies stay grey; pins and wires carry the colour of what flows (exec white,
//     number teal, bool coral, vector gold, text violet, object blue, unknown grey).
//   - GX-1b, while playing (Docs/features/graph-debug.md): the exec lines the watched object ran in the shown frame are
//     thick, the ones it did not take grey; data wires carry their value in a chip; a red dot is a breakpoint (F9, or a
//     click on a node's top-left corner); where the game stopped gets a "여기서 멈춤" note with why; "보는 중" picks which
//     object (of those using this graph) is watched; 한 노드 (F10) / 계속 (F5) in the toolbar when stopped.
//   - Notes (op "Note"): C (or the add menu) puts one around the selected nodes; dragging its title moves what is inside,
//     its corner resizes it, a click on the title of a selected note renames it.
#include "Graph/GraphDoc.h"
#include "Graph/GraphRoute.h"
#include "Platform/Window.h"
#include "Core/Math.h"
#include "Scene/GraphLibrary.h"
#include <functional>
#include "RHI/RHI.h"
#include <array>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class Batch2D;
class GraphHistoryPanel;
class GraphRunner;
class GraphTrace;
class Theme;
class UIContext;
struct GraphTraceFrame;
struct DockState;
struct Widget;

class GraphEditor {
public:
  // The workspace around the canvas (GraphEditorDetails.cpp)
  static std::shared_ptr<DockState> MakeLayout(const DockState& level);
  void InstallPanel(Widget& dock);                                                    // the "graph.details" panel
  void Tick(EditorModel& model, UIContext& ui, DockState& dock, bool active);         // keeps Details on what is picked
  std::string AddVariable(EditorModel& model);                                        // "var", a float, and picks it
  bool SetVariable(EditorModel& model, const std::string& name, const std::string& type, const std::string& defaultJson); // one undo step
  bool DeleteVariable(EditorModel& model, const std::string& name);                   // false while nodes use it
  bool RenameVariable(EditorModel& model, const std::string& from, const std::string& to); // with every node and expression that reads it; one undo step
  int DetailsClashes(const UIContext& ui) const; // Details lines wider than the panel (0; test hook)
  std::vector<std::string> VariableUsers(const std::string& name) const;
  std::string AddVariableNode(EditorModel& model, const std::string& name, bool set, float gx, float gy); // Get / Set
  const std::string& SelectedVariable() const { return selectedVar_; }
  // Functions (GraphEditorFunctions.cpp): the canvas shows one function's nodes at a time ("" = the event graph)
  const std::string& Function() const { return fn_; }
  void EnterFunction(const std::string& name);
  std::string CreateFunction(EditorModel& model, const std::string& wanted = {}); // with its Entry and Return; opens it
  bool RenameFunction(EditorModel& model, const std::string& from, const std::string& to);
  bool DeleteFunction(EditorModel& model, const std::string& name); // false while something calls it
  size_t CallsOf(const std::string& name) const;
  std::string AddParam(EditorModel& model, const std::string& fn, int side); // side: 0 inputs, 1 outputs, 2 locals
  bool SetParam(EditorModel& model, const std::string& fn, int side, const std::string& name, const std::string& newName, const std::string& type);
  bool RemoveParam(EditorModel& model, const std::string& fn, int side, const std::string& name);
  bool ConnectToReturn(EditorModel& model, const std::string& node, const std::string& pin); // the dead end a warning names
  std::string Collapse(EditorModel& model, std::string* why = nullptr); // the picked nodes become a function; its name, "" = why not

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

  // GX-2: building by wires (Runtime/GraphEditorBuild.cpp). Let go of a wire on the empty canvas and the list offers only
  // the nodes that can join that pin; the hot one shows as a dashed ghost where it will land, with a line about it.
  enum class LinkSide { In, Out, ExecOut, ExecIn }; // the pin the wire came from: a value input / a value output / an exec output / an exec input
  struct LinkChoice {
    std::string op, label, desc, category, words;
    std::string pin; // the new node's pin that joins the wire (an output for In, an input for Out, an exec pin for the others)
  };
  std::vector<LinkChoice> LinkChoices(const std::string& node, const std::string& pin, LinkSide side);
  // Adds the node so the joined pin lands on (gx, gy) (graph units) and wires it: one undo step. Returns the new id.
  std::string AddLinked(EditorModel& model, const LinkChoice& c, const std::string& node, const std::string& pin, LinkSide side, float gx, float gy);
  bool Linked(const std::string& newId, const LinkChoice& c, const std::string& node, const std::string& pin, LinkSide side) const; // wired in the document, the types fit, no error
  void OpenLinkMenu(UIContext& ui, EditorModel& model, float x, float y, const std::string& node, const std::string& pin, LinkSide side);
  std::string NewVariable(EditorModel& model, const std::string& node, const std::string& pin, LinkSide side, float gx, float gy); // "새 변수로 만들기"; returns the variable's name
  int CatalogSize() { return (int)Catalog().size(); }
  // the node list on the left (노드 목록)
  static constexpr float kListW = 208; // the node list's width (UI units)
  // GX-3: the sentence view and the overview use these
  void SelectNode(const std::string& id) { selected_ = {id}; }
  bool ChangeOp(EditorModel& model, const std::string& id, const std::string& op); // a comparison / arithmetic node becomes another kind (one undo step)
  int listMode = 1;                                                                 // 0 노드 목록, 1 내 그래프 (the left panel's tab)
  bool MinimapRect(float& x, float& y, float& w, float& h) const; // the small map's place (UI units); false = not shown
  int MinimapNodes() const { return mmNodes_; }                   // nodes drawn in it in the last Draw
  bool MinimapClickPoint(const std::string& node, float& x, float& y) const; // where that node is inside the map (test hook)
  // The material preview (GraphEditorPreview.cpp). Engine renders it before the frame's 2D drawing (PreviewWant), hands the picture back in
  // previewTex, and Draw shows it: the material file on a sphere / cube, turned by dragging.
  TextureHandle previewTex;
  bool previewFlip = false;
  bool previewOn = false; // Engine has previews to give
  struct PreviewAsk { std::string path, mesh; int w = 0, h = 0, shape = 0; float yaw = 0, pitch = 0, zoom = 1; };
  bool PreviewWant(float scale, PreviewAsk& ask) const; // the picture to render now; false = none shown
  bool PreviewRect(float& x, float& y, float& w, float& h) const; // false = not shown (not a material, too small, no callback)
  bool PreviewDrawn() const { return pvDrawn_; }                 // a picture was drawn in the last Draw (test hook)
  bool PreviewDragging() const { return pvDrag_; }
  int PreviewShape() const { return pvShape_; }
  void SetPreviewShape(int s) { pvShape_ = s; } // test hook
  float PreviewYaw() const { return pvYaw_; }
  bool listOpen = true; // on by default when the view is wide enough (>= 760 units), until the toolbar button is used
  void SetListOpen(bool on) { listOpen = on; listUser_ = true; }
  const std::set<std::string>& Favorites() const { return favorites_; }
  void ToggleFavorite(const std::string& op);
  int ListRows() const { return (int)listRows_.size(); }
  bool OverviewRowPos(const std::string& kind, const std::string& title, float& x, float& y) const; // test hook: an overview row's centre
  struct PinRef { std::string node, pin, type; LinkSide side; };
  std::vector<PinRef> PinsOf(const std::string& node); // every pin a wire can start from (test hook)
  std::vector<std::string> ListOps(); // the nodes the list shows now (its search applied), by op (test hook)
  bool CanvasRect(float& x, float& y, float& w, float& h) const { x = viewX_; y = viewY_; w = viewW_; h = viewH_; return viewW_ > 0; } // the drawing area (right of the node list, under the toolbar rows)
  bool OverNode(float x, float y, float margin = 0) const { // a node (or the small map) is at this screen point (test hook)
    for (const NL& l : vis_)
      if (x >= l.x - margin && y >= l.y - margin && x < l.x + l.w + margin && y < l.y + l.h + margin) return true;
    for (const NoteL& n : notes_)
      if (x >= n.x - margin && y >= n.y - margin && x < n.x + n.w + margin && y < n.y + n.h + margin) return true;
    float px, py, pw, ph;
    if (PreviewRect(px, py, pw, ph) && x >= px - margin && y >= py - margin && x < px + pw + margin && y < py + ph + margin) return true;
    float mx, my, mw, mh;
    return MinimapRect(mx, my, mw, mh) && x >= mx - margin && y >= my - margin && x < mx + mw + margin && y < my + mh + margin;
  }
  int GhostShown() const { return ghosts_; } // dashed ghosts drawn in the last Draw (the hot item of the link list, or a row being dragged)
  bool ListRowPos(const std::string& op, float& x, float& y) const; // test hook: a row's centre (UI units)
  void SetListFilter(const std::string& f) { listFilter_ = f; }

  // GX-1b: what the game does, drawn over the graph. The editor sets these once (null = never live).
  GraphTrace* trace = nullptr;
  const GraphRunner* runner = nullptr;
  GraphHistoryPanel* history = nullptr;
  void ToggleBreakpoint(const std::string& id);
  // A note around the selected nodes (none selected: at gx, gy in graph units); one undo step. Returns its id.
  std::string AddNote(EditorModel& model, const std::string& title = "메모", float gx = 0, float gy = 0);
  std::vector<std::pair<std::string, std::string>> WatchTargets(EditorModel& model) const; // id, name: objects that use this graph

  // Test hooks (UI units, the last Draw)
  int Clashes(const UIContext& ui) const; // texts and boxes of one row that overlap on the drawn nodes (0; test hook)
  float DrawMs() const { return drawMs_; } // the last Draw's CPU time
  bool NodeRect(const std::string& id, float& x, float& y, float& w, float& h) const;
  // kind: "in" (value in), "out" (value out), "exec-in", "exec-out" (pin = "then" / "true" / ...)
  bool PinPos(const std::string& id, const std::string& pin, const std::string& kind, float& x, float& y) const;
  bool FieldPos(const std::string& id, const std::string& pin, float& x, float& y) const; // the input's value box
  bool ControlCenter(const std::string& name, float& x, float& y) const; // "file", "save", "arrange", "fit", "watch", "step", "continue"
  bool Live() const { return live_ != nullptr; }                          // the last Draw showed a played frame
  int TakenWires() const { return taken_; }                               // exec wires drawn as run
  int ValueChips() const { return chips_; }                               // values drawn on wires and fields
  int ChipsOverSymbols() const { return chipsOver_; }                     // value chips that cover an operator's symbol (0)
  const std::string& WhyNote() const { return whyNote_; }                 // the "여기서 멈춤" note ("" = none)
  std::string WireType(const std::string& dst, const std::string& dstPin) const; // "exec", "number", "bool", "vector", "text", "object", "any"
  bool NoteRect(const std::string& id, float& x, float& y, float& w, float& h) const; // screen units
  const std::set<std::string>& Selected() const { return selected_; }
  bool Editing() const { return edit_.active; }
  int VisibleNodes() const { return (int)vis_.size(); }
  int WireCount() const { return wires_; }
  const std::vector<std::string>& RunningNodes() const { return running_; } // AI-2: marked in the last Draw
  int ErrorNodes() const;
  // Wires: routed once per change (Graph/GraphRoute: no two share a vertical run). dstPin "" = the exec wire into dst.
  int RouteCount() const { return (int)routes_.size(); }
  bool WireInfo(const std::string& dst, const std::string& dstPin, float& verticalX, float& midX, float& midY) const; // screen units
  std::string HoverWire() const; // "src->dst" of the wire under the pointer, "" = none
  const std::set<std::string>& HoverNodes() const { return hoverNodes_; } // nodes outlined by the hover (a wire's two ends)
  int HotWires() const;                                                     // wires drawn highlighted by the hover

private:
  struct Box { float x, y, w, h; };
  struct Spec {
    std::string title, info; // info: the event's values ("dt  time"), shown dimmed
    int kind = 2;            // 0 event, 1 flow, 2 function, 3 value
    bool execIn = false, plus = false, compact = false; // compact: an operator node (small, the symbol in the middle)
    std::string symbol;
    float extraW = 0; // the node is this much wider (graph units): its pin names are longer than the name column holds
    float nameW = 56; // the column of input names, before the value boxes
    float outW = 0;   // the part of the right side kept for output pins and their names (the value boxes end before it)
    std::vector<std::string> execOut, in, out;
    std::vector<std::string> inType, outType; // per pin: "number", "bool", ... (colours)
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
    std::string type;                     // "exec" or what flows (colour)
    WirePath path;                        // graph units
  };
  struct NoteL { const GraphNode* node; float x, y, w, h; }; // a note, in screen units
  enum class Drag { None, Pan, Nodes, Box, Wire, NoteSize };
  enum class PartKind { None, Body, Header, InDot, InField, OutDot, ExecIn, ExecOut, Plus, Break, NoteHead, NoteCorner };
  struct Hit { PartKind kind = PartKind::None; std::string node, pin; };
  struct Edit { bool active = false; std::string node, pin, text; };

  struct Entry { std::string op, label, desc, category, words; Spec spec; }; // one node the lists offer (GX-2)
  const std::vector<Entry>& Catalog();
  void Place(const Entry& e, PartKind kind, const std::string& pin, float gx, float gy, float& x, float& y);
  void DrawGhost(Batch2D& b, UIContext& ui, const Theme& t, float nfs);
  void DrawList(Batch2D& b, UIContext& ui, const Theme& t, const Widget& w);
  bool ListEvent(const InputEvent& e, const Widget& view, EditorModel& model, UIContext& ui); // true = used
  void BuildListRows();
  void LoadFavorites(EditorModel& model);
  const Spec& SpecOf(const GraphNode& n);
  Spec MakeSpec(const GraphNode& n) const;              // uncached (SpecOf caches it by id)
  GraphNode FreshNode(const std::string& op) const;      // a new node of op with its default inputs (id, no position)
  void Layout(const Widget& view);
  Hit HitTest(float x, float y) const;
  bool PinScreen(const NL& l, const std::string& pin, PartKind kind, float& x, float& y) const;
  void ApplyEdits(EditorModel& model, const std::string& label, const std::vector<std::pair<std::string, std::string>>& edits, int index = -1, const std::string& varsJson = {}, const std::string& functionsJson = {});
  void Commit(EditorModel& model);
  std::string NewId(const std::string& base) const;
  void Refresh();
  void RebuildRoutes();
  bool PinGraph(const GraphNode& n, const Spec& s, PartKind kind, const std::string& pin, float& x, float& y) const; // graph units
  float NodeHeight(const Spec& s, const GraphNode& n) const;                                                         // graph units
  static float NodeWidth(const Spec& s);                                                                             // graph units
  static void FieldSpan(const Spec& s, float& left, float& right); // a value box, from the node's left side (graph units)
  bool PinIsBool(const std::string& node, const std::string& pin);
  bool Moving(const std::string& id) const { return drag_ == Drag::Nodes && (selected_.count(id) || carried_.count(id)); }
  std::string PinType(const GraphNode& n, const std::string& pin, bool input) const;
  static Color TypeColor(const std::string& type);
  void NoteSize(const GraphNode& n, float& w, float& h) const; // graph units
  void CarryInside();                                          // the nodes inside the selected notes move with them
  bool SameGraph(const std::string& ref) const;                // a GraphBehaviour's graph names this document
  void UpdateLive(EditorModel& model);                         // live_, held, the targets (once a Draw)
  void DrawNotes(Batch2D& b, UIContext& ui, const Theme& t, float nfs);
  void DrawLive(Batch2D& b, UIContext& ui, const Theme& t, float nfs);
  void OpenWatchMenu(UIContext& ui, EditorModel& model, float x, float y);

  // GX-2 state
  std::vector<Entry> catalog_;
  int ghosts_ = 0;
  bool linkOpen_ = false;                       // the link list is open: its hot item is drawn as a ghost
  std::string linkNode_, linkPin_;
  LinkSide linkSide_ = LinkSide::In;
  float linkGx_ = 0, linkGy_ = 0;               // where the wire was let go (graph units)
  std::vector<LinkChoice> linkChoices_;
  std::string ghostHint_;                       // the one-line description under the ghost
  struct ListRow { int entry = -1; std::string text; int count = 0; bool header = false, fav = false; std::string section, detail, kind, node; };
  std::vector<ListRow> listRows_;
  std::set<std::string> favorites_;
  std::set<std::string> foldedSections_;
  std::string listFilter_, favPath_;
  bool listFocus_ = false, listUser_ = false, mmDrag_ = false;
  bool pvDrag_ = false, pvShown_ = false, pvDrawn_ = false;
  float pvX_ = 0, pvY_ = 0, pvYaw_ = 35, pvPitch_ = -25, pvZoom_ = 1;
  int pvShape_ = 0;
  bool PreviewEvent(const InputEvent& e);
  void DrawPreview(Batch2D& b, UIContext& ui, const Theme& t, float scale);
  int mmNodes_ = 0;
  struct MiniMap { float x = 0, y = 0, w = 0, h = 0, ox = 0, oy = 0, sc = 1; bool on = false; };
  MiniMap Mini() const;
  void DrawMinimap(Batch2D& b, UIContext& ui, const Theme& t);
  void MinimapPan(float mx, float my);
  void BuildOverviewRows();
  void OpenEventMenu(UIContext& ui, EditorModel& model, float x, float y); // "+" beside the events of 내 그래프
  void OpenVariableMenu(UIContext& ui, EditorModel& model, const std::string& name, float x, float y); // a variable dropped on the canvas
  void OpenFindMenu(UIContext& ui, EditorModel& model, float x, float y);
  void OpenMoreMenu(UIContext& ui, EditorModel& model, float x, float y);
  void BuildDetails(EditorModel& model);
  Widget* details_ = nullptr;
  std::string fn_;                                  // the function shown
  std::map<std::string, std::array<float, 3>> views_; // zoom and pan of each view left
  std::string clicked_;                             // for a double click on a call
  double clickedAt_ = 0;
  UIContext* ui_ = nullptr; // Details is built with its text measures
  float detailsW_ = 220;
  float drawMs_ = 0;
  std::string detailsKey_, shownNode_, selectedVar_, varDrag_;
  float listScroll_ = 0, listX_ = 0, listY_ = 0, listW_ = 0, listH_ = 0;
  int listPress_ = -1;                          // the row a press started on
  bool listDrag_ = false;
  std::string listDragOp_;
  uint64_t listRev_ = ~0ull;
  std::vector<Box> listRects_;                  // each row's rect (UI units), by row index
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
  float viewX_ = 0, viewY_ = 0, viewW_ = 0, viewH_ = 0, barH_ = 30; // barH_: the toolbar's height (a narrow view wraps it to more rows)
  std::vector<std::string> running_; // AI-2: ids of the running behavior tree branch
  int wires_ = 0;
  std::string tipText_;
  bool fitted_ = false;
  std::string error_; // a failed open / save, shown in the toolbar
  std::vector<Route> routes_;
  bool routesDirty_ = true;
  int hoverRoute_ = -1;
  std::set<std::string> hoverNodes_, hotRoutes_; // hotRoutes_: "src|srcPin|dst|dstPin" keys drawn bright
  std::string hoverWire_;
  // notes
  std::vector<NoteL> notes_;
  std::set<std::string> carried_; // nodes inside the notes being dragged
  std::string sizing_, noteClick_;
  float sizeW_ = 0, sizeH_ = 0, sizeW0_ = 0, sizeH0_ = 0;
  // GX-1b
  const GraphTraceFrame* live_ = nullptr;
  bool held_ = false;      // the watched line waits at a node of this graph
  std::string stopped_;    // that node
  int taken_ = 0, chips_ = 0, chipsOver_ = 0;
  std::vector<Box> symbols_; // where each operator symbol was drawn this frame
  std::string whyNote_;
  struct Chip { float x, y; std::string text; };
  std::vector<Chip> wireChips_;
  mutable std::vector<std::pair<std::string, std::string>> targets_;
  int targetsAge_ = 1000;
};

} // namespace bdg

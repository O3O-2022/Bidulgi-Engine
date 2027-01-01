#pragma once
// The Anim Graph editor (queue 7-1; Unreal's Animation Blueprint editor), a tab beside the viewport in the Animation
// workspace. Two canvases on one panel:
//   AnimGraph  the pose graph: State Machine, Blend by Bool / Int, Layered Blend per Bone, Slot, Two Bone IK, Look At and
//              Output Pose nodes; drag from an output pin to an input pin to wire them (right-angled wires, the lane
//              B graph editor's routing), right-click for the node search menu; double-click a State Machine to open it
//   a machine  states (clip, blend space, a sub-machine, conduits) and transitions: drag from a state's rim to another
//              state to add a transition, click its round icon to edit its rule (Speed > 1 && !Jump, Stop ...), blend
//              time and curve, time remaining / automatic; the entry arrow; right-click to add states
// One compact toolbar row (graph dropdown, breadcrumb, + 상태 / + 노드, fit, "»"), Korean UI text with engine terms in
// English. The Details panel (right) shows the selection, or the parameter list (float / int / bool / trigger) with live
// values while playing. In Play the active state, the transition being taken and the blend weights are drawn live from
// the running AnimationSystem. Every edit is one "animasset" command (Ctrl+Z / Ctrl+Y).
#include "Anim/AnimGraph.h"
#include "Platform/Window.h"
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class AnimEditor;
class EditorModel;
class UIContext;
struct Widget;

class AnimGraphEditor {
public:
  enum class Sel { None, State, Transition, Node, Var };
  std::string path;     // the open .animgraph ("" = none)
  int machine = -1;     // the machine on the canvas (-1 = the AnimGraph)
  Sel sel = Sel::None;
  int index = -1;       // selected state / transition / node
  std::string varName;  // the selected variable (Sel::Var; picked in "내 그래프")
  // The variable values the preview runs with (the Animation editor's Graph mode reads them): Details sets them.
  std::map<std::string, float> preview;
  std::vector<std::string> fire;      // triggers to fire in the preview once
  std::map<std::string, float> PreviewVars() const; // one value per variable of the open graph (0 until set)
  std::vector<std::string> TakeTriggers() { std::vector<std::string> out; out.swap(fire); return out; }
  float panX = 0, panY = 0, zoom = 1;
  std::string status;
  AnimEditor* host = nullptr; // the Animation editor: its mode switch is drawn on this canvas's toolbar

  // debugObject: the object whose running Animator the canvas shows in Play
  void InstallPanel(Widget& dock, std::function<EditorModel*()> model, std::function<std::string()> debugObject);
  void InstallMyGraph(Widget& dock);   // the "내 그래프" panel: AnimGraph, state machines, variables (each with a +)
  void SetDetails(Widget* details) { details_ = details; }
  bool Shown() const;
  void Tick(EditorModel& model, UIContext& ui, double dt);
  void HandleEvents(std::vector<InputEvent>& events, EditorModel& model, UIContext& ui, bool textFocused);
  bool Animating() const { return drag_ != Drag::None || statusTime_ > 0 || live_; }

  // Actions (menus, Details; tests call them too)
  std::string NewGraph(EditorModel& model, const std::string& object); // for the object's model; sets its Animator.graph
  bool Open(const std::string& graphPath);
  void OpenMachine(int m);                                             // -1 = the AnimGraph
  int AddState(EditorModel& model, const std::string& name, float gx, float gy, bool conduit = false, const std::string& subMachine = {});
  int AddTransition(EditorModel& model, int from, int to);
  bool SetEntry(EditorModel& model, int state);
  bool EditState(EditorModel& model, int state, const AnimGraphDef::State& s);
  bool EditTransition(EditorModel& model, int t, const AnimGraphDef::Transition& tr); // `when` is parsed again
  int AddNode(EditorModel& model, AnimGraphDef::PoseNode::Op op, float gx, float gy, const std::string& machineName = {});
  bool Connect(EditorModel& model, int from, int to, int pin);
  bool EditNode(EditorModel& model, int node, const AnimGraphDef::PoseNode& n);
  bool AddParam(EditorModel& model, const std::string& name, AnimGraphDef::VarType type);
  bool RemoveParam(EditorModel& model, const std::string& name);
  std::string AddParamNamed(EditorModel& model, AnimGraphDef::VarType type); // "Bool", "Bool2" ...: the name made, selected
  bool RenameParam(EditorModel& model, const std::string& from, const std::string& to); // rules and nodes follow
  bool Arrange(EditorModel& model);                                         // the pose nodes left to right by what feeds what, none over another
  int AddMachine(EditorModel& model);                                         // a new state machine (and its node), opened
  bool RemoveSelected(EditorModel& model);
  bool Write(EditorModel& model, const AnimGraphDef& d, const std::string& label);

  // Queries and test hooks (UI units, last draw)
  std::shared_ptr<const AnimGraphDef> Doc() const;
  std::string DebugState() const;   // the running state of the machine on the canvas ("" = not playing)
  bool StateCenter(int state, float& x, float& y) const;
  bool StateRim(int state, float& x, float& y) const;   // a point on the state's right edge (drag from here to link)
  bool NodeCenter(int node, float& x, float& y) const;
  bool PinPoint(int node, int pin, float& x, float& y) const; // pin -1 = the output
  bool CanvasPoint(float gx, float gy, float& x, float& y) const;
  bool CanvasRect(float& x, float& y, float& w, float& h) const { x = vx_, y = vy_ + barH_, w = vw_, h = vh_ - barH_; return vw_ > 0; }
  void FitView(); // everything on the canvas in view (F)
  bool ControlCenter(const std::string& name, float& x, float& y) const;
  bool Fits(std::string* why = nullptr) const;
  bool MineCenter(const std::string& what, float& x, float& y, bool visibleOnly = true) const; // test hook: a row of "내 그래프" by its text (or "+node" / "+machine" / "+var")
  bool MineRect(float& x, float& y, float& w, float& h) const { x = mgX_, y = mgY_, w = mgW_, h = mgH_; return mgW_ > 0; }

private:
  enum class Drag { None, Move, Link, Wire, Pan };
  struct Control { std::string name, tip; float x, y, w, h; };
  struct Box { int index; float x, y, w, h; };
  struct Arrow { int index; float x0, y0, x1, y1, mx, my; };
  std::function<EditorModel*()> modelOf_;
  std::function<std::string()> debugObject_;
  Widget* panel_ = nullptr;
  Widget* details_ = nullptr;
  std::string detailsKey_;
  mutable std::shared_ptr<AnimGraphDef> cache_;
  mutable uint64_t cacheRev_ = 0;
  mutable std::string cachePath_;
  std::vector<Control> controls_;
  std::vector<std::string> overflow_;
  std::vector<Box> boxes_;   // states or nodes on screen
  std::vector<Arrow> arrows_;
  float vx_ = 0, vy_ = 0, vw_ = 0, vh_ = 0, barH_ = 32;
  Drag drag_ = Drag::None;
  int dragIndex_ = -1, dragPin_ = -1;
  float downX_ = 0, downY_ = 0, mouseX_ = 0, mouseY_ = 0, dragDX_ = 0, dragDY_ = 0;
  int nodeOverlap_ = 0; // node pairs the last draw found over each other (Fits)
  int textCut_ = 0; // node texts the last draw had to shorten (Fits)
  bool rightDown_ = false, moved_ = false, live_ = false;
  double lastClick_ = 0, clock_ = 0;
  int lastClickIndex_ = -2;
  float statusTime_ = 0;
  std::string hover_;
  float ToScreenX(float gx) const { return vx_ + (gx + panX) * zoom; }
  float ToScreenY(float gy) const { return vy_ + barH_ + (gy + panY) * zoom; }
  float ToGraphX(float x) const { return (x - vx_) / zoom - panX; }
  float ToGraphY(float y) const { return (y - vy_ - barH_) / zoom - panY; }
  struct MineRow { int kind; std::string text; int index; float y; bool header; }; // kind 0 AnimGraph, 1 machine, 2 variable
  struct MinePlus { int kind; float x, y, w, h; };
  std::vector<MineRow> mineRows_;
  std::vector<MinePlus> minePlus_;
  float mgX_ = 0, mgY_ = 0, mgW_ = 0, mgH_ = 0, mgScroll_ = 0;
  void DrawMine(Widget& w, UIContext& ui);
  bool HandleMine(const InputEvent& ev, EditorModel& model, UIContext& ui);
  void Draw(Widget& w, UIContext& ui);
  void DrawMachine(UIContext& ui, const AnimGraphDef& d);
  void DrawPose(UIContext& ui, const AnimGraphDef& d);
  void BuildDetails(EditorModel& model, UIContext& ui);
  void OpenCanvasMenu(EditorModel& model, UIContext& ui, float x, float y);
  void Press(const std::string& name, EditorModel& model, UIContext& ui);
  bool HandleMouse(const InputEvent& ev, EditorModel& model, UIContext& ui);
  int HitBox(float x, float y) const;
  int HitArrow(float x, float y) const;
  int HitPin(float x, float y, bool output) const; // node index * 16 + pin (output: pin 15)
  const AnimGraphDef::Machine* Shown(const AnimGraphDef& d) const;
};
}

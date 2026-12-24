#pragma once
// The Animation editor (lane C, Docs/features/animation.md "애니메이션 편집"), laid out like Unreal's animation /
// montage editor. Choosing the "Animation" workspace tab swaps the dock to its own layout (MakeLayout):
//   Skeleton (left, full height): the bone tree with a search box
//   Scene (centre, large): the 3D view with the skeleton over the model, a rotate / move gizmo on the selected bone,
//                          and one compact toolbar row (asset dropdown, step / play / step, time, key, delete key,
//                          gizmo mode, layer dropdown with weight / mute / bake); what does not fit goes into "»"
//   Timeline (bottom, tabbed with Project / Console): ruler (drag to scrub, Ctrl+wheel zooms, Shift+wheel pans),
//                          the montage's Section strip, the selected bone's keys, named Notify tracks ("+ 트랙"):
//                          right-click a track to add a notify or a notify state, drag to move, drag an edge to
//                          resize; overlapping states stack in sub-rows
//   Details (right): what is selected — a notify, a section, a track, the bone (layer weight, mute, keys, bake), or
//                          the montage's settings — as fields that write through the command bus
// Leaving the tab puts the level layout back. The previewed object is the selected one with an Animator and a skinned
// MeshRenderer (else the first such object). Keys go into an additive layer over the clip (`.animedit`); every change
// is one "animasset" command, so Ctrl+Z / Ctrl+Y undo and redo it. Nothing here runs while playing.
#include "Anim/AnimAssets.h"
#include "Anim/AnimationSystem.h"
#include "Platform/Window.h"
#include "Runtime/Gizmo.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class SceneView;
class UIContext;
struct DockState;
struct Widget;

class AnimEditor {
public:
  enum class Sel { None, Bone, Notify, Section, Track };
  std::string object;  // the previewed object ("" = chosen on the next tick)
  std::string clip;    // the clip being edited ("" = the model's first)
  std::string montage; // a .montage open on the timeline ("" = the clip)
  float time = 0;      // seconds on the timeline (clip time, or montage time)
  bool playing = false, loop = true;
  bool showRig = true; // 리그: the IK chains and targets and the ragdoll's bodies over the model (Docs/features/animation.md)
  int bone = -1;       // selected joint
  int layer = 0;       // the key layer keys go into
  int notify = -1;     // selected notify (of the clip's .animedit or the montage)
  int section = -1;    // selected montage section
  int track = -1;      // selected notify track
  Sel sel = Sel::None; // what the Details panel shows
  GizmoMode mode = GizmoMode::Rotate;
  std::string status;  // last action (shown briefly in the viewport)

  // Dock: the panels (hidden outside the layout) and the layout itself (built from the level layout's titles)
  void InstallPanels(Widget& dock, std::function<EditorModel*()> model);
  // 7-1: the asset menu also lists anim graphs; these open one (and show the Anim Graph tab) or make a new one
  std::function<void(const std::string& path)> openGraph;
  std::function<void()> newGraph;
  bool graphDetails = false; // the Anim Graph tab is showing: it owns the Details panel
  Widget* DetailsPanel() const { return details_; }
  static std::shared_ptr<DockState> MakeLayout(const DockState& level);

  void Tick(EditorModel& model, UIContext& ui, double dt); // picks the object, plays, preview pose, Details
  void Deactivate();                                      // the workspace was left: rest poses again
  // Mouse / keys for the viewport, the Skeleton list and the Timeline (events over them are taken out).
  void HandleEvents(std::vector<InputEvent>& events, const Widget& view, EditorModel& model, UIContext& ui);
  void DrawViewport(Widget& view, UIContext& ui, EditorModel& model, SceneView& sv); // after the 3D view drew
  bool Animating() const { return playing || drag_ != Drag::None || (!hoverName_.empty() && hoverTime_ < 0.6f) || statusTime_ > 0; }

  // What the controls do (toolbar, menus, Details; tests call them too)
  bool SelectBone(const std::string& name);
  void SetTime(float t);                       // scrubbing: an unkeyed gizmo pose is dropped
  bool PoseBone(const glm::vec3& localT, const glm::quat& localR); // what a gizmo drag leaves on the selected bone
  bool AddKey(EditorModel& model);             // the selected bone as shown, at `time`, into the layer
  bool DeleteKey(EditorModel& model);          // the selected bone's key at `time`
  bool AddLayer(EditorModel& model);
  bool SetLayerWeight(EditorModel& model, float w);
  bool ToggleMute(EditorModel& model);
  std::string Bake(EditorModel& model);        // the clip + layers as a new .anim ("" = nothing to bake)
  bool AddNotify(EditorModel& model, AnimNotify n); // at n.time on the open timeline (clip or montage)
  bool RemoveNotify(EditorModel& model, int index);
  bool MoveNotify(EditorModel& model, int index, float time, float duration);
  bool EditNotify(EditorModel& model, int index, const AnimNotify& n, const std::string& label);
  bool AddTrack(EditorModel& model);
  bool RenameTrack(EditorModel& model, int index, const std::string& name);
  std::string NewMontage(EditorModel& model);  // from the clip; opens it
  bool AddSection(EditorModel& model);         // at `time`, linked after the section it splits
  bool RemoveSection(EditorModel& model, int index);
  bool ToggleSectionLoop(EditorModel& model);  // the section at `time` loops onto itself / goes on
  bool EditMontage(EditorModel& model, const MontageDef& m, const std::string& label);
  void CycleClip(int step);
  void CycleMontage(int step);                 // through the model's montages ("" included)
  void OpenClip(const std::string& name);
  void OpenMontage(const std::string& path);

  // Queries and test hooks (UI units, last draw)
  std::shared_ptr<const SkinnedModelData> Model() const { return data_; }
  const AnimClip* Clip() const;
  float Length() const;
  std::vector<std::string> Clips() const;
  std::vector<std::string> Montages() const;   // .montage files of the model
  const std::vector<AnimNotify>& Notifies() const;
  std::vector<std::string> TrackNames() const; // at least one
  std::shared_ptr<const AnimClipEdit> Edit() const;
  std::shared_ptr<const MontageDef> MontageDoc() const;
  bool ControlCenter(const std::string& name, float& x, float& y) const; // toolbar / timeline control centre
  bool JointScreen(int joint, float& x, float& y) const;                 // where a joint is drawn
  bool GizmoPoint(GizmoHandle h, float& x, float& y) const;              // a point on the bone gizmo's handle
  bool InViewport(float x, float y) const { return x > vx_ + 4 && x < vx_ + vw_ - 4 && y > vy_ + barH_ + 4 && y < vy_ + vh_ - 4; } // below the toolbar
  bool TrackPoint(int trackIndex, float t, float& x, float& y) const;     // inside a notify track at time t
  bool NotifyCenter(int index, float& x, float& y) const;
  int SubRowOf(int index) const;               // the stacked sub-row a notify got (-1: not drawn)
  bool Fits(std::string* why = nullptr) const; // the toolbar and the panels fit their space (nothing clipped)
  int RigChains() const { return rigIK_; }   // IK chains drawn in the last frame
  int RigTargets() const { return rigTargets_; }
  int RigBodies() const { return rigBodies_; } // ragdoll bodies drawn in the last frame
  const std::vector<glm::mat4>& PoseModel() const { return poseModel_; }

private:
  enum class Drag { None, Gizmo, Scrub, NotifyMove, NotifyStart, NotifyEnd };
  struct Control { std::string name, tip; float x, y, w, h; };
  struct NotifyBox { int index; float x0, x1, y, h; bool state; };
  std::function<EditorModel*()> modelOf_;
  Widget* details_ = nullptr;
  std::string detailsKey_;
  std::shared_ptr<const SkinnedModelData> data_;
  std::vector<AnimClip> extra_;   // .anim clips for the model
  std::string mesh_;
  uint64_t extraRev_ = 0;
  bool hasOverride_ = false;
  glm::vec3 overT_{0.f};
  glm::quat overR_{1.f, 0.f, 0.f, 0.f};
  std::vector<glm::mat4> poseModel_; // joint model matrices shown
  glm::mat4 world_{1.f};             // the object's world matrix
  GizmoView view_;
  bool haveView_ = false;
  GizmoDrag gizmo_;
  GizmoHandle hot_ = GizmoHandle::None;
  Drag drag_ = Drag::None;
  glm::vec3 dragT_{0.f};
  glm::quat dragR_{1.f, 0.f, 0.f, 0.f};
  float dragTime_ = 0, dragGrab_ = 0;
  // viewport toolbar
  std::vector<Control> controls_;      // toolbar + timeline buttons (hit areas)
  std::vector<std::string> overflow_;  // toolbar items in "»"
  float vx_ = 0, vy_ = 0, vw_ = 0, vh_ = 0, barH_ = 32;
  std::string hoverName_;
  float hoverTime_ = 0, mouseX_ = -1, mouseY_ = -1, statusTime_ = 0;
  // skeleton list
  float skX_ = 0, skY_ = 0, skW_ = 0, skH_ = 0, skScroll_ = 0;
  std::vector<int> skRows_;            // joint per visible row
  // timeline
  float tlX_ = 0, tlY_ = 0, tlW_ = 0, tlH_ = 0; // the panel
  float trX_ = 0, trW_ = 1;                     // track area (right of the labels)
  float viewStart_ = 0, viewLen_ = 0;           // visible time range (0 = all)
  float tlScroll_ = 0;
  float rulerY_ = 0, sectionY_ = -1, keyY_ = 0;
  struct TrackRow { int track; float y, h; int subRows; };
  std::vector<TrackRow> trackRows_;
  std::vector<NotifyBox> notifyBoxes_;
  std::vector<int> subRow_;                     // per notify
  void Pick(EditorModel& model);
  void Publish();
  bool CurrentPose(LocalPose& pose) const;      // the shown local pose (with the gizmo pose)
  bool BoneWorld(int j, glm::mat4& m) const;
  bool MakeFrame(GizmoFrame& f) const;
  bool WriteEdit(EditorModel& model, const AnimClipEdit& e, const std::string& label);
  bool WriteMontageDoc(EditorModel& model, const MontageDef& m, const std::string& label);
  AnimClipEdit EditCopy() const;
  float TimeAt(float x) const;                  // timeline x -> seconds
  float XAt(float t) const;                     // seconds -> timeline x
  void Press(const std::string& control, EditorModel& model, UIContext& ui);
  void OpenAssetMenu(EditorModel& model, UIContext& ui, float x, float y);
  void OpenLayerMenu(EditorModel& model, UIContext& ui, float x, float y);
  void OpenTrackMenu(EditorModel& model, UIContext& ui, float x, float y, int trackIndex, float t, int onNotify);
  void LayoutStacks();                          // sub-rows of overlapping states, per track
  void DrawSkeleton(Widget& w, UIContext& ui);
  void DrawRig(Batch2D& b, UIContext& ui, const Theme& t, EditorModel& model); // IK chains / targets, ragdoll bodies
  int rigIK_ = 0, rigTargets_ = 0, rigBodies_ = 0; // drawn in the last frame (tests)
  void DrawTimeline(Widget& w, UIContext& ui);
  void DrawTooltip(UIContext& ui);
  void BuildDetails(EditorModel& model, UIContext& ui);
  bool HandleSkeleton(const InputEvent& ev);
  bool HandleTimeline(const InputEvent& ev, EditorModel& model, UIContext& ui);
  bool HandleViewport(const InputEvent& ev, const Widget& view, EditorModel& model, UIContext& ui);
};
}

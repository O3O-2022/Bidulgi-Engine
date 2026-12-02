#pragma once
// The Animation editor (lane C, Docs/features/animation.md "애니메이션 편집"): the "Animation" workspace tab shows it in
// the Scene panel, over the 3D view. Like Unreal's animation editor:
//   - toolbar: clip (◀ name ▶), play / pause, Key (K) / delete key, the key layer (name, weight, mute, + layer), Bake,
//     the montage (open / new, + section, loop), notifies (+ sound, + effect, + event, + state)
//   - skeleton tree on the left; bones are also picked in the viewport (joint dots over the model)
//   - a rotate / move gizmo on the selected bone (E / W); the posed bone shows until a key is added or time moves
//   - timeline at the bottom: ruler (click / drag to scrub), the selected bone's keys, the montage's sections, and
//     notify tracks (points as diamonds, states as bars; drag to move, drag a state's end to resize, Delete removes)
// The previewed object is the selected one with an Animator and a skinned MeshRenderer (else the first such object).
// Keys go into an additive layer over the clip (`.animedit`, AnimAssets); every change is one "animasset" command,
// so Ctrl+Z / Ctrl+Y undo and redo it. Nothing here runs while playing.
#include "Anim/AnimAssets.h"
#include "Anim/AnimationSystem.h"
#include "Platform/Window.h"
#include "Runtime/Gizmo.h"
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class SceneView;
class UIContext;
struct Widget;

class AnimEditor {
public:
  std::string object;  // the previewed object ("" = chosen on the next tick)
  std::string clip;    // the clip being edited ("" = the model's first)
  std::string montage; // a .montage open on the timeline ("" = the clip)
  float time = 0;      // seconds on the timeline (clip time, or montage time)
  bool playing = false, loop = true;
  int bone = -1;       // selected joint
  int layer = 0;       // the key layer keys go into
  int notify = -1;     // selected notify (of the clip's .animedit or the montage)
  GizmoMode mode = GizmoMode::Rotate;
  std::string status;  // last action, shown in the toolbar

  void Tick(EditorModel& model, double dt);  // picks the object, advances play, publishes the preview pose
  void Deactivate();                         // the workspace was left: the views show rest poses again
  void HandleEvents(std::vector<InputEvent>& events, const Widget& view, EditorModel& model, SceneView& sv);
  void Draw(Widget& view, UIContext& ui, EditorModel& model, SceneView& sv); // after the 3D view drew
  bool Animating() const { return playing || drag_ != Drag::None; }

  // What the controls do (buttons, keys; tests call them too)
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
  std::string NewMontage(EditorModel& model);  // from the clip; opens it
  bool AddSection(EditorModel& model);         // at `time`, linked after the section it splits
  bool ToggleSectionLoop(EditorModel& model);  // the section at `time` loops onto itself / goes on
  void CycleClip(int step);
  void CycleMontage(int step);                 // through the model's montages ("" included)

  // Queries (tests, the Inspector)
  std::shared_ptr<const SkinnedModelData> Model() const { return data_; }
  const AnimClip* Clip() const;
  float Length() const;
  std::vector<std::string> Clips() const;
  const std::vector<AnimNotify>& Notifies() const;
  std::shared_ptr<const AnimClipEdit> Edit() const;
  bool ControlCenter(const std::string& name, float& x, float& y) const; // a toolbar control's centre (UI units)
  bool JointScreen(int joint, float& x, float& y) const;                 // where a joint is drawn
  bool GizmoPoint(GizmoHandle h, float& x, float& y) const;              // a point on the bone gizmo's handle
  bool TimelineX(float t, float& x, float& y) const;                     // the ruler at time t
  const std::vector<glm::mat4>& PoseModel() const { return poseModel_; }

private:
  enum class Drag { None, Gizmo, Scrub, NotifyMove, NotifyEnd };
  struct Control { std::string name; float x, y, w, h; };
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
  std::vector<Control> controls_;
  float vx_ = 0, vy_ = 0, vw_ = 0, vh_ = 0;   // the panel
  float treeW_ = 170, barH_ = 30, timeH_ = 156; // layout (UI units)
  float tlX_ = 0, tlW_ = 1, tlY_ = 0;           // timeline track area
  float treeScroll_ = 0;
  void Pick(EditorModel& model);
  void Publish();
  bool CurrentPose(LocalPose& pose) const;      // the shown local pose (with the gizmo pose)
  bool BoneWorld(int j, glm::mat4& m) const;
  bool MakeFrame(GizmoFrame& f) const;
  bool WriteEdit(EditorModel& model, const AnimClipEdit& e, const std::string& label);
  bool WriteMontage(EditorModel& model, const MontageDef& m, const std::string& label);
  AnimClipEdit EditCopy() const;
  std::shared_ptr<const MontageDef> MontageDoc() const;
  float TimeAt(float x) const;
  int NotifyAt(float x, float y, bool& onEnd) const;
  void Press(const std::string& control, EditorModel& model);
};
}

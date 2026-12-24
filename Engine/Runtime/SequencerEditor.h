#pragma once
// The Sequencer panel (queue 7-2; Unreal's Sequencer), a dock panel next to Project / Console in the Level layout:
//   toolbar (one row, icons, "»" overflow): sequence dropdown (open, new, close), step / play / step, time, key (K),
//            "+ 트랙" dropdown (the selected object's Transform / a field / animation / sound / effect / event, camera
//            cut, sub-sequence), dopesheet / curve view
//   left:    named track rows; right: ruler (drag to scrub, Ctrl+wheel zoom, Shift+wheel pan) and the track lanes —
//            keys as diamonds, sections as bars (drag to move, drag an edge to resize), right-click to add / delete
//   curve:   the selected track's channels as curves; drag keys, right-click a key for its tangent (자동, 선형, 상수,
//            베지어), drag a bezier handle
//   Details: (right column) the selected key, section or track, else the sequence's length and frame rate
// Keyframing: select an object, change it in the viewport or the Inspector, press K. Scrubbing and playing drive the
// scene through a SequenceApplier, which keeps every value it changed: closing the sequence, starting Play or saving
// the scene puts them back first, so the saved scene never holds sequence values (Unreal's "restore state").
#include "Sequencer/SequencePlayback.h"
#include "Platform/Window.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;
class UIContext;
struct Widget;

class SequencerEditor {
public:
  enum class Sel { None, Track, Key, Section };
  enum class View { Dope, Curve };
  std::string path;        // the open .sequence ("" = none)
  float time = 0;
  bool playing = false;
  int track = -1, section = -1, channel = -1;
  float keyTime = -1;      // selected key time (dopesheet: every channel at it; curve: `channel`)
  Sel sel = Sel::None;
  View view = View::Dope;
  std::string status;
  SequenceApplier applier;

  void InstallPanel(Widget& dock, std::function<EditorModel*()> model);
  void Tick(EditorModel& model, UIContext& ui, double dt); // preview (when something changed), Details
  void HandleEvents(std::vector<InputEvent>& events, EditorModel& model, UIContext& ui, bool textFocused);
  void Restore(EditorModel& model); // the scene as it was before the preview (Play, save, close)
  void Reapply() { dirty_ = true; }
  bool Animating() const { return playing || drag_ != Drag::None || statusTime_ > 0 || (!hover_.empty() && hoverTime_ < 0.6f); }
  bool Shown() const;     // the panel is on screen

  // What the controls do (tests call them too)
  std::string NewSequence(EditorModel& model);
  bool Open(EditorModel& model, const std::string& seqPath);
  void Close(EditorModel& model);
  void SetTime(float t);
  bool KeySelected(EditorModel& model);    // K: the selected object's keyed tracks at `time` (Transform made if none)
  int AddTrack(EditorModel& model, SeqTrack t);
  bool AddSection(EditorModel& model, int trackIndex, SeqSection s);
  bool RemoveTrack(EditorModel& model, int trackIndex);
  bool RemoveSection(EditorModel& model, int trackIndex, int sectionIndex);
  bool RemoveKeys(EditorModel& model, int trackIndex, float t, int onlyChannel = -1);
  bool MoveKeys(EditorModel& model, int trackIndex, float from, float to, int onlyChannel = -1);
  bool SetKey(EditorModel& model, int trackIndex, int ch, float t, float v);
  bool SetInterp(EditorModel& model, int trackIndex, int ch, float t, KeyInterp m);
  bool SetTangent(EditorModel& model, int trackIndex, int ch, float t, float slope);
  bool EditSection(EditorModel& model, int trackIndex, int sectionIndex, const SeqSection& s);
  bool EditSequence(EditorModel& model, const SequenceDef& d, const std::string& label);

  // Queries and test hooks (UI units, last draw)
  std::shared_ptr<const SequenceDef> Doc() const;
  std::vector<std::string> Sequences() const;
  bool ControlCenter(const std::string& name, float& x, float& y) const;
  bool TrackPoint(int trackIndex, float t, float& x, float& y) const; // inside a track's lane at time t
  bool Fits(std::string* why = nullptr) const;
  std::string TrackLabel(const EditorModel& model, int trackIndex) const;

private:
  enum class Drag { None, Scrub, KeyMove, SectionMove, SectionStart, SectionEnd, CurveKey, Tangent };
  struct Control { std::string name, tip; float x, y, w, h; };
  struct Row { int track; float y, h; };
  struct Box { int track, section; float x0, x1, y, h; };
  struct CurvePt { int ch; float t, v, x, y; };
  std::function<EditorModel*()> modelOf_;
  Widget* panel_ = nullptr;
  bool detailsToggle_ = false; // the 상세 button: flips the default (shown when the panel is wide, hidden when narrow)
  Widget* details_ = nullptr;
  std::string detailsKey_;
  bool dirty_ = true;
  uint64_t appliedRev_ = 0;
  float appliedTime_ = -1;
  std::vector<Control> controls_;
  std::vector<std::string> overflow_;
  std::vector<Row> rows_;
  std::vector<Box> boxes_;
  std::vector<CurvePt> curvePts_;
  float px_ = 0, py_ = 0, pw_ = 0, ph_ = 0; // the view area
  float listW_ = 190, barH_ = 32, rulerH_ = 24;
  float trX_ = 0, trW_ = 1, laneY_ = 0;
  float viewStart_ = 0, viewLen_ = 0, scroll_ = 0;
  float curveLo_ = 0, curveHi_ = 1, curveY0_ = 0, curveY1_ = 1;
  Drag drag_ = Drag::None;
  int dragTrack_ = -1, dragSection_ = -1, dragCh_ = -1;
  float dragFrom_ = 0, dragNow_ = 0, dragValue_ = 0, dragGrab_ = 0;
  float statusTime_ = 0, mouseX_ = -1, mouseY_ = -1, hoverTime_ = 0;
  std::string hover_;
  float Length() const;
  float XAt(float t) const;
  float TimeAt(float x) const;
  float YAt(float v) const;
  float ValueAt(float y) const;
  void Draw(Widget& w, UIContext& ui);
  void DrawDope(UIContext& ui, EditorModel* model);
  void DrawCurve(UIContext& ui);
  void BuildDetails(EditorModel& model, UIContext& ui);
  void Press(const std::string& name, EditorModel& model, UIContext& ui);
  void OpenSequenceMenu(EditorModel& model, UIContext& ui, float x, float y);
  void OpenAddTrackMenu(EditorModel& model, UIContext& ui, float x, float y);
  void OpenLaneMenu(EditorModel& model, UIContext& ui, float x, float y, int trackIndex, float t);
  bool HandleMouse(const InputEvent& ev, EditorModel& model, UIContext& ui);
  bool Write(EditorModel& model, const SequenceDef& d, const std::string& label);
};
}

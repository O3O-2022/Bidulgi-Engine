#pragma once
// Animation montages (lane C, C-2; Unreal's Anim Montage): a clip (or part of one) cut into named sections, played on
// a slot over whatever the Animator's graph plays, with blend in / out, play rate, notifies and notify states.
//
// `.montage`:
//   {"v":1, "model":"Models/Hero.gltf", "clip":"Attack", "start":0, "end":-1,
//    "slot":"UpperBody", "fromBone":"Spine",          // the slot's bone mask ("" / DefaultSlot: every bone)
//    "blendIn":0.2, "blendOut":0.25, "rate":1,
//    "sections":[{"name":"Windup", "t":0, "next":"Swing"}, {"name":"Swing", "t":0.4, "next":"Recover"},
//                {"name":"Loop", "t":0.9, "next":"Loop"}, {"name":"Recover", "t":1.2}],
//    "notifies":[{"kind":"window", "name":"HitWindow", "t":0.45, "dur":0.25}, ...]}
//
// Time on the montage = clip time - start. Each section runs to the next section's time (the last to the end); then
// playback goes on to the section named in `next` (contiguous: no break; elsewhere or itself: a jump, which ends the
// notify states that were active), or, with no `next`, the montage ends: blend out starts `blendOut` seconds before
// that end so the weight reaches 0 there (Unreal's auto blend out), and the notify states still active end with it.
// Stop() / an interrupting montage on the same slot blends out at once and ends every active state right away.
#include "Anim/AnimEdit.h"
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace bdg {
struct MontageDef {
  struct Section {
    std::string name;
    float time = 0;
    std::string next; // "" = the montage ends after this section
  };
  std::string model, clip, slot = "DefaultSlot", fromBone;
  float start = 0, end = -1; // part of the clip (end < 0: the clip's end)
  float blendIn = 0.2f, blendOut = 0.2f, rate = 1.f;
  float length = 0;          // montage seconds (set from the clip when loaded; 0 = unknown)
  std::vector<Section> sections; // by time; none = one "Default" section over everything
  std::vector<AnimNotify> notifies;
  std::vector<std::string> trackNames; // notify track names in the editor

  int FindSection(std::string_view name) const;
  int SectionAt(float t) const;
  float SectionEnd(int i) const;
  void Normalize(); // sorts sections, adds "Default" when empty, clamps times
};
bool ParseMontage(std::string_view json, MontageDef& out, std::string* error = nullptr);
std::string WriteMontage(const MontageDef& m);

// One montage playing on one object.
class MontageInstance {
public:
  enum class State { BlendingIn, Playing, BlendingOut, Done };
  struct Event {
    enum class Kind { BlendingOut, Ended };
    Kind kind = Kind::Ended;
    bool interrupted = false;
  };
  // Starts at `section` ("" = the first). false: no such section (starts at the first anyway).
  bool Start(std::shared_ptr<const MontageDef> def, std::string name, float rate, const std::string& section);
  void Update(float dt, std::vector<Event>& events, std::vector<NotifyFire>& fires);
  // Blends out over `blendOut` seconds (< 0: the montage's), ending every active notify state now. interrupted: a
  // Stop or another montage (true), or not.
  void Stop(float blendOut, std::vector<Event>& events, std::vector<NotifyFire>& fires, bool interrupted = true);
  bool JumpToSection(const std::string& section, std::vector<NotifyFire>& fires);
  bool SetNextSection(const std::string& from, const std::string& to); // changes this instance's copy of the links

  State GetState() const { return state_; }
  bool Done() const { return state_ == State::Done; }
  float Weight() const { return weight_; }
  float Position() const { return pos_; }                  // montage seconds
  float ClipTime() const { return def_ ? def_->start + pos_ : 0.f; }
  std::string SectionName() const;
  const std::string& Name() const { return name_; }
  const MontageDef* Def() const { return def_.get(); }
  const std::vector<AnimNotify>& Notifies() const { return def_ ? def_->notifies : empty_; }
  const NotifyTracker& Tracker() const { return tracker_; }
  float rate = 1.f;

private:
  std::shared_ptr<const MontageDef> def_;
  std::vector<std::string> next_; // per section: where playback goes after it (a copy, SetNextSection changes it)
  std::string name_;
  State state_ = State::Done;
  float pos_ = 0, weight_ = 0, blendT_ = 0, blendDur_ = 0, blendFrom_ = 0;
  int section_ = 0;
  bool first_ = true, interrupted_ = false;
  NotifyTracker tracker_;
  static const std::vector<AnimNotify> empty_;
  void Finish(std::vector<Event>& events, std::vector<NotifyFire>& fires);
  void Advance(float dt, std::vector<Event>& events, std::vector<NotifyFire>& fires, bool notifies);
  void BeginBlendOut(float seconds, bool interrupted, std::vector<Event>& events);
};
}

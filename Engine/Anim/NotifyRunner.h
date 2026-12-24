#pragma once
// What notifies do in play mode (lane C, C-3 / C-4): takes the AnimationSystem's notify and montage events and
//   sound   point: plays the clip once at the bone; state: loops it from Begin to End, following the bone
//   effect  point: plays the effect at the bone; state: plays it looping on the bone, stopped at End
//   event   point: calls the object's C# method of that name (no argument or a string) and OnAnimationEvent(name);
//           state: OnAnimNotifyBegin / OnAnimNotifyEnd(string name) on the object's Behaviours, and the C#
//           AnimNotifyState class named by the notify (NotifyBegin / NotifyTick / NotifyEnd), one instance per state
//   window  state only: nothing to play; scripts ask Animator.IsNotifyStateActive(name) (hit windows, combo windows)
// and the montage events as OnMontageBlendingOut / OnMontageEnded(string montage, bool interrupted).
// StopAll (play stops) ends whatever is still running.
#include "Anim/AnimationSystem.h"
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace bdg {
class BehaviourRunner;

class NotifyRunner {
public:
  void Dispatch(const std::vector<AnimationSystem::NotifyEvent>& notifies, const std::vector<AnimationSystem::MontageEvent>& montages,
                BehaviourRunner* scripts);
  void StopAll();
  struct Stats {
    int points = 0, begins = 0, ticks = 0, ends = 0;
    int soundsStarted = 0, soundsFailed = 0, effectsStarted = 0, effectsFailed = 0, scriptCalls = 0;
    int montageBlendOuts = 0, montageEnds = 0;
  };
  const Stats& Totals() const { return stats_; }
  size_t Running() const { return running_.size(); } // looping sounds / effects of active notify states
  std::vector<std::string> log;                       // last notify lines ("begin effect Trail@RightHand"), capped

private:
  struct Live { uint32_t sound = 0, effect = 0; };
  std::map<std::string, Live> running_; // by notify state key
  Stats stats_;
  void Note(std::string line);
};
}

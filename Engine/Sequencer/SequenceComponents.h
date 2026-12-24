#pragma once
// SequencePlayer (queue 7-2; Unreal's Level Sequence Actor): plays a `.sequence` in the game. Scripts call Play / Stop
// / Pause / SetTime like any Callable (C# Sequence.Play(gameObject) ...); when it ends (not looping) the object's
// Behaviours hear OnSequenceFinished(string sequence) and its Graphs the event of that name.
#include "Core/Reflection.h"
#include <string>
#include <vector>

namespace bdg {
BCLASS(Component)
struct SequencePlayer {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "The .sequence to play") std::string sequence;
  BPROPERTY(Edit, Tooltip = "Start when the game starts") bool playOnStart = true;
  BPROPERTY(Edit, Tooltip = "Start over when it ends") bool loop = false;
  BPROPERTY(Edit, Range = "0,4", Tooltip = "Playback speed") float speed = 1.f;
  BFUNCTION(Callable) void Play() { pending.push_back({1, 0.f}); }
  BFUNCTION(Callable) void Stop() { pending.push_back({2, 0.f}); }  // back to the start
  BFUNCTION(Callable) void Pause() { pending.push_back({3, 0.f}); }
  BFUNCTION(Callable) void SetTime(float seconds) { pending.push_back({4, seconds}); }
  BFUNCTION(Callable) bool IsPlaying() const { return livePlaying; }
  BFUNCTION(Callable) float GetTime() const { return liveTime; }
  struct Op { int kind; float value; };
  std::vector<Op> pending; // not saved: taken by play mode
  bool livePlaying = false; // not saved
  float liveTime = 0.f;     // not saved
};
}

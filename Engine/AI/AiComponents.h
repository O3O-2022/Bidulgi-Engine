#pragma once
// Perception component (AI-3, Docs/features/perception.md): what this object notices while playing. The result goes
// to the blackboard of the object's BehaviorTree (target, seen, lastKnown) and to its scripts
// (OnTargetSeen / OnTargetLost / OnNoiseHeard).
#include "Core/Reflection.h"
#include <string>

namespace bdg {

BCLASS(Component)
struct AIPerception {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Names of the objects to watch for (their beginning), separated by commas") std::string targets = "Player";
  BPROPERTY(Edit, Range = "0,1000", Header = "Sight", Tooltip = "Sees this far (metres); 0 = blind") float sightRange = 15.f;
  BPROPERTY(Edit, Range = "0,360", Tooltip = "The whole view cone (degrees), around where the object faces") float sightAngle = 100.f;
  BPROPERTY(Edit, Range = "0,100", Tooltip = "This close it notices a target all round, not only in front (walls still hide it)") float nearRange = 2.f;
  BPROPERTY(Edit, Range = "-10,10", Tooltip = "Height of the eyes above the object's origin") float eyeHeight = 0.7f;
  BPROPERTY(Edit, Range = "-10,10", Tooltip = "Height above a target's origin that is looked at") float targetHeight = 0.3f;
  BPROPERTY(Edit, Range = "0,1000", Header = "Hearing", Tooltip = "Hears a noise of loudness 1 from this far; 0 = deaf") float hearingRange = 12.f;
  BPROPERTY(Edit, Range = "0,600", Header = "Memory", Tooltip = "Seconds until a target that is no longer seen or heard is forgotten") float forgetTime = 4.f;
  BPROPERTY(Edit, Range = "0,2", Tooltip = "Seconds between looks") float interval = 0.1f;
  BPROPERTY(ReadOnly, Transient, Header = "While playing", Tooltip = "Id of the target (empty: none)") std::string target;
  BPROPERTY(ReadOnly, Transient) bool canSee = false;
  BPROPERTY(ReadOnly, Transient, Tooltip = "Where the target (or a noise) was last noticed") Vec3 lastKnown;
  // A script's order: forget everything (applied on the next update).
  BFUNCTION(Callable) void Forget() { forget = true; }
  bool forget = false; // not saved
};

} // namespace bdg

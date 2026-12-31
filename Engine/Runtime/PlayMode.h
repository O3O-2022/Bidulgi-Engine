#pragma once
// Play mode (queue 3-6). Play runs the game on a copy of the edited world: Start() keeps the edited scene as a
// snapshot and opens a fresh command-history layer, so the open scene becomes the play world (the Scene view,
// Hierarchy, Inspector and gizmos all work on it, and Ctrl+Z only undoes edits made while playing). Stop()
// puts the edited world back exactly as it was, with its own undo history. Values the user changed while
// playing (set commands still done at Stop) are offered afterwards: KeepPending() applies them to the edited
// world through commands, as one undo step; DiscardPending() forgets them. What the game itself changes
// (behaviours such as Rotator) is never kept.
#include "AI/BtWorld.h"
#include "AI/NavWorld.h"
#include "AI/SenseWorld.h"
#include "Anim/AnimationSystem.h"
#include "Anim/NotifyRunner.h"
#include "Sequencer/SequencePlayback.h"
#include "Core/Command.h"
#include "Physics/PhysicsWorld.h"
#include "Scene/CameraShake.h"
#include "Scripting/BehaviourRunner.h"
#include "Graph/GraphRunner.h"
#include "Scripting/LuaRunner.h"
#include "GameUI/UIRuntime.h"
#include "Runtime/RuntimeDebug.h"
#include "Audio/AudioRunner.h"
#include "Net/NetWorld.h"
#include <map>
#include <string>
#include <vector>

namespace bdg {
class EditorModel;

class PlayMode {
public:
  bool Start(EditorModel& model);
  bool Stop(EditorModel& model);
  // Runs the built-in behaviours for dt seconds of game time (Rotator for now; scripts come with M4).
  void Tick(EditorModel& model, double dt);
  bool Playing() const { return playing_; }
  // Play mode tools (queue 3-6b): pause (also before Play: the game starts paused), one frame at a time, and a
  // time scale for game time (0.1x .. 4x).
  void SetPaused(bool p) { paused_ = p; if (!p) step_ = false; audio_.SetPaused(p); }
  bool Paused() const { return paused_; }
  void Step() { if (playing_) { paused_ = true; step_ = true; } } // advance exactly one frame (1/60 s), then hold
  void SetTimeScale(float s);
  float TimeScale() const { return timeScale_; }
  static constexpr double kStepSeconds = 1.0 / 60.0;
  double Time() const { return time_; }      // game seconds since Start
  // Camera shake on the game camera (E-9): CameraShakeSource components (play on start, Play button) and
  // Camera.Shake calls, attenuated by distance; the Game view adds this offset to its camera.
  ShakeOffset Shake() const { return playing_ ? shaker_.Current() : ShakeOffset{}; }
  size_t ShakesPlaying() const { return shaker_.Active(); }
  const BehaviourRunner& Scripts() const { return scripts_; }
  BehaviourRunner& Scripts() { return scripts_; } // fixed step from the project settings
  UIRuntime& UiRuntime() { return uiRt_; }
  RuntimeDebug& Debug() { return debug_; }
  // The variables of an object's behaviours: {"csharp":{"Type":{..}},"lua":{..},"graph":{..}} (the runtime state panel).
  std::string BehaviourVars(const std::string& object);
  LuaRunner& Lua() { return lua_; }               // Lua scripts (5-3): tests read their fields
  GraphRunner& Graphs() { return graphs_; }       // graphs (5-1): tests read their variables and waits (4-6b)
  const AudioRunner& Audio() const { return audio_; } // AudioSource components (6-3)
  // Animators (7-1): updated after the scripts each frame (their Play / SetFloat / SetTrigger calls apply the same
  // frame); events reach the object's Behaviours as OnAnimationEvent(string name).
  const AnimationSystem& Animation() const { return anim_; }
  const NotifyRunner& Notifies() const { return notify_; } // lane C: what notifies played
  const SequenceRunner& Sequences() const { return sequences_; } // 7-2: SequencePlayer components
  uint64_t Frames() const { return frames_; } // ticks since Start
  // Physics (6-2): stepped on the fixed step (Scripts().fixedStep / maxFixedSteps), before C# FixedUpdate; collision
  // and trigger events go to the object's Behaviours right after each step. Gravity from the project settings.
  PhysicsWorld::Settings physicsSettings;
  // Multiplayer (round 7): how this game plays on the network (the editor's Play options, the player's --server /
  // --connect). Standalone = no network. The world arrives from the server for a client.
  NetSettings netSettings;
  NetWorld& Net() { return net_; }
  const NetWorld& Net() const { return net_; }
  const PhysicsWorld& Physics() const { return physics_; }
  const NavWorld& Nav() const { return nav_; } // AI-1: agents and the baked mesh
  const BtWorld& Trees() const { return trees_; } // AI-2: behavior trees
  const SenseWorld& Senses() const { return senses_; } // AI-3
  float AiMs() const { return aiMs_; } // navigation, trees and senses of the last frame, their script events included
  float GuiMs() const { return guiMs_; } // the scripts' OnGUI of the last frame, handing the lists over included
  struct PhysicsCounts { uint64_t collisionEnter = 0, collisionExit = 0, triggerEnter = 0, triggerExit = 0; };
  const PhysicsCounts& PhysicsEvents() const { return physicsCounts_; } // since Start

  struct Change { Command cmd; std::string label; }; // "Crystal: Transform.position"
  const std::vector<Change>& Pending() const { return pending_; }
  int KeepPending(EditorModel& model); // returns how many values were applied
  void DiscardPending() { pending_.clear(); }

private:
  bool playing_ = false;
  std::string snapshot_;          // the edited world (scene text)
  std::vector<std::string> selection_;
  std::vector<Change> pending_;
  double time_ = 0;
  uint64_t frames_ = 0;
  bool paused_ = false, step_ = false;
  float timeScale_ = 1.f;
  CameraShaker shaker_;
  BehaviourRunner scripts_; // C# Behaviours (4-2)
  GraphRunner graphs_;      // GraphBehaviour components (5-1)
  LuaRunner lua_;           // LuaBehaviour components (5-3)
  UIRuntime uiRt_;          // UI screens, bindings, events (7-3)
  RuntimeDebug debug_;      // watches and the break condition (7-3b)
  PhysicsWorld physics_;    // 6-2
  PhysicsCounts physicsCounts_;
  double physicsAcc_ = 0;   // fixed-step clock when no C# runs
  void StepPhysics(EditorModel& m, double step);
  void TickNav(EditorModel& m, float dt);
  NavWorld nav_;            // AI-1
  BtWorld trees_;           // AI-2
  SenseWorld senses_;       // AI-3
  float aiMs_ = 0, guiMs_ = 0;
  AudioRunner audio_;       // AudioSource / AudioListener (6-3)
  AnimationSystem anim_;    // 7-1
  NotifyRunner notify_;     // lane C: notify sounds, effects, script calls
  SequenceRunner sequences_; // 7-2
  NetWorld net_;            // round 7
  bool StartNet(EditorModel& m, const NetSettings& s, std::string* error);
  bool shakesStarted_ = false;
  std::map<std::string, CameraShakeDef> shakeCache_; // asset name -> definition (read once per play)
  bool FindShake(EditorModel& m, const std::string& name, CameraShakeDef& out);
  void TickShakes(EditorModel& m, float dt);
};
}

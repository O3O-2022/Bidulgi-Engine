#pragma once
// Driving the scene from a sequence (queue 7-2):
//   SequenceApplier  writes a sequence's values at a time into the scene and remembers each value it changed the
//                    first time, so Restore() puts the scene back exactly (Unreal's "restore state"): the editor's
//                    preview never reaches the saved scene. Camera cuts drive SequenceCamera() (the Game view and the
//                    built game render from it while it is on), blended between cuts.
//   SequenceRunner   play mode: every SequencePlayer component plays its sequence (play on start, loop, speed,
//                    Play / Stop / Pause / SetTime), fires events (C# method + Graph event by name), sounds, effects
//                    and animations as their sections start, and sends OnSequenceFinished.
// Sequences are text documents in the project (read through AnimAssets: one store, one undo command "animasset").
#include "Render3D/Renderer3D.h"
#include "Sequencer/Sequence.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class AssetDatabase;
class BehaviourRunner;
class CommandBus;
class GraphRunner;
class Scene;

struct SequenceCameraState {
  bool on = false;
  Camera3D camera;
  std::string cut; // the cut's camera object
};
SequenceCameraState& SequenceCamera();
bool CameraOf(const Scene& scene, const std::string& object, Camera3D& out); // from the object's transform and Camera

std::shared_ptr<const SequenceDef> LoadSequence(const std::string& path); // null: missing or broken (warned once)
SequenceLoader SequenceFiles();                                          // LoadSequence as a loader

bool GetFieldJson(const Scene& scene, const std::string& object, const std::string& path, std::string& json);
bool SetFieldJson(Scene& scene, const std::string& object, const std::string& path, const std::string& json);

class SequenceApplier {
public:
  const AssetDatabase* assets = nullptr; // skinned models for anim tracks (editor preview poses)
  bool posePreview = false;              // anim tracks pose their objects (editor, outside play)
  void Apply(Scene& scene, const SequenceDef& def, float t, const SequenceLoader& load);
  void Restore(Scene& scene);
  bool Active() const { return !originals_.empty() || camera_ || !posed_.empty(); }
  size_t Saved() const { return originals_.size(); }

private:
  std::map<std::pair<std::string, std::string>, std::string> originals_;
  std::vector<std::string> posed_;
  bool camera_ = false;
};

class SequenceRunner {
public:
  struct Fired { std::string kind, object, name; float time = 0; }; // what fired, at which sequence time
  void Begin(Scene& scene, const AssetDatabase* assets);
  void Tick(Scene& scene, CommandBus& bus, float dt, BehaviourRunner* scripts, GraphRunner* graphs);
  void End(Scene& scene);
  size_t Players() const { return players_.size(); }
  std::vector<Fired> log; // capped

private:
  struct P {
    std::string path;
    std::shared_ptr<const SequenceDef> def;
    float time = 0;
    bool playing = false, first = true, finished = false;
    SequenceApplier apply;
    bool seen = false;
  };
  std::map<std::string, P> players_;
  const AssetDatabase* assets_ = nullptr;
  bool running_ = false;
};
}

#pragma once
// Animation in play mode (queue 7-1, 7-1b): every object with an Animator and a MeshRenderer naming a skinned model gets
// a runtime per graph layer (AnimatorRuntime: machine, shared variables, cross-fades). Each frame it takes the script
// calls waiting on the component (Play, SetFloat, SetTrigger, SetLayerWeight), advances the layers, samples and mixes
// the clips (blend spaces, override / additive layers over bone masks), moves the Transform by the root joint when
// rootMotion is on, runs the object's AnimatorIK (feet on the ground through physics raycasts, look-at / aim offset,
// reach, FABRIK chains), hands the skeleton to physics when its Ragdoll is active, and turns the pose into joint
// matrices (the Scene and Game views skin with them on the GPU). Live state, blend weights and variables go back to
// the component for the Inspector; the events crossed go back to PlayMode (C# OnAnimationEvent).
// Outside play mode skinned models show their rest pose (or the Animation editor's preview pose).
// Lane C: clips get the key layers of their .animedit (AnimAssets), montages play on slots over the layers
// (PlayMontage / StopMontage / JumpToSection), and the notifies of clips and montages come out as NotifyEvents
// (Begin / Tick / End for notify states, which always end: interrupted, blended out, stopped, looped, removed).
#include "Anim/AnimGraph.h"
#include "Anim/AnimEdit.h"
#include "Anim/Montage.h"
#include "Anim/RagdollSetup.h"
#include "Anim/SpringBones.h"
#include "Anim/Skeleton.h"
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace bdg {
class AssetDatabase;
class PhysicsWorld;
class Scene;
struct SceneObject;
struct AnimatorIK;
struct Ragdoll;
struct SpringBones;
struct Animator;

// Skeletal data of a project model by path (imported once without textures; the Scene view hands over what it
// imported so the file is read once). Null: not a skinned model, or not readable.
std::shared_ptr<const SkinnedModelData> SkinnedModel(const AssetDatabase* assets, const std::string& path);
void RememberSkinnedModel(const std::string& path, uint64_t hash, std::shared_ptr<const SkinnedModelData> data);
void ForgetSkinnedModels();
// A graph by path without a project (tests, generated content); found before the asset database.
void RememberAnimGraph(const std::string& path, std::shared_ptr<AnimGraphDef> graph);

class AnimationSystem {
public:
  void Begin(const AssetDatabase* assets);
  void BeginPreview(const AssetDatabase* assets); // the Animation editor's own system on a private scene: not the Active() one
  void End();
  bool Running() const { return running_; }
  struct Event { std::string object, name, state; };
  // physics: raycasts for foot IK and the bodies of ragdolls (null: no foot IK, no ragdolls)
  void Tick(Scene& scene, float dt, std::vector<Event>& events, PhysicsWorld* physics = nullptr);

  struct Pose {
    std::string mesh;                // the model it belongs to (MeshRenderer.mesh)
    std::vector<glm::mat4> skin;     // per joint: jointModel * inverseBind
    std::vector<glm::mat4> model;    // per joint: model space (tests, gizmos)
    uint64_t serial = 0;             // changes every update
    std::vector<float> morph;        // ANIM-8: the clips' morph weights (by the skeleton's morphNames)
    std::vector<char> morphSet;      // 1 = a clip animates that weight
  };
  const Pose* PoseOf(std::string_view objectId) const;

  // Lane C: notifies and montage events of the last updates (taken by play mode, which plays the sounds and effects
  // and calls the scripts). position / rotation: the bone (or the object) in world space after that update's pose.
  struct NotifyEvent {
    std::string object, source; // source: the clip or the montage path the notify belongs to
    AnimNotify notify;
    NotifyFire::Phase phase = NotifyFire::Phase::Point;
    float dt = 0;
    std::string key;            // the same for the Begin, Ticks and End of one notify state
    glm::vec3 position{0.f};
    glm::quat rotation{1.f, 0.f, 0.f, 0.f};
  };
  struct MontageEvent {
    std::string object, montage;
    bool ended = false;        // false: blending out
    bool interrupted = false;
  };
  std::vector<NotifyEvent> TakeNotifies();
  std::vector<MontageEvent> TakeMontageEvents();
  void EndNotifies(); // every active notify state of every object ends now (play stops); take them after
  const std::vector<MontageInstance>* MontagesOf(std::string_view objectId) const;
  // 7-1: a BlendBool node's weight of its "true" pose (-1: no such object / node); the runtime of machine m is
  // RuntimeOf(object, m) when the graph has a pose graph.
  float PoseNodeWeight(std::string_view objectId, int node) const;
  uint64_t NotifiesSent() const { return notifiesSent_; }
  const AnimatorRuntime* RuntimeOf(std::string_view objectId, size_t layer = 0) const;
  size_t Count() const { return insts_.size(); }
  uint64_t EventsSent() const { return eventsSent_; }
  bool RagdollActive(std::string_view objectId) const;
  // The running system (play mode or the built player); null outside play. The views read poses through it.
  static const AnimationSystem* Active();

private:
  struct Inst {
    std::string mesh, graphPath;
    std::shared_ptr<const SkinnedModelData> data;
    std::shared_ptr<AnimGraphDef> graph;
    std::vector<AnimatorRuntime> layers;           // [0] base, then the graph's layers
    std::vector<std::vector<char>> masks;          // per extra layer: joints it drives
    std::map<std::string, float> layerWeights;     // SetLayerWeight overrides by layer name
    std::shared_ptr<AnimatorRuntime::Params> params;
    std::vector<glm::mat4> restModel;
    Pose pose;
    float lift[2] = {0, 0}, hipDrop = 0;           // foot IK, smoothed
    glm::vec3 footNormal[2] = {{0, 1, 0}, {0, 1, 0}}; // ground normal under each foot (world), smoothed
    float handW[2] = {0, 0};                          // hand IK: how much each hand is placed, smoothed
    glm::vec3 handPos[2] = {{0, 0, 0}, {0, 0, 0}};    // where it is placed (model space), smoothed
    bool handHave[2] = {false, false};
    int ragdoll = -1;                              // PhysicsWorld handle
    RagdollBuild rag;                              // bodies <-> joints of the ragdoll
    float ragWeight = 0, ragTarget = 0, ragRate = 0; // physics share now, where it is going, per second
    bool ragPartial = false;                       // a hit reaction (bones above Ragdoll::hitRoot kinematic)
    float ragHitTimer = 0;
    std::vector<glm::mat4> animModel, ragModel;    // scratch: the animated pose, the ragdoll's
    SpringState springs;
    std::vector<SpringChainDef> springChains;
    std::vector<SpringColliderDef> springColliders;
    bool seen = false;
    // lane C
    std::shared_ptr<std::vector<AnimClip>> extraClips; // .anim clips made for this model
    mutable std::map<std::string, std::shared_ptr<const AnimClipEdit>> edits; // by clip (null: none), at editsRev
    uint64_t editsRev = 0;
    struct ClipNotifies { std::string clip; NotifyTracker tracker; std::shared_ptr<const AnimClipEdit> edit; };
    std::vector<ClipNotifies> clipNotifies;          // per layer: the clip whose notifies fire
    std::vector<MontageInstance> montages;           // oldest first (older ones blend out under newer)
    std::vector<std::vector<char>> montageMasks;     // per montage: its slot's joints
    std::vector<std::string> montagePaths;
    // 7-1: the pose graph's per-node state, and scratch reused every frame (no allocation once warm)
    struct PoseNodeState {
      float w = 0;                            // BlendBool: weight of "true"
      std::vector<float> ws;                  // BlendInt: per pose
      std::vector<char> mask;                 // LayeredBlend
      std::vector<int> in;                    // input nodes
      std::vector<glm::mat4> model;           // IK scratch
      std::vector<std::pair<int, float>> chain;
      uint64_t tick = 0;
    };
    std::vector<PoseNodeState> poseNodes;
    std::vector<std::string> graphSlots;      // slots a Slot node or a state takes
    LocalPose pose0;
    std::vector<AnimatorRuntime::ClipSample> liveSamples;
    std::vector<AnimatorRuntime::ClipSample> notifySamples;
    mutable std::deque<LocalPose> pool;
    mutable size_t poolTop = 0;
    mutable std::deque<std::vector<AnimatorRuntime::ClipSample>> samplePool;
    mutable size_t sampleTop = 0;
  };
  std::map<std::string, Inst, std::less<>> insts_;
  std::map<std::string, std::shared_ptr<AnimGraphDef>> graphs_; // by path; null = could not be read (warned once)
  const AssetDatabase* assets_ = nullptr;
  bool running_ = false;
  uint64_t eventsSent_ = 0;
  std::vector<NotifyEvent> notifies_;
  std::vector<MontageEvent> montageEvents_;
  uint64_t notifiesSent_ = 0;
  std::shared_ptr<AnimGraphDef> LoadGraph(const std::string& path);
  const AnimClip* ClipOf(const Inst& in, const std::string& name) const;
  const AnimClipEdit* EditOf(const Inst& in, const std::string& clip) const;
  void EmitFires(Inst& in, const std::string& id, const std::string& source, const std::vector<AnimNotify>& list, const std::vector<NotifyFire>& fires);
  void TickNotifiesAndMontages(Inst& in, const std::string& id, Animator& anim, float dt);
  void PlaceNotifies(const Inst& in, Scene& scene, const std::string& id, size_t from);
  void SetUp(Inst& in, const SceneObject& o, const std::string& id, const std::string& clip);
  void SampleLayer(const Inst& in, const AnimatorRuntime& rt, bool atStart, LocalPose& pose, int depth = 0) const;
  void EvalPose(Inst& in, Scene& scene, const std::string& id, int node, float dt, LocalPose& out, int depth = 0);
  void ApplyMontages(const Inst& in, LocalPose& pose, const std::string* slot) const;
  LocalPose& AcquirePose(const Inst& in) const;
  std::vector<AnimatorRuntime::ClipSample>& AcquireSamples(const Inst& in) const;
  std::vector<std::string> stack_;
  std::vector<AnimatorRuntime::FiredEvent> fired_;
  uint64_t tick_ = 0;
  const std::string emptyString_;
  void Evaluate(Inst& in, Scene& scene, const std::string& id, bool rootMotion, float dt, PhysicsWorld* physics);
  void ApplyIK(Inst& in, Scene& scene, const std::string& id, AnimatorIK& ik, LocalPose& pose, std::vector<glm::mat4>& model, float dt,
               PhysicsWorld* physics);
  struct FootSettings {
    std::string left = "LeftFoot", right = "RightFoot";
    float maxStep = 0.45f, footHeight = 0.f, smoothing = 14.f, maxTilt = 35.f, alpha = 1.f;
    bool align = true;
    float kneeMin = 0.f;
  };
  // Feet on the ground under them (raycasts), hips lowered for the lower foot, feet turned to the slope. tilt: degrees.
  void FootPlace(Inst& in, Scene& scene, const std::string& id, const FootSettings& fs, LocalPose& pose, std::vector<glm::mat4>& model, float dt,
                 PhysicsWorld* physics, float lift[2], float tilt[2]);
  // Hand IK: each hand onto a handle object or the wall in front of its shoulder; live[f] = how much it is placed.
  void HandPlace(Inst& in, Scene& scene, const std::string& id, const AnimatorIK& ik, LocalPose& pose, std::vector<glm::mat4>& model, float dt,
                 PhysicsWorld* physics, float live[2]);
  bool ApplyRagdoll(Inst& in, Scene& scene, const std::string& id, Ragdoll& rag, const LocalPose& pose, std::vector<glm::mat4>& model,
                    float dt, PhysicsWorld* physics);
  void ApplySprings(Inst& in, Scene& scene, const std::string& id, SpringBones& sb, LocalPose& pose, std::vector<glm::mat4>& model, float dt);
  float CurveValue(const Inst& in, const std::string& name) const; // a float curve of the base layer's clips (weighted)
  PhysicsWorld* physics_ = nullptr; // during Tick (FootPlacement nodes)
};

// The Animation editor's pose for an object outside play (the views skin with it when no system runs).
void SetPreviewPose(const std::string& objectId, AnimationSystem::Pose pose);
void ClearPreviewPoses();
const AnimationSystem::Pose* PreviewPoseOf(std::string_view objectId);
// A bone mask: the named joints and everything under them (none named: every joint).
std::vector<char> BoneMask(const Skeleton& sk, const std::vector<std::string>& roots, const std::string& what);
}

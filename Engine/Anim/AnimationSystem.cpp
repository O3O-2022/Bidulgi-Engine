#include "Anim/AnimationSystem.h"
#include "Anim/AnimAssets.h"
#include "Anim/IK.h"
#include "Anim/RagdollSetup.h"
#include "Anim/SpringBones.h"
#include "Physics/PhysicsWorld.h"
#include "Assets/AssetDatabase.h"
#include "Assets/ModelImport.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <iterator>
#include <glm/gtc/matrix_transform.hpp>
#include <mutex>

namespace bdg {
namespace {
struct CachedModel { uint64_t hash = 0; std::shared_ptr<const SkinnedModelData> data; bool failed = false; };
std::map<std::string, CachedModel>& Models() {
  static std::map<std::string, CachedModel> m;
  return m;
}
std::mutex g_modelsMutex;
const AnimationSystem* g_active = nullptr;
uint64_t g_poseSerial = 0;

const AssetRecord* FindAsset(const AssetDatabase* db, const std::string& path) {
  if (!db || path.empty()) return nullptr;
  if (const AssetRecord* r = db->ByPath(path)) return r;
  for (const AssetRecord* r : db->All()) { // a file name alone
    const size_t slash = r->path.find_last_of('/');
    if ((slash == std::string::npos ? r->path : r->path.substr(slash + 1)) == path) return r;
  }
  return nullptr;
}

std::string FullPath(const AssetDatabase* db, const std::string& rel) { return db->Root() + "/" + rel; }

// The root joint's local translation in a clip at time t (rest value when the clip does not move it).
glm::vec3 RootTranslation(const AnimClip& clip, int joint, float t, const glm::vec3& rest) {
  for (const AnimChannel& c : clip.channels) {
    if (c.joint != joint || c.path != AnimChannel::Translation || c.times.empty()) continue;
    LocalPose p;
    p.t.assign((size_t)joint + 1, rest);
    p.r.assign((size_t)joint + 1, glm::quat(1, 0, 0, 0));
    p.s.assign((size_t)joint + 1, glm::vec3(1));
    AnimClip one;
    one.channels.push_back(c);
    SampleClip(one, t, p);
    return p.t[joint];
  }
  return rest;
}
}

std::shared_ptr<const SkinnedModelData> SkinnedModel(const AssetDatabase* assets, const std::string& path) {
  const AssetRecord* rec = FindAsset(assets, path);
  if (!rec) { // not in a project (tests, or a file the database has not seen): only what was handed over
    std::lock_guard<std::mutex> lock(g_modelsMutex);
    auto it = Models().find(path);
    return it == Models().end() ? nullptr : it->second.data;
  }
  {
    std::lock_guard<std::mutex> lock(g_modelsMutex);
    auto it = Models().find(rec->path);
    if (it != Models().end() && it->second.hash == rec->hash) return it->second.data;
  }
  ImportedModel im;
  std::string err;
  std::shared_ptr<const SkinnedModelData> data;
  if (ImportModel(PathU8(FullPath(assets, rec->path)), im, &err, false)) data = im.skinned;
  else LogWarn("animation: {} did not import: {}", rec->path, err);
  RememberSkinnedModel(rec->path, rec->hash, data);
  return data;
}

void RememberSkinnedModel(const std::string& path, uint64_t hash, std::shared_ptr<const SkinnedModelData> data) {
  std::lock_guard<std::mutex> lock(g_modelsMutex);
  Models()[path] = {hash, std::move(data), false};
}

void ForgetSkinnedModels() {
  std::lock_guard<std::mutex> lock(g_modelsMutex);
  Models().clear();
}

const AnimationSystem* AnimationSystem::Active() { return g_active; }

// ---- lane C: preview poses, masks ----
namespace {
std::map<std::string, AnimationSystem::Pose, std::less<>>& PreviewPoses() {
  static std::map<std::string, AnimationSystem::Pose, std::less<>> p;
  return p;
}
}
void SetPreviewPose(const std::string& id, AnimationSystem::Pose pose) {
  pose.serial = ++g_poseSerial;
  PreviewPoses()[id] = std::move(pose);
}
void ClearPreviewPoses() { PreviewPoses().clear(); }
const AnimationSystem::Pose* PreviewPoseOf(std::string_view id) {
  auto it = PreviewPoses().find(id);
  return it == PreviewPoses().end() ? nullptr : &it->second;
}
std::vector<char> BoneMask(const Skeleton& sk, const std::vector<std::string>& roots, const std::string& what) {
  std::vector<char> mask(sk.joints.size(), 0);
  for (const std::string& b : roots) {
    const int j = sk.Find(b);
    if (j < 0) LogWarn("animation: {}: no bone '{}'", what, b);
    else mask[j] = 1;
  }
  if (roots.empty()) std::fill(mask.begin(), mask.end(), 1);
  for (size_t j = 0; j < sk.joints.size(); ++j) // parents come first
    if (sk.joints[j].parent >= 0 && mask[sk.joints[j].parent]) mask[j] = 1;
  return mask;
}

void AnimationSystem::Begin(const AssetDatabase* assets) {
  assets_ = assets;
  {
    std::error_code ec;
    AnimAssets::Instance().SetRoot(assets ? assets->Root() : PathToU8(std::filesystem::current_path(ec) / "Assets"));
  }
  notifies_.clear();
  montageEvents_.clear();
  notifiesSent_ = 0;
  insts_.clear();
  graphs_.clear();
  running_ = true;
  eventsSent_ = 0;
  g_active = this;
}

void AnimationSystem::BeginPreview(const AssetDatabase* assets) {
  assets_ = assets;
  notifies_.clear();
  montageEvents_.clear();
  notifiesSent_ = 0;
  insts_.clear();
  graphs_.clear();
  running_ = true;
  eventsSent_ = 0;
}

void AnimationSystem::End() {
  if (running_ && (insts_.size() || eventsSent_)) LogInfo("animation: stopped ({} animators, {} events)", insts_.size(), eventsSent_);
  insts_.clear();
  graphs_.clear();
  notifies_.clear();
  montageEvents_.clear();
  running_ = false;
  if (g_active == this) g_active = nullptr;
}

const AnimationSystem::Pose* AnimationSystem::PoseOf(std::string_view id) const {
  auto it = insts_.find(id);
  return it == insts_.end() || it->second.pose.skin.empty() ? nullptr : &it->second.pose;
}

const AnimatorRuntime* AnimationSystem::RuntimeOf(std::string_view id, size_t layer) const {
  auto it = insts_.find(id);
  return it == insts_.end() || layer >= it->second.layers.size() ? nullptr : &it->second.layers[layer];
}

bool AnimationSystem::RagdollActive(std::string_view id) const {
  auto it = insts_.find(id);
  return it != insts_.end() && it->second.ragdoll >= 0;
}

namespace {
std::map<std::string, std::shared_ptr<AnimGraphDef>>& KnownGraphs() {
  static std::map<std::string, std::shared_ptr<AnimGraphDef>> g;
  return g;
}
}
void RememberAnimGraph(const std::string& path, std::shared_ptr<AnimGraphDef> graph) {
  std::lock_guard<std::mutex> lock(g_modelsMutex);
  if (graph) KnownGraphs()[path] = std::move(graph);
  else KnownGraphs().erase(path);
}

std::shared_ptr<AnimGraphDef> AnimationSystem::LoadGraph(const std::string& path) {
  if (auto it = graphs_.find(path); it != graphs_.end()) return it->second;
  {
    std::lock_guard<std::mutex> lock(g_modelsMutex);
    if (auto k = KnownGraphs().find(path); k != KnownGraphs().end()) return graphs_[path] = k->second;
  }
  std::shared_ptr<AnimGraphDef> g;
  const AssetRecord* rec = FindAsset(assets_, path);
  std::string text, err;
  if (!rec || !ReadTextU8(FullPath(assets_, rec->path), text)) LogWarn("animation: graph {} not found in the project", path);
  else {
    auto def = std::make_shared<AnimGraphDef>();
    if (ParseAnimGraph(text, *def, &err)) g = def;
    else LogWarn("animation: {}: {}", rec->path, err);
  }
  graphs_[path] = g;
  return g;
}

void AnimationSystem::SetUp(Inst& in, const SceneObject& o, const std::string& id, const std::string& clip) {
  in.data = SkinnedModel(assets_, in.mesh);
  if (!in.data && !in.mesh.empty()) LogWarn("animation: {} ({}): {} has no skeleton to animate", o.name, id, in.mesh);
  if (!in.graphPath.empty()) in.graph = LoadGraph(in.graphPath);
  std::shared_ptr<const SkinnedModelData> data = in.data;
  in.extraClips = std::make_shared<std::vector<AnimClip>>();
  if (data) *in.extraClips = AnimAssets::Instance().ClipsFor(in.mesh, data->skeleton);
  std::shared_ptr<std::vector<AnimClip>> extra = in.extraClips;
  auto duration = [data, extra](const std::string& c) -> float {
    const AnimClip* a = data ? data->Clip(c) : nullptr;
    if (!a || (!c.empty() && a->name != c))
      for (const AnimClip& x : *extra)
        if (x.name == c) return x.duration;
    return a ? a->duration : -1.f;
  };
  in.params = std::make_shared<AnimatorRuntime::Params>();
  if (in.graph)
    for (const AnimGraphDef::Var& v : in.graph->vars) (*in.params)[v.name] = 0.f;
  in.layers.assign(1, AnimatorRuntime{});
  in.layers[0].Init(in.graph.get(), duration, 0, in.params);
  in.layers[0].Start(clip.empty() && !in.graph && data && !data->clips.empty() ? data->clips[0].name : clip);
  in.masks.clear();
  in.poseNodes.clear();
  in.graphSlots.clear();
  const bool poseGraph = in.graph && in.graph->OutputNode() >= 0;
  if (in.graph && data && poseGraph) {
    // 7-1: one runtime per state machine (layers[i] runs machine i: pose nodes and machine states sample them)
    for (size_t m = 1; m < in.graph->machines.size(); ++m) {
      AnimatorRuntime rt;
      rt.Init(in.graph.get(), duration, (int)m, in.params);
      rt.Start("");
      in.layers.push_back(std::move(rt));
    }
    for (const AnimGraphDef::PoseNode& n : in.graph->pose) {
      Inst::PoseNodeState ps;
      for (const std::string& input : n.inputs) ps.in.push_back(input.empty() ? -1 : in.graph->FindPose(input));
      if (n.op == AnimGraphDef::PoseNode::Op::Layered) {
        std::vector<std::string> roots = n.bones;
        if (!n.fromBone.empty()) roots.push_back(n.fromBone);
        ps.mask = BoneMask(data->skeleton, roots, std::format("pose node '{}' of {}", n.id, in.mesh));
      }
      if (n.op == AnimGraphDef::PoseNode::Op::BlendInt) ps.ws.assign(n.inputs.size(), 0.f);
      if (n.op == AnimGraphDef::PoseNode::Op::BlendBool) ps.w = 1.f; // starts on the "true" side until the first update
      if (n.op == AnimGraphDef::PoseNode::Op::Slot) in.graphSlots.push_back(n.slot);
      in.poseNodes.push_back(std::move(ps));
    }
    for (const AnimGraphDef::Machine& m : in.graph->machines)
      for (const AnimGraphDef::State& st : m.states)
        if (!st.slot.empty()) in.graphSlots.push_back(st.slot);
  } else if (in.graph && data)
    for (const AnimGraphDef::Layer& l : in.graph->layers) {
      AnimatorRuntime rt;
      rt.Init(in.graph.get(), duration, l.machine, in.params);
      rt.Start("");
      in.layers.push_back(std::move(rt));
      std::vector<std::string> roots = l.bones;
      if (!l.fromBone.empty()) roots.push_back(l.fromBone);
      in.masks.push_back(BoneMask(data->skeleton, roots, std::format("layer '{}' of {}", l.name, in.mesh)));
    }
  if (data) {
    LocalPose rest;
    RestPose(data->skeleton, rest);
    PoseToModel(data->skeleton, rest, in.restModel);
  }
}

void AnimationSystem::Tick(Scene& scene, float dt, std::vector<Event>& events, PhysicsWorld* physics) {
  if (!running_) return;
  ++tick_;
  physics_ = physics;
  for (auto& [id, in] : insts_) in.seen = false;
  stack_.assign(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack_.empty()) {
    const std::string id = std::move(stack_.back());
    stack_.pop_back();
    SceneObject* o = scene.Find(id);
    if (!o) continue;
    for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack_.push_back(*c);
    Component* ac = o->Find("Animator");
    Component* mc = ac ? o->Find("MeshRenderer") : nullptr;
    if (!ac) continue;
    Animator& anim = *static_cast<Animator*>(ac->data);
    const std::string& mesh = mc ? static_cast<const MeshRenderer*>(mc->data)->mesh : emptyString_;
    auto it = insts_.find(id);
    if (it == insts_.end() || it->second.mesh != mesh || it->second.graphPath != anim.graph) {
      if (it != insts_.end() && it->second.ragdoll >= 0 && physics) physics->RemoveRagdoll(it->second.ragdoll);
      Inst in;
      in.mesh = mesh;
      in.graphPath = anim.graph;
      SetUp(in, *o, id, anim.clip);
      it = insts_.insert_or_assign(id, std::move(in)).first;
    }
    Inst& in = it->second;
    in.seen = true;
    for (const AnimatorOp& op : anim.pending) {
      if (op.kind == AnimatorOp::Play) { // the first layer whose machine has that state (else the base: a clip by name)
        size_t l = 0;
        for (size_t k = 0; k < in.layers.size(); ++k)
          if (in.layers[k].HasState(op.name)) { l = k; break; }
        if (!in.layers[l].PlayState(op.name, op.value < 0 ? anim.crossFade : op.value))
          LogWarn("animation: {}: no state or clip \"{}\" to play", o->name, op.name);
      } else if (op.kind >= AnimatorOp::PlayMontage) {
        continue; // montage calls: below, after the layers move
      } else if (op.kind == AnimatorOp::SetTrigger) (*in.params)[op.name] = 1.f;
      else if (op.kind == AnimatorOp::LayerWeight) in.layerWeights[op.name] = std::clamp(op.value, 0.f, 1.f);
      else (*in.params)[op.name] = op.value;
    }
    fired_.clear();
    for (AnimatorRuntime& rt : in.layers) rt.Update(dt, std::max(anim.speed, 0.f), fired_);
    for (AnimatorRuntime::FiredEvent& f : fired_) events.push_back({id, std::move(f.name), std::move(f.state)});
    eventsSent_ += fired_.size();
    const size_t firstNotify = notifies_.size();
    TickNotifiesAndMontages(in, id, anim, dt * std::max(anim.speed, 0.f));
    anim.pending.clear();
    Evaluate(in, scene, id, anim.rootMotion, dt, physics);
    PlaceNotifies(in, scene, id, firstNotify);
    const AnimatorRuntime& base = in.layers[0];
    anim.liveState = base.StateName();
    anim.liveFade = base.FadeWeight();
    if (anim.liveParams.size() == in.params->size()) { // same variables: copy the values in place (no allocation)
      size_t k = 0;
      for (const auto& [n, v] : *in.params) anim.liveParams[k++].second = v;
    } else anim.liveParams.assign(in.params->begin(), in.params->end());
    anim.liveBlend.clear();
    base.Samples(base.Fading() ? base.Next() : base.Current(), in.liveSamples);
    if (in.liveSamples.size() > 1 || ((base.Fading() ? base.Next() : base.Current()).blend && !in.liveSamples.empty()))
      for (const AnimatorRuntime::ClipSample& s : in.liveSamples)
        std::format_to(std::back_inserter(anim.liveBlend), "{}{} {:.2f}", anim.liveBlend.empty() ? "" : " · ", s.clip, s.weight);
  }
  for (auto it = insts_.begin(); it != insts_.end();) {
    if (it->second.seen) { ++it; continue; }
    { // the object (or its Animator) went: its notify states end, its montages end interrupted
      Inst& gone = it->second;
      std::vector<NotifyFire> fires;
      for (Inst::ClipNotifies& cn : gone.clipNotifies) {
        fires.clear();
        cn.tracker.EndAll(fires);
        if (cn.edit) EmitFires(gone, it->first, cn.clip, cn.edit->notifies, fires);
      }
      for (size_t m = 0; m < gone.montages.size(); ++m) {
        fires.clear();
        std::vector<MontageInstance::Event> evs;
        gone.montages[m].Stop(0.f, evs, fires);
        EmitFires(gone, it->first, gone.montagePaths[m], gone.montages[m].Notifies(), fires);
        for (const MontageInstance::Event& ev : evs)
          montageEvents_.push_back({it->first, gone.montagePaths[m], ev.kind == MontageInstance::Event::Kind::Ended, ev.interrupted});
      }
    }
    if (it->second.ragdoll >= 0 && physics) physics->RemoveRagdoll(it->second.ragdoll);
    it = insts_.erase(it);
  }
}

// Scratch poses and sample lists, reused frame after frame (a deque keeps references stable as it grows).
LocalPose& AnimationSystem::AcquirePose(const Inst& in) const {
  if (in.poolTop == in.pool.size()) in.pool.emplace_back();
  return in.pool[in.poolTop++];
}
std::vector<AnimatorRuntime::ClipSample>& AnimationSystem::AcquireSamples(const Inst& in) const {
  if (in.sampleTop == in.samplePool.size()) in.samplePool.emplace_back();
  return in.samplePool[in.sampleTop++];
}

// Montages playing on `slot` ("" = those whose slot no Slot node or state takes) over the pose, oldest first.
void AnimationSystem::ApplyMontages(const Inst& in, LocalPose& pose, const std::string* slot) const {
  const Skeleton& sk = in.data->skeleton;
  for (size_t m = 0; m < in.montages.size(); ++m) {
    const MontageInstance& mi = in.montages[m];
    const float w = mi.Weight();
    if (w <= 0.f || !mi.Def()) continue;
    const std::string& ms = mi.Def()->slot;
    if (slot ? ms != *slot : std::find(in.graphSlots.begin(), in.graphSlots.end(), ms) != in.graphSlots.end()) continue;
    const AnimClip* c = ClipOf(in, mi.Def()->clip);
    if (!c) continue;
    LocalPose& mp = AcquirePose(in);
    RestPose(sk, mp);
    SampleClip(*c, mi.ClipTime(), mp);
    if (const AnimClipEdit* edit = EditOf(in, mi.Def()->clip)) ApplyKeyLayers(sk, edit->layers, mi.ClipTime(), mp);
    const std::vector<char>& mask = in.montageMasks[m];
    for (size_t j = 0; j < pose.Size(); ++j) {
      if (!mask[j]) continue;
      pose.t[j] = glm::mix(pose.t[j], mp.t[j], w);
      pose.s[j] = glm::mix(pose.s[j], mp.s[j], w);
      pose.r[j] = glm::normalize(glm::slerp(pose.r[j], glm::dot(pose.r[j], mp.r[j]) < 0 ? -mp.r[j] : mp.r[j], w));
    }
    --in.poolTop;
  }
}

// One layer's pose: its clip samples mixed by weight, then cross-faded into the state it goes to. atStart: every clip
// at time 0 (the reference an additive layer's motion is measured from). A state that runs another machine samples
// that machine's runtime; a state with a slot gets the slot's montages over its pose.
void AnimationSystem::SampleLayer(const Inst& in, const AnimatorRuntime& rt, bool atStart, LocalPose& pose, int depth) const {
  const Skeleton& sk = in.data->skeleton;
  auto mix = [&](const AnimatorRuntime::Play& p, LocalPose& out) {
    RestPose(sk, out);
    if (p.sub >= 0) {
      if (depth < 4 && (size_t)p.sub < in.layers.size()) SampleLayer(in, in.layers[p.sub], atStart, out, depth + 1);
    } else {
      std::vector<AnimatorRuntime::ClipSample>& samples = AcquireSamples(in);
      rt.Samples(p, samples);
      float sum = 0;
      LocalPose& tmp = AcquirePose(in);
      for (const AnimatorRuntime::ClipSample& s : samples) {
        const AnimClip* c = ClipOf(in, s.clip);
        if (!c || s.weight <= 0) continue;
        const AnimClipEdit* edit = EditOf(in, s.clip); // lane C: the clip's key layers on top
        const float t = atStart ? 0.f : s.time;
        if (sum <= 0) {
          SampleClip(*c, t, out);
          if (edit) ApplyKeyLayers(sk, edit->layers, t, out);
          sum = s.weight;
          continue;
        }
        RestPose(sk, tmp);
        SampleClip(*c, t, tmp);
        if (edit) ApplyKeyLayers(sk, edit->layers, t, tmp);
        sum += s.weight;
        BlendPose(out, tmp, s.weight / sum);
      }
      --in.poolTop;
      --in.sampleTop;
    }
    if (const AnimGraphDef::Machine* m = rt.Machine(); m && p.state >= 0 && !m->states[p.state].slot.empty() && !atStart)
      ApplyMontages(in, out, &m->states[p.state].slot);
  };
  mix(rt.Current(), pose);
  if (rt.Fading()) {
    LocalPose& other = AcquirePose(in);
    mix(rt.Next(), other);
    BlendPose(pose, other, rt.FadeWeight());
    --in.poolTop;
  }
}

// 7-1: a node of the pose graph into `out` (inputs first). Weights of blend nodes move once per update.
void AnimationSystem::EvalPose(Inst& in, Scene& scene, const std::string& id, int node, float dt, LocalPose& out, int depth) {
  using Op = AnimGraphDef::PoseNode::Op;
  const Skeleton& sk = in.data->skeleton;
  if (node < 0 || depth > 32) {
    RestPose(sk, out);
    return;
  }
  const AnimGraphDef::PoseNode& n = in.graph->pose[node];
  Inst::PoseNodeState& ps = in.poseNodes[node];
  const bool step = ps.tick != tick_; // a node read by two others still moves once
  ps.tick = tick_;
  auto param = [&](const std::string& name) {
    if (name.rfind("curve:", 0) == 0) return CurveValue(in, name.substr(6)); // a float curve of the playing clip (7-1b)
    auto it = in.params->find(name);
    return it == in.params->end() ? 0.f : it->second;
  };
  auto input = [&](size_t k, LocalPose& dst) { EvalPose(in, scene, id, k < ps.in.size() ? ps.in[k] : -1, dt, dst, depth + 1); };
  const float rate = [&] { return n.blend > 0 ? dt / n.blend : 1.f; }();
  switch (n.op) {
    case Op::Machine:
      if (n.machineIndex >= 0 && (size_t)n.machineIndex < in.layers.size()) SampleLayer(in, in.layers[n.machineIndex], false, out);
      else RestPose(sk, out);
      break;
    case Op::BlendBool: {
      const float target = param(n.var) != 0.f ? 1.f : 0.f; // weight of the "true" pose
      if (step) ps.w = ps.w < target ? std::min(ps.w + rate, target) : std::max(ps.w - rate, target);
      if (ps.w >= 1.f - 1e-4f) input(0, out);
      else if (ps.w <= 1e-4f) input(1, out);
      else {
        input(1, out);
        LocalPose& b = AcquirePose(in);
        input(0, b);
        BlendPose(out, b, ps.w);
        --in.poolTop;
      }
      break;
    }
    case Op::BlendInt: {
      const int pick = std::clamp((int)std::lround(param(n.var)), 0, std::max((int)n.inputs.size() - 1, 0));
      if (step)
        for (size_t k = 0; k < ps.ws.size(); ++k) {
          const float target = (int)k == pick ? 1.f : 0.f;
          ps.ws[k] = ps.ws[k] < target ? std::min(ps.ws[k] + rate, target) : std::max(ps.ws[k] - rate, target);
        }
      float sum = 0;
      LocalPose& b = AcquirePose(in);
      RestPose(sk, out);
      for (size_t k = 0; k < ps.ws.size(); ++k) {
        if (ps.ws[k] <= 1e-4f) continue;
        if (sum <= 0) {
          input(k, out);
          sum = ps.ws[k];
          continue;
        }
        input(k, b);
        sum += ps.ws[k];
        BlendPose(out, b, ps.ws[k] / sum);
      }
      --in.poolTop;
      break;
    }
    case Op::Layered: {
      input(0, out);
      const float w = std::clamp(n.weightVar.empty() ? n.weight : param(n.weightVar), 0.f, 1.f);
      if (w <= 0.f || ps.mask.empty()) break;
      LocalPose& lp = AcquirePose(in);
      input(1, lp);
      if (n.additive) { // the blend pose's motion from its first frame (a machine input) or from the rest pose
        LocalPose& ref = AcquirePose(in);
        const int src = ps.in.size() > 1 ? ps.in[1] : -1;
        if (src >= 0 && in.graph->pose[src].op == Op::Machine && (size_t)in.graph->pose[src].machineIndex < in.layers.size())
          SampleLayer(in, in.layers[in.graph->pose[src].machineIndex], true, ref);
        else RestPose(sk, ref);
        for (size_t j = 0; j < out.Size(); ++j) {
          if (!ps.mask[j]) continue;
          out.t[j] += (lp.t[j] - ref.t[j]) * w;
          const glm::quat delta = glm::normalize(glm::inverse(ref.r[j]) * lp.r[j]);
          out.r[j] = glm::normalize(out.r[j] * glm::slerp(glm::quat(1, 0, 0, 0), delta, w));
        }
        --in.poolTop;
      } else
        for (size_t j = 0; j < out.Size(); ++j) {
          if (!ps.mask[j]) continue;
          out.t[j] = glm::mix(out.t[j], lp.t[j], w);
          out.s[j] = glm::mix(out.s[j], lp.s[j], w);
          out.r[j] = glm::normalize(glm::slerp(out.r[j], glm::dot(out.r[j], lp.r[j]) < 0 ? -lp.r[j] : lp.r[j], w));
        }
      --in.poolTop;
      break;
    }
    case Op::Slot:
      input(0, out);
      ApplyMontages(in, out, &n.slot);
      break;
    case Op::TwoBoneIK:
    case Op::LookAt: {
      input(0, out);
      const float alpha = std::clamp(n.weightVar.empty() ? n.weight : param(n.weightVar), 0.f, 1.f);
      const int end = sk.Find(n.bone);
      if (alpha <= 0.f || end < 0 || n.target.empty() || !scene.Find(n.target) || !scene.Find(id)) break;
      const glm::vec3 target = glm::vec3(glm::inverse(scene.WorldMatrix(id)) * glm::vec4(glm::vec3(scene.WorldMatrix(n.target)[3]), 1.f));
      PoseToModel(sk, out, ps.model);
      if (n.op == Op::TwoBoneIK) {
        const int mid = sk.joints[end].parent, upper = mid >= 0 ? sk.joints[mid].parent : -1;
        if (upper >= 0) TwoBoneIK(sk, out, ps.model, upper, mid, end, target, glm::vec3(0, -0.3f, -1.f), alpha);
      } else {
        ps.chain.assign(1, {end, 1.f});
        LookAt(sk, out, ps.model, ps.chain, glm::vec3(0, 0, 1), target, alpha, n.maxAngle);
      }
      break;
    }
    case Op::Fabrik: {
      input(0, out);
      const float alpha = std::clamp(n.weightVar.empty() ? n.weight : param(n.weightVar), 0.f, 1.f);
      const int tip = sk.Find(n.bone);
      if (alpha <= 0.f || tip < 0 || n.target.empty() || !scene.Find(n.target) || !scene.Find(id)) break;
      const glm::vec3 target = glm::vec3(glm::inverse(scene.WorldMatrix(id)) * glm::vec4(glm::vec3(scene.WorldMatrix(n.target)[3]), 1.f));
      const std::vector<int> chain = JointChain(sk, tip, n.chainLength);
      if (chain.size() < 2) break;
      LocalPose& before = AcquirePose(in);
      before = out;
      PoseToModel(sk, out, ps.model);
      Fabrik(sk, out, ps.model, chain, target);
      if (alpha < 1.f) {
        BlendPose(before, out, alpha);
        out = before;
      }
      --in.poolTop;
      break;
    }
    case Op::FootPlacement: {
      input(0, out);
      FootSettings fs;
      if (n.bones.size() > 0) fs.left = n.bones[0];
      if (n.bones.size() > 1) fs.right = n.bones[1];
      fs.maxStep = n.maxStep;
      fs.maxTilt = n.maxAngle;
      fs.alpha = std::clamp(n.weightVar.empty() ? n.weight : param(n.weightVar), 0.f, 1.f);
      if (!physics_ || !step) break; // once per update (the smoothing moves once)
      PoseToModel(sk, out, ps.model);
      float lift[2], tilt[2];
      FootPlace(in, scene, id, fs, out, ps.model, dt, physics_, lift, tilt);
      if (SceneObject* o = scene.Find(id))
        if (Component* ic = o->Find("AnimatorIK")) { // the live values show on the component when there is one
          AnimatorIK& ik = *static_cast<AnimatorIK*>(ic->data);
          ik.liveLeftLift = lift[0], ik.liveRightLift = lift[1], ik.liveHipDrop = in.hipDrop, ik.liveLeftTilt = tilt[0], ik.liveRightTilt = tilt[1];
        }
      break;
    }
    case Op::Output: input(0, out); break;
  }
}

float AnimationSystem::CurveValue(const Inst& in, const std::string& name) const {
  if (in.layers.empty()) return 0.f;
  const AnimatorRuntime& rt = in.layers[0];
  float v = 0;
  auto add = [&](const AnimatorRuntime::Play& p, float weight) {
    std::vector<AnimatorRuntime::ClipSample>& samples = AcquireSamples(in);
    rt.Samples(p, samples);
    for (const AnimatorRuntime::ClipSample& sm : samples)
      if (const AnimClipEdit* e = EditOf(in, sm.clip))
        if (const AnimCurve* c = e->Curve(name)) v += weight * sm.weight * c->Sample(sm.time);
    --in.sampleTop;
  };
  add(rt.Current(), rt.Fading() ? 1.f - rt.FadeWeight() : 1.f);
  if (rt.Fading()) add(rt.Next(), rt.FadeWeight());
  return v;
}

float AnimationSystem::PoseNodeWeight(std::string_view id, int node) const {
  auto it = insts_.find(id);
  if (it == insts_.end() || node < 0 || (size_t)node >= it->second.poseNodes.size()) return -1.f;
  return it->second.poseNodes[node].w;
}

void AnimationSystem::Evaluate(Inst& in, Scene& scene, const std::string& id, bool rootMotion, float dt, PhysicsWorld* physics) {
  if (!in.data || (in.data->skeleton.Empty() && in.data->skeleton.morphNames.empty()) || in.layers.empty()) return; // (a model without joints but with blend shapes still plays its weight clips)
  const Skeleton& sk = in.data->skeleton;
  SceneObject* obj = scene.Find(id);
  Component* rc = obj ? obj->Find("Ragdoll") : nullptr;
  Ragdoll* rag = rc ? static_cast<Ragdoll*>(rc->data) : nullptr;
  const bool ragOn = rag && physics && (in.ragdoll >= 0 || rag->active || rag->pendingWeight > 0 || !rag->pendingHits.empty());
  const bool limp = ragOn && !in.ragPartial && (in.ragdoll >= 0 || rag->active || rag->pendingWeight > 0); // no root motion
  in.poolTop = in.sampleTop = 0;
  LocalPose& pose = in.pose0;
  if (in.graph && !in.poseNodes.empty()) {
    EvalPose(in, scene, id, in.graph->OutputNode(), dt, pose); // 7-1: the AnimGraph
  } else {
    SampleLayer(in, in.layers[0], false, pose);
    // layers over the base: override (masked bones move towards the layer's pose) or additive (the layer's motion
    // from its clips' first frame added on top)
    for (size_t l = 1; l < in.layers.size() && in.graph && l - 1 < in.graph->layers.size(); ++l) {
      const AnimGraphDef::Layer& def = in.graph->layers[l - 1];
      float w = def.weight;
      if (auto it = in.layerWeights.find(def.name); it != in.layerWeights.end()) w = it->second;
      if (!def.weightVar.empty()) w = std::clamp(in.layers[l].Get(def.weightVar), 0.f, 1.f);
      if (w <= 0.f) continue;
      LocalPose& lp = AcquirePose(in);
      SampleLayer(in, in.layers[l], false, lp);
      const std::vector<char>& mask = in.masks[l - 1];
      if (def.additive) {
        LocalPose& ref = AcquirePose(in);
        SampleLayer(in, in.layers[l], true, ref);
        for (size_t j = 0; j < pose.Size(); ++j) {
          if (!mask[j]) continue;
          pose.t[j] += (lp.t[j] - ref.t[j]) * w;
          const glm::quat delta = glm::normalize(glm::inverse(ref.r[j]) * lp.r[j]);
          pose.r[j] = glm::normalize(pose.r[j] * glm::slerp(glm::quat(1, 0, 0, 0), delta, w));
        }
        --in.poolTop;
      } else {
        for (size_t j = 0; j < pose.Size(); ++j) {
          if (!mask[j]) continue;
          pose.t[j] = glm::mix(pose.t[j], lp.t[j], w);
          pose.s[j] = glm::mix(pose.s[j], lp.s[j], w);
          pose.r[j] = glm::normalize(glm::slerp(pose.r[j], glm::dot(pose.r[j], lp.r[j]) < 0 ? -lp.r[j] : lp.r[j], w));
        }
      }
      --in.poolTop;
    }
  }
  // lane C: montages on slots the graph does not take, oldest first (one blending out under a newer one blending in)
  ApplyMontages(in, pose, nullptr);
  std::vector<glm::mat4>& model = in.pose.model;
  PoseToModel(sk, pose, model);
  const int root = sk.root;
  if (rootMotion && root >= 0 && !limp) {
    // Horizontal motion of the root joint (model space): taken out of the pose (it plays in place) and added to the
    // Transform. Per clip sample of the base layer: from the clip start (offset) and since the last update (delta).
    const AnimatorRuntime& rt = in.layers[0];
    const glm::mat3 parent = sk.joints[root].parent >= 0 ? glm::mat3(model[sk.joints[root].parent]) : glm::mat3(1.f);
    glm::vec3 offset(0.f), delta(0.f);
    auto addPlay = [&](const AnimatorRuntime::Play& p, float weight) {
      std::vector<AnimatorRuntime::ClipSample>& samples = AcquireSamples(in);
      rt.Samples(p, samples);
      for (const AnimatorRuntime::ClipSample& s : samples) {
        const AnimClip* c = ClipOf(in, s.clip);
        const float w = weight * s.weight;
        if (!c || w <= 0) continue;
        const glm::vec3 rest = sk.joints[root].t;
        const glm::vec3 now = RootTranslation(*c, root, s.time, rest), start = RootTranslation(*c, root, 0.f, rest);
        glm::vec3 d = now - RootTranslation(*c, root, s.prevTime, rest);
        if (s.wrapped) d += RootTranslation(*c, root, s.duration, rest) - start;
        offset += parent * (now - start) * w;
        delta += parent * d * w;
      }
      --in.sampleTop;
    };
    addPlay(rt.Current(), rt.Fading() ? 1.f - rt.FadeWeight() : 1.f);
    if (rt.Fading()) addPlay(rt.Next(), rt.FadeWeight());
    offset.y = delta.y = 0.f;
    pose.t[root] -= glm::inverse(parent) * offset; // in place
    PoseToModel(sk, pose, model);
    if (obj && glm::dot(delta, delta) > 0.f)
      if (Component* tc = obj->Find("Transform")) {
        Transform& t = *static_cast<Transform*>(tc->data);
        const glm::vec3 world = glm::mat3(scene.WorldMatrix(id)) * delta;
        const glm::mat3 parentWorld = obj->parent.empty() ? glm::mat3(1.f) : glm::mat3(scene.WorldMatrix(obj->parent));
        const glm::vec3 local = glm::inverse(parentWorld) * world;
        t.position = {t.position.x + local.x, t.position.y + local.y, t.position.z + local.z};
      }
  }
  const bool fullyLimp = limp && in.ragdoll >= 0 && in.ragWeight >= 0.999f && in.ragTarget >= 0.999f;
  if (!fullyLimp) { // the animated pose: IK, then spring bones (the ragdoll blends over the result)
    if (Component* ic = obj ? obj->Find("AnimatorIK") : nullptr) ApplyIK(in, scene, id, *static_cast<AnimatorIK*>(ic->data), pose, model, dt, physics);
    if (Component* sc = obj ? obj->Find("SpringBones") : nullptr) ApplySprings(in, scene, id, *static_cast<SpringBones*>(sc->data), pose, model, dt);
  }
  if (ragOn) ApplyRagdoll(in, scene, id, *rag, pose, model, dt, physics);
  else if (rag) rag->liveWeight = 0.f, rag->liveBodies = 0, rag->livePartial = false;
  ModelToSkin(sk, model, in.pose.skin);
  in.pose.morph = pose.w;      // ANIM-8: morph weights animated by the clips
  in.pose.morphSet = pose.wSet;
  if (!sk.morphNames.empty() && obj)
    if (Component* mc = obj->Find("MorphTargets")) { // the component shows (and scripts read) what the clips drive
      MorphTargets& mt = *static_cast<MorphTargets*>(mc->data);
      for (size_t i = 0; i < pose.w.size() && i < pose.wSet.size() && i < sk.morphNames.size(); ++i)
        if (pose.wSet[i]) mt.SetWeight(sk.morphNames[i], pose.w[i]);
    }
  if (in.pose.mesh != in.mesh) in.pose.mesh = in.mesh;
  in.pose.serial = ++g_poseSerial; // never repeats, across play sessions too
}

void AnimationSystem::ApplyIK(Inst& in, Scene& scene, const std::string& id, AnimatorIK& ik, LocalPose& pose, std::vector<glm::mat4>& model,
                              float dt, PhysicsWorld* physics) {
  const Skeleton& sk = in.data->skeleton;
  const glm::mat4 world = scene.WorldMatrix(id), inv = glm::inverse(world);
  const glm::mat3 inv3 = glm::mat3(inv);
  auto targetOf = [&](const std::string& object, glm::vec3& out) {
    if (object.empty() || !scene.Find(object)) return false;
    out = glm::vec3(inv * glm::vec4(glm::vec3(scene.WorldMatrix(object)[3]), 1.f)); // model space
    return true;
  };
  if (ik.footIK && physics) { // feet on the ground (the graph's FootPlacement node does the same)
    FootSettings fs;
    fs.left = ik.leftFoot;
    fs.right = ik.rightFoot;
    fs.maxStep = ik.maxStep;
    fs.footHeight = ik.footHeight;
    fs.smoothing = ik.smoothing;
    fs.align = ik.alignFeet;
    fs.maxTilt = ik.maxFootTilt;
    fs.kneeMin = ik.kneeMin;
    float lift[2], tilt[2];
    FootPlace(in, scene, id, fs, pose, model, dt, physics, lift, tilt);
    ik.liveLeftLift = lift[0];
    ik.liveRightLift = lift[1];
    ik.liveHipDrop = in.hipDrop;
    ik.liveLeftTilt = tilt[0];
    ik.liveRightTilt = tilt[1];
  }
  // reach: a hand onto a target
  glm::vec3 target;
  if (ik.reachWeight > 0 && targetOf(ik.reachTarget, target)) {
    const std::vector<int> arm = JointChain(sk, sk.Find(ik.hand), 3);
    if (arm.size() == 3) TwoBoneIK(sk, pose, model, arm[0], arm[1], arm[2], target, glm::vec3(0, -0.3f, -1.f), ik.reachWeight, ik.elbowMin);
  }
  if (ik.handIK) {
    float live[2] = {0, 0};
    HandPlace(in, scene, id, ik, pose, model, dt, physics, live);
    ik.liveLeftHand = live[0];
    ik.liveRightHand = live[1];
  } else ik.liveLeftHand = ik.liveRightHand = 0.f;
  // FABRIK chain
  if (targetOf(ik.chainTarget, target) && !ik.chainEnd.empty()) {
    const std::vector<int> chain = JointChain(sk, sk.Find(ik.chainEnd), std::max(ik.chainLength, 2));
    if (!chain.empty()) Fabrik(sk, pose, model, chain, target);
  }
  // look-at / aim offset: the two bones above the head take `aimSpine` of the turn, the head the rest
  if (ik.lookWeight > 0 && targetOf(ik.lookAt, target)) {
    const int head = sk.Find(ik.head);
    if (head >= 0) {
      std::vector<std::pair<int, float>> chain;
      const std::vector<int> up = JointChain(sk, head, 3);
      for (size_t i = 0; i + 1 < up.size(); ++i) chain.push_back({up[i], ik.aimSpine * 0.5f});
      chain.push_back({head, 1.f});
      const glm::vec3 forward = glm::inverse(ModelRotation(in.restModel[head])) * glm::vec3(0, 0, 1); // models face +Z (glTF)
      ik.liveLookError = LookAt(sk, pose, model, chain, forward, target, ik.lookWeight, ik.maxLookAngle);
    }
  }
}

void AnimationSystem::HandPlace(Inst& in, Scene& scene, const std::string& id, const AnimatorIK& ik, LocalPose& pose, std::vector<glm::mat4>& model,
                                float dt, PhysicsWorld* physics, float live[2]) {
  const Skeleton& sk = in.data->skeleton;
  live[0] = live[1] = 0;
  const glm::mat4 world = scene.WorldMatrix(id), inv = glm::inverse(world);
  glm::vec3 forward = glm::vec3(world * glm::vec4(0, 0, 1, 0)); // models face +Z (glTF)
  forward = glm::length(forward) > 1e-5f ? glm::normalize(forward) : glm::vec3(0, 0, 1);
  const float k = std::clamp(dt * 14.f, 0.f, 1.f);
  std::vector<std::string> ignore; // the object itself and its parents (a character's capsule)
  for (const SceneObject* o = scene.Find(id); o; o = o->parent.empty() ? nullptr : scene.Find(o->parent)) ignore.push_back(o->id);
  const std::string* handle[2] = {&ik.leftHandle, &ik.rightHandle};
  const int hands[2] = {sk.Find(ik.leftHand), sk.Find(ik.rightHand)};
  for (int f = 0; f < 2; ++f) {
    const std::vector<int> arm = hands[f] >= 0 ? JointChain(sk, hands[f], 3) : std::vector<int>{};
    if (arm.size() != 3) continue;
    const glm::vec3 shoulder = glm::vec3(world * model[arm[0]][3]);
    const float armLen = glm::length(glm::vec3(model[arm[1]][3]) - glm::vec3(model[arm[0]][3])) + glm::length(glm::vec3(model[arm[2]][3]) - glm::vec3(model[arm[1]][3]));
    float want = 0;
    glm::vec3 targetWorld{0};
    if (!handle[f]->empty() && scene.Find(*handle[f])) { // a handle object: gripped when it is within the arm's reach
      targetWorld = glm::vec3(scene.WorldMatrix(*handle[f])[3]);
      const float dist = glm::length(targetWorld - shoulder);
      want = std::clamp((armLen * 1.1f - dist) / (0.25f * armLen), 0.f, 1.f);
    } else if (ik.wallHands && physics) { // the nearest thing in front of the shoulder
      const float reach = ik.handReach > 0 ? ik.handReach : armLen;
      PhysicsWorld::RayResult hit;
      if (physics->Raycast(shoulder, forward, reach + 0.05f, hit, ignore)) {
        const glm::vec3 n = glm::length(hit.normal) > 0.5f ? glm::normalize(hit.normal) : -forward;
        targetWorld = hit.point + n * ik.handOffset;
        want = std::clamp((reach - hit.distance) / (0.25f * reach), 0.f, 1.f);
      }
    }
    want *= ik.handWeight;
    const glm::vec3 targetModel = glm::vec3(inv * glm::vec4(targetWorld, 1.f));
    if (want > 0.f) {
      in.handPos[f] = in.handHave[f] ? glm::mix(in.handPos[f], targetModel, k) : targetModel; // the first grab snaps to the spot
      in.handHave[f] = true;
    }
    in.handW[f] += (want - in.handW[f]) * k;
    if (in.handW[f] < 0.002f) {
      in.handW[f] = 0.f;
      in.handHave[f] = false;
      continue;
    }
    TwoBoneIK(sk, pose, model, arm[0], arm[1], arm[2], in.handPos[f], glm::vec3(0, -0.3f, -1.f), in.handW[f], ik.elbowMin);
    live[f] = in.handW[f];
  }
}

void AnimationSystem::FootPlace(Inst& in, Scene& scene, const std::string& id, const FootSettings& fs, LocalPose& pose,
                                std::vector<glm::mat4>& model, float dt, PhysicsWorld* physics, float lift[2], float tilt[2]) {
  const Skeleton& sk = in.data->skeleton;
  lift[0] = lift[1] = tilt[0] = tilt[1] = 0;
  if (!physics) return;
  const glm::mat4 world = scene.WorldMatrix(id), inv = glm::inverse(world);
  const glm::mat3 inv3 = glm::mat3(inv);
  const float k = std::clamp(dt * fs.smoothing, 0.f, 1.f);
  std::vector<std::string> ignore; // the object itself and its parents (a character's capsule)
  for (const SceneObject* o = scene.Find(id); o; o = o->parent.empty() ? nullptr : scene.Find(o->parent)) ignore.push_back(o->id);
  const int feet[2] = {sk.Find(fs.left), sk.Find(fs.right)};
  float want[2] = {0, 0};
  glm::vec3 normal[2] = {{0, 1, 0}, {0, 1, 0}};
  for (int f = 0; f < 2; ++f) {
    if (feet[f] < 0) continue;
    const float height = fs.footHeight > 0 ? fs.footHeight : std::max(in.restModel[feet[f]][3].y, 0.f);
    const glm::vec3 foot = glm::vec3(world * model[feet[f]][3]);
    // how high the clip lifts the foot (a step in the air): kept above the ground under it, so walking still swings
    const float swing = std::max(model[feet[f]][3].y - in.restModel[feet[f]][3].y, 0.f);
    PhysicsWorld::RayResult hit;
    if (physics->Raycast(foot + glm::vec3(0, fs.maxStep, 0), {0, -1, 0}, 2 * fs.maxStep + height, hit, ignore)) {
      want[f] = std::clamp(hit.point.y + height + swing - foot.y, -fs.maxStep, fs.maxStep) * fs.alpha;
      if (glm::length(hit.normal) > 0.5f && swing < 0.05f) normal[f] = glm::normalize(hit.normal); // a planted foot follows the slope
    }
  }
  for (int f = 0; f < 2; ++f) {
    in.lift[f] += (want[f] - in.lift[f]) * k;
    in.footNormal[f] = glm::normalize(glm::mix(in.footNormal[f], normal[f], k));
  }
  in.hipDrop += (std::min({in.lift[0], in.lift[1], 0.f}) - in.hipDrop) * k;
  const int root = sk.root;
  if (root >= 0 && std::fabs(in.hipDrop) > 1e-5f) {
    const int p = sk.joints[root].parent;
    const glm::mat3 parent = p >= 0 ? glm::mat3(model[p]) : glm::mat3(1.f);
    pose.t[root] += glm::inverse(parent) * (inv3 * glm::vec3(0, in.hipDrop, 0));
    PoseToModel(sk, pose, model);
  }
  const glm::vec3 upModel = glm::normalize(inv3 * glm::vec3(0, 1, 0));
  for (int f = 0; f < 2; ++f) {
    lift[f] = in.lift[f];
    const std::vector<int> leg = feet[f] >= 0 ? JointChain(sk, feet[f], 3) : std::vector<int>{};
    if (leg.size() != 3) continue;
    const glm::quat footRot = ModelRotation(model[leg[2]]); // the clip's foot rotation, kept through the leg IK
    const glm::vec3 target = glm::vec3(model[leg[2]][3]) + inv3 * glm::vec3(0, in.lift[f] - in.hipDrop, 0);
    TwoBoneIK(sk, pose, model, leg[0], leg[1], leg[2], target, glm::vec3(0, 0, 1), 1.f, fs.kneeMin);
    if (!fs.align || fs.maxTilt <= 0) continue;
    // the foot turns with the ground: the rotation from straight up to the surface normal, limited to maxTilt
    const glm::vec3 n = glm::normalize(inv3 * in.footNormal[f]);
    glm::quat q = RotationBetween(upModel, n);
    const float angle = glm::degrees(2.f * std::acos(std::clamp(std::fabs(q.w), 0.f, 1.f)));
    if (angle > fs.maxTilt && angle > 1e-3f) q = glm::slerp(glm::quat(1, 0, 0, 0), q, fs.maxTilt / angle);
    q = glm::slerp(glm::quat(1, 0, 0, 0), q, fs.alpha);
    SetModelRotation(sk, pose, model, leg[2], glm::normalize(q * footRot));
    tilt[f] = std::min(angle, fs.maxTilt) * fs.alpha;
  }
}

namespace {
glm::mat4 BlendModel(const glm::mat4& a, const glm::mat4& b, float w) {
  if (w <= 0.f) return a;
  if (w >= 1.f) return b;
  const glm::quat ra = ModelRotation(a);
  glm::quat rb = ModelRotation(b);
  if (glm::dot(ra, rb) < 0) rb = -rb;
  const glm::vec3 scale(glm::length(glm::vec3(a[0])), glm::length(glm::vec3(a[1])), glm::length(glm::vec3(a[2])));
  glm::mat4 m = glm::mat4_cast(glm::normalize(glm::slerp(ra, rb, w)));
  m[0] *= scale.x, m[1] *= scale.y, m[2] *= scale.z;
  m[3] = glm::vec4(glm::mix(glm::vec3(a[3]), glm::vec3(b[3]), w), 1.f);
  return m;
}
} // namespace

bool AnimationSystem::ApplyRagdoll(Inst& in, Scene& scene, const std::string& id, Ragdoll& rag, const LocalPose& pose,
                                   std::vector<glm::mat4>& model, float dt, PhysicsWorld* physics) {
  const Skeleton& sk = in.data->skeleton;
  const glm::mat4 world = scene.WorldMatrix(id), inv = glm::inverse(world);
  auto rateFor = [](float seconds) { return seconds > 1e-4f ? 1.f / seconds : 1e9f; };
  auto remove = [&] {
    if (in.ragdoll >= 0) physics->RemoveRagdoll(in.ragdoll);
    in.ragdoll = -1;
    in.ragPartial = false;
    in.ragWeight = in.ragTarget = 0;
  };
  auto create = [&](int limpFrom) {
    if (!BuildRagdoll(sk, model, world, rag, limpFrom, in.rag)) return false;
    glm::vec3 velocity(0.f); // start with the character's speed
    for (const SceneObject* o = scene.Find(id); o; o = o->parent.empty() ? nullptr : scene.Find(o->parent))
      if (Component* rb = const_cast<SceneObject*>(o)->Find("Rigidbody")) {
        const Vec3 v = static_cast<const Rigidbody*>(rb->data)->velocity;
        velocity = {v.x, v.y, v.z};
        break;
      }
    in.ragdoll = physics->AddRagdoll(id, in.rag.bones, velocity);
    in.ragPartial = limpFrom >= 0;
    return in.ragdoll >= 0;
  };
  // what scripts asked for: Enable / Disable / BlendTo (full ragdoll), Hit (a hit reaction)
  if (rag.pendingWeight >= 0) {
    if (rag.pendingWeight > 0 && in.ragPartial) remove(); // a hit reaction becomes a full ragdoll
    in.ragTarget = rag.pendingWeight;
    in.ragRate = rateFor(rag.pendingSeconds >= 0 ? rag.pendingSeconds : rag.blendTime);
    rag.pendingWeight = rag.pendingSeconds = -1;
  } else if (rag.active && !in.ragPartial && in.ragTarget <= 0) { // turned on in the Inspector (or `active` set)
    in.ragTarget = 1;
    in.ragRate = rateFor(rag.blendTime);
  } else if (!rag.active && !in.ragPartial && in.ragTarget > 0) {
    in.ragTarget = 0;
    in.ragRate = rateFor(rag.blendTime);
  }
  if (in.ragdoll < 0 && in.ragTarget > 0 && !create(-1)) {
    remove();
    return false;
  }
  for (auto& [bone, impulse] : rag.pendingHits) {
    if (in.ragdoll < 0) {
      int from = sk.Find(rag.hitRoot);
      if (from < 0) from = sk.root;
      if (!create(from)) break;
      in.ragTarget = rag.hitWeight;
      in.ragRate = rateFor(0.06f);
    }
    if (in.ragPartial) in.ragHitTimer = rag.hitTime;
    int j = sk.Find(bone); // the bone, or its nearest simulated ancestor
    while (j >= 0 && in.rag.boneOfJoint[j] < 0) j = sk.joints[j].parent;
    if (j >= 0) physics->PushRagdollBone(in.ragdoll, in.rag.boneOfJoint[j], {impulse.x, impulse.y, impulse.z});
  }
  rag.pendingHits.clear();
  if (in.ragPartial && in.ragHitTimer > 0 && (in.ragHitTimer -= dt) <= 0) { // the hit is over: back to the animation
    in.ragTarget = 0;
    in.ragRate = rateFor(std::max(rag.blendTime, 0.25f));
  }
  if (in.ragdoll < 0) {
    rag.liveWeight = 0;
    return false;
  }
  // weight towards the target
  const float stepW = in.ragRate * dt;
  in.ragWeight = in.ragWeight < in.ragTarget ? std::min(in.ragWeight + stepW, in.ragTarget) : std::max(in.ragWeight - stepW, in.ragTarget);
  if (in.ragWeight <= 0.f && in.ragTarget <= 0.f) { // back to the Animator
    remove();
    rag.liveWeight = 0;
    rag.liveBodies = 0;
    rag.livePartial = false;
    return false;
  }
  std::vector<phys::BodyState> states;
  if (!physics->RagdollState(in.ragdoll, states)) return false;
  in.animModel = model;
  in.ragModel.resize(model.size());
  float speed = 0;
  for (size_t j = 0; j < sk.joints.size(); ++j) { // simulated joints from their bodies, the others follow their parent
    const int b = in.rag.boneOfJoint[j];
    if (b >= 0 && (size_t)b < states.size()) {
      const glm::mat4 bodyWorld = glm::translate(glm::mat4(1.f), states[b].position) * glm::mat4_cast(states[b].rotation);
      in.ragModel[j] = inv * bodyWorld * in.rag.boneToJoint[b];
      if (!in.rag.bones[b].kinematic) speed = std::max(speed, glm::length(states[b].velocity));
    } else {
      const int p = sk.joints[j].parent;
      in.ragModel[j] = p >= 0 ? in.ragModel[p] * JointLocalMatrix(pose, j) : JointLocalMatrix(pose, j);
    }
  }
  // kinematic bones (hit reactions) follow the animated pose; the limp ones hang from them
  for (size_t b = 0; b < in.rag.bones.size(); ++b)
    if (in.rag.bones[b].kinematic) {
      const glm::mat4 bodyWorld = world * in.animModel[in.rag.jointOfBone[b]] * glm::inverse(in.rag.boneToJoint[b]);
      physics->DriveRagdollBone(in.ragdoll, (int)b, glm::vec3(bodyWorld[3]), ModelRotation(bodyWorld), dt);
    }
  const int limpFrom = in.ragPartial ? [&] { int f = sk.Find(rag.hitRoot); return f < 0 ? sk.root : f; }() : -1;
  for (size_t j = 0; j < sk.joints.size(); ++j) {
    float w = in.ragWeight * in.rag.weight[j];
    if (limpFrom >= 0 && !JointUnder(sk, (int)j, limpFrom)) w = 0;
    model[j] = BlendModel(in.animModel[j], in.ragModel[j], w);
  }
  rag.liveWeight = in.ragWeight;
  rag.liveSpeed = speed;
  rag.liveBodies = (int32_t)in.rag.bones.size();
  rag.livePartial = in.ragPartial;
  return true;
}

void AnimationSystem::ApplySprings(Inst& in, Scene& scene, const std::string& id, SpringBones& sb, LocalPose& pose, std::vector<glm::mat4>& model,
                                   float dt) {
  const Skeleton& sk = in.data->skeleton;
  in.springChains.clear();
  for (const SpringChain& c : sb.chains) {
    SpringChainDef d;
    d.root = sk.Find(c.root);
    if (d.root < 0) continue;
    d.length = c.length;
    d.stiffness = c.stiffness;
    d.damping = c.damping;
    d.gravity = c.gravity;
    d.radius = c.radius;
    in.springChains.push_back(d);
  }
  in.springColliders.clear();
  for (const SpringCollider& c : sb.colliders)
    if (const int b = sk.Find(c.bone); b >= 0) in.springColliders.push_back({b, c.radius, c.length});
  SolveSprings(sk, pose, model, scene.WorldMatrix(id), in.springChains, in.springColliders, in.springs, dt, sb.weight);
  sb.liveOffset = in.springs.offset;
  sb.liveSpeed = in.springs.speed;
}

// ---- lane C: edited clips, montages, notifies ----
const AnimClip* AnimationSystem::ClipOf(const Inst& in, const std::string& name) const {
  if (!in.data) return nullptr;
  if (const AnimClip* c = in.data->Clip(name)) return c;
  if (in.extraClips)
    for (const AnimClip& x : *in.extraClips)
      if (x.name == name) return &x;
  return nullptr;
}

const AnimClipEdit* AnimationSystem::EditOf(const Inst& in, const std::string& clip) const {
  if (auto it = in.edits.find(clip); it != in.edits.end()) return it->second.get();
  std::shared_ptr<const AnimClipEdit> e = AnimAssets::Instance().Edit(in.mesh, clip);
  in.edits[clip] = e;
  return e.get();
}

void AnimationSystem::EmitFires(Inst&, const std::string& id, const std::string& source, const std::vector<AnimNotify>& list,
                                const std::vector<NotifyFire>& fires) {
  for (const NotifyFire& f : fires) {
    if (f.index < 0 || (size_t)f.index >= list.size()) continue;
    NotifyEvent ev;
    ev.object = id;
    ev.source = source;
    ev.notify = list[f.index];
    ev.phase = f.phase;
    ev.dt = f.dt;
    ev.key = std::format("{}|{}|{}", id, source, f.index);
    if (f.phase != NotifyFire::Phase::Tick) ++notifiesSent_;
    notifies_.push_back(std::move(ev));
  }
}

void AnimationSystem::TickNotifiesAndMontages(Inst& in, const std::string& id, Animator& anim, float dt) {
  AnimAssets& store = AnimAssets::Instance();
  std::vector<NotifyFire> fires;
  std::vector<MontageInstance::Event> evs;
  auto sendEvents = [&](size_t m) {
    for (const MontageInstance::Event& ev : evs)
      montageEvents_.push_back({id, in.montagePaths[m], ev.kind == MontageInstance::Event::Kind::Ended, ev.interrupted});
    evs.clear();
  };
  const bool docsChanged = in.editsRev != store.Revision();
  if (docsChanged) {
    in.edits.clear();
    in.editsRev = store.Revision();
  }
  // clip notifies, per layer: those of the clip with the most weight (Unreal: the highest weighted animation)
  in.clipNotifies.resize(in.layers.size());
  std::vector<AnimatorRuntime::ClipSample>& samples = in.notifySamples; // reused (no allocation once warm)
  for (size_t l = 0; l < in.layers.size(); ++l) {
    const AnimatorRuntime& rt = in.layers[l];
    rt.Samples(rt.Fading() && rt.FadeWeight() >= 0.5f ? rt.Next() : rt.Current(), samples);
    const AnimatorRuntime::ClipSample* best = nullptr;
    for (const AnimatorRuntime::ClipSample& s : samples)
      if (!best || s.weight > best->weight) best = &s;
    Inst::ClipNotifies& cn = in.clipNotifies[l];
    const std::string clip = best ? best->clip : std::string();
    bool first = false;
    if (clip != cn.clip || docsChanged) { // another clip (or its notifies changed): the old states end
      fires.clear();
      cn.tracker.EndAll(fires);
      if (cn.edit) EmitFires(in, id, cn.clip, cn.edit->notifies, fires);
      first = clip != cn.clip;
      cn.clip = clip;
      cn.edit = clip.empty() ? nullptr : store.Edit(in.mesh, clip);
    }
    if (!best || !cn.edit || cn.edit->notifies.empty()) continue;
    const std::vector<AnimNotify>& list = cn.edit->notifies;
    fires.clear();
    if (best->wrapped) { // looped: to the end, every state ends, again from 0
      cn.tracker.Advance(list, best->prevTime, best->duration, first, dt, fires);
      cn.tracker.EndAll(fires);
      cn.tracker.Advance(list, 0.f, best->time, true, dt, fires);
    } else cn.tracker.Advance(list, std::min(best->prevTime, best->time), best->time, first, dt, fires);
    EmitFires(in, id, clip, list, fires);
  }
  // montage calls
  for (const AnimatorOp& op : anim.pending) {
    if (op.kind < AnimatorOp::PlayMontage) continue;
    if (op.kind == AnimatorOp::PlayMontage) {
      std::shared_ptr<const MontageDef> base = store.Montage(op.name);
      const AnimClip* c = base ? ClipOf(in, base->clip) : nullptr;
      if (!c) {
        LogWarn("animation: {}: cannot play montage \"{}\" ({})", id, op.name, base ? "no clip \"" + base->clip + "\" in " + in.mesh : std::string("not found"));
        continue;
      }
      auto def = std::make_shared<MontageDef>(*base);
      const float end = def->end < 0 ? c->duration : std::min(def->end, c->duration);
      def->length = std::max(end - def->start, 0.f);
      for (size_t m = 0; m < in.montages.size(); ++m) // the same slot: the one playing is interrupted
        if (!in.montages[m].Done() && in.montages[m].Def()->slot == def->slot) {
          fires.clear();
          in.montages[m].Stop(def->blendIn, evs, fires);
          EmitFires(in, id, in.montagePaths[m], in.montages[m].Notifies(), fires);
          sendEvents(m);
        }
      MontageInstance mi;
      if (!mi.Start(def, op.name, op.value > 0 ? op.value : 1.f, op.arg)) LogWarn("animation: montage {}: no section \"{}\"", op.name, op.arg);
      in.montages.push_back(std::move(mi));
      in.montageMasks.push_back(BoneMask(in.data->skeleton, def->fromBone.empty() ? std::vector<std::string>{} : std::vector<std::string>{def->fromBone},
                                         "montage " + op.name));
      in.montagePaths.push_back(op.name);
    } else if (op.kind == AnimatorOp::StopMontage) {
      for (size_t m = 0; m < in.montages.size(); ++m) {
        fires.clear();
        in.montages[m].Stop(op.value, evs, fires);
        EmitFires(in, id, in.montagePaths[m], in.montages[m].Notifies(), fires);
        sendEvents(m);
      }
    } else { // JumpToSection / SetNextSection: the newest montage still playing that has the section
      bool done = false;
      for (size_t m = in.montages.size(); m-- > 0 && !done;) {
        MontageInstance& mi = in.montages[m];
        if (mi.Done() || mi.GetState() == MontageInstance::State::BlendingOut || mi.Def()->FindSection(op.name) < 0) continue;
        fires.clear();
        done = op.kind == AnimatorOp::JumpToSection ? mi.JumpToSection(op.name, fires) : mi.SetNextSection(op.name, op.arg);
        EmitFires(in, id, in.montagePaths[m], mi.Notifies(), fires);
      }
      if (!done) LogWarn("animation: {}: no playing montage has a section \"{}\"", id, op.name);
    }
  }
  for (size_t m = 0; m < in.montages.size(); ++m) {
    fires.clear();
    in.montages[m].Update(dt, evs, fires);
    EmitFires(in, id, in.montagePaths[m], in.montages[m].Notifies(), fires);
    sendEvents(m);
  }
  for (size_t m = in.montages.size(); m-- > 0;)
    if (in.montages[m].Done()) {
      in.montages.erase(in.montages.begin() + (std::ptrdiff_t)m);
      in.montageMasks.erase(in.montageMasks.begin() + (std::ptrdiff_t)m);
      in.montagePaths.erase(in.montagePaths.begin() + (std::ptrdiff_t)m);
    }
  // live state for scripts and the Inspector
  anim.liveMontage.clear();
  anim.liveSection.clear();
  for (size_t m = in.montages.size(); m-- > 0;)
    if (in.montages[m].GetState() != MontageInstance::State::BlendingOut) {
      anim.liveMontage = in.montagePaths[m];
      anim.liveSection = in.montages[m].SectionName();
      break;
    }
  anim.liveNotifyStates.clear();
  auto addActive = [&](const NotifyTracker& t, const std::vector<AnimNotify>& list) {
    for (int i : t.ActiveStates())
      if ((size_t)i < list.size()) anim.liveNotifyStates.push_back(list[i].Label());
  };
  for (const Inst::ClipNotifies& cn : in.clipNotifies)
    if (cn.edit) addActive(cn.tracker, cn.edit->notifies);
  for (const MontageInstance& mi : in.montages) addActive(mi.Tracker(), mi.Notifies());
}

void AnimationSystem::PlaceNotifies(const Inst& in, Scene& scene, const std::string& id, size_t from) {
  if (from >= notifies_.size()) return;
  const glm::mat4 world = scene.Find(id) ? scene.WorldMatrix(id) : glm::mat4(1.f);
  for (size_t k = from; k < notifies_.size(); ++k) {
    NotifyEvent& ev = notifies_[k];
    if (ev.object != id) continue;
    const int j = in.data && !ev.notify.bone.empty() ? in.data->skeleton.Find(ev.notify.bone) : -1;
    const glm::mat4 m = j >= 0 && (size_t)j < in.pose.model.size() ? world * in.pose.model[j] : world;
    ev.position = glm::vec3(m[3]);
    glm::mat3 r(m);
    for (int c = 0; c < 3; ++c) r[c] = glm::length(r[c]) > 1e-6f ? glm::normalize(r[c]) : r[c];
    ev.rotation = glm::normalize(glm::quat_cast(r));
  }
}

void AnimationSystem::EndNotifies() {
  for (auto& [id, in] : insts_) {
    std::vector<NotifyFire> fires;
    for (Inst::ClipNotifies& cn : in.clipNotifies) {
      fires.clear();
      cn.tracker.EndAll(fires);
      if (cn.edit) EmitFires(in, id, cn.clip, cn.edit->notifies, fires);
    }
    for (size_t m = 0; m < in.montages.size(); ++m) {
      fires.clear();
      std::vector<MontageInstance::Event> evs;
      in.montages[m].Stop(0.f, evs, fires);
      EmitFires(in, id, in.montagePaths[m], in.montages[m].Notifies(), fires);
      for (const MontageInstance::Event& ev : evs)
        montageEvents_.push_back({id, in.montagePaths[m], ev.kind == MontageInstance::Event::Kind::Ended, ev.interrupted});
    }
    in.montages.clear();
    in.montageMasks.clear();
    in.montagePaths.clear();
  }
}

std::vector<AnimationSystem::NotifyEvent> AnimationSystem::TakeNotifies() { return std::exchange(notifies_, {}); }
std::vector<AnimationSystem::MontageEvent> AnimationSystem::TakeMontageEvents() { return std::exchange(montageEvents_, {}); }
const std::vector<MontageInstance>* AnimationSystem::MontagesOf(std::string_view id) const {
  auto it = insts_.find(id);
  return it == insts_.end() ? nullptr : &it->second.montages;
}
}

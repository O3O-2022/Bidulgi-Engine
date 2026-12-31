#include "Sequencer/SequencePlayback.h"
#include "Spline/SplineCurve.h"
#include "Anim/AnimAssets.h"
#include "Anim/AnimationSystem.h"
#include "Audio/Audio.h"
#include "Core/Log.h"
#include "Graph/GraphRunner.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include "Scripting/BehaviourRunner.h"
#include "Sequencer/SequenceComponents.h"
#include "Vfx/VfxWorld.h"
#include <algorithm>
#include <cmath>
#include <format>
#include <set>

namespace bdg {
namespace {
std::string Escape(std::string_view s) {
  std::string o;
  for (char c : s) {
    if (c == '"' || c == '\\') o += '\\';
    o += c;
  }
  return o;
}
}

SequenceCameraState& SequenceCamera() {
  static SequenceCameraState s;
  return s;
}

bool CameraOf(const Scene& scene, const std::string& object, Camera3D& c) {
  const SceneObject* o = scene.Find(object);
  if (!o) return false;
  const glm::mat4 w = scene.WorldMatrix(object);
  c.position = glm::vec3(w[3]);
  const glm::vec3 fwd = -glm::vec3(w[2]), up = glm::vec3(w[1]);
  c.target = c.position + (glm::length(fwd) > 1e-6f ? glm::normalize(fwd) : glm::vec3(0, 0, -1));
  c.up = glm::length(up) > 1e-6f ? glm::normalize(up) : glm::vec3(0, 1, 0);
  for (const Component& comp : o->components)
    if (comp.type == &Camera::StaticType()) {
      const Camera& cam = *static_cast<const Camera*>(comp.data);
      c.fovY = std::clamp(cam.fov, 1.f, 179.f);
      c.orthoSize = cam.orthographic ? std::max(cam.orthographicSize, 0.01f) : 0.f;
      c.nearZ = std::max(cam.nearClip, 0.001f);
      c.farZ = std::max(cam.farClip, c.nearZ * 2);
    }
  return true;
}

// ---- sequence files (text documents of the AnimAssets store), parsed once per store revision ----
std::shared_ptr<const SequenceDef> LoadSequence(const std::string& path) {
  struct Cached { uint64_t rev = 0; std::shared_ptr<const SequenceDef> def; bool warned = false; };
  static std::map<std::string, Cached> cache;
  AnimAssets& store = AnimAssets::Instance();
  Cached& c = cache[path];
  if (c.rev == store.Revision() && (c.def || c.warned)) return c.def;
  c.rev = store.Revision();
  c.def = nullptr;
  std::string text, err;
  if (!store.Read(path, text)) {
    if (!c.warned) LogWarn("sequence: {} not found", path);
    c.warned = true;
    return nullptr;
  }
  auto d = std::make_shared<SequenceDef>();
  if (!ParseSequence(text, *d, &err) && !c.warned) {
    LogWarn("sequence: {}: {}", path, err);
    c.warned = true;
    return nullptr;
  }
  c.def = d;
  return d;
}

SequenceLoader SequenceFiles() {
  return [](const std::string& path) -> const SequenceDef* {
    auto d = LoadSequence(path);
    return d.get(); // kept alive by the cache until the store changes
  };
}

// ---- fields by path ("Component.field") ----
static Component* FindComp(const Scene& scene, const std::string& object, const std::string& path, std::string& rest) {
  SceneObject* o = const_cast<Scene&>(scene).Find(object);
  const size_t dot = path.find('.');
  if (!o || dot == std::string::npos) return nullptr;
  rest = path.substr(dot + 1);
  return o->Find(path.substr(0, dot));
}
bool GetFieldJson(const Scene& scene, const std::string& object, const std::string& path, std::string& json) {
  std::string rest;
  Component* c = FindComp(scene, object, path, rest);
  return c && Registry::Get(c->data, *c->type, rest, json);
}
bool SetFieldJson(Scene& scene, const std::string& object, const std::string& path, const std::string& json) {
  std::string rest, err;
  Component* c = FindComp(scene, object, path, rest);
  return c && Registry::Set(c->data, *c->type, rest, json, &err);
}

// ---- applier ----
void SequenceApplier::Apply(Scene& scene, const SequenceDef& def, float t, const SequenceLoader& load) {
  std::vector<SeqWrite> writes;
  auto current = [&](const std::string& object, const std::string& path) {
    // a channel without keys keeps the value the object had before the sequence touched it
    auto it = originals_.find({object, path});
    if (it != originals_.end()) return it->second;
    std::string j;
    GetFieldJson(scene, object, path, j);
    return j;
  };
  EvalKeyed(def, t, current, writes, load);
  for (const SeqWrite& w : writes) {
    const auto key = std::make_pair(w.object, w.path);
    if (!originals_.count(key)) {
      std::string before;
      if (!GetFieldJson(scene, w.object, w.path, before)) continue; // no such object / field: nothing to restore
      originals_[key] = before;
    }
    SetFieldJson(scene, w.object, w.path, w.json);
  }
  // path tracks (6-5c): objects (cameras) along splines, before the cut reads the camera
  std::vector<SeqPathAt> paths;
  EvalPaths(def, t, paths, load);
  for (const SeqPathAt& pa : paths) {
    SceneObject* so = scene.Find(pa.spline);
    Component* sc = so ? so->Find("Spline") : nullptr;
    if (!sc || !scene.Find(pa.object)) continue;
    const SplineCurve curve = SplineCurve::Of(*static_cast<const Spline*>(sc->data), scene.WorldMatrix(pa.spline));
    if (!curve.Valid()) continue;
    for (const char* path : {"Transform.position", "Transform.rotation"}) {
      const auto key = std::make_pair(pa.object, std::string(path));
      std::string before;
      if (!originals_.count(key) && GetFieldJson(scene, pa.object, path, before)) originals_[key] = before;
    }
    const SplineFrame f = curve.FrameAtDistance(pa.u * curve.Length());
    const glm::quat q = FacingRotation(f.forward, f.up);
    SetWorldPose(scene, pa.object, f.position, &q);
  }
  // camera cut (blended from the previous cut)
  const SeqCut cut = EvalCamera(def, t, load);
  SequenceCameraState& sc = SequenceCamera();
  Camera3D a, b;
  if (cut.Valid() && CameraOf(scene, cut.camera, b)) {
    if (!cut.from.empty() && cut.blend < 1.f && CameraOf(scene, cut.from, a)) {
      const float s = cut.blend * cut.blend * (3.f - 2.f * cut.blend); // ease in-out
      const glm::vec3 fa = glm::normalize(a.target - a.position), fb = glm::normalize(b.target - b.position);
      b.position = glm::mix(a.position, b.position, s);
      glm::vec3 f = glm::mix(fa, fb, s);
      f = glm::length(f) > 1e-6f ? glm::normalize(f) : fb;
      b.target = b.position + f;
      b.up = glm::normalize(glm::mix(a.up, b.up, s));
      b.fovY = a.fovY + (b.fovY - a.fovY) * s;
    }
    sc.on = true;
    sc.camera = b;
    sc.cut = cut.camera;
    camera_ = true;
  } else if (camera_) {
    sc.on = false;
    sc.cut.clear();
    camera_ = false;
  }
  // animation sections: preview poses outside play
  if (posePreview) {
    std::vector<SeqAnimAt> anims;
    EvalAnims(def, t, anims, load);
    std::set<std::string> now;
    for (const SeqAnimAt& an : anims) now.insert(an.object);
    if (std::vector<std::string>(now.begin(), now.end()) != posed_) { // an object left its section: rest pose again
      if (!posed_.empty()) ClearPreviewPoses();
      posed_.assign(now.begin(), now.end());
    }
    for (const SeqAnimAt& an : anims) {
      SceneObject* o = scene.Find(an.object);
      Component* mr = o ? o->Find("MeshRenderer") : nullptr;
      if (!mr) continue;
      const std::string mesh = static_cast<const MeshRenderer*>(mr->data)->mesh;
      auto data = SkinnedModel(assets, mesh);
      if (!data) continue;
      std::string clip = an.asset;
      float time = an.time;
      if (clip.ends_with(".montage"))
        if (auto m = AnimAssets::Instance().Montage(clip)) clip = m->clip, time += m->start;
      const AnimClip* c = data->Clip(clip);
      if (!c) continue;
      if (c->duration > 0) time = std::fmod(std::max(time, 0.f), c->duration);
      LocalPose pose;
      SampleEdited(data->skeleton, *c, AnimAssets::Instance().Edit(mesh, clip).get(), time, pose);
      AnimationSystem::Pose p;
      p.mesh = mesh;
      PoseToModel(data->skeleton, pose, p.model);
      ModelToSkin(data->skeleton, p.model, p.skin);
      SetPreviewPose(an.object, std::move(p));
    }
  }
}

void SequenceApplier::Restore(Scene& scene) {
  for (const auto& [key, json] : originals_) SetFieldJson(scene, key.first, key.second, json);
  originals_.clear();
  if (camera_) {
    SequenceCamera().on = false;
    SequenceCamera().cut.clear();
    camera_ = false;
  }
  if (!posed_.empty()) {
    ClearPreviewPoses();
    posed_.clear();
  }
}

// ---- runner (play mode) ----
void SequenceRunner::Begin(Scene& scene, const AssetDatabase* assets) {
  (void)scene;
  assets_ = assets;
  players_.clear();
  log.clear();
  running_ = true;
  SequenceCamera().on = false;
}

void SequenceRunner::End(Scene& scene) {
  for (auto& [id, p] : players_) p.apply.Restore(scene);
  players_.clear();
  running_ = false;
  SequenceCamera().on = false;
}

void SequenceRunner::Tick(Scene& scene, CommandBus& bus, float dt, BehaviourRunner* scripts, GraphRunner* graphs) {
  if (!running_) return;
  for (auto& [id, p] : players_) p.seen = false;
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  std::vector<std::pair<std::string, SequencePlayer*>> found;
  while (!stack.empty()) {
    const std::string id = stack.back();
    stack.pop_back();
    SceneObject* o = scene.Find(id);
    if (!o) continue;
    for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack.push_back(*c);
    if (Component* c = o->Find("SequencePlayer")) found.push_back({id, static_cast<SequencePlayer*>(c->data)});
  }
  const SequenceLoader load = SequenceFiles();
  auto send = [&](const std::string& object, const std::string& method, const std::string& json) {
    if (scripts && scripts->Active()) scripts->SendEvent(object, method.c_str(), json);
    if (graphs && graphs->Active()) graphs->SendEvent(scene, bus, object, method, json);
  };
  for (auto& [id, sp] : found) {
    P& p = players_[id];
    p.seen = true;
    if (p.path != sp->sequence) { // new (or another sequence)
      p.apply.Restore(scene);
      p = P{};
      p.seen = true;
      p.path = sp->sequence;
      p.playing = sp->playOnStart;
    }
    p.def = LoadSequence(p.path);
    for (const SequencePlayer::Op& op : sp->pending) {
      if (op.kind == 1) {
        if (p.finished || p.time >= (p.def ? p.def->length : 0)) p.time = 0, p.first = true;
        p.playing = true, p.finished = false;
      } else if (op.kind == 2) p.playing = false, p.time = 0, p.first = true;
      else if (op.kind == 3) p.playing = false;
      else p.time = std::clamp(op.value, 0.f, p.def ? p.def->length : 0.f), p.first = true;
    }
    const bool changed = !sp->pending.empty();
    sp->pending.clear();
    if (!p.def) continue;
    const SequenceDef& d = *p.def;
    std::vector<SeqFire> fires;
    bool finished = false;
    if (p.playing) {
      const float t0 = p.time;
      float t1 = t0 + dt * std::max(sp->speed, 0.f);
      if (t1 >= d.length) {
        CrossedSections(d, t0, d.length, p.first, fires, load);
        p.first = false;
        if (sp->loop && d.length > 0) {
          t1 = std::fmod(t1, d.length);
          CrossedSections(d, 0.f, t1, true, fires, load);
        } else {
          t1 = d.length;
          finished = true;
        }
      } else {
        CrossedSections(d, t0, t1, p.first, fires, load);
        p.first = false;
      }
      p.time = t1;
    }
    for (const SeqFire& f : fires) {
      const std::string obj = f.object.empty() ? id : f.object;
      if (log.size() < 256) log.push_back({TrackKindName(f.kind), obj, f.section.name.empty() ? f.section.asset : f.section.name, f.section.start});
      if (f.kind == SeqTrack::Kind::Event) {
        send(obj, f.section.name, std::format(R"({{"name":"{}"}})", Escape(f.section.name)));
        LogInfo("sequence: event {} on {} at {:.2f} s", f.section.name, obj, f.section.start);
      } else if (f.kind == SeqTrack::Kind::Audio) {
        AudioPlay a;
        a.clip = f.section.asset;
        const glm::vec3 pos = scene.Find(obj) ? glm::vec3(scene.WorldMatrix(obj)[3]) : glm::vec3(0.f);
        a.spatial = scene.Find(obj) != nullptr;
        a.position = {pos.x, pos.y, pos.z};
        std::string err;
        if (AudioSystem::Instance().Running() && !AudioSystem::Instance().Play(a, &err)) LogWarn("sequence: sound {}: {}", a.clip, err);
      } else if (f.kind == SeqTrack::Kind::Effect) {
        const glm::vec3 pos = scene.Find(obj) ? glm::vec3(scene.WorldMatrix(obj)[3]) : glm::vec3(0.f);
        std::string err;
        if (VfxWorld::Instance().Active() && !VfxWorld::Instance().Play(f.section.asset, pos, {1, 0, 0, 0}, 0, &err)) LogWarn("sequence: effect {}: {}", f.section.asset, err);
      } else if (f.kind == SeqTrack::Kind::Anim) {
        if (SceneObject* o = scene.Find(obj))
          if (Component* ac = o->Find("Animator")) {
            Animator& an = *static_cast<Animator*>(ac->data);
            if (f.section.asset.ends_with(".montage")) an.PlayMontage(f.section.asset, 1.f, "");
            else an.CrossFade(f.section.asset, f.section.blend);
          }
      }
    }
    if (p.playing || changed || finished) p.apply.Apply(scene, d, p.time, load); // a paused or finished one leaves the scene alone
    if (finished) {
      p.playing = false;
      p.finished = true;
      if (log.size() < 256) log.push_back({"finished", id, p.path, d.length});
      send(id, "OnSequenceFinished", std::format(R"({{"name":"{}"}})", Escape(p.path)));
      LogInfo("sequence: {} finished on {}", p.path, id);
      SequenceCamera().on = false; // the game's own camera again (the final values stay, Unreal's "keep state")
    }
    sp->livePlaying = p.playing;
    sp->liveTime = p.time;
  }
  for (auto it = players_.begin(); it != players_.end();) {
    if (it->second.seen) ++it;
    else {
      it->second.apply.Restore(scene);
      it = players_.erase(it);
    }
  }
}
}

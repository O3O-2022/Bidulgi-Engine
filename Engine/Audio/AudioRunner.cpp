#include "Audio/AudioRunner.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Physics/PhysicsWorld.h"
#include "Project/ProjectSettings.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <glm/glm.hpp>

namespace bdg {
namespace fs = std::filesystem;

namespace {
std::string U(const fs::path& p) {
  const std::u8string s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}
// Hierarchy order, the same every run.
template <class F> void Walk(Scene& scene, F&& f) {
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    SceneObject* o = scene.Find(stack.back());
    stack.pop_back();
    if (!o) continue;
    stack.insert(stack.end(), o->children.rbegin(), o->children.rend());
    f(*o);
  }
}
} // namespace

uint32_t AudioRunner::SoundOf(const std::string& objectId) const {
  for (const Src& s : srcs_)
    if (s.object == objectId) return s.sound;
  return 0;
}

void AudioRunner::Begin(Scene& scene) {
  End();
  AudioSystem& audio = AudioSystem::Instance();
  ProjectSettings settings;
  const fs::path root = fs::current_path();
  std::error_code ec;
  if (fs::exists(root / "ProjectSettings" / "Project.json", ec)) LoadProjectSettings(U(root / "ProjectSettings" / "Project.json"), settings);
  std::string err;
  if (!audio.Running() && !audio.Init(settings.audio.sampleRate, std::getenv("BDG_AUDIO_NULL") == nullptr, &err)) {
    LogWarn("audio: {}", err);
    return;
  }
  audio.SetMasterVolume(settings.audio.masterVolume);
  if (!audio.LoadMixer(U(root / "ProjectSettings" / "AudioMixer.json"), &err)) LogWarn("audio: {}", err);
  std::vector<std::string> folders{U(root / "Assets")};
  if (const char* assets = std::getenv("BDG_ASSETS")) folders.push_back(assets);
  audio.SetSearchFolders(folders);
  audio.SetPaused(false);
  active_ = true;
  Sync(scene);
}

void AudioRunner::Start(Src& s, const AudioSource& a, const Vec3& pos) {
  AudioSystem& audio = AudioSystem::Instance();
  if (s.sound) audio.Stop(s.sound);
  AudioPlay p;
  p.clip = a.clip;
  p.group = a.group;
  p.volume = a.volume;
  p.pitch = a.pitch;
  p.loop = a.loop;
  p.spatial = a.spatial;
  p.position = pos;
  p.minDistance = a.minDistance;
  p.maxDistance = a.maxDistance;
  p.rolloff = (int)a.rolloff;
  p.rolloffFactor = a.rolloffFactor;
  std::string err;
  s.sound = audio.Play(p, &err);
  s.volume = a.volume;
  s.pitch = a.pitch;
  if (!s.sound && !s.warned) {
    LogWarn("audio: {} AudioSource: {}", s.object, err);
    s.warned = true;
  }
}

void AudioRunner::Sync(Scene& scene) {
  AudioSystem& audio = AudioSystem::Instance();
  for (Src& s : srcs_) s.seen = false;
  // the listener: the first AudioListener, else the first Camera (hierarchy order)
  std::string ear;
  const AudioListener* earComp = nullptr;
  Walk(scene, [&](SceneObject& o) {
    if (earComp) return;
    if (Component* l = o.Find("AudioListener")) { ear = o.id; earComp = static_cast<const AudioListener*>(l->data); }
    else if (ear.empty() && o.Find("Camera")) ear = o.id;
  });
  ear_ = ear;
  if (!ear.empty()) {
    const glm::mat4 m = scene.WorldMatrix(ear);
    const glm::vec3 fwd = -glm::normalize(glm::vec3(m[2])), up = glm::normalize(glm::vec3(m[1]));
    audio.SetListener({m[3].x, m[3].y, m[3].z}, {fwd.x, fwd.y, fwd.z}, {up.x, up.y, up.z}, earComp ? earComp->volume : 1.f);
  }
  Walk(scene, [&](SceneObject& o) {
    Component* c = o.Find("AudioSource");
    if (!c) return;
    AudioSource& a = *static_cast<AudioSource*>(c->data);
    const Vec3 pos = scene.WorldPosition(o.id);
    auto it = std::find_if(srcs_.begin(), srcs_.end(), [&](const Src& s) { return s.object == o.id; });
    if (it == srcs_.end()) { // new: at Play, or made while playing (Spawn)
      srcs_.push_back({o.id});
      it = srcs_.end() - 1;
      if (a.playOnStart) Start(*it, a, pos);
    }
    Src& s = *it;
    s.seen = true;
    for (; a.pendingStops > 0; --a.pendingStops)
      if (s.sound) { audio.Stop(s.sound); s.sound = 0; }
    if (a.pendingPlays > 0) {
      a.pendingPlays = 0;
      Start(s, a, pos);
    }
    if (s.sound) {
      if (a.spatial) audio.SetPosition(s.sound, pos);
      if (a.volume != s.volume) audio.SetVolume(s.sound, s.volume = a.volume);
      if (a.pitch != s.pitch) audio.SetPitch(s.sound, s.pitch = a.pitch);
    }
  });
  for (Src& s : srcs_)
    if (!s.seen && s.sound) audio.Stop(s.sound);
  std::erase_if(srcs_, [](const Src& s) { return !s.seen; });
}

float AudioRunner::OcclusionOf(const std::string& objectId) const {
  for (const Src& s : srcs_)
    if (s.object == objectId) return s.occlusion;
  return 0.f;
}

// Occlusion: five physics rays from the listener to each spatial source (its centre and four points 0.4 m around it); the share
// that is blocked drives the low-pass filter and the volume (AudioSystem::SetOcclusion). The room: sixteen rays out from the
// listener; their mean length sets how long the reverb rings, how many hit something how much of it is mixed in. A zone the
// listener stands in sets the room by hand. Rays run a few times a second (sources take turns), the filters smooth the rest.
void AudioRunner::Acoustics(Scene& scene, double dt) {
  AudioSystem& audio = AudioSystem::Instance();
  const PhysicsWorld* physics = PhysicsWorld::Current();
  if (ear_.empty() || !scene.Find(ear_)) return;
  const glm::vec3 ear(scene.WorldMatrix(ear_)[3]);
  occTimer_ += dt;
  roomTimer_ += dt;
  if (physics && occTimer_ >= 0.05) { // up to eight sources per round
    occTimer_ = 0;
    size_t done = 0;
    for (size_t k = 0; k < srcs_.size() && done < 8; ++k) {
      Src& s = srcs_[(occCursor_ + k) % srcs_.size()];
      Component* c = scene.Find(s.object) ? scene.Find(s.object)->Find("AudioSource") : nullptr;
      if (!c || !s.sound) continue;
      const AudioSource& a = *static_cast<const AudioSource*>(c->data);
      float occ = 0;
      if (a.spatial && a.occlusion) {
        const glm::vec3 at(scene.WorldMatrix(s.object)[3]);
        const glm::vec3 to = at - ear;
        const float dist = glm::length(to);
        if (dist > 0.3f) {
          const glm::vec3 dir = to / dist, side = glm::normalize(glm::cross(dir, std::fabs(dir.y) > 0.95f ? glm::vec3(1, 0, 0) : glm::vec3(0, 1, 0))), up = glm::cross(side, dir);
          const glm::vec3 points[5] = {at, at + side * 0.4f, at - side * 0.4f, at + up * 0.4f, at - up * 0.4f};
          int blocked = 0;
          PhysicsWorld::RayResult hit;
          for (const glm::vec3& p : points) {
            const glm::vec3 d = p - ear;
            const float len = glm::length(d);
            if (len > 0.05f && physics->Raycast(ear, d / len, len - 0.1f, hit, {ear_, s.object})) ++blocked;
          }
          occ = (float)blocked / 5.f;
        }
      }
      s.occlusion = occ;
      audio.SetOcclusion(s.sound, occ);
      ++done;
    }
    occCursor_ = srcs_.empty() ? 0 : (occCursor_ + done) % srcs_.size();
  }
  if (roomTimer_ >= 0.2) {
    roomTimer_ = 0;
    Room r;
    // zones first
    const AudioZone* best = nullptr;
    float bestVolume = 0;
    Walk(scene, [&](SceneObject& o) {
      Component* z = o.Find("AudioZone");
      if (!z) return;
      const AudioZone& zone = *static_cast<const AudioZone*>(z->data);
      const glm::vec3 local = glm::vec3(glm::inverse(scene.WorldMatrix(o.id)) * glm::vec4(ear, 1));
      if (std::fabs(local.x) > zone.size.x * 0.5f || std::fabs(local.y) > zone.size.y * 0.5f || std::fabs(local.z) > zone.size.z * 0.5f) return;
      const float volume = zone.size.x * zone.size.y * zone.size.z;
      if (!best || zone.priority > best->priority || (zone.priority == best->priority && volume < bestVolume)) { best = &zone; bestVolume = volume; }
    });
    if (best) {
      r = {best->roomSize, best->wet, best->damping, true, 0, 0};
    } else if (physics) {
      static const glm::vec3 dirs[16] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {0.7071f, 0, 0.7071f}, {-0.7071f, 0, 0.7071f},
                                         {0.7071f, 0, -0.7071f}, {-0.7071f, 0, -0.7071f}, {0.7071f, 0.7071f, 0}, {-0.7071f, 0.7071f, 0}, {0, 0.7071f, 0.7071f},
                                         {0, 0.7071f, -0.7071f}, {0.5f, 0.7071f, 0.5f}, {-0.5f, 0.7071f, -0.5f}};
      constexpr float kMax = 40.f;
      float sum = 0;
      PhysicsWorld::RayResult hit;
      for (const glm::vec3& d : dirs) {
        ++r.rays;
        if (physics->Raycast(ear, d, kMax, hit, {ear_})) { ++r.hits; sum += hit.distance; }
        else sum += kMax;
      }
      const float mean = sum / (float)r.rays, enclosure = (float)r.hits / (float)r.rays;
      r.roomSize = std::clamp(std::log2(std::max(mean, 2.f) / 2.f) / std::log2(20.f), 0.f, 1.f); // 2 m = a closet .. 40 m = a cathedral
      r.wet = enclosure * enclosure * 0.35f;                                                       // open air: almost none; closed: full
      r.damping = 0.5f;
    }
    room_ = r;
    audio.SetReverb(r.roomSize, r.wet, r.damping);
  }
}

void AudioRunner::Frame(Scene& scene, double dt) {
  if (!active_) return;
  Sync(scene);
  Acoustics(scene, dt);
  AudioSystem& audio = AudioSystem::Instance();
  audio.Update();
  audio.Pump(dt); // no device: this frame's audio is mixed (and measured)
}

void AudioRunner::SetPaused(bool paused) {
  if (active_) AudioSystem::Instance().SetPaused(paused);
}

void AudioRunner::End() {
  if (!active_) return;
  AudioSystem::Instance().StopAll();
  AudioSystem::Instance().SetPaused(false);
  srcs_.clear();
  room_ = {};
  AudioSystem::Instance().SetReverb(0.f, 0.f, 0.5f);
  active_ = false;
}

} // namespace bdg

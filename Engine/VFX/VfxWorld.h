#pragma once
// Particle simulation on the CPU (queue 6-VFX P-1, Docs/features/particles.md). Each playing effect is an instance
// with one particle list per emitter; every fixed step (60 Hz, at most 4 per frame) runs the emitter's module stack:
// emitter update (spawn rate, bursts) -> particle spawn modules for the new ones -> particle update modules -> age and
// death. Effects come from ParticleSystem components (Sync) and from scripts (C# Vfx.Play -> Play). Seeded: the same
// effect, seed and steps give the same particles.
//
// The quality tier caps the particles alive in the whole scene (potato 500, low 2000, medium 10000, high 100000,
// ultra 500000); spawns over the cap are dropped (counted). Play mode owns the world: Begin at Play, End at Stop.
#include "Render3D/Quality.h"
#include "VFX/VfxAsset.h"
#include "VFX/VfxGpu.h"
#include <glm/gtc/quaternion.hpp>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class Scene;

class VfxWorld {
public:
  static VfxWorld& Instance(); // the game's (play mode, renderer, script requests)

  struct Particle {
    glm::vec3 pos{0}, vel{0};
    glm::vec4 color{1};
    float size = 0.1f, age = 0, life = 1;
    uint32_t serial = 0; // spawn order in the instance: a mesh particle's tumble axis, the ribbon's trail
  };
  struct Trail { // a ribbon particle's last positions, newest last
    static constexpr int kPoints = 16;
    glm::vec3 point[kPoints];
    int count = 0;
    float wait = 0; // until the next point is taken
  };
  struct Event { glm::vec3 pos, vel; }; // world space
  struct EmitterState {
    std::vector<Particle> particles;
    float time = 0;     // since the instance started
    float spawnAcc = 0; // fractional SpawnRate particles carried to the next step
    int cycle = -1;     // the loop cycle whose bursts have fired
    float cycleTime = 0;
    std::shared_ptr<vfx::GpuEmitter> gpu; // set on the first step of a "sim":"gpu" emitter that runs on the GPU
    bool simDecided = false;
    std::vector<Trail> trails;                    // alongside `particles` when the emitter has a Ribbon
    std::vector<Event> deathEvents, hitEvents;    // this step's, for sub-emitters
    size_t Count() const { return gpu ? gpu->alive : particles.size(); }
  };
  struct Effect {
    uint32_t id = 0;
    std::shared_ptr<const vfx::EffectDef> def;
    std::string object;        // owning object (ParticleSystem) or empty (Vfx.Play)
    glm::vec3 position{0};
    glm::quat rotation{1, 0, 0, 0};
    vfx::Rng rng;
    int loop = 0;              // 0 = as the effect says, 1 = loop, 2 = once
    bool emitting = true, stopped = false; // stopped: Stop() was called — no sub-emitter spawns either
    uint32_t serial = 0;
    std::vector<EmitterState> emitters;
    std::map<std::string, glm::vec4> overrides; // parameters set on this instance (SetParam)
  };
  struct Stats {
    uint64_t spawned = 0, died = 0, dropped = 0; // since Begin
  };

  void Begin(const std::vector<std::string>& assetFolders); // play started: where effects are looked for
  void End();                                                // play stopped: everything goes
  bool Active() const { return active_; }

  // Effects by name: a .vfx path relative to an assets folder, or a file name with or without .vfx found anywhere
  // under them ("Spark" -> Assets/Effects/Spark.vfx). Read once per play; a broken one is reported once.
  std::shared_ptr<const vfx::EffectDef> Find(const std::string& effect, std::string* error = nullptr);
  uint32_t Play(std::shared_ptr<const vfx::EffectDef> def, const glm::vec3& position, const glm::quat& rotation = {1, 0, 0, 0},
                uint32_t seed = 0, int loop = 0, const std::string& object = {});
  uint32_t Play(const std::string& effect, const glm::vec3& position, const glm::quat& rotation = {1, 0, 0, 0}, uint32_t seed = 0,
                std::string* error = nullptr);
  void Stop(uint32_t id, bool clear = false); // no new particles (the live ones finish), or all gone at once
  bool Playing(uint32_t id) const;           // still emitting or has live particles
  // The editor's live preview: the running instance takes the edited effect (live particles stay). False: not found,
  // or the emitters changed in number (play it again then).
  bool Retune(uint32_t id, std::shared_ptr<const vfx::EffectDef> def);
  // Sets a parameter of one playing instance, or of an object's ParticleSystem (now and every time it plays again).
  // False: no such instance, or the effect has no parameter of that name. A 3-number value is a colour with alpha 1.
  bool SetParam(uint32_t id, const std::string& name, const glm::vec4& value);
  bool SetObjectParam(const std::string& object, const std::string& name, const glm::vec4& value);
  static glm::vec4 ParamValue(const Effect& in, int index); // the instance's value, else the effect's default
  void Move(uint32_t id, const glm::vec3& position, const glm::quat& rotation);

  // ParticleSystem components: play on start, Play / Stop calls, follow the object, removed objects stop; writes the
  // live count back into the component.
  void Sync(Scene& scene);
  void Tick(float dt);              // fixed steps of 1/60 s (at most 4 per call)
  void Step(float dt);              // exactly one step (tests)

  void SetTier(QualityTier t) { limit_ = TierLimit(t); }
  void SetLimit(size_t n) { limit_ = n; }
  size_t Limit() const { return limit_; }
  // The renderer says whether compute can be used; "sim":"gpu" emitters started after that run on the GPU at the
  // Medium tier and up (the lower tiers, or no compute, keep them on the CPU: the same look, fewer particles).
  void SetGpu(bool available) { gpu_ = available; }
  bool GpuAllowed() const { return gpu_ && limit_ >= TierLimit(QualityTier::Medium); }
  size_t AliveOnGpu() const;
  bool NeedsDepth() const; // a soft sprite or a depth collision is playing
  static size_t TierLimit(QualityTier t);
  size_t Alive() const { return alive_; }
  size_t Instances() const { return instances_.size(); }
  size_t Alive(uint32_t id) const;
  const Stats& Totals() const { return stats_; }
  double SimTime() const { return simTime_; } // seconds simulated since Begin (slow frames drop time)
  const std::vector<Effect>& All() const { return instances_; }
  void Reset(); // empty, active, for tests without play mode

  static constexpr float kStep = 1.f / 60.f;

private:
  void StepInstance(Effect& in, float dt);
  // at: a sub-emitter's event (world space) instead of the instance's position
  void Spawn(Effect& in, const vfx::EmitterDef& e, EmitterState& st, int count, const Event* at = nullptr);
  Effect* Get(uint32_t id);
  const Effect* Get(uint32_t id) const;

  std::vector<Effect> instances_;
  std::map<std::string, std::shared_ptr<const vfx::EffectDef>> cache_;
  std::map<std::string, std::string> failed_;
  std::vector<std::string> folders_;
  std::map<std::string, uint32_t> owned_; // object id -> instance (ParticleSystem)
  std::map<std::string, bool> started_;   // objects whose playOnStart already ran
  std::map<std::string, std::map<std::string, glm::vec4>> objectParams_;
  uint32_t nextId_ = 1, nextSeed_ = 1;
  size_t limit_ = 10000, alive_ = 0;
  float acc_ = 0;
  double simTime_ = 0;
  bool active_ = false;
  bool gpu_ = true; // OpenGL 4.5 has compute; the renderer turns it off if the shaders do not build
  Stats stats_;
};

} // namespace bdg

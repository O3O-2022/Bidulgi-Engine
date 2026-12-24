#pragma once
// Particle effects (queue 6-VFX P-1, Docs/features/particles.md): the .vfx asset. JSONL like scenes: a header line
// for the effect, then an emitter line followed by its modules, one module per line, run in the order written
// (Niagara's module stack). A module can be switched off with "enabled":false.
//
//   {"vfx":"Spark"}
//   {"emitter":"Sparks","max":48,"duration":0.2,"loop":false}
//   {"stage":"emitter-update","module":"SpawnBurst","count":24}
//   {"stage":"particle-spawn","module":"Lifetime","value":[0.25,0.5]}
//   {"stage":"particle-spawn","module":"VelocityCone","angle":70,"speed":[2,6]}
//   {"stage":"particle-update","module":"Gravity","value":[0,-9.8,0]}
//   {"stage":"particle-update","module":"ColorOverLife","gradient":[[0,[1,0.8,0.3,1]],[1,[1,0.2,0,0]]]}
//   {"stage":"render","module":"Sprite","blend":"additive","intensity":4}
//
// Numbers may be a range [min, max] (picked per particle from the effect's seeded generator). The simulation is on the
// CPU here; the GPU path, curves from the editor and system parameters (@Color) come later.
#include <glm/glm.hpp>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bdg::vfx {
struct CustomProgram;

// Deterministic generator: the same seed gives the same particles (replays, tests, image comparison).
struct Rng {
  uint64_t s = 0x9E3779B97F4A7C15ull;
  explicit Rng(uint64_t seed = 1) : s(seed * 0x9E3779B97F4A7C15ull | 1) {}
  uint32_t Next() {
    s ^= s << 13;
    s ^= s >> 7;
    s ^= s << 17;
    return (uint32_t)(s >> 32);
  }
  float Unit() { return (Next() >> 8) * (1.f / 16777216.f); } // [0, 1)
  float Range(float lo, float hi) { return lo + (hi - lo) * Unit(); }
};

struct Range {
  float lo = 0, hi = 0;
  float Pick(Rng& r) const { return lo == hi ? lo : r.Range(lo, hi); }
};

enum class Stage { EmitterUpdate, ParticleSpawn, ParticleUpdate, Render };
enum class Kind {
  SpawnRate, SpawnBurst,                                                   // emitter update
  Lifetime, PositionPoint, PositionSphere, PositionCone, Velocity, VelocityCone, Size, Color, // particle spawn
  Gravity, Drag, ColorOverLife, SizeOverLife, Collision,                   // particle update
  Sprite,                                                                  // render
  CurlNoise,                                                               // particle update (P-4, CPU)
  Mesh, Ribbon, Light,                                                     // render (P-4, CPU)
  Custom,                                                                  // particle update: a node graph (P-5)
};
enum class Blend { Alpha, Additive };
enum class MeshShape { Cube, Sphere, Cone };

struct Module {
  Kind kind = Kind::Lifetime;
  Stage stage = Stage::ParticleSpawn;
  Range value{1, 1};          // SpawnRate (per s), Lifetime (s), Size (m), Drag (1/s); PositionSphere / Cone radius
  Range speed{1, 1};          // VelocityCone (m/s)
  glm::vec3 vec{0};           // PositionPoint offset, Velocity, Gravity, VelocityCone / PositionCone axis
  glm::vec3 spread{0};        // Velocity: +- random per axis
  glm::vec4 color{1};         // Color
  float angle = 30;           // VelocityCone / PositionCone half angle (degrees)
  float time = 0;             // SpawnBurst: when in the emitter's cycle (s)
  int count = 10;             // SpawnBurst
  bool surface = false;       // PositionSphere: on the surface instead of inside
  float plane = 0, bounce = 0.3f, friction = 0.2f; // Collision: ground plane height (world y), kept speed, lost slide
  bool kill = false;          // Collision: die on touching the ground
  bool depth = false;         // Collision (GPU emitters): also bounce off what the camera sees (the depth picture)
  float soft = 0;             // Sprite: metres over which it fades where it meets a surface (0 = hard edge)
  std::vector<std::pair<float, glm::vec4>> gradient; // ColorOverLife (life 0..1 -> colour, multiplied)
  std::vector<std::pair<float, float>> curve;        // SizeOverLife (life 0..1 -> size factor)
  // CurlNoise: value = strength (m/s2); frequency (1/m); scroll (the field drifts, 1/s)
  float frequency = 0.6f, scroll = 0.3f;
  MeshShape shape = MeshShape::Cube; // Mesh: a particle's size is the mesh's edge / diameter
  float spin = 360;           // Mesh: tumbling (degrees per second)
  float length = 0.25f;       // Ribbon: seconds of the particle's path it keeps
  float radius = 6;           // Light: range in metres (colour x intensity x alpha; at most 8 lights per emitter)
  Blend blend = Blend::Alpha; // Sprite, Ribbon
  // Custom: the graph's members as written ("\"nodes\":[..],\"out\":{..}"), its program (null: it has errors and is
  // skipped) and the errors, each on its node (VfxGraph.h)
  std::string graph;
  std::string paramName;
  int param = -1; // SpawnRate rate, SpawnBurst count, Lifetime, Velocity, Color, Size, Gravity written as "@name": the parameter that gives it
  std::shared_ptr<const CustomProgram> program;
  std::vector<std::pair<std::string, std::string>> graphErrors; // node id ("" = the graph), message
  float intensity = 1;        // Sprite: brightness factor (above 1 glows with bloom)
  bool enabled = true;        // "enabled":false: kept in the file and the editor, skipped by the simulation
  std::string raw;            // the line as read: written back unchanged until the module is edited (keeps unknown keys)
  std::string notes;          // comment lines above it
};

struct EmitterDef {
  std::string name = "Emitter";
  int max = 100;              // particles alive at once (also capped by the quality tier's scene budget)
  float duration = 1, delay = 0;
  bool loop = true;
  bool local = false;         // "space":"local": particles move with the object
  bool gpu = false;           // "sim":"gpu": compute shader update where it can (else the CPU, same look)
  // Sub-emitter (P-4): "from":"Name","on":"death"|"collision" — instead of its own clock it spawns its SpawnBurst count
  // where a particle of emitter Name dies / hits something, with "inherit" (0..1) of that particle's velocity.
  std::string from;
  bool onCollision = false;
  float inherit = 0;
  std::vector<Module> modules; // in file order (switched off ones too)
  std::string raw, notes;     // as for a module: the emitter line and the comments above it
  // Derived
  Blend blend = Blend::Alpha;
  float intensity = 1;
  float soft = 0;
  bool sprite = true;         // a Sprite module, or no other renderer
  int source = -1;            // index of `from`, or -1
  bool feeds = false;         // some emitter takes its events
  // What only the CPU does (curl noise, ribbons, meshes, lights, events): such an emitter ignores "sim":"gpu".
  bool NeedsCpu() const;
};

// A system parameter: {"vfx":"X","params":{"rate":50,"tint":[1,0,0,1]}}. Modules name it as "@rate", a Custom module
// uses the name as an input, and scripts and Graph set it on one playing instance (VfxWorld::SetParam).
struct Param {
  std::string name;
  glm::vec4 value{0};
  int width = 1; // 1..4 numbers
};
constexpr int kMaxParams = 8;

struct EffectDef {
  std::string name;
  std::vector<Param> params;
  int ParamIndex(const std::string& n) const {
    for (size_t i = 0; i < params.size(); ++i)
      if (params[i].name == n) return (int)i;
    return -1;
  }
  std::vector<EmitterDef> emitters;
  std::string raw, notes, tail; // the "vfx" line, comments above it, lines after the last module
  float LongestLife() const; // longest lifetime (s) of any emitter's particles, for "how long until it is done"
};

// Parses .vfx text. Problems (unknown module, wrong stage, bad value) are listed; the rest still loads.
// false only when nothing usable is there (no emitter).
bool ParseEffect(std::string_view text, EffectDef& out, std::vector<std::string>* problems = nullptr, std::string* error = nullptr);
bool LoadEffectFile(const std::string& path, EffectDef& out, std::vector<std::string>* problems = nullptr, std::string* error = nullptr);
const char* KindName(Kind k);
Stage StageOf(Kind k);
const char* StageName(Stage s);
const std::vector<Kind>& AllKinds();
Module DefaultModule(Kind k); // a new module of the editor's "모듈 추가", with useful starting values
// The .vfx text of an effect. Lines that were read and not edited come back exactly as they were.
std::string SaveEffect(const EffectDef& d);
std::string ModuleLine(const Module& m); // one module as its JSON line
// Blend and intensity of each emitter from its (enabled) Sprite module.
void ApplyDerived(EffectDef& d);

// Life-curve helpers (piecewise linear; empty = 1).
glm::vec4 SampleGradient(const std::vector<std::pair<float, glm::vec4>>& g, float t);
float SampleCurve(const std::vector<std::pair<float, float>>& c, float t);

} // namespace bdg::vfx

#include "VFX/VfxRender.h"
#include "VFX/VfxGraph.h"
#include "RHI/RHI.h"
#include "VFX/VfxWorld.h"
#include <format>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include "Render3D/MeshGen.h"
#include <algorithm>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
namespace {
struct Vertex {
  float pos[3];
  float uv[3]; // u, v, soft distance (m)
  float color[4]; // linear light (intensity applied); alpha = coverage
};

// Shared by every particle shader: the frame block and the soft round sprite (soft particles fade where the surface
// behind them is closer than `soft` metres; the depth is the renderer's prepass).
#define VFX_FRAME "layout(std140, binding = 10) uniform VfxFrame { mat4 uViewProj; vec4 uMode; vec4 uCamPos; vec4 uCamFwd; vec4 uCamRight; vec4 uCamUp; };\n"

const char* kVs = "#version 450\n"
    "layout(location = 0) in vec3 aPos;\n"
    "layout(location = 1) in vec3 aUv;\n"
    "layout(location = 2) in vec4 aColor;\n" VFX_FRAME R"(
layout(location = 0) out vec3 vUv;
layout(location = 1) out vec4 vColor;
layout(location = 2) out float vDepth;
void main() {
  vUv = aUv;
  vColor = aColor;
  vDepth = dot(aPos - uCamPos.xyz, uCamFwd.xyz);
  gl_Position = uViewProj * vec4(aPos, 1.0);
}
)";
// A soft round sprite. Additive: premultiplied (ONE, ONE); alpha: straight (SRC_ALPHA, ONE_MINUS_SRC_ALPHA).
const char* kFs = "#version 450\n" VFX_FRAME R"(
layout(location = 0) in vec3 vUv;
layout(location = 1) in vec4 vColor;
layout(location = 2) in float vDepth;
layout(binding = 0) uniform sampler2D uGeo; // a = view depth of the opaque scene
layout(location = 0) out vec4 oColor;
void main() {
  vec2 d = vUv.xy * 2.0 - 1.0;
  float r2 = dot(d, d);
  if (r2 >= 1.0) discard;
  float a = vColor.a * (1.0 - r2) * (1.0 - r2);
  if (vUv.z > 0.0 && uMode.y > 0.5) a *= clamp((texelFetch(uGeo, ivec2(gl_FragCoord.xy), 0).a - vDepth) / vUv.z, 0.0, 1.0);
  oColor = uMode.x > 0.5 ? vec4(vColor.rgb * a, a) : vec4(vColor.rgb, a);
}
)";

// ---- GPU emitters ----
#define VFX_PARTICLE "struct P { vec4 posAge; vec4 velLife; vec4 color; float size; uint slot; float seed; float pad; };\n"
#define VFX_SIM                                                                                                          \
  "layout(std140, binding = 11) uniform VfxSim { mat4 uModel; mat4 uViewProjS; vec4 uCamPosS; vec4 uCamFwdS;\n"         \
  "  vec4 uStep; vec4 uPlane; ivec4 uCounts; vec4 uOps[8]; vec4 uColor[64]; vec4 uSize[16]; vec4 uClock; vec4 uParam[8]; };\n"

// New particles go to the slots the CPU chose.
const char* kSpawnCs = "#version 450\nlayout(local_size_x = 64) in;\n" VFX_PARTICLE VFX_SIM R"(
layout(std430, binding = 6) buffer Particles { P p[]; };
layout(std430, binding = 7) readonly buffer Spawns { P s[]; };
void main() {
  uint i = gl_GlobalInvocationID.x;
  if (i < uint(uCounts.y)) p[s[i].slot] = s[i];
}
)";
// The update modules, in the CPU path's order: age and death, forces in stack order, motion, then collision.
// uStep = (dt, local space, depth collision, has depth); uPlane = (height, bounce, friction, flags: 1 plane, 2 kill);
// uOps[i] = (vector, kind: 0 gravity, 1 drag, 2 custom module number x); uCounts = (slots to walk, spawns, ops, -).
const char* kUpdateCs = "#version 450\nlayout(local_size_x = 64) in;\n" VFX_PARTICLE VFX_SIM R"(
layout(std430, binding = 6) buffer Particles { P p[]; };
layout(binding = 0) uniform sampler2D uGeo; // rgb world normal, a view depth
void main() {
  uint i = gl_GlobalInvocationID.x;
  if (i >= uint(uCounts.x)) return;
  float life = p[i].velLife.w;
  if (life <= 0.0) return;
  float dt = uStep.x;
  float age = p[i].posAge.w + dt;
  p[i].posAge.w = age;
  if (age >= life) { p[i].velLife.w = 0.0; return; }
  vec3 pos = p[i].posAge.xyz, vel = p[i].velLife.xyz;
  for (int k = 0; k < uCounts.z; ++k) {
    if (uOps[k].w < 0.5) vel += uOps[k].xyz * dt;
    else if (uOps[k].w < 1.5) vel *= max(0.0, 1.0 - uOps[k].x * dt);
    else CustomModule(int(uOps[k].x), pos, vel, i, age, life, dt);
  }
  pos += vel * dt;
  int flags = int(uPlane.w);
  if ((flags & 1) != 0) {
    float y = uStep.y > 0.5 ? (uModel * vec4(pos, 1.0)).y : pos.y;
    if (y < uPlane.x && vel.y < 0.0) {
      if ((flags & 2) != 0) { p[i].velLife.w = 0.0; return; }
      if (uStep.y < 0.5) pos.y = uPlane.x;
      vel.y = -vel.y * uPlane.y;
      vel.xz *= 1.0 - uPlane.z;
    }
  }
  if (uStep.z > 0.5 && uStep.w > 0.5) { // bounce off what the camera sees (world space particles)
    vec3 world = uStep.y > 0.5 ? (uModel * vec4(pos, 1.0)).xyz : pos;
    vec4 clip = uViewProjS * vec4(world, 1.0);
    if (clip.w > 0.0 && all(lessThan(abs(clip.xy), vec2(clip.w)))) {
      vec4 g = texture(uGeo, clip.xy / clip.w * 0.5 + 0.5);
      float depth = dot(world - uCamPosS.xyz, uCamFwdS.xyz);
      if (g.a < 60000.0 && depth > g.a && depth < g.a + 0.5 && uStep.y < 0.5) {
        vec3 n = normalize(g.xyz);
        float into = dot(vel, n);
        if (into < 0.0) {
          if ((flags & 2) != 0) { p[i].velLife.w = 0.0; return; }
          vec3 along = vel - n * into;
          vel = along * (1.0 - uPlane.z) - n * into * uPlane.y;
          pos += n * (depth - g.a);
        }
      }
    }
  }
  p[i].posAge.xyz = pos;
  p[i].velLife.xyz = vel;
}
)";
// Six vertices per slot, pulled from the buffer; a dead slot collapses to nothing.
// uStep = (-, local space, soft distance, intensity)
const char* kGpuVs = "#version 450\n" VFX_PARTICLE VFX_FRAME VFX_SIM R"(
layout(std430, binding = 6) readonly buffer Particles { P p[]; };
layout(location = 0) out vec3 vUv;
layout(location = 1) out vec4 vColor;
layout(location = 2) out float vDepth;
void main() {
  P q = p[gl_VertexID / 6];
  const vec2 corner[6] = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1), vec2(0, 0), vec2(1, 1), vec2(0, 1));
  vec2 c = corner[gl_VertexID % 6];
  float t = q.velLife.w > 0.0 ? clamp(q.posAge.w / q.velLife.w, 0.0, 1.0) : 0.0;
  float at = t * 63.0;
  int i0 = int(at), i1 = min(i0 + 1, 63);
  vec4 color = q.color * mix(uColor[i0], uColor[i1], fract(at));
  float size = q.size * mix(uSize[i0 / 4][i0 % 4], uSize[i1 / 4][i1 % 4], fract(at));
  vec3 center = uStep.y > 0.5 ? (uModel * vec4(q.posAge.xyz, 1.0)).xyz : q.posAge.xyz;
  vUv = vec3(c, uStep.z);
  vColor = vec4(color.rgb * uStep.w, min(color.a, 1.0));
  vDepth = dot(center - uCamPos.xyz, uCamFwd.xyz);
  if (q.velLife.w <= 0.0 || size <= 0.0 || color.a <= 0.0) { gl_Position = vec4(0.0, 0.0, 2.0, 1.0); return; }
  vec3 right = uCamRight.xyz * (size * 0.5), up = uCamUp.xyz * (size * 0.5);
  gl_Position = uViewProj * vec4(center + right * (c.x * 2.0 - 1.0) + up * (c.y * 2.0 - 1.0), 1.0);
}
)";

// The update shader of an emitter with custom modules (VfxGraph.h): their functions go before main(), and ops of
// kind 2 call them. "" = no custom module, the base shader.
std::string CustomUpdate(const vfx::EmitterDef& e) {
  std::string functions, cases;
  int n = 0;
  for (const vfx::Module& m : e.modules) {
    if (!m.enabled || m.kind != vfx::Kind::Custom || !m.program || n >= 8) continue;
    functions += m.program->GlslFunction(std::format("custom{}", n));
    cases += std::format("  if (c == {0}) custom{0}(pos, vel, color, size, age, life, p[i].seed, uClock.x, dt);\n", n);
    ++n;
  }
  std::string source = kUpdateCs;
  const std::string call = "void CustomModule(int c, inout vec3 pos, inout vec3 vel, uint i, float age, float life, float dt) {\n";
  const std::string body = n ? functions + call + "  vec4 color = p[i].color;\n  float size = p[i].size;\n" + cases +
                                   "  p[i].color = color;\n  p[i].size = size;\n}\n"
                             : call + "}\n";
  source.insert(source.find("void main()"), body);
  return source;
}

struct Frame { glm::mat4 vp; glm::vec4 mode, camPos, camFwd, camRight, camUp; };
struct Sim {
  glm::mat4 model{1}, viewProj{1};
  glm::vec4 camPos{0}, camFwd{0}, step{0}, plane{0};
  glm::ivec4 counts{0};
  glm::vec4 ops[8]{};
  glm::vec4 color[64]{};
  glm::vec4 size[16]{};
  glm::vec4 clock{0}; // x: emitter time of the step
  glm::vec4 params[vfx::kMaxParams]{};
};

struct GpuBuffer {
  BufferHandle particles;
  uint32_t capacity = 0;
  std::weak_ptr<vfx::GpuEmitter> owner; // gone: the buffer is freed
};

struct State {
  PipelineHandle alpha, additive;
  BufferHandle vertices, frame;
  size_t capacity = 0; // vertices
  std::vector<Vertex> alphaVerts, addVerts;
  bool tried = false;
  PipelineHandle gpuAlpha, gpuAdditive, spawnCs, updateCs;
  BufferHandle sim, spawns, none;
  size_t spawnCapacity = 0;
  bool gpuTried = false, gpuOk = false;
  std::map<const vfx::GpuEmitter*, GpuBuffer> buffers;
  std::map<std::string, PipelineHandle> custom; // update shader source -> pipeline (effect edits make new ones)
};
State& S() {
  static State s;
  return s;
}

bool Init(RHI& rhi) {
  State& s = S();
  if (s.tried) return s.alpha.Valid();
  s.tried = true;
  PipelineDesc d;
  d.vertexSource = kVs;
  d.fragmentSource = kFs;
  d.attrs[0] = {0, 3, offsetof(Vertex, pos)};
  d.attrs[1] = {1, 3, offsetof(Vertex, uv)};
  d.attrs[2] = {2, 4, offsetof(Vertex, color)};
  d.attrCount = 3;
  d.stride = sizeof(Vertex);
  d.depthTest = true;
  d.depthWrite = false;
  d.alphaBlend = true;
  d.debugName = "particles (alpha)";
  s.alpha = rhi.CreatePipeline(d);
  d.alphaBlend = false;
  d.additive = true;
  d.debugName = "particles (additive)";
  s.additive = rhi.CreatePipeline(d);
  s.frame = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(Frame), true);
  return s.alpha.Valid() && s.additive.Valid();
}

struct Sorted { float depth; size_t first; };

// What an emitter's "over life" modules give a particle of age t (0..1).
struct Look {
  const std::vector<std::pair<float, glm::vec4>>* gradient = nullptr;
  const std::vector<std::pair<float, float>>* curve = nullptr;
  const vfx::Module *mesh = nullptr, *ribbon = nullptr, *light = nullptr;
  explicit Look(const vfx::EmitterDef& e) {
    for (const vfx::Module& m : e.modules) {
      if (!m.enabled) continue;
      if (m.kind == vfx::Kind::ColorOverLife) gradient = &m.gradient;
      if (m.kind == vfx::Kind::SizeOverLife) curve = &m.curve;
      if (m.kind == vfx::Kind::Mesh) mesh = &m;
      if (m.kind == vfx::Kind::Ribbon) ribbon = &m;
      if (m.kind == vfx::Kind::Light) light = &m;
    }
  }
  float T(const VfxWorld::Particle& p) const { return std::clamp(p.age / p.life, 0.f, 1.f); }
  glm::vec4 Colour(const VfxWorld::Particle& p) const { return p.color * (gradient ? vfx::SampleGradient(*gradient, T(p)) : glm::vec4(1)); }
  float Size(const VfxWorld::Particle& p) const { return p.size * (curve ? vfx::SampleCurve(*curve, T(p)) : 1.f); }
};

bool InitGpu(RHI& rhi) {
  State& s = S();
  if (s.gpuTried) return s.gpuOk;
  s.gpuTried = true;
  if (const char* env = std::getenv("BDG_VFX_GPU"); env && std::string(env) == "0") return false; // forces the CPU path
  s.spawnCs = rhi.CreateComputePipeline(kSpawnCs, "particles (spawn)");
  s.updateCs = rhi.CreateComputePipeline(CustomUpdate({}).c_str(), "particles (update)");
  PipelineDesc d;
  d.vertexSource = kGpuVs;
  d.fragmentSource = kFs;
  d.attrCount = 0;
  d.stride = 4;
  d.depthTest = true;
  d.depthWrite = false;
  d.alphaBlend = true;
  d.debugName = "particles (gpu, alpha)";
  s.gpuAlpha = rhi.CreatePipeline(d);
  d.alphaBlend = false;
  d.additive = true;
  d.debugName = "particles (gpu, additive)";
  s.gpuAdditive = rhi.CreatePipeline(d);
  s.sim = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(Sim), true);
  const uint32_t zero = 0;
  s.none = rhi.CreateBuffer(BufferUsage::Vertex, &zero, sizeof zero, false);
  s.gpuOk = s.spawnCs.Valid() && s.updateCs.Valid() && s.gpuAlpha.Valid() && s.gpuAdditive.Valid();
  return s.gpuOk;
}

// The pending steps of every GPU emitter (spawn, then update), then its quads. Returns the particles alive.
size_t DrawGpu(RHI& rhi, VfxWorld& world, const glm::mat4& view, const glm::mat4& proj, TextureHandle geo, Frame frame) {
  State& s = S();
  size_t drawn = 0;
  for (auto it = s.buffers.begin(); it != s.buffers.end();)
    if (it->second.owner.expired()) rhi.DestroyBuffer(it->second.particles), it = s.buffers.erase(it);
    else ++it;
  for (const VfxWorld::Effect& in : world.All())
    for (size_t ei = 0; ei < in.def->emitters.size(); ++ei) {
      if (!in.emitters[ei].gpu) continue;
      const vfx::EmitterDef& e = in.def->emitters[ei];
      vfx::GpuEmitter& g = *in.emitters[ei].gpu;
      GpuBuffer& b = s.buffers[&g];
      if (b.owner.expired()) b.capacity = 0; // a new emitter at a freed one's address: a fresh buffer
      b.owner = in.emitters[ei].gpu;
      if (b.capacity != g.capacity) {
        if (b.particles.Valid()) rhi.DestroyBuffer(b.particles);
        const std::vector<vfx::GpuParticle> empty(g.capacity);
        b.particles = rhi.CreateBuffer(BufferUsage::Storage, empty.data(), empty.size() * sizeof(vfx::GpuParticle), true);
        b.capacity = g.capacity;
      }
      Sim sim;
      sim.model = glm::translate(glm::mat4(1), in.position) * glm::mat4_cast(in.rotation);
      sim.viewProj = proj * view;
      sim.camPos = frame.camPos;
      sim.camFwd = frame.camFwd;
      for (size_t k = 0; k < in.def->params.size(); ++k) sim.params[k] = VfxWorld::ParamValue(in, (int)k);
      PipelineHandle update = s.updateCs;
      for (const vfx::Module& m : e.modules)
        if (m.enabled && m.kind == vfx::Kind::Custom && m.program) {
          const std::string source = CustomUpdate(e);
          auto [it, fresh] = s.custom.try_emplace(source);
          if (fresh) it->second = rhi.CreateComputePipeline(source.c_str(), "particles (custom update)");
          if (it->second.Valid()) update = it->second;
          break;
        }
      int customs = 0;
      const std::vector<std::pair<float, glm::vec4>>* gradient = nullptr;
      const std::vector<std::pair<float, float>>* curve = nullptr;
      int ops = 0;
      bool depth = false;
      for (const vfx::Module& m : e.modules) {
        if (!m.enabled) continue;
        if (m.kind == vfx::Kind::ColorOverLife) gradient = &m.gradient;
        if (m.kind == vfx::Kind::SizeOverLife) curve = &m.curve;
        if (m.kind == vfx::Kind::Gravity && ops < 8) sim.ops[ops++] = glm::vec4(m.param >= 0 ? glm::vec3(VfxWorld::ParamValue(in, m.param)) : m.vec, 0);
        if (m.kind == vfx::Kind::Drag && ops < 8) sim.ops[ops++] = glm::vec4(m.value.lo, 0, 0, 1);
        if (m.kind == vfx::Kind::Custom && m.program && customs < 8 && ops < 8) sim.ops[ops++] = glm::vec4((float)customs++, 0, 0, 2);
        if (m.kind == vfx::Kind::Collision) {
          sim.plane = {m.plane, m.bounce, m.friction, m.kill ? 3.f : 1.f};
          depth = depth || m.depth;
        }
      }
      for (int i = 0; i < 64; ++i) {
        sim.color[i] = gradient ? vfx::SampleGradient(*gradient, i / 63.f) : glm::vec4(1);
        sim.size[i / 4][i % 4] = curve ? vfx::SampleCurve(*curve, i / 63.f) : 1.f;
      }
      sim.step = {VfxWorld::kStep, e.local ? 1.f : 0.f, depth ? 1.f : 0.f, geo.Valid() ? 1.f : 0.f};
      rhi.BindStorageBuffer(6, b.particles);
      if (geo.Valid()) rhi.BindTexture(0, geo);
      // slots walked by a step: only those handed out so far (spawned by this step or before)
      uint32_t walk = g.used;
      for (size_t k = 0; k < g.pending.size(); ++k) {
        const std::vector<vfx::GpuParticle>& spawns = g.pending[k];
        sim.clock.x = k < g.times.size() ? g.times[g.times.size() - g.pending.size() + k] : 0.f;
        sim.counts = {(int)walk, (int)spawns.size(), ops, 0};
        rhi.UpdateBuffer(s.sim, &sim, sizeof sim);
        rhi.BindUniformBuffer(11, s.sim);
        if (!spawns.empty()) {
          if (spawns.size() > s.spawnCapacity) {
            if (s.spawns.Valid()) rhi.DestroyBuffer(s.spawns);
            s.spawnCapacity = spawns.size() * 2;
            s.spawns = rhi.CreateBuffer(BufferUsage::Storage, nullptr, s.spawnCapacity * sizeof(vfx::GpuParticle), true);
          }
          rhi.UpdateBuffer(s.spawns, spawns.data(), spawns.size() * sizeof(vfx::GpuParticle));
          rhi.BindStorageBuffer(7, s.spawns);
          rhi.Dispatch(s.spawnCs, (uint32_t)(spawns.size() + 63) / 64);
          rhi.ComputeBarrier();
        }
        if (walk) rhi.Dispatch(update, (walk + 63) / 64);
        rhi.ComputeBarrier();
      }
      g.pending.clear();
      g.times.clear();
      if (!g.alive || !g.used) continue;
      sim.step = {VfxWorld::kStep, e.local ? 1.f : 0.f, geo.Valid() ? e.soft : 0.f, e.intensity};
      rhi.UpdateBuffer(s.sim, &sim, sizeof sim);
      rhi.BindUniformBuffer(11, s.sim);
      const bool additive = e.blend == vfx::Blend::Additive;
      frame.mode.x = additive ? 1.f : 0.f;
      rhi.UpdateBuffer(s.frame, &frame, sizeof frame);
      rhi.BindUniformBuffer(10, s.frame);
      rhi.Draw(additive ? s.gpuAdditive : s.gpuAlpha, s.none, g.used * 6);
      drawn += g.alive;
    }
  return drawn;
}
} // namespace

bool ParticleComputeAvailable(RHI& rhi) { return InitGpu(rhi); }

size_t DrawParticles(RHI& rhi, VfxWorld& world, const glm::mat4& view, const glm::mat4& proj, TextureHandle geo) {
  world.SetGpu(InitGpu(rhi));
  if (!world.Active() || world.Alive() == 0 || !Init(rhi)) return 0;
  State& s = S();
  s.alphaVerts.clear();
  s.addVerts.clear();
  const glm::mat4 inv = glm::inverse(view);
  const glm::vec3 right(inv[0]), up(inv[1]);
  Frame f{proj * view, {0, geo.Valid() ? 1.f : 0.f, 0, 0}, inv[3], -inv[2], inv[0], inv[1]};
  std::vector<Sorted> order; // alpha quads by distance (farthest first)
  size_t drawn = 0;
  for (const VfxWorld::Effect& in : world.All())
    for (size_t ei = 0; ei < in.def->emitters.size(); ++ei) {
      const vfx::EmitterDef& e = in.def->emitters[ei];
      const std::vector<VfxWorld::Particle>& ps = in.emitters[ei].particles;
      const Look look(e);
      if (look.ribbon) { // a camera-facing strip along each particle's trail, fading and narrowing to its tail
        const vfx::Module& r = *look.ribbon;
        std::vector<Vertex>& strip = r.blend == vfx::Blend::Additive ? s.addVerts : s.alphaVerts;
        const std::vector<VfxWorld::Trail>& trails = in.emitters[ei].trails;
        for (size_t i = 0; i < ps.size() && i < trails.size(); ++i) {
          const VfxWorld::Trail& tr = trails[i];
          const glm::vec4 c = look.Colour(ps[i]);
          const float half = look.Size(ps[i]) * 0.5f;
          if (tr.count < 2 || half <= 0 || c.a <= 0) continue;
          auto edge = [&](int k, float side, float v) {
            const glm::vec3 along = tr.point[std::min(k + 1, tr.count - 1)] - tr.point[std::max(k - 1, 0)];
            glm::vec3 across = glm::cross(along, glm::vec3(inv[3]) - tr.point[k]);
            const float len = glm::length(across);
            across = len > 1e-6f ? across / len : right;
            const float f = (float)k / (float)(tr.count - 1); // 0 = tail, 1 = head
            const glm::vec3 at = tr.point[k] + across * (side * half * (0.25f + 0.75f * f));
            return Vertex{{at.x, at.y, at.z}, {0.5f, v, 0}, {c.r * r.intensity, c.g * r.intensity, c.b * r.intensity, std::min(c.a, 1.f) * f}};
          };
          for (int k = 0; k + 1 < tr.count; ++k) {
            const Vertex q[4] = {edge(k, -1, 0), edge(k + 1, -1, 0), edge(k + 1, 1, 1), edge(k, 1, 1)};
            if (&strip == &s.alphaVerts) order.push_back({(view * glm::vec4(tr.point[k], 1)).z, strip.size()});
            for (int n : {0, 1, 2, 0, 2, 3}) strip.push_back(q[n]);
          }
          ++drawn;
        }
      }
      if (!e.sprite) continue; // only meshes, lights or ribbons
      std::vector<Vertex>& out = e.blend == vfx::Blend::Additive ? s.addVerts : s.alphaVerts;
      for (const VfxWorld::Particle& p : ps) {
        glm::vec4 c = look.Colour(p);
        const float size = look.Size(p);
        if (size <= 0 || c.a <= 0) continue;
        c = glm::vec4(glm::vec3(c) * e.intensity, std::min(c.a, 1.f));
        const glm::vec3 center = e.local ? in.position + in.rotation * p.pos : p.pos;
        const glm::vec3 rx = right * (size * 0.5f), ry = up * (size * 0.5f);
        const glm::vec3 corner[4] = {center - rx - ry, center + rx - ry, center + rx + ry, center - rx + ry};
        const float uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
        if (&out == &s.alphaVerts) order.push_back({(view * glm::vec4(center, 1)).z, out.size()});
        for (int k : {0, 1, 2, 0, 2, 3}) out.push_back({{corner[k].x, corner[k].y, corner[k].z}, {uv[k][0], uv[k][1], e.soft}, {c.r, c.g, c.b, c.a}});
        ++drawn;
      }
    }
  if (!order.empty()) { // view space looks down -z: the most negative z is the farthest
    std::stable_sort(order.begin(), order.end(), [](const Sorted& a, const Sorted& b) { return a.depth < b.depth; });
    std::vector<Vertex> sorted;
    sorted.reserve(s.alphaVerts.size());
    for (const Sorted& q : order) sorted.insert(sorted.end(), s.alphaVerts.begin() + (ptrdiff_t)q.first, s.alphaVerts.begin() + (ptrdiff_t)q.first + 6);
    s.alphaVerts.swap(sorted);
  }
  const size_t total = s.alphaVerts.size() + s.addVerts.size();
  if (geo.Valid()) rhi.BindTexture(0, geo);
  if (total > 0) {
    if (total > s.capacity) {
      rhi.DestroyBuffer(s.vertices);
      s.capacity = std::max<size_t>(total + total / 2, 6 * 256);
      s.vertices = rhi.CreateBuffer(BufferUsage::Vertex, nullptr, s.capacity * sizeof(Vertex), true);
    }
    if (!s.alphaVerts.empty()) rhi.UpdateBuffer(s.vertices, s.alphaVerts.data(), s.alphaVerts.size() * sizeof(Vertex));
    if (!s.addVerts.empty()) rhi.UpdateBuffer(s.vertices, s.addVerts.data(), s.addVerts.size() * sizeof(Vertex), s.alphaVerts.size() * sizeof(Vertex));
    rhi.UpdateBuffer(s.frame, &f, sizeof f);
    rhi.BindUniformBuffer(10, s.frame);
    if (!s.alphaVerts.empty()) rhi.Draw(s.alpha, s.vertices, (uint32_t)s.alphaVerts.size());
    if (!s.addVerts.empty()) {
      // the mode switch needs its own uniform data: a second small update after the alpha draw
      Frame add = f;
      add.mode.x = 1;
      rhi.UpdateBuffer(s.frame, &add, sizeof add);
      rhi.Draw(s.additive, s.vertices, (uint32_t)s.addVerts.size(), (uint32_t)s.alphaVerts.size());
    }
  }
  if (s.gpuOk) {
    drawn += DrawGpu(rhi, world, view, proj, geo, f);
  }
  return drawn;
}

void AppendParticleScene(const VfxWorld& world, Renderer3D& renderer, VfxMeshes& meshes, std::vector<DrawItem3D>& items,
                         std::vector<LocalLight3D>& lights) {
  if (!world.Active() || world.Alive() == 0) return;
  int meshLeft = 500, lightLeft = 32; // one draw call / one clustered light each
  for (const VfxWorld::Effect& in : world.All())
    for (size_t ei = 0; ei < in.def->emitters.size(); ++ei) {
      const vfx::EmitterDef& e = in.def->emitters[ei];
      const std::vector<VfxWorld::Particle>& ps = in.emitters[ei].particles;
      const Look look(e);
      auto centre = [&](const VfxWorld::Particle& p) { return e.local ? in.position + in.rotation * p.pos : p.pos; };
      if (look.mesh) {
        if (!meshes.made) {
          meshes.shape[0] = renderer.CreateMesh(MakeBox(1, 1, 1));
          meshes.shape[1] = renderer.CreateMesh(MakeSphere(0.5f, 12, 8));
          meshes.shape[2] = renderer.CreateMesh(MakeCone(0.5f, 1, 12));
          meshes.made = true;
        }
        for (const VfxWorld::Particle& p : ps) {
          const glm::vec4 c = look.Colour(p);
          const float size = look.Size(p);
          if (size <= 0 || meshLeft <= 0) continue;
          // a tumble axis of its own, from the spawn order
          const float k = (float)p.serial * 2.399963f;
          const glm::vec3 axis = glm::normalize(glm::vec3(std::sin(k), std::cos(k * 1.7f), std::sin(k * 0.6f + 1)) + glm::vec3(1e-3f));
          DrawItem3D item;
          item.mesh = &meshes.shape[(int)look.mesh->shape];
          item.model = glm::translate(glm::mat4(1), centre(p)) *
                       glm::mat4_cast(glm::angleAxis(glm::radians(look.mesh->spin) * p.age + k, axis)) * glm::scale(glm::mat4(1), glm::vec3(size));
          item.material.baseColor = {c.r, c.g, c.b, 1};
          item.material.roughness = 0.8f;
          items.push_back(item);
          --meshLeft;
        }
      }
      if (look.light && !ps.empty()) {
        const size_t count = std::min<size_t>(ps.size(), 8);
        for (size_t i = 0; i < count && lightLeft > 0; ++i) {
          const VfxWorld::Particle& p = ps[i * ps.size() / count];
          const glm::vec4 c = look.Colour(p);
          if (c.a <= 0) continue;
          LocalLight3D l;
          l.position = centre(p);
          l.color = {c.r, c.g, c.b, 1};
          l.intensity = look.light->intensity * std::min(c.a, 1.f);
          l.range = look.light->radius;
          lights.push_back(l);
          --lightLeft;
        }
      }
    }
}

void DestroyVfxMeshes(Renderer3D& renderer, VfxMeshes& meshes) {
  if (!meshes.made) return;
  for (Mesh3D& m : meshes.shape) renderer.DestroyMesh(m);
  meshes.made = false;
}

void ShutdownParticleRenderer(RHI& rhi) {
  State& s = S();
  rhi.DestroyPipeline(s.alpha);
  rhi.DestroyPipeline(s.additive);
  rhi.DestroyBuffer(s.vertices);
  rhi.DestroyBuffer(s.frame);
  if (s.gpuTried) {
    for (auto& [key, b] : s.buffers) rhi.DestroyBuffer(b.particles);
    rhi.DestroyPipeline(s.gpuAlpha);
    rhi.DestroyPipeline(s.gpuAdditive);
    rhi.DestroyPipeline(s.spawnCs);
    rhi.DestroyPipeline(s.updateCs);
    rhi.DestroyBuffer(s.sim);
    rhi.DestroyBuffer(s.spawns);
    rhi.DestroyBuffer(s.none);
  }
  s = State{};
}
} // namespace bdg

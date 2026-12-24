#pragma once
// GPU particles (queue 6-VFX P-3, Docs/features/particles.md). The module stack is the CPU path's: spawn modules run
// on the CPU (so both paths start every particle identically) and the new particles are handed to a compute shader,
// which runs the update modules (gravity, drag, plane and depth collision, age) and keeps the particles in a storage
// buffer that the vertex shader reads directly. The CPU never reads the buffer back: it knows when each slot's
// particle dies (lifetime), so it can hand out slots and count what is alive.
#include <glm/glm.hpp>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <queue>
#include <utility>
#include <vector>

namespace bdg::vfx {

struct GpuParticle { // std430, 64 bytes
  glm::vec4 posAge{0};  // xyz, age
  glm::vec4 velLife{0}; // xyz, life (0 = dead)
  glm::vec4 color{1};
  float size = 0;
  uint32_t slot = 0;    // where a new particle goes
  float seed = 0;       // custom modules' "seed"
  float pad = 0;
};

// The CPU side of one GPU emitter.
struct GpuEmitter {
  std::vector<uint32_t> freeSlots;
  std::priority_queue<std::pair<uint64_t, uint32_t>, std::vector<std::pair<uint64_t, uint32_t>>, std::greater<>> deaths; // (step, slot)
  std::vector<std::vector<GpuParticle>> pending; // the spawns of each step the GPU has not run yet
  std::vector<float> times;                      // the emitter's time at each of those steps
  uint64_t step = 0;
  uint32_t capacity = 0, used = 0; // used: slots ever handed out (what the shaders walk)
  size_t alive = 0;
};

} // namespace bdg::vfx

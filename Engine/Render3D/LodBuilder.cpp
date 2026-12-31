#include "Render3D/LodBuilder.h"
#include "Core/Log.h"
#include <meshoptimizer.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <format>
#include <fstream>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#endif

namespace bdg {
namespace {
constexpr uint32_t kMagic = 0x444F4C42, kVersion = 1; // "BLOD"; raise the version when BuildLods changes its results
struct Header {
  uint32_t magic, version;
  uint64_t vertices, indices;
  uint32_t levels, pad;
};
}

uint64_t MeshContentHash(const MeshData& d) { // FNV-1a over the bytes (also the key of baked GI: do not change)
  uint64_t h = 1469598103934665603ull;
  const auto fold = [&](const void* p, size_t n) {
    const uint8_t* b = static_cast<const uint8_t*>(p);
    for (size_t i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
  };
  fold(d.vertices.data(), d.vertices.size() * sizeof(Vertex3D));
  fold(d.indices.data(), d.indices.size() * sizeof(uint32_t));
  return h;
}
bool WantsLods(const MeshData& d) { return d.indices.size() >= 3 * 400 && !d.vertices.empty(); }
std::string LodFileName(const MeshData& d) { return std::format("{:016x}-{}.lod", MeshContentHash(d), d.indices.size()); }

std::vector<LodLevel> BuildLods(const MeshData& d) {
  // GFX-7: the full mesh's indices thinned (normals and UVs kept as attributes so seams hold). Same vertex buffer.
  std::vector<LodLevel> levels;
  if (!WantsLods(d)) return levels;
  const float scale = meshopt_simplifyScale(&d.vertices[0].px, d.vertices.size(), sizeof(Vertex3D));
  const float weights[5] = {0.5f, 0.5f, 0.5f, 0.5f, 0.5f}; // normal xyz, uv
  size_t lastCount = d.indices.size();
  for (float keep : {0.5f, 0.25f, 0.1f}) {
    const size_t target = std::max<size_t>((size_t)((float)d.indices.size() * keep) / 3 * 3, 3 * 40);
    if (target >= lastCount * 9 / 10) continue;
    LodLevel level;
    level.indices.resize(d.indices.size());
    float relative = 0.f;
    const size_t n = meshopt_simplifyWithAttributes(level.indices.data(), d.indices.data(), d.indices.size(), &d.vertices[0].px, d.vertices.size(),
                                                    sizeof(Vertex3D), &d.vertices[0].nx, sizeof(Vertex3D), weights, 5, nullptr, target, 1.f, 0, &relative);
    if (n < 3 || n >= lastCount * 9 / 10) continue; // stalled (topology): this level would not save anything
    level.indices.resize(n);
    level.indices.shrink_to_fit();
    level.error = relative * scale;
    lastCount = n;
    levels.push_back(std::move(level));
  }
  return levels;
}

bool SaveLods(const std::filesystem::path& file, const MeshData& mesh, const std::vector<LodLevel>& levels) {
  std::error_code ec;
  std::filesystem::create_directories(file.parent_path(), ec);
  // written whole under a name of this thread's own, then renamed: never half a file
  std::filesystem::path partial = file;
  partial += std::format(".{}.tmp", std::hash<std::thread::id>{}(std::this_thread::get_id()));
  {
    std::ofstream f(partial, std::ios::binary | std::ios::trunc);
    const Header h{kMagic, kVersion, mesh.vertices.size(), mesh.indices.size(), (uint32_t)levels.size(), 0};
    f.write(reinterpret_cast<const char*>(&h), sizeof h);
    for (const LodLevel& l : levels) {
      const uint64_t n = l.indices.size();
      f.write(reinterpret_cast<const char*>(&n), sizeof n);
      f.write(reinterpret_cast<const char*>(&l.error), sizeof l.error);
      f.write(reinterpret_cast<const char*>(l.indices.data()), std::streamsize(n * sizeof(uint32_t)));
    }
    if (!f.flush()) return false;
  }
  std::filesystem::rename(partial, file, ec);
  if (ec) std::filesystem::remove(partial, ec);
  return std::filesystem::exists(file, ec);
}

bool LoadLods(const std::filesystem::path& file, const MeshData& mesh, std::vector<LodLevel>& levels) {
  levels.clear();
  std::ifstream f(file, std::ios::binary);
  Header h{};
  if (!f.read(reinterpret_cast<char*>(&h), sizeof h) || h.magic != kMagic || h.version != kVersion || h.vertices != mesh.vertices.size() ||
      h.indices != mesh.indices.size() || h.levels > 3)
    return false;
  for (uint32_t k = 0; k < h.levels; ++k) {
    uint64_t n = 0;
    LodLevel l;
    if (!f.read(reinterpret_cast<char*>(&n), sizeof n) || n > h.indices || n % 3 != 0 || !f.read(reinterpret_cast<char*>(&l.error), sizeof l.error)) break;
    l.indices.resize(size_t(n));
    if (!f.read(reinterpret_cast<char*>(l.indices.data()), std::streamsize(n * sizeof(uint32_t)))) break;
    if (std::any_of(l.indices.begin(), l.indices.end(), [&](uint32_t i) { return i >= h.vertices; })) break;
    levels.push_back(std::move(l));
  }
  if (levels.size() == h.levels) return true;
  levels.clear();
  return false;
}

LodBuilder& LodBuilder::Instance() {
  static LodBuilder b;
  return b;
}

LodBuilder::~LodBuilder() {
  {
    std::lock_guard lock(mutex_);
    quit_ = true;
    jobs_.clear();
  }
  wake_.notify_all();
  for (std::thread& t : threads_) t.join();
}

void LodBuilder::SetCacheFolder(const std::filesystem::path& folder) {
  std::lock_guard lock(mutex_);
  cache_ = folder;
}

void LodBuilder::Run(Job& job) {
  std::filesystem::path folder;
  {
    std::lock_guard lock(mutex_);
    folder = cache_;
  }
  Done done{job.target, {}};
  bool cached = false;
  if (!job.target.expired()) {
    const std::filesystem::path file = folder.empty() ? folder : folder / std::format("{:016x}-{}.lod", job.hash, job.mesh->indices.size());
    cached = !file.empty() && LoadLods(file, *job.mesh, done.levels);
    if (!cached) {
      done.levels = BuildLods(*job.mesh);
      if (!file.empty()) SaveLods(file, *job.mesh, done.levels);
    }
  }
  std::lock_guard lock(mutex_);
  if (!job.target.expired()) ++(cached ? counts_.cached : counts_.computed);
  done_.push_back(std::move(done));
}

void LodBuilder::Work() {
#ifdef _WIN32
  SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL); // the game's frames come first
#endif
  std::unique_lock lock(mutex_);
  while (true) {
    wake_.wait(lock, [&] { return quit_ || !jobs_.empty(); });
    if (quit_) return;
    Job job = std::move(jobs_.front());
    jobs_.pop_front();
    ++running_;
    lock.unlock();
    Run(job);
    lock.lock();
    --running_;
    finished_.notify_all();
  }
}

void LodBuilder::Request(std::weak_ptr<Target> target, std::shared_ptr<const MeshData> mesh, uint64_t contentHash) {
  if (!mesh || mesh->indices.size() < 3 * 400) return;
#ifdef __EMSCRIPTEN__ // no threads on the web: here and now
  Job job{std::move(target), std::move(mesh), contentHash};
  Run(job);
  std::lock_guard lock(mutex_);
  reported_ = false;
#else
  {
    std::lock_guard lock(mutex_);
    if (threads_.empty()) {
      const unsigned cores = std::max(2u, std::thread::hardware_concurrency());
      for (unsigned i = 0; i < std::clamp(cores / 2, 1u, 6u); ++i) threads_.emplace_back([this] { Work(); });
    }
    jobs_.push_back({std::move(target), std::move(mesh), contentHash});
    reported_ = false;
  }
  wake_.notify_one();
#endif
}

void LodBuilder::Pump(const Upload& upload, size_t budget) {
  std::unique_lock lock(mutex_);
  if (wait_) finished_.wait(lock, [&] { return jobs_.empty() && running_ == 0; });
  size_t sent = 0;
  while (!done_.empty() && (wait_ || sent < budget)) {
    Done done = std::move(done_.front());
    done_.pop_front();
    const std::shared_ptr<Target> target = done.target.lock();
    if (!target || target->dead) continue;
    lock.unlock();
    for (const LodLevel& l : done.levels) {
      const size_t bytes = l.indices.size() * sizeof(uint32_t);
      target->items.push_back({upload(l.indices.data(), bytes), (uint32_t)l.indices.size(), l.error});
      sent += bytes;
    }
    lock.lock();
  }
  if (!reported_ && jobs_.empty() && done_.empty() && running_ == 0) {
    reported_ = true;
    LogInfo("lod: ready ({} computed, {} from the cache)", counts_.computed, counts_.cached);
  }
}

size_t LodBuilder::Pending() const {
  std::lock_guard lock(mutex_);
  return jobs_.size() + running_ + done_.size();
}

LodBuilder::Counts LodBuilder::Totals() const {
  std::lock_guard lock(mutex_);
  return counts_;
}

void LodBuilder::Cancel() {
  std::unique_lock lock(mutex_);
  jobs_.clear();
  finished_.wait(lock, [&] { return running_ == 0; });
  done_.clear();
}

} // namespace bdg

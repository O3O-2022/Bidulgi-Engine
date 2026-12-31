#pragma once
// Levels of detail made off the main thread (Docs/features/lod.md). Renderer3D::CreateMesh asks for a mesh's levels;
// its own threads read them from the project's cache or compute them with meshoptimizer, and Pump (main thread, once
// a frame) turns finished ones into index buffers, a few megabytes at a time. Until then the full mesh is drawn.
#include "RHI/RHI.h"
#include "Render3D/MeshGen.h"
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace bdg {

// A list shared by all copies of its owner (a Mesh3D is copied around by value), so levels that arrive later are seen
// by every copy.
template <class T> class SharedList {
public:
  struct Data {
    std::vector<T> items;
    bool dead = false; // the mesh was destroyed: nothing more is added
  };
  size_t size() const { return d_ ? d_->items.size() : 0; }
  bool empty() const { return size() == 0; }
  const T& operator[](size_t i) const { return d_->items[i]; }
  T* begin() const { return d_ ? d_->items.data() : nullptr; }
  T* end() const { return d_ ? d_->items.data() + d_->items.size() : nullptr; }
  void push_back(const T& v) { Own()->items.push_back(v); }
  void Kill() {
    if (d_) d_->dead = true, d_->items.clear();
    d_.reset();
  }
  std::shared_ptr<Data> Own() {
    if (!d_) d_ = std::make_shared<Data>();
    return d_;
  }

private:
  std::shared_ptr<Data> d_;
};

struct LodLevel {
  std::vector<uint32_t> indices;
  float error = 0; // how far (mesh units) its surface can lie from the full one
};
// The key of a mesh's data (vertices and indices): what Mesh3D::contentHash holds and cache files are named after.
uint64_t MeshContentHash(const MeshData& mesh);
bool WantsLods(const MeshData& mesh);           // big enough to have levels
std::string LodFileName(const MeshData& mesh);  // in <project>/.cache/lods
// The levels of one mesh: about 1/2, 1/4 and 1/10 of the triangles; none for small meshes.
std::vector<LodLevel> BuildLods(const MeshData& mesh);
bool SaveLods(const std::filesystem::path& file, const MeshData& mesh, const std::vector<LodLevel>& levels);
// False: no such file, another version, or not of this mesh (vertex and index counts, indices out of range).
bool LoadLods(const std::filesystem::path& file, const MeshData& mesh, std::vector<LodLevel>& levels);

struct Mesh3DLod { BufferHandle indices; uint32_t indexCount = 0; float error = 0; };

class LodBuilder {
public:
  using Target = SharedList<Mesh3DLod>::Data;
  using Upload = std::function<BufferHandle(const void* data, size_t bytes)>;
  struct Counts { uint64_t computed = 0, cached = 0; };
  static LodBuilder& Instance();
  ~LodBuilder();

  // Where results are kept (<project>/.cache/lods); empty = not kept.
  void SetCacheFolder(const std::filesystem::path& folder);
  // Automated runs (screenshots, checks) wait in Pump until everything asked for is there, so every frame is the same
  // on every run. Interactive sessions do not.
  void SetWait(bool wait) { wait_ = wait; }
  void Request(std::weak_ptr<Target> target, std::shared_ptr<const MeshData> mesh, uint64_t contentHash);
  // Main thread: uploads finished levels, at most about `budget` bytes (all of them when waiting).
  void Pump(const Upload& upload, size_t budget = 8u << 20);
  size_t Pending() const; // asked for and not yet uploaded
  Counts Totals() const;
  void Cancel(); // forget what is queued (the renderer goes away)

private:
  struct Job { std::weak_ptr<Target> target; std::shared_ptr<const MeshData> mesh; uint64_t hash = 0; };
  struct Done { std::weak_ptr<Target> target; std::vector<LodLevel> levels; };
  mutable std::mutex mutex_;
  std::condition_variable wake_, finished_;
  std::deque<Job> jobs_;
  std::deque<Done> done_;
  std::vector<std::thread> threads_;
  std::filesystem::path cache_;
  Counts counts_;
  size_t running_ = 0;
  bool quit_ = false, wait_ = false;
  bool reported_ = true;

  void Work();
  void Run(Job& job);
};

} // namespace bdg

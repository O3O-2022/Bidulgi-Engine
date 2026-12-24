#pragma once
// Multithreaded game code (queue 4-6c): a worker pool sized to the cores (cores - 1 workers; the game thread
// helps while it waits). Docs/architecture/scripting.md#멀티스레드.
//
//   bdg::Jobs::ParallelFor(bullets.size(), [&](int i) { pos[i] += vel[i] * dt; });   // returns when all are done
//   JobHandle a = Jobs::Run(BuildNavMesh);  Jobs::Run(BakeCovers, {a});              // B after A
//   Jobs::Wait(a);
//   co_await RunOnWorker([&] { return FindPath(a, b); });                            // BTask: back on the game thread
//   RunOnWorker([] { return FindPath(a, b); }, [](Path p) { Follow(p); });           // callback form
//
// Workers must not touch the scene: game-thread-only APIs (command bus, script requests, waits) fail with an error
// there (CheckGameThread). Shuffle mode (Jobs::SetShuffle(seed), or BDG_JOBS_SHUFFLE=seed) runs ParallelFor's
// indices and the queued jobs in a seeded random order instead of in order, to shake out code that depends on it.
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace bdg {

struct JobState;
struct JobHandle {
  std::shared_ptr<JobState> s;
  bool Valid() const { return s != nullptr; }
  bool Done() const;
};

class Jobs {
public:
  static int Workers();                // worker threads (cores - 1, at least 1)
  static bool OnWorker();              // the calling thread is one of the pool's
  static bool InJob();                 // inside a job's code (also when the game thread runs it while it waits)
  static JobHandle Run(std::function<void()> fn, std::vector<JobHandle> after = {});
  static void Wait(const JobHandle& h); // helps with queued jobs while it waits
  // fn(i) for i in [0, n), split over the workers and the calling thread; returns when all are done. grain = indices per
  // piece (0 = about 4 pieces per thread).
  static void ParallelFor(int n, const std::function<void(int)>& fn, int grain = 0);
  static void SetShuffle(uint64_t seed); // 0 = in order
  static uint64_t Shuffle();
  static uint64_t Completed();           // jobs finished so far (tests)
};

} // namespace bdg

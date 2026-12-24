#include "Tasks/Jobs.h"
#include "Core/Log.h"
#include <algorithm>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <exception>
#include <mutex>
#include <thread>

namespace bdg {

struct JobState {
  std::function<void()> fn;
  int waitingOn = 0;                                 // unfinished jobs it runs after
  std::vector<std::shared_ptr<JobState>> dependents; // jobs that run after it
  bool done = false;
};

namespace {
thread_local bool t_worker = false;
thread_local int t_jobDepth = 0; // job code on this thread (the game thread helps while it waits)

uint64_t SplitMix(uint64_t& s) {
  uint64_t z = (s += 0x9E3779B97F4A7C15ull);
  z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
  z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
  return z ^ (z >> 31);
}

class Pool {
public:
  std::mutex mx;
  std::condition_variable cv, doneCv;
  std::deque<std::shared_ptr<JobState>> queue;
  std::vector<std::thread> threads;
  std::atomic<uint64_t> shuffle{0}, completed{0};
  uint64_t rng = 0, forCalls = 0;
  bool quit = false;

  Pool() {
    if (const char* s = std::getenv("BDG_JOBS_SHUFFLE")) shuffle = std::strtoull(s, nullptr, 10);
    rng = shuffle;
    const unsigned cores = std::max(2u, std::thread::hardware_concurrency());
    for (unsigned i = 0; i + 1 < cores; ++i)
      threads.emplace_back([this] {
        t_worker = true;
        for (;;) {
          std::shared_ptr<JobState> j;
          {
            std::unique_lock lock(mx);
            cv.wait(lock, [&] { return quit || !queue.empty(); });
            if (quit && queue.empty()) return;
            j = PopLocked();
          }
          Execute(j);
        }
      });
  }
  ~Pool() {
    {
      std::lock_guard lock(mx);
      quit = true;
    }
    cv.notify_all();
    for (std::thread& t : threads) t.join();
  }

  // the next job: the oldest, or in shuffle mode a seeded random one
  std::shared_ptr<JobState> PopLocked() {
    size_t at = 0;
    if (shuffle != 0 && queue.size() > 1) at = (size_t)(SplitMix(rng) % queue.size());
    std::shared_ptr<JobState> j = queue[at];
    queue.erase(queue.begin() + (ptrdiff_t)at);
    return j;
  }

  void Execute(const std::shared_ptr<JobState>& j) {
    ++t_jobDepth;
    try {
      if (j->fn) j->fn();
    } catch (const std::exception& e) {
      LogError("jobs: a job threw: {}", e.what());
    } catch (...) {
      LogError("jobs: a job threw");
    }
    --t_jobDepth;
    j->fn = nullptr;
    std::vector<std::shared_ptr<JobState>> ready;
    {
      std::lock_guard lock(mx);
      j->done = true;
      for (auto& d : j->dependents)
        if (--d->waitingOn == 0) ready.push_back(d);
      j->dependents.clear();
      for (auto& d : ready) queue.push_back(d);
    }
    ++completed;
    if (!ready.empty()) cv.notify_all();
    doneCv.notify_all();
  }

  // runs one queued job on the calling thread; false = nothing queued
  bool HelpOne() {
    std::shared_ptr<JobState> j;
    {
      std::lock_guard lock(mx);
      if (queue.empty()) return false;
      j = PopLocked();
    }
    Execute(j);
    return true;
  }
};

Pool& P() {
  static Pool p;
  return p;
}
} // namespace

bool JobHandle::Done() const {
  if (!s) return true;
  std::lock_guard lock(P().mx);
  return s->done;
}

int Jobs::Workers() { return (int)P().threads.size(); }
bool Jobs::OnWorker() { return t_worker; }
bool Jobs::InJob() { return t_worker || t_jobDepth > 0; }
void Jobs::SetShuffle(uint64_t seed) {
  Pool& p = P();
  std::lock_guard lock(p.mx);
  p.shuffle = seed;
  p.rng = seed;
  p.forCalls = 0;
}
uint64_t Jobs::Shuffle() { return P().shuffle; }
uint64_t Jobs::Completed() { return P().completed; }

JobHandle Jobs::Run(std::function<void()> fn, std::vector<JobHandle> after) {
  Pool& p = P();
  auto j = std::make_shared<JobState>();
  j->fn = std::move(fn);
  {
    std::lock_guard lock(p.mx);
    for (const JobHandle& a : after)
      if (a.s && !a.s->done) {
        a.s->dependents.push_back(j);
        ++j->waitingOn;
      }
    if (j->waitingOn == 0) p.queue.push_back(j);
  }
  p.cv.notify_one();
  return JobHandle{j};
}

void Jobs::Wait(const JobHandle& h) {
  if (!h.s) return;
  Pool& p = P();
  for (;;) {
    {
      std::lock_guard lock(p.mx);
      if (h.s->done) return;
    }
    if (p.HelpOne()) continue;
    std::unique_lock lock(p.mx);
    p.doneCv.wait_for(lock, std::chrono::milliseconds(1), [&] { return h.s->done || !p.queue.empty(); });
  }
}

void Jobs::ParallelFor(int n, const std::function<void(int)>& fn, int grain) {
  if (n <= 0) return;
  Pool& p = P();
  const int threads = Workers() + 1;
  if (grain <= 0) grain = std::max(1, n / (threads * 4));
  const int pieces = (n + grain - 1) / grain;
  std::vector<int> order; // shuffle mode: a seeded permutation of the indices
  if (p.shuffle != 0) {
    order.resize((size_t)n);
    for (int i = 0; i < n; ++i) order[(size_t)i] = i;
    uint64_t s;
    {
      std::lock_guard lock(p.mx);
      s = p.shuffle * 31 + ++p.forCalls;
    }
    for (int i = n - 1; i > 0; --i) std::swap(order[(size_t)i], order[(size_t)(SplitMix(s) % (uint64_t)(i + 1))]);
  }
  auto piece = [&](int k) {
    const int b = k * grain, e = std::min(n, b + grain);
    for (int i = b; i < e; ++i) fn(order.empty() ? i : order[(size_t)i]);
  };
  if (pieces == 1) {
    ++t_jobDepth;
    piece(0);
    --t_jobDepth;
    return;
  }
  std::vector<JobHandle> hs;
  hs.reserve((size_t)pieces - 1);
  for (int k = 1; k < pieces; ++k) hs.push_back(Run([&piece, k] { piece(k); }));
  ++t_jobDepth; // the calling thread's share is job code too (the thread check treats it as a worker)
  piece(0);
  --t_jobDepth;
  for (const JobHandle& h : hs) Wait(h);
}

} // namespace bdg

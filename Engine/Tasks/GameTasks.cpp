#include "Tasks/GameTasks.h"
#include "Tasks/Jobs.h"
#include "Core/Log.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <atomic>
#include <set>
#include <thread>

namespace bdg {
namespace {
// static initialisation runs on the thread that starts the program: the game thread unless SetGameThread moves it
std::thread::id g_gameThread = std::this_thread::get_id();
std::mutex g_reportedMx;
std::set<std::string> g_reported;
} // namespace

bool IsGameThread() { return std::this_thread::get_id() == g_gameThread && !Jobs::InJob(); }
void SetGameThread() { g_gameThread = std::this_thread::get_id(); }

bool CheckGameThread(const char* what, std::source_location where) {
  if (IsGameThread()) return true;
  std::string file = where.file_name();
  if (const size_t s = file.find_last_of("/\\"); s != std::string::npos) file = file.substr(s + 1);
  const std::string key = std::format("{}:{}", file, where.line());
  {
    std::lock_guard lock(g_reportedMx);
    if (!g_reported.insert(key + what).second) return false;
  }
  LogError("game-thread-only API {} called from a worker thread ({}): use RunOnWorker's result on the game thread "
           "(Docs/architecture/scripting.md#멀티스레드)", what, key);
  return false;
}

GameTasks& GameTasks::Get() {
  static GameTasks t;
  return t;
}

void GameTasks::Begin() {
  End();
  time_ = 0;
  frame_ = 0;
  cancelled_ = 0;
  events_.clear();
}

void GameTasks::End() {
  while (!waits_.empty()) CancelEntry(waits_.begin());
  std::lock_guard lock(postMx_);
  posted_.clear();
}

void GameTasks::CancelEntry(std::map<uint64_t, Entry>::iterator it) {
  std::function<void()> cancel = std::move(it->second.cancel);
  waits_.erase(it);
  ++cancelled_;
  if (cancel) cancel(); // may cancel or add other waits
}

uint64_t GameTasks::Add(const std::string& owner, const std::string& scope, WaitSpec w, std::function<void()> resume,
                        std::function<void()> cancel) {
  if (!CheckGameThread("GameTasks.Add (Wait / WaitUntil / WaitForEvent)")) return 0;
  if (w.kind == WaitSpec::Kind::Event) w.seen = EventCount(w.event);
  const uint64_t id = next_++;
  waits_[id] = Entry{owner, scope, std::move(w), frame_, false, std::move(resume), std::move(cancel)};
  return id;
}

bool GameTasks::Cancel(uint64_t id) {
  auto it = waits_.find(id);
  if (it == waits_.end()) return false;
  CancelEntry(it);
  return true;
}

bool GameTasks::Complete(uint64_t id) {
  auto it = waits_.find(id);
  if (it == waits_.end()) return false;
  it->second.due = true;
  return true;
}

int GameTasks::CancelOwner(const std::string& owner, const std::string& scope) {
  int n = 0;
  for (auto it = waits_.begin(); it != waits_.end();) {
    if (it->second.owner == owner && (scope.empty() || it->second.scope == scope)) {
      const uint64_t id = it->first;
      CancelEntry(it);
      ++n;
      it = waits_.upper_bound(id); // the cancel callback may have changed the map
    } else ++it;
  }
  return n;
}

void GameTasks::Post(std::function<void()> fn) {
  std::lock_guard lock(postMx_);
  posted_.push_back(std::move(fn));
}

void GameTasks::Drain() {
  std::vector<std::function<void()>> run;
  {
    std::lock_guard lock(postMx_);
    run.swap(posted_);
  }
  for (auto& fn : run) fn();
}

void GameTasks::Emit(const std::string& name) { ++events_[name]; }

uint64_t GameTasks::EventCount(const std::string& name) const {
  auto it = events_.find(name);
  return it == events_.end() ? 0 : it->second;
}

void GameTasks::Advance(double dt) {
  ++frame_;
  time_ += dt;
}

void GameTasks::Tick(const Scene* scene) {
  Drain(); // finished worker jobs mark their waits due
  std::vector<uint64_t> ids;
  ids.reserve(waits_.size());
  for (const auto& [id, e] : waits_) ids.push_back(id);
  for (const uint64_t id : ids) {
    auto it = waits_.find(id);
    if (it == waits_.end()) continue; // cancelled by an earlier resume
    Entry& e = it->second;
    if (!e.owner.empty() && scene && !scene->Find(e.owner)) { // its object was destroyed
      CancelEntry(it);
      continue;
    }
    if (e.addedFrame >= frame_) continue; // started in this frame
    bool due = false;
    switch (e.w.kind) {
      case WaitSpec::Kind::Time: due = time_ >= e.w.until; break;
      case WaitSpec::Kind::Frame: due = true; break;
      case WaitSpec::Kind::Until: due = !e.w.cond || e.w.cond(); break;
      case WaitSpec::Kind::Event: due = EventCount(e.w.event) > e.w.seen; break;
      case WaitSpec::Kind::External: due = e.due; break;
    }
    if (!due) continue;
    it = waits_.find(id); // the condition may have changed the map
    if (it == waits_.end()) continue;
    std::function<void()> resume = std::move(it->second.resume);
    waits_.erase(it);
    if (resume) resume();
  }
}

} // namespace bdg

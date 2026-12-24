#pragma once
// Waiting in game code (queue 4-6b) and the game thread (4-6c). Docs/architecture/scripting.md#기다리기.
//
// GameTasks is the play session's clock for things that wait: C++ BTask coroutines (Tasks/BTask.h) register here;
// Lua and graphs keep their own lists inside their runners but follow the same rules, and C# has Scheduler.cs:
//  - game time: Advance(dt) before the scripts' Update and Tick after it, once per game frame, never while paused
//    (one step = one frame), so time scale, pause and step apply. Nothing finishes in the frame it started waiting.
//  - every wait has an owner object: when it is gone (destroyed) the wait is cancelled; runners also cancel an
//    owner's waits when its behaviour is disabled or its script reloads; End() (Stop) cancels everything.
//  - events by name: Emit("DoorOpened") from any language; WaitForEvent resumes after the next Update.
//  - Post(fn) from any thread: fn runs on the game thread (how RunOnWorker comes back).
// The game thread is the thread that started the program (or the one that called SetGameThread). Game-thread-only
// APIs (the command bus, the script request channel, adding waits) check it and fail with a clear error on a worker.
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <source_location>
#include <string>
#include <vector>

namespace bdg {
class Scene;

bool IsGameThread(); // and not inside a job (Jobs::InJob)
void SetGameThread(); // the calling thread becomes the game thread
// false + an error in the log ("game-thread-only API <what> called from a worker thread (file:line)") on a worker.
// Logged once per call site.
bool CheckGameThread(const char* what, std::source_location where = std::source_location::current());

struct WaitSpec {
  enum class Kind { Time, Frame, Until, Event, External } kind = Kind::Frame;
  double until = 0;           // Time: the game time to reach
  std::function<bool()> cond; // Until: checked once per frame
  std::string event;          // Event: its name
  uint64_t seen = 0;          //        and its count when the wait started
};

class GameTasks {
public:
  static GameTasks& Get();

  void Begin(); // play starts: time 0, no waits, no events
  void End();   // play stops: every wait cancelled, posted work dropped
  // Per game frame (never while paused): Advance(dt) before the scripts' Update, so Time() is this frame's game time
  // as in C# Time.time and Lua; Tick after Update resumes what is due.
  void Advance(double dt);
  void Tick(const Scene* scene);
  void Drain();                             // posted work now (game thread)

  // A wait of `owner` (an object id; "" = the play session). resume runs on the game thread when it is due;
  // cancel when it is cancelled instead (owner gone, CancelOwner, End). Returns its id (0 on a worker thread).
  uint64_t Add(const std::string& owner, const std::string& scope, WaitSpec w, std::function<void()> resume,
               std::function<void()> cancel = {});
  bool Cancel(uint64_t id);
  bool Complete(uint64_t id); // an External wait is due now (e.g. its worker job finished); false = it was cancelled
  int CancelOwner(const std::string& owner, const std::string& scope = ""); // "" = every scope
  void Post(std::function<void()> fn); // any thread

  void Emit(const std::string& name);
  uint64_t EventCount(const std::string& name) const;

  double Time() const { return time_; }
  uint64_t Frame() const { return frame_; }
  size_t Waiting() const { return waits_.size(); }
  uint64_t Cancelled() const { return cancelled_; }

private:
  struct Entry {
    std::string owner, scope;
    WaitSpec w;
    uint64_t addedFrame = 0;
    bool due = false; // External: completed
    std::function<void()> resume, cancel;
  };
  void CancelEntry(std::map<uint64_t, Entry>::iterator it);
  std::map<uint64_t, Entry> waits_;
  std::map<std::string, uint64_t> events_;
  std::mutex postMx_;
  std::vector<std::function<void()>> posted_;
  double time_ = 0;
  uint64_t frame_ = 0, next_ = 1, cancelled_ = 0;
};

} // namespace bdg

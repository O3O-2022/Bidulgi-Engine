#pragma once
// C++20 coroutines for game code (queue 4-6b): the same waits as C# `await` and Lua `wait`, by the same rules
// (Tasks/GameTasks.h: game time, owner object, nothing finishes in the frame it started).
//
//   bdg::BTask OpenDoor(std::string door) {
//     co_await bdg::Wait(2);                                  // game time: pause, time scale and step apply
//     co_await bdg::WaitUntil([&] { return PlayerNear(); });  // checked once per frame after Update
//     co_await bdg::WaitForEvent("PowerOn");                  // Emit("PowerOn") from any language
//     co_await bdg::NextFrame();
//     int path = co_await bdg::RunOnWorker([] { return FindPath(); }); // a worker thread, then back on the game thread
//   }
//   BTask t = bdg::StartTask("g6", [] { return OpenDoor("g6"); });     // owned by object g6
//
// A task runs at once up to its first co_await. It belongs to the owner given to StartTask (or to the task that
// started it): destroying that object, GameTasks::CancelOwner or Stop cancel it at the co_await where it waits —
// the coroutine frame is destroyed, so destructors (RAII) run, and nothing after the co_await does.
// BTask is a handle: dropping it does not stop the task; Cancel() does.
#include "Tasks/GameTasks.h"
#include "Tasks/Jobs.h"
#include "Core/Log.h"
#include <coroutine>
#include <exception>
#include <memory>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>

namespace bdg {

namespace detail {
struct TaskState {
  std::string owner;
  std::coroutine_handle<> handle; // while suspended at a wait
  uint64_t wait = 0;              // its GameTasks id
  bool done = false, cancelled = false;
};
inline thread_local std::string t_taskOwner; // the owner new tasks get (StartTask, a resuming task)
struct OwnerScope {
  std::string old;
  explicit OwnerScope(std::string o) : old(std::exchange(t_taskOwner, std::move(o))) {}
  ~OwnerScope() { t_taskOwner = std::move(old); }
};
} // namespace detail

class BTask {
public:
  struct promise_type {
    std::shared_ptr<detail::TaskState> state = std::make_shared<detail::TaskState>();
    promise_type() { state->owner = detail::t_taskOwner; }
    BTask get_return_object() { return BTask(state); }
    std::suspend_never initial_suspend() noexcept { return {}; }
    struct Final {
      bool await_ready() noexcept { return false; }
      void await_suspend(std::coroutine_handle<promise_type> h) noexcept {
        h.promise().state->done = true;
        h.promise().state->handle = {};
        h.destroy(); // a finished task frees itself
      }
      void await_resume() noexcept {}
    };
    Final final_suspend() noexcept { return {}; }
    void return_void() {}
    void unhandled_exception() {
      try {
        std::rethrow_exception(std::current_exception());
      } catch (const std::exception& e) {
        LogError("BTask (owner {}): {}", state->owner.empty() ? "-" : state->owner, e.what());
      } catch (...) {
        LogError("BTask (owner {}): an exception", state->owner.empty() ? "-" : state->owner);
      }
    }
  };

  BTask() = default;
  bool Done() const { return !s_ || s_->done; }
  bool Cancelled() const { return s_ && s_->cancelled; }
  bool Waiting() const { return s_ && s_->wait != 0; }
  const std::string& Owner() const {
    static const std::string none;
    return s_ ? s_->owner : none;
  }
  void Cancel() {
    if (s_ && s_->wait) GameTasks::Get().Cancel(s_->wait);
  }

private:
  explicit BTask(std::shared_ptr<detail::TaskState> s) : s_(std::move(s)) {}
  std::shared_ptr<detail::TaskState> s_;
};

// Starts a task owned by `owner` (an object id; "" = the play session): fn() returns the BTask.
template <class F> BTask StartTask(std::string owner, F&& fn) {
  detail::OwnerScope scope(std::move(owner));
  return std::forward<F>(fn)();
}

namespace detail {
// registers the suspended coroutine with GameTasks; resume / cancel come from there
inline void Park(std::coroutine_handle<BTask::promise_type> h, WaitSpec w) {
  std::shared_ptr<TaskState> s = h.promise().state;
  s->handle = h;
  s->wait = GameTasks::Get().Add(
      s->owner, "cpp", std::move(w),
      [s] {
        s->wait = 0;
        std::coroutine_handle<> c = std::exchange(s->handle, {});
        OwnerScope scope(s->owner);
        c.resume();
      },
      [s] {
        s->wait = 0;
        s->cancelled = true;
        std::coroutine_handle<> c = std::exchange(s->handle, {});
        if (c) c.destroy(); // the frame's destructors run; the task never continues
      });
  if (!s->wait) { // not the game thread: the task cannot wait here (the error is logged)
    s->cancelled = true;
    s->handle = {};
    h.destroy();
  }
}

struct WaitAwaiter {
  WaitSpec w;
  bool await_ready() const noexcept { return false; }
  void await_suspend(std::coroutine_handle<BTask::promise_type> h) { Park(h, std::move(w)); }
  void await_resume() const noexcept {}
};
} // namespace detail

// game-time seconds
inline detail::WaitAwaiter Wait(double seconds) {
  WaitSpec w;
  w.kind = WaitSpec::Kind::Time;
  w.until = GameTasks::Get().Time() + std::max(0.0, seconds);
  return {std::move(w)};
}
inline detail::WaitAwaiter NextFrame() { return {WaitSpec{}}; }
inline detail::WaitAwaiter WaitUntil(std::function<bool()> condition) {
  WaitSpec w;
  w.kind = WaitSpec::Kind::Until;
  w.cond = std::move(condition);
  return {std::move(w)};
}
inline detail::WaitAwaiter WaitForEvent(std::string name) {
  WaitSpec w;
  w.kind = WaitSpec::Kind::Event;
  w.event = std::move(name);
  return {std::move(w)};
}
// any language's events (Lua Events.emit, the graph's Events.Emit node and C# Events.Emit reach the same list)
inline void EmitEvent(const std::string& name) {
  if (CheckGameThread("EmitEvent")) GameTasks::Get().Emit(name);
}

// fn() on a worker; the task continues on the game thread with its result. Cancelled meanwhile: the result is dropped.
template <class F> auto RunOnWorker(F fn) {
  using R = std::invoke_result_t<F>;
  struct Awaiter {
    F fn;
    std::shared_ptr<std::optional<std::conditional_t<std::is_void_v<R>, bool, R>>> result =
        std::make_shared<std::optional<std::conditional_t<std::is_void_v<R>, bool, R>>>();
    bool await_ready() const noexcept { return false; }
    void await_suspend(std::coroutine_handle<BTask::promise_type> h) {
      WaitSpec w;
      w.kind = WaitSpec::Kind::External;
      std::shared_ptr<detail::TaskState> s = h.promise().state; // before Park: on a worker thread it frees the frame
      detail::Park(h, std::move(w));
      const uint64_t wait = s->wait;
      if (!wait) return;
      Jobs::Run([f = std::move(fn), r = result, wait]() mutable {
        if constexpr (std::is_void_v<R>) {
          f();
          *r = true;
        } else *r = f();
        GameTasks::Get().Post([wait] { GameTasks::Get().Complete(wait); });
      });
    }
    R await_resume() {
      if constexpr (!std::is_void_v<R>) return std::move(**result);
    }
  };
  return Awaiter{std::move(fn)};
}

// callback form: fn() on a worker, then(result) on the game thread
template <class F, class Then> JobHandle RunOnWorker(F fn, Then then) {
  using R = std::invoke_result_t<F>;
  return Jobs::Run([f = std::move(fn), t = std::move(then)]() mutable {
    if constexpr (std::is_void_v<R>) {
      f();
      GameTasks::Get().Post([t = std::move(t)]() mutable { t(); });
    } else {
      auto r = std::make_shared<R>(f());
      GameTasks::Get().Post([t = std::move(t), r]() mutable { t(std::move(*r)); });
    }
  });
}

} // namespace bdg

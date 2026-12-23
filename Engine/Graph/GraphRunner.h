#pragma once
// Runs the graphs of a scene in play mode (queue 5-1): one instance per GraphBehaviour component. Events:
//   Start (first frame after the instance exists and is enabled), Update (every frame), FixedUpdate,
//   OnCollisionEnter / Exit, OnTriggerEnter / Exit (from physics, same payload as the C# events).
// A run is: an event node, then the nodes its exec pins lead to. Value nodes are computed once per executed node
// (Unreal computes a pure node again for every pin that reads it). One run is cut after maxSteps nodes (a loop
// that never ends must not freeze the game); the error is logged once per node.
// GX-P: a graph is translated once when it loads (names become numbers, expressions are lowered), and in play mode a
// library node calls its reflected function directly (no JSON, no command bus): a run allocates nothing unless a value
// is a text or a vector. Tests/GraphRunnerOld.* keeps the runner from before as the reference it is compared with.
#include "Core/Command.h"
#include "Graph/Graph.h"
#include "Scene/Scene.h"
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace bdg {
class AssetDatabase;
class GraphTrace;
struct GraphVals; // the values an event gives a run (GraphRunner.cpp)

class GraphRunner {
public:
  int maxSteps = 20000;
  // path -> file text (empty = not found). Default: the project's assets (by path or file name).
  std::function<std::string(const std::string& path)> load;

  void Begin(Scene& scene, CommandBus& bus, const AssetDatabase* assets);
  void Frame(Scene& scene, CommandBus& bus, double dt);          // Start, then Update
  void FixedStep(Scene& scene, CommandBus& bus, double step);    // FixedUpdate
  void SendEvent(Scene& scene, CommandBus& bus, const std::string& object, const std::string& method, const std::string& json);
  void End();
  bool Active() const { return active_; }
  size_t Instances() const { return insts_.size(); }
  uint64_t Runs() const { return runs_; }
  uint64_t Steps() const { return steps_; }
  size_t Waiting() const; // 4-6b: exec lines stopped at a wait node
  // The variables of an instance as JSON (tests, the editor's debug view).
  std::string VarsJson(const std::string& object) const;

  // GX-1: the editor's recorder (Graph/GraphTrace.h). Null (a built game, or nobody watching) = nothing recorded.
  GraphTrace* trace = nullptr;
  // A line of the watched object that reached a breakpoint waits here (its values with it) while the game is paused.
  size_t Held() const { return held_.size(); }
  bool StepNode(Scene& scene, CommandBus& bus); // F10: run the first waiting node, stop again at the nodes after it
  void Continue(Scene& scene, CommandBus& bus); // F5: run the waiting lines on, to the next breakpoint

  struct Prog; // GX-P (internal): a graph translated once for running (GraphRunner.cpp): numbers for names, lowered expressions
private:
  // 4-6b: an exec line stopped at a Game.Wait / WaitUntil / NextFrame / WaitForEvent node
  struct Pending {
    int node = -1;            // index in the graph
    double until = -1;        // Wait: game time
    std::string event;        // WaitForEvent: its name and count when the wait started
    uint64_t seen = 0;
    bool condition = false;   // WaitUntil: the node's "condition" input, every frame
    int frame = 0;            // when it started (nothing finishes in that frame)
  };
  struct Out { // a node's output (results: exec nodes this run; pure: value nodes for the executing node)
    GValue v;
    uint64_t res = 0, pure = 0; // the epoch it was written in
  };
  struct Inst {
    std::string object, path;
    Handle<SceneObject> handle;
    std::shared_ptr<Graph> graph;
    std::shared_ptr<const Prog> prog;
    std::vector<GValue> vars;    // by the program's variable number (names in Prog, sorted)
    std::vector<char> hasVar;
    std::vector<Out> outs;       // reused by every run (a run inside a run of the same object gets its own)
    bool busy = false;
    bool enabled = true, started = false, seen = false;
    std::vector<std::string> reported; // node ids already logged as failing
    std::vector<Pending> pending;      // cleared when the behaviour is disabled; gone with the object
  };
  struct HeldLine {
    std::string object;
    int node = -1;
    std::map<std::string, GValue> values;
    std::vector<std::pair<int, GValue>> results; // output number, value
  };
  struct Cached {
    std::shared_ptr<Graph> graph;
    std::shared_ptr<const Prog> prog;
  };
  void RunHeld(Scene& scene, CommandBus& bus, const HeldLine& line, bool step);
  GraphTrace* Watching() const;
  std::vector<HeldLine> held_;
  void Resume(Scene& scene, CommandBus& bus, size_t inst);
  void Sync(Scene& scene);
  const Cached& LoadGraph(const std::string& path);
  void Run(Scene& scene, CommandBus& bus, Inst& in, const std::vector<int>& events, const GraphVals& values);
  std::vector<Inst> insts_;
  std::map<std::string, Cached> cache_;
  const AssetDatabase* assets_ = nullptr;
  bool active_ = false;
  double time_ = 0;
  int frame_ = 0;
  uint64_t runs_ = 0, steps_ = 0, epoch_ = 0;
  Command changed_; // what onChanged hears when a graph calls a function directly in play mode
  friend struct GraphExec;
  friend struct GraphVals;
};

} // namespace bdg

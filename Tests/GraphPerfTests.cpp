// GX-P: how fast a graph runs, and that the fast runner does exactly what the old one did (Tests/GraphRunnerOld.*):
// the same variables, component values, log lines, failing nodes, waits and step counts on random graphs.
#include "Core/Log.h"
#include "Graph/Graph.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphRunner.h"
#include "Graph/GraphTrace.h"
#include "GraphRunnerOld.h"
#include "Scene/Components.h"
#include "Scene/SampleComponents.h"
#include "bdg_test.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <format>
#include <map>
#include <random>

using namespace bdg;

long TestAllocCount();          // AnimGraphTests.cpp: heap allocations while counting is on
void TestCountAllocs(bool on);

namespace {
template <class R> struct World {
  Scene scene;
  CommandBus bus{scene};
  R runner;
  std::map<std::string, std::string> files;
  explicit World(bool play = true) {
    runner.load = [this](const std::string& p) {
      auto it = files.find(p);
      return it == files.end() ? std::string() : it->second;
    };
    if (play) bus.PushLayer(); // play mode: what a graph changes is game state (no undo step, no log line)
  }
  void Object(const std::string& id, const std::string& graph) {
    scene.Create(id, id, "");
    scene.AddComponent(id, Health::StaticType());
    scene.AddComponent(id, Transform::StaticType());
    static_cast<Health*>(scene.Find(id)->Find("Health")->data)->current = 1000000;
    auto* gb = static_cast<GraphBehaviour*>(scene.AddComponent(id, GraphBehaviour::StaticType()));
    gb->graph = graph;
  }
  Health& Hp(const std::string& id) { return *static_cast<Health*>(scene.Find(id)->Find("Health")->data); }
};

// nanoseconds for one pass of a loop body (best of several frames; the loop's own step is included)
template <class R> double PerBody(const std::string& body, int count = 2000, int frames = 12) {
  World<R> w;
  w.files["b.graph"] = "{\"v\":1,\"vars\":{\"x\":{\"default\":0}}}\n"
                       R"({"id":"up","op":"Event.Update"})" "\n" +
                       std::format(R"({{"id":"l","op":"For","after":"up","in":{{"from":0,"to":{}}}}})", count) + "\n" + body;
  w.Object("o", "b.graph");
  w.runner.maxSteps = 1 << 30;
  w.runner.Begin(w.scene, w.bus, nullptr);
  double best = 1e30;
  for (int f = 0; f < frames; ++f) {
    const auto t0 = std::chrono::steady_clock::now();
    w.runner.Frame(w.scene, w.bus, 0.016);
    const double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count();
    best = std::min(best, ns / count);
  }
  return best;
}

const char* kSetBody = R"({"id":"s","op":"Set","after":"l.body","in":{"var":"x","value":"l.index * 1.0001 + 1"}})" "\n";
const char* kOpsBody = R"({"id":"m","op":"Op.*","in":{"a":"l.index","b":1.0001}})" "\n"
                       R"({"id":"a","op":"Op.+","in":{"a":"m","b":1}})" "\n"
                       R"({"id":"s","op":"Set","after":"l.body","in":{"var":"x","value":"a"}})" "\n";
const char* kCallBody = R"({"id":"d","op":"Health.Damage","after":"l.body","in":{"amount":1}})" "\n";

// 100 objects, each an Update of 10 nodes with two function calls: milliseconds per frame
const char* kTenNodes =
    "{\"v\":1,\"vars\":{\"pos\":{\"default\":0},\"speed\":{\"default\":3},\"hits\":{\"default\":0}}}\n"
    R"({"id":"up","op":"Event.Update"})" "\n"
    R"({"id":"go","op":"Op.>","in":{"a":"dt","b":0}})" "\n"
    R"({"id":"br","op":"Branch","after":"up","in":{"cond":"go"}})" "\n"
    R"({"id":"mul","op":"Op.*","in":{"a":"speed","b":"dt"}})" "\n"
    R"({"id":"add","op":"Op.+","in":{"a":"pos","b":"mul"}})" "\n"
    R"({"id":"mv","op":"Set","after":"br.true","in":{"var":"pos","value":"add"}})" "\n"
    R"({"id":"d1","op":"Health.Damage","after":"mv","in":{"amount":1}})" "\n"
    R"({"id":"cnt","op":"Set","after":"d1","in":{"var":"hits","value":"hits + 1"}})" "\n"
    R"({"id":"d2","op":"Health.Damage","after":"cnt","in":{"amount":"hits % 2"}})" "\n"
    R"({"id":"far","op":"Set","after":"d2","in":{"var":"speed","value":"3 - (pos > 100) * 2"}})" "\n";

template <class R> double HundredMs(int frames = 30) {
  World<R> w;
  w.files["t.graph"] = kTenNodes;
  for (int i = 0; i < 100; ++i) w.Object(std::format("e{}", i), "t.graph");
  w.runner.Begin(w.scene, w.bus, nullptr);
  w.runner.Frame(w.scene, w.bus, 0.016); // Start, warm
  double best = 1e30;
  for (int f = 0; f < frames; ++f) {
    const auto t0 = std::chrono::steady_clock::now();
    w.runner.Frame(w.scene, w.bus, 0.016);
    best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
  }
  return best;
}
} // namespace

TEST_CASE("GX-P speed: a Set, two operator nodes, a function call, 100 objects x 10 nodes (numbers in the log)") {
  const double set0 = PerBody<GraphRunnerOld>(kSetBody), ops0 = PerBody<GraphRunnerOld>(kOpsBody), call0 = PerBody<GraphRunnerOld>(kCallBody, 500);
  const double set1 = PerBody<GraphRunner>(kSetBody), ops1 = PerBody<GraphRunner>(kOpsBody), call1 = PerBody<GraphRunner>(kCallBody, 500);
  const double f0 = HundredMs<GraphRunnerOld>(5), f1 = HundredMs<GraphRunner>();
  std::printf("graph speed (ns per pass, old -> new): set %.0f -> %.0f, ops %.0f -> %.0f, call %.0f -> %.0f; 100 objects x 10 nodes: %.3f -> %.3f ms\n",
              set0, set1, ops0, ops1, call0, call1, f0, f1);
  // targets: 100 / 300 / 300 ns; a slow CI machine gets room (the numbers above are the record)
#if defined(NDEBUG) && !defined(BDG_ASAN) // Release only: a Debug build or AddressSanitizer is many times slower (the numbers above are the record)
  CHECK(set1 < 400);
  CHECK(ops1 < 1200);
  CHECK(call1 < 1200);
  CHECK(f1 < 1.0);
#endif
}

TEST_CASE("GX-P: a warm frame of 100 graphs allocates nothing (numbers only)") {
  World<GraphRunner> w;
  w.files["t.graph"] = kTenNodes;
  for (int i = 0; i < 100; ++i) w.Object(std::format("e{}", i), "t.graph");
  w.runner.Begin(w.scene, w.bus, nullptr);
  for (int f = 0; f < 3; ++f) w.runner.Frame(w.scene, w.bus, 0.016); // Start, first runs: buffers made
  TestCountAllocs(true);
  w.runner.Frame(w.scene, w.bus, 0.016);
  w.runner.FixedStep(w.scene, w.bus, 0.02);
  TestCountAllocs(false);
  CHECK(TestAllocCount() == 0);
  CHECK(w.Hp("e7").current < 1000000); // it did run
}

namespace {
// ---- random graphs: the old runner and the new one must do the same ----
struct Gen {
  std::mt19937 rng;
  std::vector<std::string> values, execs; // value node ids (with their output names), exec node ids
  explicit Gen(unsigned seed) : rng(seed) {}
  int R(int n) { return (int)(rng() % (unsigned)n); }
  std::string Leaf() {
    static const char* fixed[] = {"x", "y", "z", "w", "dt", "time", "frame", "self", "other", "pi", "true", "'a'", "'bb'", "v.x", "v.q", "nope"};
    switch (R(4)) {
      case 0: return std::to_string(R(7) - 2);
      case 1: return std::format("{}.{}", R(5), R(10));
      case 2: if (!values.empty()) return values[(size_t)R((int)values.size())]; [[fallthrough]];
      default: return fixed[R((int)std::size(fixed))];
    }
  }
  std::string Expr(int depth = 0) {
    if (depth > 2 || R(3) == 0) return Leaf();
    static const char* bin[] = {"+", "-", "*", "/", "%", "<", ">", "<=", ">=", "==", "!=", "&&", "||"};
    switch (R(6)) {
      case 0: return "-" + Expr(depth + 1);
      case 1: return "!" + Expr(depth + 1);
      case 2: {
        static const char* fn1[] = {"abs", "floor", "sqrt", "str", "num", "sign", "len"};
        static const char* fn2[] = {"min", "max", "pow", "atan2"};
        if (R(2)) return std::format("{}({})", fn1[R((int)std::size(fn1))], Expr(depth + 1));
        if (R(4) == 0) return std::format("vec3({}, {}, 1)", Expr(depth + 1), Expr(depth + 1));
        return std::format("{}({}, {})", fn2[R((int)std::size(fn2))], Expr(depth + 1), Expr(depth + 1));
      }
      default: return std::format("({} {} {})", Expr(depth + 1), bin[R((int)std::size(bin))], Expr(depth + 1));
    }
  }
  static std::string Q(const std::string& s) { // a JSON string
    std::string o = "\"";
    for (char c : s) { if (c == '"' || c == '\\') o += '\\'; o += c; }
    return o + "\"";
  }
  std::string Graph() {
    std::string g = "{\"v\":1,\"vars\":{\"x\":{\"default\":1},\"y\":{\"default\":2},\"v\":{\"default\":[1,2,3]}}}\n";
    g += R"({"id":"st","op":"Event.Start"})" "\n" R"({"id":"up","op":"Event.Update"})" "\n";
    g += R"({"id":"col","op":"Event.OnCollisionEnter"})" "\n" R"({"id":"fx","op":"Event.FixedUpdate"})" "\n";
    execs = {"st", "up", "up", "col", "fx"};
    std::vector<std::string> afterPin = {"", "", "", "", ""};
    const int count = 4 + R(14);
    for (int i = 0; i < count; ++i) {
      const std::string id = std::format("n{}", i);
      if (R(3) == 0) { // a value node
        static const char* ops[] = {"Op.+", "Op.-", "Op.*", "Op./", "Op.<", "Op.>=", "Op.==", "Op.And", "Op.Not", "Op.Min", "Op.Abs", "Op.Clamp", "Op.%"};
        switch (R(4)) {
          case 0: {
            const char* op = ops[R((int)std::size(ops))];
            const GraphOpInfo* info = FindGraphOp(op);
            std::string in;
            for (const std::string& p : info->in) in += std::format("{}{}:{}", in.empty() ? "" : ",", Q(p), Q(Expr()));
            g += std::format(R"({{"id":"{}","op":"{}","in":{{{}}}}})", id, op, in) + "\n";
            values.push_back(id);
            values.push_back(id + ".out");
            break;
          }
          case 1:
            g += std::format(R"({{"id":"{}","op":"Expr","in":{{"a":{},"b":{}}}}})", id, Q(Expr()), Q(Expr())) + "\n";
            values.push_back(id);
            values.push_back(id + ".b");
            break;
          case 2:
            g += std::format(R"({{"id":"{}","op":"Health.Ratio"}})", id) + "\n";
            values.push_back(id);
            break;
          default:
            g += std::format(R"({{"id":"{}","op":"Health.Get current"}})", id) + "\n";
            values.push_back(id + ".result");
            break;
        }
        continue;
      }
      const size_t parent = (size_t)R((int)execs.size());
      const std::string after = afterPin[parent].empty() ? execs[parent] : execs[parent] + "." + afterPin[parent];
      std::string line;
      std::vector<std::string> pins = {""};
      switch (R(10)) {
        case 0: line = std::format(R"("op":"Branch","in":{{"cond":{}}})", Q(Expr())); pins = {"true", "false"}; break;
        case 1: line = std::format(R"("op":"For","in":{{"from":{},"to":{}}})", R(2), Q(R(2) ? std::to_string(R(5)) : Expr())); pins = {"body", ""}; values.push_back(id + ".index"); break;
        case 2: line = std::format(R"("op":"Health.Damage","in":{{"amount":{}}})", Q(Expr())); values.push_back(id); break;
        case 3: line = std::format(R"("op":"Health.Set current","in":{{"value":{}}})", Q(Expr())); break;
        case 4: line = std::format(R"("op":"Log","in":{{"text":{}}})", Q(Expr())); break;
        case 5: line = std::format(R"("op":"Api.Game.Wait","in":{{"seconds":{}}})", Q(R(2) ? "0.02" : Expr())); break;
        case 6: line = R(2) ? R"("op":"Api.Game.NextFrame")" : std::format(R"("op":"Api.Game.WaitUntil","in":{{"condition":{}}})", Q(Expr())); break;
        default: {
          static const char* vars[] = {"x", "y", "z", "v"};
          line = std::format(R"("op":"Set","in":{{"var":"{}","value":{}}})", vars[R(4)], Q(Expr()));
          break;
        }
      }
      g += std::format(R"({{"id":"{}",{},"after":"{}"}})", id, line, after) + "\n";
      for (const std::string& p : pins) { execs.push_back(id); afterPin.push_back(p); }
    }
    return g;
  }
};

template <class R> struct Played {
  explicit Played(bool play) : w(play) {}
  World<R> w;
  GraphTrace trace;
  std::vector<std::string> log; // what the run logged, frame by frame, with the state after each step
};

template <class R> void Play(Played<R>& p, const std::string& graph, unsigned seed, bool play, bool watch, const std::vector<std::string>& bps) {
  (void)play;
  p.w.files["r.graph"] = graph;
  p.w.Object("o", "r.graph");
  p.w.Object("p", "r.graph");
  p.w.runner.maxSteps = seed % 3 == 0 ? 40 : 400;
  if (watch) {
    p.trace.object = "o";
    for (const std::string& b : bps) p.trace.breakpoints.insert(b);
    p.w.runner.trace = &p.trace;
  }
  std::vector<std::string>* sink = &p.log;
  SetLogHook([sink](LogLevel, std::string_view s) { sink->emplace_back(s); });
  auto state = [&](const char* what) {
    p.log.push_back(std::format("{} vars={} {} hp={} {} steps={} runs={} waiting={} held={} undo={}", what, p.w.runner.VarsJson("o"), p.w.runner.VarsJson("p"),
                                p.w.Hp("o").current, p.w.Hp("p").current, p.w.runner.Steps(), p.w.runner.Runs(), p.w.runner.Waiting(), p.w.runner.Held(),
                                p.w.bus.UndoDepth()));
  };
  p.w.runner.Begin(p.w.scene, p.w.bus, nullptr);
  for (int f = 0; f < 6; ++f) {
    p.w.runner.Frame(p.w.scene, p.w.bus, 0.016);
    state("frame");
    if (f == 1) {
      p.w.runner.FixedStep(p.w.scene, p.w.bus, 0.02);
      state("fixed");
      p.w.runner.SendEvent(p.w.scene, p.w.bus, "o", "OnCollisionEnter", R"({"other":"wall","x":5})");
      state("event");
    }
    if (p.w.runner.Held()) {
      p.w.runner.StepNode(p.w.scene, p.w.bus);
      state("step");
      p.w.runner.Continue(p.w.scene, p.w.bus);
      state("continue");
    }
  }
  SetLogHook({});
  for (const GraphTraceFrame& f : p.trace.History()) {
    std::string s = std::format("trace {} vars={} cut={} |", f.frame, f.vars, f.cut);
    for (const GraphTraceEdge& e : f.edges) s += " " + e.from + "." + e.pin + ">" + e.to;
    s += " |";
    for (const std::string& n : f.nodes) s += " " + n;
    s += " |";
    for (const auto& [k, v] : f.values) s += " " + k + "=" + v;
    p.log.push_back(s);
  }
  p.log.push_back("stopped at " + p.trace.StoppedAt());
}
} // namespace

TEST_CASE("GX-P: the new runner does what the old one did, on 400 random graphs (play and edit mode, watched or not)") {
  int same = 0, runs = 0, failed = 0, failing = 0, waiting = 0, held = 0, undo = 0;
  for (unsigned seed = 1; seed <= 400; ++seed) {
    Gen gen(seed);
    const std::string graph = gen.Graph();
    const bool play = seed % 2 == 0, watch = seed % 4 < 2;
    std::vector<std::string> bps;
    if (watch && !gen.execs.empty() && seed % 8 == 0) bps.push_back(gen.execs[(size_t)gen.R((int)gen.execs.size())]);
    Played<GraphRunnerOld> a(play);
    Played<GraphRunner> b(play);
    Play(a, graph, seed, play, watch, bps);
    Play(b, graph, seed, play, watch, bps);
    ++runs;
    for (const std::string& l : b.log) {
      if (l.find("): ") != std::string::npos && l.find("graph r.graph") != std::string::npos) ++failing;
      if (l.find("waiting=1") != std::string::npos || l.find("waiting=2") != std::string::npos) ++waiting;
      if (l.rfind("step ", 0) == 0) ++held;
      if (l.find("undo=1") != std::string::npos) ++undo;
    }
    if (a.log == b.log) { ++same; continue; }
    if (++failed <= 3) { // the first lines that differ, to see what went wrong
      std::printf("seed %u differs (play=%d watch=%d)\n%s\n", seed, play, watch, graph.c_str());
      for (size_t i = 0; i < std::max(a.log.size(), b.log.size()); ++i) {
        const std::string x = i < a.log.size() ? a.log[i] : "(none)", y = i < b.log.size() ? b.log[i] : "(none)";
        if (x != y) { std::printf("  old: %s\n  new: %s\n", x.c_str(), y.c_str()); break; }
      }
    }
  }
  std::printf("graph runner comparison: %d of %d random graphs the same (lines with a failing node %d, a wait %d, a held line %d, an undo step %d)\n", same, runs,
              failing, waiting, held, undo);
  CHECK(failing > 50);
  CHECK(waiting > 50);
  CHECK(held > 5);
  CHECK(undo > 5);
  CHECK(same == runs);
}

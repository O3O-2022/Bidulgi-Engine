// GX-1 graph trace: what the watched object's graph did per frame (exec lines, values, why), breakpoints that hold a
// line while the game is paused, F10 / F5, a fixed-size history, and no cost when nobody is watching.
#include "Core/Command.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphRunner.h"
#include "Graph/GraphTrace.h"
#include "Scene/Components.h"
#include "Scene/SampleComponents.h"
#include "bdg_test.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <map>
#include <string>

using namespace bdg;

namespace {
const char* kGraph = "{\"v\":1,\"vars\":{\"n\":{\"type\":\"float\",\"default\":0},\"m\":{\"type\":\"float\",\"default\":0}}}\n"
                     R"({"id":"up","op":"Event.Update"})" "\n"
                     R"({"id":"inc","op":"Set","after":"up","in":{"var":"n","value":"n+1"}})" "\n"
                     R"({"id":"br","op":"Branch","after":"inc","in":{"cond":"n>=3"},"true":"hurt","false":"tw"})" "\n"
                     R"({"id":"hurt","op":"Health.Damage","in":{"amount":5}})" "\n"
                     R"({"id":"tw","op":"Set","in":{"var":"m","value":"n*2"}})" "\n";

struct TraceFixture {
  Scene scene;
  CommandBus bus{scene};
  GraphRunner runner;
  GraphTrace trace;
  std::map<std::string, std::string> files;
  TraceFixture() {
    runner.load = [this](const std::string& p) {
      auto it = files.find(p);
      return it == files.end() ? std::string() : it->second;
    };
    files["t.graph"] = kGraph;
    for (const char* id : {"hero", "other"}) {
      scene.Create(id, id, "");
      scene.AddComponent(id, Health::StaticType());
      scene.AddComponent(id, Transform::StaticType());
      static_cast<GraphBehaviour*>(scene.AddComponent(id, GraphBehaviour::StaticType()))->graph = "t.graph";
    }
    runner.trace = &trace;
  }
  void Frames(int n) {
    for (int i = 0; i < n; ++i) runner.Frame(scene, bus, 1.0 / 60);
  }
  int Hp(const char* id = "hero") { return (int)static_cast<Health*>(scene.Find(id)->Find("Health")->data)->current; }
  double Var(const char* name) {
    const std::string v = runner.VarsJson("hero"), key = std::string("\"") + name + "\":";
    const size_t at = v.find(key);
    return at == std::string::npos ? -1 : std::stod(v.substr(at + key.size()));
  }
};
} // namespace

TEST_CASE("GX-1 trace: the watched object's exec lines, values and why") {
  TraceFixture f;
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.Frames(1); // nobody picked: nothing recorded
  CHECK(f.trace.History().empty());
  f.trace.object = "hero";
  f.Frames(1); // n = 2: the false side
  const GraphTraceFrame* fr = f.trace.Last();
  CHECK(fr != nullptr);
  if (!fr) return;
  CHECK_EQ(fr->frame, 2);
  CHECK(fr->Took("up", "then") && fr->Took("inc", "then") && fr->Took("br", "false") && !fr->Took("br", "true"));
  CHECK(fr->Ran("up") && fr->Ran("tw") && !fr->Ran("hurt"));
  const std::string* cond = fr->Value("br.cond");
  const std::string* tw = fr->Value("tw.value");
  CHECK(cond && std::stod(*cond) == 0);
  CHECK(tw && std::stod(*tw) == 4);
  CHECK(fr->vars.find("\"n\":2") != std::string::npos);
  const std::string why = f.trace.Why("tw");
  std::printf("  why: %s\n", why.c_str());
  CHECK(why.rfind("up → inc → br: cond = ", 0) == 0 && why.find("→ false → tw") != std::string::npos);
  CHECK(f.trace.Why("hurt").empty());
  f.Frames(1); // n = 3: the true side, on hero only (the other object runs too, unrecorded)
  CHECK(f.trace.Last()->Took("br", "true") && f.trace.Last()->Ran("hurt"));
  CHECK_EQ(f.Hp(), 95);
  CHECK_EQ(f.Hp("other"), 95);
  CHECK_EQ(f.trace.History().size(), (size_t)2);
}

TEST_CASE("GX-1 trace: a breakpoint holds the line, F10 runs one node, F5 goes on") {
  TraceFixture f;
  f.trace.object = "hero";
  f.trace.breakpoints.insert("hurt");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.Frames(2);
  CHECK(!f.trace.Hit());
  f.Frames(1); // n = 3: the line reaches hurt and waits there
  CHECK(f.trace.Hit());
  CHECK(!f.trace.Hit()); // read once
  CHECK_EQ(f.trace.StoppedAt(), std::string("hurt"));
  CHECK_EQ(f.runner.Held(), (size_t)1);
  CHECK_EQ(f.Hp(), 100);        // not yet
  CHECK_EQ(f.Hp("other"), 95);  // breakpoints are the watched object's
  CHECK(f.runner.StepNode(f.scene, f.bus)); // F10: hurt runs, nothing after it
  CHECK_EQ(f.Hp(), 95);
  CHECK_EQ(f.runner.Held(), (size_t)0);
  CHECK(!f.runner.StepNode(f.scene, f.bus));
  f.Frames(1); // held again on the next frame
  CHECK(f.trace.Hit() && f.runner.Held() == 1);
  f.runner.Continue(f.scene, f.bus); // F5
  CHECK_EQ(f.Hp(), 90);
  CHECK_EQ(f.runner.Held(), (size_t)0);

  TraceFixture g; // F10 from the first node: one node at a time, values kept on the way
  g.trace.object = "hero";
  g.trace.breakpoints.insert("inc");
  g.runner.Begin(g.scene, g.bus, nullptr);
  g.Frames(1);
  CHECK(g.trace.Hit() && g.trace.StoppedAt() == "inc");
  CHECK(g.Var("n") == 0);
  CHECK(g.runner.StepNode(g.scene, g.bus)); // inc
  CHECK(g.Var("n") == 1 && g.trace.StoppedAt() == "br");
  CHECK(g.runner.StepNode(g.scene, g.bus)); // br: false
  CHECK(g.trace.StoppedAt() == "tw" && g.Var("m") == 0);
  const std::string why = g.trace.Why("tw");
  CHECK(why.find("br: cond = ") != std::string::npos);
  g.runner.Continue(g.scene, g.bus);
  CHECK(g.Var("m") == 2 && g.runner.Held() == 0);
  g.runner.End();
  CHECK_EQ(g.runner.Held(), (size_t)0);
}

TEST_CASE("GX-1 trace: the history keeps a fixed number of frames, each one can be looked at again") {
  TraceFixture f;
  f.trace.object = "hero";
  f.trace.capacity = 50;
  f.files["t.graph"] = "{\"v\":1,\"vars\":{\"n\":{\"type\":\"float\",\"default\":0}}}\n"
                       R"({"id":"up","op":"Event.Update"})" "\n"
                       R"({"id":"inc","op":"Set","after":"up","in":{"var":"n","value":"n+1"}})" "\n"
                       R"({"id":"l","op":"For","after":"inc","in":{"to":1000}})" "\n"
                       R"({"id":"w","op":"Set","after":"l.body","in":{"var":"k","value":"l.index"}})" "\n";
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.Frames(200);
  const auto& h = f.trace.History();
  CHECK_EQ(h.size(), (size_t)50);
  CHECK_EQ(h.front().frame, 151);
  CHECK_EQ(h.back().frame, 200);
  bool same = true, capped = true;
  for (const GraphTraceFrame& fr : h) {
    const std::string* v = fr.Value("inc.value");
    same = same && v && std::stod(*v) == fr.frame; // frame 161's n is 161, not the latest
    capped = capped && fr.cut && fr.nodes.size() == GraphTrace::kMaxNodes && fr.edges.size() == GraphTrace::kMaxEdges &&
             fr.values.size() <= GraphTrace::kMaxValues;
  }
  CHECK(same);
  CHECK(capped);
}

TEST_CASE("GX-1 trace: no cost when nobody is watching (measured)") {
  const std::string busy = "{\"v\":1}\n"
                           R"({"id":"up","op":"Event.Update"})" "\n"
                           R"({"id":"l","op":"For","after":"up","in":{"to":400}})" "\n"
                           R"({"id":"w","op":"Set","after":"l.body","in":{"var":"k","value":"l.index*2+1"}})" "\n";
  double best[3] = {1e9, 1e9, 1e9}; // 0 = no trace, 1 = a trace with nobody picked, 2 = watching; interleaved
  for (int rep = 0; rep < 7; ++rep)
    for (int mode = 0; mode < 3; ++mode) {
      TraceFixture f;
      f.files["t.graph"] = busy;
      if (mode == 0) f.runner.trace = nullptr;
      if (mode == 2) f.trace.object = "hero";
      f.runner.Begin(f.scene, f.bus, nullptr);
      f.Frames(1);
      const auto t0 = std::chrono::steady_clock::now();
      f.Frames(20);
      const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
      best[mode] = std::min(best[mode], us / (20.0 * 2 * 401)); // per node run
    }
  const double none = best[0], idle = best[1], watching = best[2];
  std::printf("  graph trace cost: %.3f us/node no trace, %.3f idle, %.3f watching\n", none, idle, watching);
  CHECK(idle <= none * 1.5 + 0.05); // the same path (one pointer check per run); the margins are timer noise: a node takes about 0.05 us now
}

TEST_CASE("GX-1b note: a box with a title, never run, kept through a save") {
  const std::string text = std::string(kGraph) + R"({"id":"note","op":"Note","in":{"text":"체력이 낮으면","w":400,"h":260},"pos":[0,-40]})" "\n";
  const auto g = Graph::Parse(text);
  CHECK(g->problems.empty());
  const GraphNode* n = g->Find("note");
  CHECK(n && n->error.empty() && n->Input("text") && n->Input("text")->text == "체력이 낮으면");
  CHECK(GraphExecPins("Note").empty());
  CHECK(Graph::Parse(g->Write())->Write() == g->Write());
  const auto bad = Graph::Parse(std::string(kGraph) + R"({"id":"note","op":"Note","in":{"text":"x"}})" "\n" R"({"id":"after","op":"Set","after":"note","in":{"var":"n","value":"1"}})" "\n");
  const GraphNode* a = bad->Find("after");
  CHECK(a && a->error.find("note") != std::string::npos);
  const auto bad2 = Graph::Parse(std::string(kGraph) + R"({"id":"note","op":"Note","after":"up","in":{"text":"x"}})" "\n");
  CHECK(bad2->Find("note") && !bad2->Find("note")->error.empty());
  // a running graph with a note in it runs as before
  TraceFixture f;
  f.files["t.graph"] = text;
  f.trace.object = "hero";
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.Frames(3);
  CHECK_EQ(f.Hp(), 95);
  CHECK(!f.trace.Last()->Ran("note"));
}

TEST_CASE("GX-1b value chips: short, readable values on the wires") {
  CHECK_EQ(GraphValueChip("true"), std::string("True"));
  CHECK_EQ(GraphValueChip("false"), std::string("False"));
  CHECK_EQ(GraphValueChip("null"), std::string("없음"));
  CHECK_EQ(GraphValueChip("19"), std::string("19"));
  CHECK_EQ(GraphValueChip("2.5000"), std::string("2.5"));
  CHECK_EQ(GraphValueChip("0.333333"), std::string("0.33"));
  CHECK_EQ(GraphValueChip("[1,0,2.5]"), std::string("(1, 0, 2.5)"));
  CHECK_EQ(GraphValueChip("\"hi\""), std::string("\"hi\""));
  CHECK_EQ(GraphValueChip("{\"a\":1}"), std::string("{…}"));
  const std::string longText = GraphValueChip("\"가나다라마바사아자차카타파하\"", 8); // cut on a whole character
  CHECK(longText.size() > 3 && longText.substr(longText.size() - 3) == "…");
  for (size_t i = 0; i + 3 < longText.size(); ++i) CHECK((unsigned char)longText[i] != 0xFF);
  CHECK(GraphValueChip("1e30").find('e') != std::string::npos);
}

TEST_CASE("GX-1b why: the branch a node was reached through") {
  TraceFixture f;
  f.trace.object = "hero";
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.Frames(1); // n = 1: false → tw
  const GraphTraceEdge* e = f.trace.LastBranch("tw");
  CHECK(e && e->from == "br" && e->pin == "false");
  CHECK(f.trace.LastBranch("up") == nullptr);
  f.Frames(2); // n = 3: true → hurt
  e = f.trace.LastBranch("hurt");
  CHECK(e && e->from == "br" && e->pin == "true");
}

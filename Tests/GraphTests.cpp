// Graph text format and VM (queue 5-1).
#include "Graph/Graph.h"
#include "Core/Utf8Path.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphDoc.h"
#include "Graph/GraphRoute.h"
#include "Graph/GraphRunner.h"
#include "Scene/Components.h"
#include "Scene/SampleComponents.h"
#include "bdg_test.h"
#include <cmath>
#include <filesystem>
#include <fstream>

using namespace bdg;

namespace {
struct MapEnv : GraphEnv {
  std::map<std::string, GValue> m;
  bool Lookup(const std::string& n, GValue& o) override {
    auto it = m.find(n);
    if (it == m.end()) return false;
    o = it->second;
    return true;
  }
};
double Eval(const std::string& text, GraphEnv& env, bool* ok = nullptr) {
  GraphExprPtr e;
  std::string err;
  GValue v;
  const bool good = e.Compile(text, &err) && e.Eval(env, v, &err);
  if (ok) *ok = good;
  return v.n;
}
struct Fixture {
  Scene scene;
  CommandBus bus{scene};
  GraphRunner runner;
  std::map<std::string, std::string> files;
  Fixture() {
    runner.load = [this](const std::string& p) {
      auto it = files.find(p);
      return it == files.end() ? std::string() : it->second;
    };
    scene.Create("hero", "Hero", "");
    scene.AddComponent("hero", Health::StaticType());
    scene.AddComponent("hero", Transform::StaticType());
  }
  void Attach(const std::string& graph, const std::string& object = "hero") {
    auto* gb = static_cast<GraphBehaviour*>(scene.AddComponent(object, GraphBehaviour::StaticType()));
    gb->graph = graph;
  }
  Health& Hp(const std::string& object = "hero") { return *static_cast<Health*>(scene.Find(object)->Find("Health")->data); }
};
} // namespace

TEST_CASE("graph expressions: arithmetic, names, functions, vectors") {
  MapEnv env;
  env.m["speed"] = GValue::Num(3);
  env.m["dt"] = GValue::Num(0.5);
  env.m["pos"] = GValue::Json("[1,2,3]");
  env.m["name"] = GValue::Str("Bo");
  CHECK(Eval("speed*dt + 1", env) == 2.5);
  CHECK(Eval("-(speed - 5) * 2", env) == 4);
  CHECK(Eval("min(speed, 2) + max(1, 4) % 3", env) == 3);
  CHECK(Eval("pos.y + x(pos)", env) == 3);
  CHECK(Eval("len(vec3(3,4,0))", env) == 5);
  CHECK(Eval("x(pos + vec3(1,1,1)*2)", env) == 3);
  CHECK(Eval("speed > 2 && !(dt >= 1)", env) == 1);
  CHECK(Eval("name == 'Bo'", env) == 1);
  CHECK(Eval("clamp(10, 0, 5) + lerp(0, 10, 0.5)", env) == 10);
  bool ok = true;
  Eval("speed +", env, &ok);
  CHECK(!ok);
  Eval("nothing + 1", env, &ok);
  CHECK(!ok);
  Eval("1 / (speed - 3)", env, &ok);
  CHECK(!ok);
}

TEST_CASE("graph file: JSONL parse, write back, and a bad line does not stop the rest (5-1b)") {
  const std::string text =
      R"({"v":1,"class":"Goblin","vars":{"speed":{"type":"float","default":2}}})" "\n"
      "// a comment\n"
      R"({"id":"upd","op":"Event.Update"})" "\n"
      R"({"id":"y","op":"Expr","in":{"v":"speed*dt"}})" "\n"
      "this is not json\n"
      R"({"id":"hit","op":"Health.Damage","after":"upd","in":{"amount":3}})" "\n"
      R"({"id":"bad","op":"No.Such.Op","after":"hit"})" "\n"
      R"({"id":"lost","op":"Log","after":"ghost","in":{"text":"x"}})" "\n"
      R"({"id":"syn","op":"Log","after":"hit","in":{"text":"1 +"}})" "\n"
      R"({"id":"pos","op":"Log","after":"hit","in":{"text":"'ok'"},"pos":[10,-20.5]})" "\n";
  auto g = Graph::Parse(text);
  CHECK(g->cls == "Goblin" && g->vars.size() == 1 && g->vars[0].name == "speed");
  CHECK(g->nodes.size() == 8);
  CHECK(g->Find("upd") && g->Find("upd")->error.empty());
  CHECK(g->Find("hit") && g->Find("hit")->error.empty());
  CHECK(g->Find("bad") && g->Find("bad")->error.find("unknown op") != std::string::npos);
  CHECK(g->Find("lost") && !g->Find("lost")->error.empty());
  CHECK(g->Find("syn") && !g->Find("syn")->error.empty());
  CHECK(g->Find("line5") && !g->Find("line5")->error.empty()); // the unreadable line
  CHECK(g->Find("pos") && g->Find("pos")->error.empty() && g->Find("pos")->x == 10 && g->Find("pos")->y == -20.5f);
  CHECK(!g->problems.empty());
  const auto out = Graph::Parse(g->Write()); // nothing is lost: every node, good or bad, survives a save
  CHECK(out->nodes.size() == g->nodes.size());
  CHECK(out->Write() == g->Write());
  CHECK(out->Find("hit")->Input("amount")->text == "3");
}

TEST_CASE("graph VM: Start / Update events call reflected functions through the command bus") {
  Fixture f;
  f.files["g.graph"] =
      R"({"v":1,"vars":{"hits":{"type":"int","default":0}}})" "\n"
      R"({"id":"st","op":"Event.Start"})" "\n"
      R"({"id":"rev","op":"Health.Set current","after":"st","in":{"current":50}})" "\n"
      R"({"id":"up","op":"Event.Update"})" "\n"
      R"({"id":"n","op":"Expr","in":{"amount":"hits + 1"}})" "\n"
      R"({"id":"dmg","op":"Health.Damage","after":"up","in":{"amount":"n.amount"}})" "\n"
      R"({"id":"cnt","op":"Set","after":"dmg","in":{"var":"hits","value":"hits + 1"}})" "\n";
  f.Attach("g.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  CHECK(f.runner.Instances() == 1);
  f.runner.Frame(f.scene, f.bus, 0.016); // Start (50), Update: Damage(1)
  CHECK(f.Hp().current == 49);
  f.runner.Frame(f.scene, f.bus, 0.016); // Damage(2)
  CHECK(f.Hp().current == 47);
  CHECK(f.runner.VarsJson("hero") == R"({"hits":2})");
  CHECK(f.bus.UndoDepth() > 0); // graph edits are commands: logged, and undo steps
  f.runner.End();
  CHECK(f.runner.Instances() == 0);
}

TEST_CASE("graph VM: Branch, For, value nodes, event values (collision)") {
  Fixture f;
  f.files["g.graph"] =
      R"({"v":1,"vars":{"total":{"default":0}}})" "\n"
      R"({"id":"col","op":"Event.OnCollisionEnter"})" "\n"
      R"({"id":"br","op":"Branch","after":"col","in":{"cond":"other == 'wall'"},"true":"loop","false":"no"})" "\n"
      R"({"id":"loop","op":"For","in":{"from":1,"to":5}})" "\n"
      R"({"id":"add","op":"Set","after":"loop.body","in":{"var":"total","value":"total + loop.index"}})" "\n"
      R"({"id":"fin","op":"Health.Damage","after":"loop","in":{"amount":"total"}})" "\n"
      R"({"id":"no","op":"Health.Damage","in":{"amount":1}})" "\n";
  f.Attach("g.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016); // events reach only started instances
  f.runner.SendEvent(f.scene, f.bus, "hero", "OnCollisionEnter", R"({"other":"floor"})");
  CHECK(f.Hp().current == 99); // the false pin
  f.runner.SendEvent(f.scene, f.bus, "hero", "OnCollisionEnter", R"({"other":"wall"})");
  CHECK(f.runner.VarsJson("hero") == R"({"total":10})"); // 1+2+3+4
  CHECK(f.Hp().current == 89);
}

TEST_CASE("graph VM: a run that never ends is cut, and other graphs keep running") {
  Fixture f;
  f.files["loop.graph"] =
      "{\"v\":1}\n"
      R"({"id":"up","op":"Event.Update"})" "\n"
      R"({"id":"l","op":"For","after":"up","in":{"to":100000000}})" "\n"
      R"({"id":"w","op":"Set","after":"l.body","in":{"var":"k","value":"1"}})" "\n";
  f.Attach("loop.graph");
  f.scene.Create("other", "Other", "");
  f.scene.AddComponent("other", Health::StaticType());
  f.Attach("ok.graph", "other");
  f.files["ok.graph"] =
      "{\"v\":1}\n"
      R"({"id":"up","op":"Event.Update"})" "\n"
      R"({"id":"d","op":"Health.Damage","after":"up","in":{"amount":5}})" "\n";
  f.runner.maxSteps = 500;
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(f.runner.Steps() < 1200); // the loop graph stopped at the limit
  CHECK(f.Hp("other").current == 95);
}

TEST_CASE("graph VM: a graph that is not there only warns") {
  Fixture f;
  f.Attach("missing.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(f.runner.Active());
  CHECK(f.Hp().current == 100);
}

TEST_CASE("graph document: edits are bus commands (undo / redo, history), Save writes the file (queue 5-2)") {
  const std::string file = PathToU8(std::filesystem::temp_directory_path() / "bdg_graph_doc_test.graph");
  {
    std::ofstream f(std::filesystem::path(PathU8(file)), std::ios::binary);
    f << "{\"v\":1}\n{\"id\":\"up\",\"op\":\"Event.Update\"}\n";
  }
  GraphDoc* d = GraphDocs::Instance().Open("t.graph", file, false);
  CHECK(d != nullptr);
  if (!d) return;
  Scene s;
  CommandBus bus(s);
  const std::string line = R"({"id":"say","op":"Log","after":"up","in":{"text":"'hi'"}})";
  std::string err;
  CHECK(bus.Execute(GraphDocs::Edit("t.graph", "say", line), &err));
  CHECK(d->graph->nodes.size() == 2 && d->Dirty() && d->graph->Find("say")->error.empty());
  CHECK(bus.Undo() && d->graph->nodes.size() == 1);
  CHECK(bus.Redo() && d->graph->nodes.size() == 2);
  bus.BeginGroup("two edits", "ui"); // a group is one undo step
  CHECK(bus.Execute(GraphDocs::Edit("t.graph", "say", R"({"id":"say","op":"Log","after":"up","in":{"text":"'bye'"},"pos":[5,6]})")));
  CHECK(bus.Execute(GraphDocs::Edit("t.graph", "say", "")));
  bus.EndGroup();
  CHECK(d->graph->nodes.size() == 1);
  CHECK(bus.Undo() && d->graph->nodes.size() == 2 && d->graph->Find("say")->Input("text")->text == "'hi'"); // back as it was, in place
  CHECK(!bus.Execute(GraphDocs::Edit("nothing.graph", "x", line), &err) && err.find("not open") != std::string::npos);
  CHECK(GraphDocs::Instance().Save("t.graph", &err));
  CHECK(!d->Dirty());
  std::string text;
  CHECK(ReadTextU8(file, text) && text.find("\"id\":\"say\"") != std::string::npos);
  GraphDocs::Instance().Close("t.graph");
  std::filesystem::remove(std::filesystem::path(PathU8(file)));
}

TEST_CASE("graph operator nodes: comparison, logic, math (queue 5-2)") {
  auto run = [](const char* op, std::vector<GValue> a) {
    GValue out;
    std::string err;
    const bool ok = ApplyGraphOp(op, a, out, &err);
    return ok ? out.n : -999.0;
  };
  const GValue n2 = GValue::Num(2), n3 = GValue::Num(3), t = GValue::Num(1), f = GValue::Num(0);
  CHECK(run("Op.>", {n3, n2}) == 1 && run("Op.>", {n2, n3}) == 0 && run("Op.>=", {n2, n2}) == 1 && run("Op.<", {n2, n3}) == 1);
  CHECK(run("Op.<=", {n3, n2}) == 0 && run("Op.==", {n2, n2}) == 1 && run("Op.!=", {n2, n3}) == 1 && run("Op.==", {n2, GValue::Str("2")}) == 0);
  CHECK(run("Op.<", {GValue::Str("a"), GValue::Str("b")}) == 1);
  CHECK(run("Op.And", {t, f}) == 0 && run("Op.And", {t, t}) == 1 && run("Op.Or", {f, t}) == 1 && run("Op.Not", {f}) == 1 && run("Op.Not", {t}) == 0);
  CHECK(run("Op.+", {n2, n3}) == 5 && run("Op.-", {n2, n3}) == -1 && run("Op.*", {n2, n3}) == 6 && run("Op./", {n3, n2}) == 1.5 && run("Op.%", {n3, n2}) == 1);
  CHECK(run("Op.Min", {n2, n3}) == 2 && run("Op.Max", {n2, n3}) == 3 && run("Op.Abs", {GValue::Num(-4)}) == 4 && run("Op.Clamp", {GValue::Num(9), f, n3}) == 3);
  CHECK(run("Op./", {n3, f}) == -999.0); // divided by zero is an error, not infinity
  CHECK(run("Op.>", {n3}) == -999.0 && run("Op.Nope", {n3}) == -999.0); // wrong input count / unknown
  CHECK(FindGraphOp("Op.>=") && FindGraphOp("Op.>=")->Label().find(">=") != std::string::npos && FindGraphOp("Op.>=")->Label().find("Greater") != std::string::npos);
  CHECK(IsGraphValueOp("Op.+") && IsBuiltinGraphOp("Op.Clamp") && !IsBuiltinGraphOp("Op.Nope"));
  // in a file: an ordinary line, read by id; an old file with an Expr condition still works
  Fixture f1;
  f1.files["g.graph"] =
      "{\"v\":1}\n"
      R"({"id":"up","op":"Event.Update"})" "\n"
      R"({"id":"big","op":"Op.>","in":{"a":"frame","b":1}})" "\n"
      R"({"id":"br","op":"Branch","after":"up","in":{"cond":"big"},"true":"hit"})" "\n"
      R"({"id":"hit","op":"Health.Damage","in":{"amount":5}})" "\n";
  f1.Attach("g.graph");
  f1.runner.Begin(f1.scene, f1.bus, nullptr);
  f1.runner.Frame(f1.scene, f1.bus, 0.016); // frame 1: 1 > 1 is false
  CHECK(f1.Hp().current == 100);
  f1.runner.Frame(f1.scene, f1.bus, 0.016); // frame 2
  CHECK(f1.Hp().current == 95);
  const auto g = Graph::Parse(f1.files["g.graph"]);
  CHECK(g->problems.empty() && Graph::Parse(g->Write())->Write() == g->Write());
}

TEST_CASE("graph wire routing: no two wires share a vertical run (queue 5-2)") {
  // five wires through one gap, targets above and below, two of them from one output
  std::vector<WireEnds> w = {{100, 100, 400, 40}, {100, 140, 400, 300}, {120, 200, 410, 180}, {100, 100, 400, 260}, {110, 340, 420, 120}};
  const auto paths = RouteWires(w);
  CHECK(paths.size() == w.size());
  struct Run { size_t wire; float x, y0, y1; };
  std::vector<Run> vertical;
  for (size_t i = 0; i < paths.size(); ++i) {
    CHECK(paths[i].front() == std::make_pair(w[i].x0, w[i].y0) && paths[i].back() == std::make_pair(w[i].x1, w[i].y1));
    for (size_t k = 1; k < paths[i].size(); ++k) {
      CHECK(paths[i][k].first == paths[i][k - 1].first || paths[i][k].second == paths[i][k - 1].second); // right angles only
      if (paths[i][k].first == paths[i][k - 1].first && paths[i][k].second != paths[i][k - 1].second)
        vertical.push_back({i, paths[i][k].first, std::min(paths[i][k].second, paths[i][k - 1].second), std::max(paths[i][k].second, paths[i][k - 1].second)});
    }
  }
  CHECK(vertical.size() == w.size());
  for (size_t a = 0; a < vertical.size(); ++a)
    for (size_t b = a + 1; b < vertical.size(); ++b) {
      const bool overlap = vertical[a].y0 < vertical[b].y1 && vertical[b].y0 < vertical[a].y1;
      CHECK(!(overlap && std::fabs(vertical[a].x - vertical[b].x) < 8.f)); // lanes at least 8 apart where the runs would touch
    }
  // of the wires going down, the one that goes farthest takes the leftmost lane
  CHECK(paths[1][1].first < paths[3][1].first); // (y 300 beats y 260)
  // a wire that goes backwards loops through the middle; one wire alone keeps the middle of its gap
  const auto back = RouteWires({{300, 50, 100, 150}});
  CHECK(back[0].size() == 6 && back[0][1].first > 300 && back[0][4].first < 100);
  const auto one = RouteWires({{0, 0, 200, 80}});
  CHECK(one[0].size() == 4 && one[0][1].first == 100);
}

TEST_CASE("graph easy-API nodes: the C# / Lua names as nodes, through the script request channel (5-3b)") {
  CHECK(FindGraphApi("Api.Game.Spawn") && FindGraphApi("Api.Game.Spawn")->name == "Game.Spawn" && !FindGraphApi("Api.Game.Spawn")->pure);
  CHECK(FindGraphApi("Api.Input.Pressed") && FindGraphApi("Api.Input.Pressed")->pure && IsGraphValueOp("Api.Input.Pressed"));
  Fixture f;
  f.files["g.graph"] =
      "{\"v\":1}\n"
      R"({"id":"up","op":"Event.Update"})" "\n"
      R"({"id":"pressed","op":"Api.Input.Pressed","in":{"action":"'Nothing'"}})" "\n"
      R"({"id":"br","op":"Branch","after":"up","in":{"cond":"pressed"},"true":"no","false":"spawn"})" "\n"
      R"J({"id":"spawn","op":"Api.Game.Spawn","in":{"name":"'Coin'","position":"vec3(1, 2, 3)"}})J" "\n"
      R"({"id":"no","op":"Health.Damage","in":{"amount":99}})" "\n";
  f.Attach("g.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(f.Hp().current == 100);                 // the (unpressed) input said false
  CHECK(f.scene.Roots().size() == 2);            // Game.Spawn made the Coin
  bool coin = false;
  for (const std::string& id : f.scene.Roots()) coin |= f.scene.Find(id)->name == "Coin";
  CHECK(coin);
}

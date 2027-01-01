// Graph text format and VM (queue 5-1).
#include "Scripting/GameSettings.h"
#include "VFX/VfxWorld.h"
#include "Graph/Graph.h"
#include "Core/Utf8Path.h"
#include "Graph/GraphComponents.h"
#include "Graph/GraphDoc.h"
#include "Graph/GraphRoute.h"
#include "Graph/GraphRunner.h"
#include "Graph/GraphText.h"
#include "Runtime/Problems.h"
#include "Graph/GraphTrace.h"
#include "Scene/Components.h"
#include "Scene/SampleComponents.h"
#include "bdg_test.h"
#include <cmath>
#include <cstring>
#include <format>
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

TEST_CASE("graph Settings nodes: set, apply, and ask what this PC can show") {
  CHECK(FindGraphApi("Api.Settings.IsSupported") && FindGraphApi("Api.Settings.IsSupported")->pure);
  GameSettings& gs = GameSettings::Instance();
  gs.Reset();
  bool applied = false;
  gs.hooks = [&](const GameSettings&) { applied = true; };
  gs.rayTracing = [] { return false; };
  Fixture f;
  f.files["s.graph"] =
      "{\"v\":1}\n"
      R"({"id":"start","op":"Event.Start"})" "\n"
      R"J({"id":"set","op":"Api.Settings.Set","after":"start","in":{"key":"'graphics.rayShadows'","value":"'On'"}})J" "\n"
      R"({"id":"apply","op":"Api.Settings.Apply","after":"set"})" "\n"
      R"J({"id":"can","op":"Api.Settings.IsSupported","in":{"key":"'graphics.rayShadows'"}})J" "\n"
      R"({"id":"br","op":"Branch","after":"apply","in":{"cond":"can"},"true":"yes","false":"no"})" "\n"
      R"({"id":"yes","op":"Health.Damage","in":{"amount":99}})" "\n"
      R"({"id":"no","op":"Health.Damage","in":{"amount":1}})" "\n";
  f.Attach("s.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(gs.Str("graphics.rayShadows") == "On" && applied);
  CHECK(f.Hp().current == 99); // not supported: the "false" branch
  gs.hooks = {};
  gs.rayTracing = {};
  gs.Reset();
}

TEST_CASE("graph Vfx nodes: Vfx.Play, then Vfx.Set changes a parameter of that effect (6-VFX P-5)") {
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "bdg-graph-vfx";
  std::filesystem::create_directories(dir);
  std::ofstream(dir / "Glow.vfx", std::ios::binary) << "{\"vfx\":\"Glow\",\"params\":{\"rate\":5}}\n{\"emitter\":\"E\"}\n"
                                           "{\"stage\":\"emitter-update\",\"module\":\"SpawnRate\",\"rate\":\"@rate\"}\n";
  Fixture f;
  f.files["v.graph"] =
      "{\"v\":1}\n"
      R"({"id":"start","op":"Event.Start"})" "\n"
      R"J({"id":"play","op":"Api.Vfx.Play","after":"start","in":{"effect":"'Glow'","at":"vec3(0, 1, 0)"}})J" "\n"
      R"({"id":"set","op":"Api.Vfx.Set","after":"play","in":{"effect":"play.out","name":"'rate'","value":90}})" "\n";
  f.Attach("v.graph");
  VfxWorld& vfx = VfxWorld::Instance();
  vfx.Begin({dir.string()});
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(vfx.All().size() == 1);
  if (vfx.All().size() == 1) CHECK(VfxWorld::ParamValue(vfx.All()[0], 0).x == 90.f);
  vfx.End();
  std::filesystem::remove_all(dir);
}

// ---- 5-1b: a graph file that is broken opens anyway, says what is wrong, and loses nothing on save -------------------------------

namespace {
const char* kGoodGraph =
    "{\"v\":1,\"class\":\"Goblin\",\"vars\":{\"speed\":{\"type\":\"float\",\"default\":2}},\"note\":\"keep me\"}\n"
    "{\"id\":\"upd\",\"op\":\"Event.Update\",\"pos\":[0,0]}\n"
    "{\"id\":\"y\",\"op\":\"Expr\",\"in\":{\"v\":\"speed*dt\"}}\n"
    "{\"id\":\"hit\",\"op\":\"Health.Damage\",\"after\":\"upd\",\"in\":{\"amount\":\"y\"}}\n"
    "{\"id\":\"br\",\"op\":\"Branch\",\"after\":\"hit\",\"in\":{\"cond\":1},\"true\":\"hit\",\"false\":\"hit\"}\n";
std::string FileText(const std::filesystem::path& p) {
  std::string t;
  ReadTextU8(p.string(), t);
  return t;
}
} // namespace

TEST_CASE("graph load safety: truncated, binary, wrong-type and BOM files open with errors on the right nodes") {
  const std::string good = kGoodGraph;
  { // cut in the middle of the last line: that line is red, the rest is fine
    auto g = Graph::Parse(good.substr(0, good.size() - 25));
    CHECK(g->nodes.size() == 4);
    CHECK(g->Find("hit") && g->Find("hit")->error.empty());
    const bool lastBad = !g->nodes.back().error.empty() && !g->nodes.back().raw.empty();
    CHECK(lastBad);
    CHECK(!g->problems.empty());
  }
  { // a BOM in front of the header does not turn the header into a bad line
    auto g = Graph::Parse("\xEF\xBB\xBF" + good);
    CHECK(g->cls == "Goblin");
    CHECK(g->nodes.size() == 4);
    CHECK(g->problems.empty());
  }
  { // not a graph at all
    auto g = Graph::Parse(std::string("\x89PNG\r\n\x1a\n\0\0\0\rIHDR", 16));
    bool binary = false;
    for (const std::string& p : g->problems) binary = binary || p.find("binary") != std::string::npos;
    CHECK(binary);
    auto arr = Graph::Parse("[1,2,3]\n{\"id\":5}\n");
    CHECK(!arr->problems.empty());
    for (const GraphNode& n : arr->nodes) CHECK(!n.error.empty());
  }
  { // wrong types name the key
    auto g = Graph::Parse("{\"v\":1}\n{\"id\":\"a\",\"op\":\"Log\",\"in\":\"oops\"}\n{\"id\":\"b\",\"op\":\"Log\",\"pos\":\"x\"}\n{\"id\":3,\"op\":\"Log\"}\n{\"id\":\"c\",\"op\":\"Log\",\"in\":{\"text\":[1]}}\n");
    CHECK(g->Find("a") && g->Find("a")->error.find("\"in\"") != std::string::npos);
    CHECK(g->Find("b") && g->Find("b")->error.find("\"pos\"") != std::string::npos);
    CHECK(g->Find("c") && g->Find("c")->error.find("\"text\"") != std::string::npos);
    CHECK(g->nodes.size() == 4);
  }
  { // a header from a newer version is reported but its unknown keys survive a save
    auto g = Graph::Parse("{\"v\":7,\"future\":{\"a\":1}}\n{\"id\":\"u\",\"op\":\"Event.Update\"}\n");
    CHECK(!g->problems.empty());
    CHECK(g->Write().find("\"future\"") != std::string::npos);
  }
  { // the header line of a good file comes back as it was (unknown key "note")
    auto g = Graph::Parse(good);
    CHECK(g->Write() == good);
  }
}

TEST_CASE("graph load safety: circles are marked, loops through Branch are not, and nothing recurses") {
  auto g = Graph::Parse(
      "{\"v\":1}\n"
      "{\"id\":\"up\",\"op\":\"Event.Update\"}\n"
      "{\"id\":\"a\",\"op\":\"Log\",\"after\":\"b\",\"in\":{\"text\":\"1\"}}\n"
      "{\"id\":\"b\",\"op\":\"Log\",\"after\":\"a\",\"in\":{\"text\":\"1\"}}\n"
      "{\"id\":\"me\",\"op\":\"Log\",\"after\":\"me\",\"in\":{\"text\":\"1\"}}\n"
      "{\"id\":\"v1\",\"op\":\"Expr\",\"in\":{\"v\":\"v2+1\"}}\n"
      "{\"id\":\"v2\",\"op\":\"Expr\",\"in\":{\"v\":\"v1+1\"}}\n"
      "{\"id\":\"ok1\",\"op\":\"Log\",\"after\":\"up\",\"in\":{\"text\":\"1\"}}\n"
      "{\"id\":\"br\",\"op\":\"Branch\",\"after\":\"ok1\",\"in\":{\"cond\":\"1\"},\"true\":\"ok1\"}\n");
  for (const char* id : {"a", "b", "me", "v1", "v2"}) CHECK((g->Find(id) && !g->Find(id)->error.empty()));
  CHECK(g->Find("a")->error.find("circle") != std::string::npos);
  CHECK(g->Find("v1")->error.find("circle") != std::string::npos);
  CHECK(g->Find("ok1")->error.empty());
  CHECK(g->Find("br")->error.empty());
  { // a very long chain of "after" and of value nodes: no recursion, no crash
    std::string t = "{\"v\":1}\n";
    for (int i = 0; i < 20000; ++i) t += std::format("{{\"id\":\"n{}\",\"op\":\"Expr\",\"after\":\"n{}\",\"in\":{{\"v\":\"n{}+1\"}}}}\n", i, (i + 1) % 20000, (i + 1) % 20000);
    auto big = Graph::Parse(t);
    CHECK(big->nodes.size() == 20000);
    CHECK(!big->nodes[0].error.empty());
  }
  { // expressions: deep nesting and huge chains are refused, not recursed into
    GraphExprPtr e;
    std::string err;
    CHECK(!e.Compile(std::string(1000, '(') + "1" + std::string(1000, ')'), &err));
    CHECK(err.find("deep") != std::string::npos);
    CHECK(!e.Compile(std::string(1000, '-') + "1", &err));
    std::string chain = "1";
    for (int i = 0; i < 3000; ++i) chain += "+1";
    CHECK(!e.Compile(chain, &err)); // over 4000 characters
    CHECK(e.Compile("((((1+2))))*-(-3)", &err));
  }
}

TEST_CASE("graph load safety: fuzzed files never crash and keep every line on a save (5-1b)") {
  uint64_t seed = 0x9E3779B97F4A7C15ull;
  auto rnd = [&](uint32_t n) {
    seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17;
    return (uint32_t)(seed % n);
  };
  const std::string good = kGoodGraph;
  for (size_t cut = 0; cut <= good.size(); ++cut) { // every truncation point
    auto g = Graph::Parse(good.substr(0, cut));
    auto again = Graph::Parse(g->Write());
    if (again->Write() != g->Write()) { CHECK(false); break; }
  }
  const char* junk[] = {"{", "}", "\"", "\\", "[", "]", ",", ":", "\n", "\0", "\xff", "((", "after", "\"after\":\"x\"", "\"in\":", "{\"id\":\"q\"}"};
  for (int round = 0; round < 1500; ++round) {
    std::string t = good;
    for (int k = 1 + (int)rnd(6); k > 0; --k) {
      const size_t at = t.empty() ? 0 : rnd((uint32_t)t.size());
      switch (rnd(4)) {
      case 0: if (!t.empty()) t.erase(at, 1 + rnd(8)); break;
      case 1: { const char* j = junk[rnd(16)]; t.insert(at, j, *j ? std::strlen(j) : 1); break; } // "\0" is one zero byte
      case 2: if (!t.empty()) t[at] = (char)rnd(256); break;
      default: if (!t.empty()) t.insert(at, t.substr(rnd((uint32_t)t.size()), rnd(60))); break;
      }
    }
    auto g = Graph::Parse(t);
    const std::string w = g->Write();
    auto g2 = Graph::Parse(w);
    if (g2->nodes.size() != g->nodes.size()) { CHECK(false); break; } // nothing is dropped by a save ...
    if (g2->Write() != w) { CHECK(false); break; }                    // ... and a second save changes nothing
    g->Repair();
    Graph::Parse(g->Write());
  }
  { // unreadable lines come back byte for byte
    const std::string text = "{\"v\":1}\n{\"id\":\"a\",\"op\":\"Log\"\nnot json at all \xe2\x82\xac\n{\"id\":\"b\",\"op\":\"Log\",\"in\":{\"text\":\"'x'\"}}\n";
    auto g = Graph::Parse(text);
    CHECK(g->Write() == text);
  }
}

TEST_CASE("graph load safety: a run that meets circles and broken nodes ends, and the rest still runs") {
  Fixture f;
  f.files["bad.graph"] =
      "{\"v\":1}\n"
      R"({"id":"up","op":"Event.Update"})" "\n"
      R"({"id":"v1","op":"Expr","in":{"v":"v2+1"}})" "\n"
      R"({"id":"v2","op":"Expr","in":{"v":"v1+1"}})" "\n"
      R"({"id":"x","op":"Health.Damage","after":"up","in":{"amount":"v1"}})" "\n"
      R"({"id":"d","op":"Health.Damage","after":"x","in":{"amount":4}})" "\n"
      "garbage\n";
  f.Attach("bad.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(f.Hp().current <= 100); // the circle's node is skipped, nothing hangs or crashes
}

TEST_CASE("graph load safety: Repair fixes links to nothing, duplicate ids and circles; the document keeps a .bak and a crash opens safe mode") {
  auto g = Graph::Parse(
      "{\"v\":1}\n"
      "{\"id\":\"up\",\"op\":\"Event.Update\"}\n"
      "{\"id\":\"a\",\"op\":\"Log\",\"after\":\"ghost\",\"in\":{\"text\":\"'x'\"}}\n"
      "{\"id\":\"a\",\"op\":\"Log\",\"after\":\"up\",\"in\":{\"text\":\"'y'\"}}\n"
      "{\"id\":\"c\",\"op\":\"Branch\",\"after\":\"up\",\"in\":{\"cond\":\"1\"},\"true\":\"nowhere\"}\n"
      "{\"id\":\"p\",\"op\":\"Log\",\"after\":\"q\",\"in\":{\"text\":\"'p'\"}}\n"
      "{\"id\":\"q\",\"op\":\"Log\",\"after\":\"p\",\"in\":{\"text\":\"'q'\"}}\n"
      "broken line\n");
  CHECK(!g->problems.empty());
  const auto log = g->Repair();
  CHECK(log.size() >= 4);
  size_t red = 0;
  for (const GraphNode& n : g->nodes) red += !n.error.empty();
  CHECK(red == 1); // only the unreadable line is left
  CHECK(Graph::Parse(g->Write())->nodes.size() == g->nodes.size());

  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "bdg-graph-safety";
  fs::remove_all(dir);
  fs::create_directories(dir);
  const std::string file = (dir / "x.graph").string();
  const std::string broken = std::string(kGoodGraph) + "this line is not json\n";
  { std::ofstream(file, std::ios::binary) << broken; }
  GraphDocs& docs = GraphDocs::Instance();
  GraphDoc* d = docs.Open("x", file, false);
  CHECK(d != nullptr);
  if (!d) return;
  CHECK(!d->safeMode);
  CHECK(d->loadProblems > 0);
  CHECK(!fs::exists(file + ".opening")); // the marker is gone once the file is read
  std::string err;
  CHECK(docs.Save("x", &err));
  CHECK(FileText(file) == broken);                 // nothing lost, the bad line included
  CHECK(FileText(file + ".bak") == broken);        // and the file as it was is kept
  CHECK(!fs::exists(file + ".tmp"));
  docs.Close("x");
  { std::ofstream(file + ".opening") << "x"; }       // a crash while opening left its marker
  d = docs.Open("x", file, false);
  CHECK(d != nullptr);
  if (!d) return;
  CHECK(d->safeMode);
  CHECK(!docs.Save("x", &err));                    // read-only
  CHECK(FileText(file) == broken);
  CHECK(!fs::exists(file + ".opening"));
  docs.Close("x");
  d = docs.Open("x", file, false); // the open after that is normal again
  CHECK(d != nullptr);
  if (!d) return;
  CHECK(!d->safeMode);
  docs.Close("x");
  fs::remove_all(dir);
}

namespace {
const char* kFn =
    R"({"v":1,"vars":{"total":{"type":"float","default":0},"got":{"type":"float","default":0}},"functions":{"Add":{"in":{"amount":{"type":"float","default":1}},"out":{"sum":{"type":"float","default":0}}}}})"
    "\n"
    R"({"id":"go","op":"Event.Start"})" "\n"
    R"({"id":"a","op":"Call.Add","after":"go","in":{"amount":5}})" "\n"
    R"({"id":"keep","op":"Set","after":"a","in":{"var":"got","value":"a.sum"}})" "\n"
    R"({"id":"b","op":"Call.Add","after":"keep"})" "\n"
    R"({"id":"keep2","op":"Set","after":"b","in":{"var":"got","value":"got*100+b.sum"}})" "\n"
    R"({"id":"in","op":"Fn.Entry","fn":"Add"})" "\n"
    R"({"id":"add","op":"Set","fn":"Add","after":"in","in":{"var":"total","value":"total+amount"}})" "\n"
    R"({"id":"ret","op":"Fn.Return","fn":"Add","after":"add","in":{"sum":"total"}})" "\n";
}

TEST_CASE("graph functions: the file keeps them; a graph without any is written as before") {
  const auto g = Graph::Parse(kFn);
  CHECK(g->problems.empty());
  CHECK(g->functions.size() == 1 && g->functions[0].name == "Add" && g->functions[0].in.size() == 1 && g->functions[0].out.size() == 1);
  CHECK(g->Find("add")->fn == "Add");
  CHECK(Graph::Parse(g->Write())->Write() == g->Write()); // stable
  CHECK(g->HeaderLine().find("\"functions\"") != std::string::npos);
  const std::string plain = R"({"v":1})" "\n" R"({"id":"go","op":"Event.Start"})" "\n" R"({"id":"l","op":"Log","after":"go","in":{"text":"'hi'"}})" "\n";
  CHECK(Graph::Parse(plain)->Write() == plain);
}

TEST_CASE("graph functions: inputs and outputs, a call after a call, defaults") {
  Fixture f;
  f.files["fn.graph"] = kFn;
  f.Attach("fn.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  // 0 + 5 = 5 kept in got; then +1 (the default) = 6; got = 5*100 + 6
  CHECK(f.runner.VarsJson("hero") == R"({"got":506,"total":6})");
}

TEST_CASE("graph functions: a wait inside goes on, and only the Return continues the caller") {
  Fixture f;
  f.files["w.graph"] =
      R"({"v":1,"vars":{"n":{"type":"float","default":0}},"functions":{"Later":{"in":{},"out":{}}}})" "\n"
      R"({"id":"go","op":"Event.Start"})" "\n"
      R"({"id":"c","op":"Call.Later","after":"go"})" "\n"
      R"({"id":"after","op":"Set","after":"c","in":{"var":"n","value":"n+10"}})" "\n"
      R"({"id":"in","op":"Fn.Entry","fn":"Later"})" "\n"
      R"({"id":"w","op":"Api.Game.Wait","fn":"Later","after":"in","in":{"seconds":0.1}})" "\n"
      R"({"id":"one","op":"Set","fn":"Later","after":"w","in":{"var":"n","value":"n+1"}})" "\n"
      R"({"id":"ret","op":"Fn.Return","fn":"Later","after":"one"})" "\n";
  f.Attach("w.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.05);
  CHECK(f.runner.VarsJson("hero") == R"({"n":0})" && f.runner.Waiting() == 1);
  f.runner.Frame(f.scene, f.bus, 0.05);
  f.runner.Frame(f.scene, f.bus, 0.05);
  CHECK(f.runner.VarsJson("hero") == R"({"n":11})" && f.runner.Waiting() == 0);
}

TEST_CASE("graph functions: a function that reaches itself is refused; lines do not cross functions") {
  const auto g = Graph::Parse(
      R"({"v":1,"functions":{"A":{"in":{},"out":{}},"B":{"in":{},"out":{}}}})" "\n"
      R"({"id":"go","op":"Event.Start"})" "\n"
      R"({"id":"c","op":"Call.A","after":"go"})" "\n"
      R"({"id":"ea","op":"Fn.Entry","fn":"A"})" "\n"
      R"({"id":"ab","op":"Call.B","fn":"A","after":"ea"})" "\n"
      R"({"id":"eb","op":"Fn.Entry","fn":"B"})" "\n"
      R"({"id":"ba","op":"Call.A","fn":"B","after":"eb"})" "\n"
      R"({"id":"cross","op":"Log","fn":"B","after":"go","in":{"text":"'x'"}})" "\n");
  CHECK(!g->Find("ab")->error.empty());
  CHECK(!g->Find("ba")->error.empty());
  CHECK(!g->Find("cross")->error.empty());
  CHECK(g->Find("c")->error.empty());
  CHECK(g->Expanded()->nodes.size() < 30); // the refused calls are not opened up
}

TEST_CASE("graph functions: a breakpoint inside a function holds the line, F10 steps on, the trace names the file's nodes") {
  Fixture f;
  f.files["fn.graph"] = kFn;
  f.Attach("fn.graph");
  GraphTrace trace;
  trace.object = "hero";
  trace.breakpoints.insert("add");
  f.runner.trace = &trace;
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(f.runner.Held() == 1 && trace.StoppedAt() == "add");
  CHECK(f.runner.VarsJson("hero") == R"({"got":0,"total":0})");
  trace.breakpoints.clear();
  f.runner.Continue(f.scene, f.bus);
  CHECK(f.runner.Held() == 0 && f.runner.VarsJson("hero") == R"({"got":506,"total":6})");
}

TEST_CASE("graph functions: a local hides the graph variable of the same name and starts over at every call") {
  Fixture f;
  f.files["l.graph"] =
      R"({"v":1,"vars":{"n":{"type":"float","default":100},"seen":{"type":"float","default":0}},"functions":{"Count":{"in":{},"out":{},"locals":{"n":{"type":"float","default":0}}}}})" "\n"
      R"({"id":"go","op":"Event.Start"})" "\n"
      R"({"id":"a","op":"Call.Count","after":"go"})" "\n"
      R"({"id":"b","op":"Call.Count","after":"a"})" "\n"
      R"({"id":"in","op":"Fn.Entry","fn":"Count"})" "\n"
      R"({"id":"inc","op":"Set","fn":"Count","after":"in","in":{"var":"n","value":"n+1"}})" "\n"
      R"({"id":"tell","op":"Set","fn":"Count","after":"inc","in":{"var":"seen","value":"seen*10+n"}})" "\n"
      R"({"id":"ret","op":"Fn.Return","fn":"Count","after":"tell"})" "\n";
  f.Attach("l.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(f.runner.VarsJson("hero") == R"({"n":100,"seen":11})");
  const auto g = Graph::Parse(f.files["l.graph"]);
  CHECK(Graph::Parse(g->Write())->functions[0].locals.size() == 1);
}

TEST_CASE("graph functions: calls nested too deep stop with a message instead of growing without end") {
  std::string header = R"({"v":1,"functions":{)", body;
  for (int i = 0; i < 40; ++i) {
    header += std::format("{}\"F{}\":{{\"in\":{{}},\"out\":{{}}}}", i ? "," : "", i);
    body += std::format("{{\"id\":\"e{}\",\"op\":\"Fn.Entry\",\"fn\":\"F{}\"}}\n", i, i);
    if (i + 1 < 40) body += std::format("{{\"id\":\"c{}\",\"op\":\"Call.F{}\",\"fn\":\"F{}\",\"after\":\"e{}\"}}\n", i, i + 1, i, i);
  }
  const auto g = Graph::Parse(header + "}}\n" + R"({"id":"go","op":"Event.Start"})" "\n" R"({"id":"m","op":"Call.F0","after":"go"})" "\n" + body);
  CHECK(g->problems.empty());
  const auto x = g->Expanded();
  int tooDeep = 0;
  for (const GraphNode& n : x->nodes) tooDeep += n.error == "calls nested too deep" ? 1 : 0;
  CHECK(tooDeep == 1);
}

TEST_CASE("graph functions: a wire from the entry's pin reads the parameter") {
  Fixture f;
  f.files["p.graph"] =
      R"({"v":1,"vars":{"got":{"type":"float","default":0}},"functions":{"Put":{"in":{"x":{"type":"float","default":2}},"out":{}}}})" "\n"
      R"({"id":"go","op":"Event.Start"})" "\n"
      R"({"id":"c","op":"Call.Put","after":"go","in":{"x":7}})" "\n"
      R"({"id":"in","op":"Fn.Entry","fn":"Put"})" "\n"
      R"({"id":"s","op":"Set","fn":"Put","after":"in","in":{"var":"got","value":"in.x*3"}})" "\n"
      R"({"id":"ret","op":"Fn.Return","fn":"Put","after":"s"})" "\n";
  f.Attach("p.graph");
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(f.runner.VarsJson("hero") == R"({"got":21})");
}

TEST_CASE("graph functions: a line that never reaches the Return is warned about; a loop body's end is not") {
  const auto g = Graph::Parse(
      R"({"v":1,"functions":{"F":{"in":{},"out":{}}}})" "\n"
      R"({"id":"in","op":"Fn.Entry","fn":"F"})" "\n"
      R"({"id":"for","op":"For","fn":"F","after":"in","in":{"from":0,"to":2}})" "\n"
      R"({"id":"inside","op":"Log","fn":"F","after":"for.body","in":{"text":"'x'"}})" "\n"
      R"({"id":"br","op":"Branch","fn":"F","after":"for","in":{"cond":"true"}})" "\n"
      R"({"id":"ret","op":"Fn.Return","fn":"F","after":"br.true"})" "\n");
  CHECK(g->problems.empty());
  CHECK(g->warnings.size() == 1);
  CHECK(!g->Find("br")->warning.empty() && g->Find("br")->deadPin == "false");
  CHECK(g->Find("inside")->warning.empty() && g->Find("for")->warning.empty());
  CHECK(g->ReturnOf("F")->id == "ret");
  g->Find("br")->next.emplace_back("false", "ret");
  g->Validate();
  CHECK(g->warnings.empty());
}

TEST_CASE("graph functions: the trace names the function's own nodes and says which call stopped there") {
  Fixture f;
  f.files["fn.graph"] = kFn;
  f.Attach("fn.graph");
  GraphTrace trace;
  trace.object = "hero";
  trace.breakpoints.insert("add");
  f.runner.trace = &trace;
  f.runner.Begin(f.scene, f.bus, nullptr);
  f.runner.Frame(f.scene, f.bus, 0.016);
  CHECK(trace.StoppedAt() == "add" && trace.stoppedCall == "a"); // the first of the two calls
  f.runner.Continue(f.scene, f.bus);
  CHECK(f.runner.Held() == 1 && trace.StoppedAt() == "add" && trace.stoppedCall == "b");
  CHECK(trace.Last() && trace.Last()->nodes.size() > 0);
  for (const std::string& id : trace.Last()->nodes) CHECK(id.find("__") == std::string::npos);
  for (const GraphTraceEdge& e : trace.Last()->edges) CHECK(e.from.find("__") == std::string::npos && e.to.find("__") == std::string::npos);
  // the run history tells the two calls apart
  f.runner.Continue(f.scene, f.bus);
  std::string all;
  for (const GraphTraceFrame& fr : trace.History()) all += fr.PathText(64) + "\n";
  CHECK(all.find("a 안[") != std::string::npos);
  CHECK(all.find("b 안[") != std::string::npos);
}

TEST_CASE("graph functions: the path text brackets each call and cuts long paths") {
  GraphTraceFrame fr;
  fr.nodes = {"go", "in", "add", "in", "add", "end"};
  fr.calls = {"", "a", "a", "b", "b", ""};
  CHECK(fr.PathText(24) == "go → a 안[in → add] → b 안[in → add] → end");
  CHECK(fr.PathText(3) == "go → a 안[in → add] …");
}

TEST_CASE("graph functions: the sentences say the function, its call and what it gives back") {
  const auto g = Graph::Parse(kFn);
  std::string all;
  for (const SentenceLine& l : GraphSentences(*g)) all += SentenceText(l) + "\n";
  CHECK(all.find("함수 Add(amount) → sum") != std::string::npos);
  CHECK(all.find("함수 Add 실행") != std::string::npos);
  CHECK(all.find("돌려주기") != std::string::npos);
  CHECK(all.find("이어지지 않은 노드") == std::string::npos);
}

TEST_CASE("graph functions: a saved file with a line that never returns is in the problem list") {
  Problem p;
  CHECK(!FindGraphProblem({"Graphs/a.graph", "a.graph", kFn}, p));
  const std::string dead = R"({"v":1,"functions":{"F":{"in":{},"out":{}}}})" "\n" R"({"id":"in","op":"Fn.Entry","fn":"F"})" "\n";
  CHECK(FindGraphProblem({"Graphs/b.graph", "b.graph", dead}, p));
  CHECK(p.kind == "graph" && p.fix.empty() && p.what.find("주의") != std::string::npos);
}

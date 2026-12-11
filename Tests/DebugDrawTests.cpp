// Debug draw (queue 4-4b): shapes live for their time, draw as segments, the script ops add them.
#include "Core/Command.h"
#include "Debug/DebugDraw.h"
#include "Scene/Scene.h"
#include "Scripting/ScriptApi.h"
#include "bdg_test.h"

using namespace bdg;

TEST_CASE("debug draw: shapes last their duration, one-frame ones go at the next Tick; disabled adds nothing (4-4b)") {
  DebugDraw& d = DebugDraw::Instance();
  d.enabled = true;
  d.Clear();
  d.Line({0, 0, 0}, {1, 0, 0}, {1, 0, 0, 1}); // this frame
  d.Sphere({0, 1, 0}, 0.5f, {0, 1, 0, 1}, 2.0f);
  d.Text({0, 2, 0}, "hi", {1, 1, 1, 1}, 0.5f);
  CHECK(d.Count() == 3);
  d.Tick(0.016);
  CHECK(d.Count() == 2); // the one-frame line went
  d.Tick(0.6);
  CHECK(d.Count() == 1); // the text ran out (0.5 s)
  d.Tick(2.0);
  CHECK(d.Count() == 0);
  d.enabled = false;
  d.Box({0, 0, 0}, {1, 1, 1}, {1, 1, 1, 1}, 5);
  CHECK(d.Count() == 0); // a shipped game collects nothing
  d.enabled = true;
}

TEST_CASE("debug draw: requests from scripts add every kind of shape (4-4b)") {
  Scene s;
  CommandBus bus(s);
  DebugDraw& d = DebugDraw::Instance();
  d.enabled = true;
  d.Clear();
  const char* reqs[] = {
      R"({"op":"debug.line","from":[0,0,0],"to":[1,1,1],"color":[1,0,0],"duration":1})", R"({"op":"debug.ray","origin":[0,0,0],"dir":[0,0,-1],"length":5})",
      R"({"op":"debug.arrow","from":[0,0,0],"to":[0,2,0]})",           R"({"op":"debug.box","center":[0,1,0],"size":[1,2,1]})",
      R"({"op":"debug.sphere","center":[0,1,0],"radius":0.5})",        R"({"op":"debug.capsule","from":[0,0,0],"to":[0,1,0],"radius":0.3})",
      R"({"op":"debug.text","at":[0,3,0],"text":"hello"})"};
  for (const char* r : reqs) CHECK(HandleScriptRequest(s, bus, r).find("\"ok\":true") != std::string::npos);
  CHECK(d.Count() == 7);
  CHECK(d.Shapes()[0].kind == DebugDraw::Kind::Line && d.Shapes()[0].remaining == 1.f && d.Shapes()[0].color.r == 1.f && d.Shapes()[0].color.g == 0.f);
  CHECK(d.Shapes()[1].b.z == -5.f); // a ray: origin + direction * length
  CHECK(d.Shapes()[6].text == "hello");
  CHECK(HandleScriptRequest(s, bus, R"({"op":"debug.nothing"})").find("\"ok\":false") != std::string::npos);
  d.Clear();
}

#include "Runtime/ConsoleView.h"
TEST_CASE("console: a log line names its source, a Lua line or a Graph node (4-4b)") {
  std::string name, graph, node;
  int line = 0;
  CHECK(ConsoleView::FindSource("lua: [hero.Update] Menus.lua:144: attempt to index nil", name, line) && name == "Menus.lua" && line == 144);
  CHECK(ConsoleView::FindSource("Scripts/Player.cs(40,7): error CS1002", name, line) && name == "Scripts/Player.cs" && line == 40);
  CHECK(ConsoleView::FindGraphNode("graph Menus.graph on hero: node dmg (Health.Damage): input amount: unknown name", graph, node) && graph == "Menus.graph" && node == "dmg");
  CHECK(ConsoleView::FindGraphNode("graph NewGraph.graph: node broken: unknown op \"No.Such\"", graph, node) && graph == "NewGraph.graph" && node == "broken");
  CHECK(!ConsoleView::FindGraphNode("lua: Hero.lua:3: boom", graph, node) && !ConsoleView::FindGraphNode("graph x.graph not found", graph, node));
}

// Scripted editor check of behavior trees (AI-2). Included by Engine.cpp with the other EditorTests files.

// BDG_BTREE_TEST=1 (a new project; run with --frames 1500): a guard with a .btree (patrol between two points; with a
// target: walk up, face it, a Lua "Attack" task, rest) and a C# "Taunt" task on a second object. The tree opens in
// the graph editor (no errors; a node added there is undone). In Play: patrol runs, giving the target interrupts it,
// the guard reaches and attacks it (marked running in the graph view), losing it goes back to patrol.
namespace btreetest {
int view = 0, patrol = 0, interrupt = 0, attack = 0, marked = 0, back = 0, csharp = 0;
int step = 0, at = 0;
}
void InjectBtreeTest(bdg_engine* e, int frame, float) {
  using namespace btreetest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->sceneView || !m->assets || !e->editor) return;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("btree test: {} {}: {}", name, target, err);
  };
  auto object = [&](const char* id, const std::string& position, const char* mesh, const std::string& scale) {
    run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
    run("set", id, std::format(R"({{"path":"Transform.position","value":[{}]}})", position));
    if (!scale.empty()) run("set", id, std::format(R"({{"path":"Transform.scale","value":[{}]}})", scale));
    if (mesh) run("addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"{}","material":"bdg:Grid"}}}})", mesh));
  };
  auto pos = [&](const char* id) { return glm::vec3(m->scene.WorldMatrix(id)[3]); };
  auto running = [&](const char* id, const char* node) {
    const std::vector<std::string> p = e->play.Trees().ActivePath(id);
    return std::find(p.begin(), p.end(), node) != p.end();
  };
  auto blackboard = [&](const std::string& value) {
    const_cast<bdg::BtWorld&>(e->play.Trees()).Set("guard", "target", bdg::bt::Value::Of(value));
  };
  if (frame == 2) {
    const std::filesystem::path root = bdg::PathU8(e->assets.Root());
    std::ofstream(root / "Guard.btree", std::ios::binary)
        << R"({"v":1,"keys":{"target":{"type":"object"}}}
{"id":"root","type":"Selector"}
{"id":"fight","type":"Sequence","parent":"root","if":[{"type":"Blackboard","key":"target","op":"set","abort":"both"}]}
{"id":"go","type":"MoveTo","parent":"fight","key":"target","acceptance":1.5}
{"id":"face","type":"FaceTarget","parent":"fight","key":"target"}
{"id":"hit","type":"Script","parent":"fight","name":"Attack"}
{"id":"rest","type":"Wait","parent":"fight","seconds":0.2}
{"id":"patrol","type":"Sequence","parent":"root"}
{"id":"a","type":"MoveTo","parent":"patrol","position":[-5,0,-3],"acceptance":0.3}
{"id":"w","type":"Wait","parent":"patrol","seconds":0.3}
{"id":"b","type":"MoveTo","parent":"patrol","position":[-5,0,3],"acceptance":0.3}
)";
    std::ofstream(root / "Taunt.btree", std::ios::binary) << "{\"v\":1}\n{\"id\":\"root\",\"type\":\"Script\",\"name\":\"Taunt\"}\n";
    std::ofstream(root / "Guard.lua", std::ios::binary)
        << "return Behaviour { attacks = 0, aborted = 0,\n"
           "  Attack = function(self) wait(0.3); self.attacks = self.attacks + 1; BT.Finish(self.gameObject, true) end,\n"
           "  AttackAbort = function(self) self.aborted = self.aborted + 1 end }\n";
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Basic3D);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots()))
      if (m->scene.Find(id)->Find("MeshRenderer")) run("del", id, "{}");
    object("floor", "0,-0.5,0", "Cube", "20,1,16");
    run("addcomp", "floor", R"({"type":"Collider","value":{}})");
    object("surface", "0,0,0", nullptr, "");
    run("addcomp", "surface", R"({"type":"NavSurface","value":{}})");
    object("player", "5,1,0", "Cylinder", "0.8,2,0.8");
    object("guard", "-5,1,0", "Cylinder", "0.8,2,0.8");
    run("addcomp", "guard", R"({"type":"NavAgent","value":{}})");
    run("addcomp", "guard", R"({"type":"LuaBehaviour","value":{"script":"Guard.lua"}})");
    run("addcomp", "guard", R"({"type":"BehaviorTree","value":{"tree":"Guard.btree"}})");
    object("clown", "5,1,5", "Cylinder", "0.8,2,0.8");
    if (bdg::Registry::Instance().Find("BtProbe")) run("addcomp", "clown", R"({"type":"BtProbe","value":{}})");
    run("addcomp", "clown", R"({"type":"BehaviorTree","value":{"tree":"Taunt.btree"}})");
    m->ClearSelection();
  }
  if (frame == 5) {
    if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1;
    e->graphEditor.Open(*m, "Guard.btree");
  }
  if (frame == 10) {
    bdg::GraphDoc* d = e->graphEditor.Doc();
    bool ok = d && d->behavior && d->graph->nodes.size() == 10 && e->graphEditor.ErrorNodes() == 0 && e->graphEditor.WireCount() >= 8;
    if (ok) {
      e->graphEditor.AddNode(*m, "Bt.Wait", 900, 900, "", "");
      ok = e->graphEditor.Doc()->graph->nodes.size() == 11;
      std::string err;
      ok = m->bus.Undo(&err) && e->graphEditor.Doc()->graph->nodes.size() == 10 && ok;
    }
    view = ok ? 1 : 0;
    if (d)
      for (const std::string& p : d->graph->problems) bdg::LogInfo("btree test: problem: {}", p);
    if (!ok) bdg::LogInfo("btree test: view: doc={} nodes={} errors={} wires={}", d != nullptr, d ? d->graph->nodes.size() : 0,
                          e->graphEditor.ErrorNodes(), e->graphEditor.WireCount());
  }
  static const bool shot = std::getenv("BDG_BTREE_SHOT") != nullptr;
  if (frame == 20) {
    TogglePlay(e);
    e->play.SetPaused(true);
    if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1; // Play shows the game: back to the tree
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("scene");
    at = frame;
    step = 1;
  }
  if (step == 0 || !e->play.Playing()) return;
  e->play.Step();
  const int f = frame - at;
  auto next = [&]() { ++step, at = frame; };
  if (step == 1 && f > 60) {
    patrol = running("guard", "patrol") && !running("guard", "fight") && glm::distance(pos("guard"), {-5, 1, 0}) > 1 ? 1 : 0;
    blackboard("player");
    next();
  } else if (step == 2 && f > 2) {
    interrupt = running("guard", "go") ? 1 : 0;
    next();
  } else if (step == 3 && running("guard", "hit") && f > 2) {
    attack = glm::distance(pos("guard"), pos("player")) < 2.2f ? 1 : 0;
    next();
  } else if (step == 4 && f > 2) {
    const std::vector<std::string>& r = e->graphEditor.RunningNodes();
    marked = std::find(r.begin(), r.end(), "fight") != r.end() ? 1 : 0;
    if (shot) {
      step = 100;
      e->play.SetPaused(true);
      return;
    }
    next();
  } else if (step == 5 && e->play.Lua().Field("guard", "attacks") >= "2") {
    blackboard("");
    next();
  } else if (step == 6 && f > 3) {
    back = running("guard", "patrol") && !running("guard", "fight") ? 1 : 0;
    csharp = !m->scene.Find("clown")->Find("BtProbe") ? 1
             : e->play.Scripts().FieldsOf("clown").find("\"taunts\":0") == std::string::npos ? 1 : 0;
    TogglePlay(e);
    bdg::LogInfo("btree test: view={} patrol={} interrupt={} attack={} marked={} back={} csharp={} lua_errors={}", view, patrol, interrupt, attack,
                 marked, back, csharp, e->play.Lua().Errors());
    e->quitNow = true;
  }
}
void ReportBtreeTest(bdg_engine* e) {
  using namespace btreetest;
  if (e->play.Playing() && step != 100)
    bdg::LogInfo("btree test: stopped at step {}: view={} patrol={} interrupt={} attack={} marked={}", step, view, patrol, interrupt, attack, marked);
}
BDG_EDITOR_TEST("BDG_BTREE_TEST", InjectBtreeTest, ReportBtreeTest)

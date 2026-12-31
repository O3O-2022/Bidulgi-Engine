// Scripted editor check of navigation (AI-1). Included by Engine.cpp with the other EditorTests files.

// BDG_NAV_TEST=1 (a new project; run with --frames 1400): a floor cut by a wall with two gaps and a NavSurface; the
// Scene view shows the baked mesh. In Play a door (NavObstacle) closes the near gap: a Lua agent goes the long way
// and gets OnNavArrived; with both gaps closed it gets OnNavFailed; opened again it goes back. A physics character
// walks too, a graph agent follows the first one, a C# NavProbe arrives. BDG_NAV_SHOT=1 stops with the mesh showing.
namespace navtest {
int view = 0, around = 0, arrived = 0, failed = 0, reopened = 0, physics = 0, follow = 0, csharp = 0;
int step = 0, at = 0;
float maxZ = -100;
}
void InjectNavTest(bdg_engine* e, int frame, float) {
  using namespace navtest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->sceneView || !m->assets) return;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("nav test: {} {}: {}", name, target, err);
  };
  auto object = [&](const char* id, const std::string& position, const char* mesh, const std::string& scale, bool collider) {
    run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
    run("set", id, std::format(R"({{"path":"Transform.position","value":[{}]}})", position));
    if (!scale.empty()) run("set", id, std::format(R"({{"path":"Transform.scale","value":[{}]}})", scale));
    if (mesh) run("addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"{}","material":"bdg:Grid"}}}})", mesh));
    if (collider) run("addcomp", id, R"({"type":"Collider","value":{}})");
  };
  auto pos = [&](const char* id) { return glm::vec3(m->scene.WorldMatrix(id)[3]); };
  auto agent = [&](const char* id) { return static_cast<bdg::NavAgent*>(m->scene.Find(id)->Find("NavAgent")->data); };
  auto lua = [&](const char* field) { return e->play.Lua().Field("walker", field); };
  auto door = [&](const char* id, const std::string& position) { run("set", id, std::format(R"({{"path":"Transform.position","value":[{}]}})", position)); };
  static const bool shot = std::getenv("BDG_NAV_SHOT") != nullptr;
  if (frame == 2) {
    std::ofstream(bdg::PathU8(e->assets.Root()) / "Walker.lua", std::ios::binary)
        << "return Behaviour { arrived = 0, failed = 0,\n"
           "  Start = function(self) self.gameObject:Get(\"NavAgent\"):MoveTo(Vector3(6, 0, 0)) end,\n"
           "  OnNavArrived = function(self) self.arrived = self.arrived + 1 end,\n"
           "  OnNavFailed = function(self) self.failed = self.failed + 1 end }\n";
    std::ofstream(bdg::PathU8(e->assets.Root()) / "Chaser.graph", std::ios::binary)
        << "{\"v\":1}\n{\"id\":\"st\",\"op\":\"Event.Start\"}\n"
           "{\"id\":\"go\",\"op\":\"Api.Nav.Follow\",\"after\":\"st\",\"in\":{\"target\":\"self\",\"other\":\"'walker'\"}}\n";
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Basic3D);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots()))
      if (m->scene.Find(id)->Find("MeshRenderer")) run("del", id, "{}");
    object("floor", "0,-0.5,0", "Cube", "20,1,16", true);
    object("wall1", "0,1,-4.5", "Cube", "1,2,7", true);
    object("wall2", "0,1,3", "Cube", "1,2,4", true);
    object("wall3", "0,1,8", "Cube", "1,2,0.4", true);
    object("surface", "0,0,0", nullptr, "", false);
    run("addcomp", "surface", R"({"type":"NavSurface","value":{}})");
    object("door", "0,1,30", "Cube", "0.4,2,2.2", true);
    run("addcomp", "door", R"({"type":"NavObstacle","value":{}})");
    object("plug", "0,1,40", "Cube", "0.4,2,3.2", false);
    run("addcomp", "plug", R"({"type":"NavObstacle","value":{}})");
    object("walker", "-6,1,0", "Cylinder", "0.8,2,0.8", false);
    run("addcomp", "walker", R"({"type":"NavAgent","value":{}})");
    run("addcomp", "walker", R"({"type":"LuaBehaviour","value":{"script":"Walker.lua"}})");
    object("runner", "-6,1,-4", "Cylinder", "0.8,2,0.8", false);
    run("addcomp", "runner", R"({"type":"Rigidbody","value":{"type":"Character"}})");
    run("addcomp", "runner", R"({"type":"Collider","value":{}})");
    run("addcomp", "runner", R"({"type":"NavAgent","value":{}})");
    object("chaser", "-8,1,3", "Cylinder", "0.8,2,0.8", false);
    run("addcomp", "chaser", R"({"type":"NavAgent","value":{"stoppingDistance":1.5,"speed":5}})");
    run("addcomp", "chaser", R"({"type":"GraphBehaviour","value":{"graph":"Chaser.graph"}})");
    if (bdg::Registry::Instance().Find("NavProbe")) {
      object("probe", "7,1,-6", "Cylinder", "0.8,2,0.8", false);
      run("addcomp", "probe", R"({"type":"NavAgent","value":{}})");
      run("addcomp", "probe", R"({"type":"NavProbe","value":{"goalX":3,"goalZ":-6}})");
    }
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("scene");
    e->sceneView->frameEaseSeconds = 0;
    e->sceneView->camera.pivot = {0, 0, 0};
    e->sceneView->camera.distance = 26;
    e->sceneView->camera.pitch = -60;
    e->sceneView->camera.yaw = 0;
    m->ClearSelection();
  }
  if (frame == 40) view = e->sceneView->NavQuads() > 4 ? 1 : 0;
  if (shot) return;
  if (frame == 45) {
    TogglePlay(e);
    e->play.SetPaused(true);
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("scene"); // the paths show here
    door("door", "0,1,0"); // the near gap closes before the first order
    agent("runner")->MoveTo({-2, 0, -6});
    at = frame;
    step = 1;
  }
  if (step == 0 || !e->play.Playing()) return;
  e->play.Step();
  const int f = frame - at;
  maxZ = std::max(maxZ, pos("walker").z);
  auto next = [&]() { ++step, at = frame; };
  if (step == 1 && lua("arrived") == "1") {
    arrived = glm::length(glm::vec2(pos("walker").x - 6, pos("walker").z)) < 0.5f ? 1 : 0;
    around = maxZ > 4.5f ? 1 : 0;
    door("plug", "0,1,6.3"); // now the far gap too
    agent("walker")->MoveTo({-6, 0, 0});
    next();
  } else if (step == 2 && f > 30) {
    failed = lua("failed") == "1" && lua("arrived") == "1" ? 1 : 0;
    door("door", "0,1,30");
    door("plug", "0,1,40");
    maxZ = -100;
    agent("walker")->MoveTo({-6, 0, 0});
    next();
  } else if (step == 3 && lua("arrived") == "2") {
    reopened = maxZ < 3 ? 1 : 0; // straight through the open door
    next();
  } else if (step == 4 && f > 240) {
    const glm::vec3 r = pos("runner");
    physics = agent("runner")->status == bdg::NavStatus::Arrived && glm::length(glm::vec2(r.x + 2, r.z + 6)) < 0.6f ? 1 : 0;
    follow = glm::distance(pos("chaser"), pos("walker")) < 2.6f ? 1 : 0;
    if (m->scene.Find("probe")) {
      const std::string fields = e->play.Scripts().FieldsOf("probe");
      csharp = fields.find("\"arrived\":1") != std::string::npos ? 1 : 0;
    }
    TogglePlay(e);
    bdg::LogInfo("nav test: view={} around={} arrived={} failed={} reopened={} physics={} follow={} csharp={} lua_errors={}", view, around, arrived,
                 failed, reopened, physics, follow, csharp, e->play.Lua().Errors());
    e->quitNow = true;
  }
}
void ReportNavTest(bdg_engine* e) {
  using namespace navtest;
  if (e->play.Playing())
    bdg::LogInfo("nav test: stopped at step {}: view={} around={} arrived={} failed={} reopened={} maxZ={:.1f}", step, view, around, arrived, failed,
                 reopened, maxZ);
}
BDG_EDITOR_TEST("BDG_NAV_TEST", InjectNavTest, ReportNavTest)

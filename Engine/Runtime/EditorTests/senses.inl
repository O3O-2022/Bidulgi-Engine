// Scripted editor check of perception (AI-3). Included by Engine.cpp with the other EditorTests files.

// BDG_SENSE_TEST=1 (a new project; run with --frames 1500): a guard with AIPerception and a tree (seen: walk to the
// target; else: walk to where it was last noticed). In Play: behind a wall the player is not seen; with the wall gone
// but the guard turned away neither; facing it is seen (Lua and C# OnTargetSeen) and chased; taken out of range it is
// forgotten after forgetTime (OnTargetLost); a noise behind the guard is heard and walked to.
namespace sensetest {
int wall = 0, angle = 0, seen = 0, chase = 0, lost = 0, heard = 0, search = 0, csharp = 0;
int step = 0, at = 0;
}
void InjectSenseTest(bdg_engine* e, int frame, float) {
  using namespace sensetest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !m->assets) return;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("sense test: {} {}: {}", name, target, err);
  };
  auto set = [&](const char* id, const char* path, const std::string& value) {
    run("set", id, std::format(R"({{"path":"{}","value":[{}]}})", path, value));
  };
  auto object = [&](const char* id, const std::string& position, const char* mesh, const std::string& scale, bool collider) {
    run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
    set(id, "Transform.position", position);
    if (!scale.empty()) set(id, "Transform.scale", scale);
    if (mesh) run("addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"{}","material":"bdg:Grid"}}}})", mesh));
    if (collider) run("addcomp", id, R"({"type":"Collider","value":{}})");
  };
  auto pos = [&](const char* id) { return glm::vec3(m->scene.WorldMatrix(id)[3]); };
  auto senses = [&]() { return static_cast<bdg::AIPerception*>(m->scene.Find("guard")->Find("AIPerception")->data); };
  auto lua = [&](const char* field) { return e->play.Lua().Field("guard", field); };
  if (frame == 2) {
    const std::filesystem::path root = bdg::PathU8(e->assets.Root());
    std::ofstream(root / "Sense.btree", std::ios::binary)
        << R"({"v":1,"keys":{"target":{"type":"object"},"seen":{"type":"bool"},"lastKnown":{"type":"vec3"}}}
{"id":"root","type":"Selector"}
{"id":"chase","type":"MoveTo","parent":"root","key":"target","acceptance":1.5,"if":[{"type":"Blackboard","key":"seen","op":"set","abort":"both"}]}
{"id":"search","type":"Sequence","parent":"root","if":[{"type":"Blackboard","key":"lastKnown","op":"set","abort":"both"}]}
{"id":"go","type":"MoveTo","parent":"search","key":"lastKnown","acceptance":0.5}
{"id":"look","type":"Wait","parent":"search","seconds":0.5}
{"id":"idle","type":"Wait","parent":"root","seconds":0.2}
)";
    std::ofstream(root / "Sense.lua", std::ios::binary)
        << "return Behaviour { seen = 0, lost = 0, heard = 0,\n"
           "  OnTargetSeen = function(self) self.seen = self.seen + 1 end,\n"
           "  OnTargetLost = function(self) self.lost = self.lost + 1 end,\n"
           "  OnNoiseHeard = function(self) self.heard = self.heard + 1 end,\n"
           "  Shout = function(self) AI.MakeNoise(Vector3(-4, 1, 5), 1) end }\n";
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Basic3D);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots()))
      if (m->scene.Find(id)->Find("MeshRenderer")) run("del", id, "{}");
    object("floor", "0,-0.5,0", "Cube", "24,1,16", true);
    object("surface", "0,0,0", nullptr, "", false);
    run("addcomp", "surface", R"({"type":"NavSurface","value":{}})");
    object("wall", "1,1.5,0", "Cube", "0.5,3,6", true);
    run("addcomp", "wall", R"({"type":"NavObstacle","value":{}})"); // moved away in Play: the mesh must open
    object("player", "5,1,0", "Cylinder", "0.8,2,0.8", true);
    run("rename", "player", R"({"name":"Player"})");
    object("guard", "-3,1,0", "Cylinder", "0.8,2,0.8", false);
    set("guard", "Transform.rotation", "0,-90,0"); // faces +X, the player
    run("addcomp", "guard", R"({"type":"NavAgent","value":{"faceMovement":true}})");
    run("addcomp", "guard", R"({"type":"LuaBehaviour","value":{"script":"Sense.lua"}})");
    run("addcomp", "guard", R"({"type":"AIPerception","value":{"sightRange":12,"forgetTime":3}})");
    if (bdg::Registry::Instance().Find("BtProbe")) run("addcomp", "guard", R"({"type":"BtProbe","value":{}})");
    run("addcomp", "guard", R"({"type":"BehaviorTree","value":{"tree":"Sense.btree"}})");
    m->ClearSelection();
  }
  if (frame == 8) {
    TogglePlay(e);
    e->play.SetPaused(true);
    at = frame;
    step = 1;
  }
  if (step == 0 || !e->play.Playing()) return;
  e->play.Step();
  const int f = frame - at;
  auto next = [&]() { ++step, at = frame; };
  if (step == 1 && f > 40) {
    wall = senses()->target.empty() && lua("seen") == "0" ? 1 : 0;
    set("guard", "Transform.rotation", "0,90,0"); // turned away
    set("wall", "Transform.position", "1,1.5,20");
    next();
  } else if (step == 2 && f > 40) {
    angle = senses()->target.empty() && lua("seen") == "0" ? 1 : 0;
    set("guard", "Transform.rotation", "0,-90,0");
    next();
  } else if (step == 3 && f > 20) {
    seen = senses()->canSee && senses()->target == "player" && lua("seen") == "1" ? 1 : 0;
    next();
  } else if (step == 4 && f > 200) {
    chase = glm::distance(pos("guard"), pos("player")) < 2.2f ? 1 : 0;
    if (!chase) bdg::LogInfo("sense test: chase: guard {:.1f},{:.1f} running {}", pos("guard").x, pos("guard").z,
                             static_cast<bdg::BehaviorTree*>(m->scene.Find("guard")->Find("BehaviorTree")->data)->running);
    set("player", "Transform.position", "40,1,0");
    next();
  } else if (step == 5 && f > 30 && lua("lost") == "1") {
    lost = senses()->target.empty() && f >= 150 ? 1 : 0; // not before forgetTime (3 s)
    next();
  } else if (step == 6 && f > 240) {
    e->play.Lua().SendEvent(m->scene, m->bus, "guard", "Shout", "");
    next();
  } else if (step == 7 && f > 4) {
    heard = lua("heard") == "1" && std::abs(senses()->lastKnown.x + 4) < 0.1f ? 1 : 0;
    next();
  } else if (step == 8 && f > 300) {
    search = glm::length(glm::vec2(pos("guard").x + 4, pos("guard").z - 5)) < 0.8f ? 1 : 0;
    if (!search) bdg::LogInfo("sense test: search: guard {:.1f},{:.1f} running {}", pos("guard").x, pos("guard").z,
                              static_cast<bdg::BehaviorTree*>(m->scene.Find("guard")->Find("BehaviorTree")->data)->running);
    csharp = !m->scene.Find("guard")->Find("BtProbe") ? 1
             : e->play.Scripts().FieldsOf("guard").find("\"sights\":1") != std::string::npos ? 1 : 0;
    TogglePlay(e);
    bdg::LogInfo("sense test: wall={} angle={} seen={} chase={} lost={} heard={} search={} csharp={} lua_errors={}", wall, angle, seen, chase, lost,
                 heard, search, csharp, e->play.Lua().Errors());
    e->quitNow = true;
  }
}
void ReportSenseTest(bdg_engine* e) {
  using namespace sensetest;
  if (e->play.Playing())
    bdg::LogInfo("sense test: stopped at step {}: wall={} angle={} seen={} chase={} lost={} heard={}", step, wall, angle, seen, chase, lost, heard);
}
BDG_EDITOR_TEST("BDG_SENSE_TEST", InjectSenseTest, ReportSenseTest)

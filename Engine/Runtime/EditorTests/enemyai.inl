// Scripted editor checks of the enemy AI as a whole. Included by Engine.cpp with the other EditorTests files.

// BDG_ENEMYAI_TEST=1 (BDG_ASSETS = the Assets folder of a copy of Samples/EnemyAI; run with --frames 4000): the sample
// opens and plays; its demo player walks up and runs away. The guard patrols, chases, attacks, loses the player and
// returns to its patrol.
namespace enemyaitest {
int patrol = 0, chase = 0, attack = 0, lost = 0, back = 0, started = 0;
}
void InjectEnemyAiTest(bdg_engine* e, int frame, float) {
  using namespace enemyaitest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !m->assets) return;
  if (frame == 2) {
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) {
      if (l.find("enemy: patrolling") != std::string_view::npos) patrol = 1;
      if (l.find("enemy: sees the player") != std::string_view::npos) chase = 1;
      if (l.find("enemy: attack") != std::string_view::npos) attack = 1;
      if (l.find("enemy: lost the player") != std::string_view::npos) lost = 1;
      if (l.find("enemy: back on patrol") != std::string_view::npos) back = 1;
    });
    const auto project = std::filesystem::path(bdg::PathU8(e->assets.Root())).parent_path();
    const std::u8string scene = (project / "Scenes" / "Main.scene").generic_u8string();
    if (!m->OpenScene(std::string(scene.begin(), scene.end()))) bdg::LogError("enemy ai test: the sample scene did not open");
  }
  if (frame == 8) {
    TogglePlay(e);
    e->play.SetPaused(true); // every frame 1/60 s of game time: the same run on any PC
    started = 1;
  }
  if (!started || !e->play.Playing()) return;
  e->play.Step();
  if (back || frame == 3990) {
    TogglePlay(e);
    bdg::LogInfo("enemy ai test: patrol={} chase={} attack={} lost={} back={} frames={} lua_errors={}", patrol, chase, attack, lost, back, frame,
                 e->play.Lua().Errors());
    bdg::SetLogHook(nullptr);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_ENEMYAI_TEST", InjectEnemyAiTest, nullptr)

// BDG_AIPERF_TEST=1 (a new project; run with --frames 1300): fifty enemies with NavAgent, AIPerception and a behavior
// tree on a 60 x 60 m floor with walls; they patrol between far points, and the ones that see the circling player
// chase it. The time navigation, trees and senses take together, per frame, over 1200 frames of 1/60 s.
namespace aiperftest {
std::vector<float> times;
int started = 0;
double moved = 0, seeing = 0;
glm::vec3 last[50];
}
void InjectAiPerfTest(bdg_engine* e, int frame, float) {
  using namespace aiperftest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !m->assets) return;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("ai perf test: {} {}: {}", name, target, err);
  };
  auto object = [&](const std::string& id, const std::string& position, const std::string& scale, const char* mesh, bool collider) {
    run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
    run("set", id, std::format(R"({{"path":"Transform.position","value":[{}]}})", position));
    run("set", id, std::format(R"({{"path":"Transform.scale","value":[{}]}})", scale));
    if (mesh) run("addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"{}","material":"bdg:Grid"}}}})", mesh));
    if (collider) run("addcomp", id, R"({"type":"Collider","value":{}})");
  };
  if (frame == 2) {
    times.clear();
    const std::filesystem::path root = bdg::PathU8(e->assets.Root());
    for (int k = 0; k < 4; ++k) { // four patrol routes across the map
      const char* a[] = {"-24,0,-24", "24,0,-24", "-24,0,0", "0,0,-24"};
      const char* b[] = {"24,0,24", "-24,0,24", "24,0,0", "0,0,24"};
      std::ofstream(root / std::format("Guard{}.btree", k), std::ios::binary)
          << std::format(R"({{"v":1,"keys":{{"target":{{"type":"object"}},"seen":{{"type":"bool"}},"lastKnown":{{"type":"vec3"}}}}}}
{{"id":"root","type":"Selector"}}
{{"id":"fight","type":"Sequence","parent":"root","if":[{{"type":"Blackboard","key":"seen","op":"set","abort":"both"}}],"services":[{{"type":"Distance","key":"target","interval":0.2}}]}}
{{"id":"chase","type":"MoveTo","parent":"fight","key":"target","acceptance":2}}
{{"id":"face","type":"FaceTarget","parent":"fight","key":"target"}}
{{"id":"rest","type":"Wait","parent":"fight","seconds":0.5}}
{{"id":"search","type":"Sequence","parent":"root","if":[{{"type":"Blackboard","key":"lastKnown","op":"set","abort":"both"}}]}}
{{"id":"go","type":"MoveTo","parent":"search","key":"lastKnown","acceptance":1}}
{{"id":"look","type":"Wait","parent":"search","seconds":0.5}}
{{"id":"patrol","type":"Sequence","parent":"root"}}
{{"id":"a","type":"MoveTo","parent":"patrol","position":[{}],"acceptance":3}}
{{"id":"b","type":"MoveTo","parent":"patrol","position":[{}],"acceptance":3}}
)",
                         a[k], b[k]);
    }
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Basic3D);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots()))
      if (m->scene.Find(id)->Find("MeshRenderer")) run("del", id, "{}");
    object("floor", "0,-0.5,0", "60,1,60", "Cube", true);
    for (int i = 0; i < 8; ++i)
      object(std::format("wall{}", i), std::format("{},1.5,{}", -18 + 12 * (i % 4), i < 4 ? -10 : 10), i % 2 ? "8,3,0.6" : "0.6,3,8", "Cube", true);
    object("surface", "0,0,0", "1,1,1", nullptr, false);
    run("addcomp", "surface", R"({"type":"NavSurface","value":{"showMesh":false}})");
    object("Player", "10,1,0", "0.8,2,0.8", "Cylinder", true);
    for (int i = 0; i < 50; ++i) {
      const std::string id = std::format("enemy{:02}", i);
      object(id, std::format("{},1,{}", -22.5 + 5 * (i % 10), -20 + 9 * (i / 10)), "0.8,2,0.8", "Cylinder", false);
      run("addcomp", id, R"({"type":"NavAgent","value":{}})");
      run("addcomp", id, R"({"type":"AIPerception","value":{}})");
      run("addcomp", id, std::format(R"({{"type":"BehaviorTree","value":{{"tree":"Guard{}.btree"}}}})", i % 4));
    }
    m->ClearSelection();
  }
  if (frame == 8) {
    TogglePlay(e);
    e->play.SetPaused(true);
    started = frame;
  }
  if (!started || !e->play.Playing()) return;
  const int f = frame - started;
  { // the player goes round a circle of 16 m, a lap in 20 s
    const float t = f / 60.f * 0.314f;
    if (bdg::SceneObject* p = m->scene.Find("Player"))
      if (bdg::Component* c = p->Find("Transform")) static_cast<bdg::Transform*>(c->data)->position = {16 * std::cos(t), 1, 16 * std::sin(t)};
  }
  e->play.Step();
  if (f > 2) times.push_back(e->play.AiMs()); // Step runs the frame in the next Tick: the value is the last one's
  if (f % 60 == 0)
    for (int i = 0; i < 50; ++i) {
      const std::string id = std::format("enemy{:02}", i);
      const glm::vec3 p(m->scene.WorldMatrix(id)[3]);
      if (f > 0) moved += glm::distance(p, last[i]);
      last[i] = p;
      if (const bdg::SceneObject* o = m->scene.Find(id))
        if (const bdg::Component* c = const_cast<bdg::SceneObject*>(o)->Find("AIPerception"))
          seeing += static_cast<const bdg::AIPerception*>(c->data)->canSee ? 1 : 0;
    }
  if (times.size() >= 1200) {
    std::vector<float> sorted = times;
    std::sort(sorted.begin(), sorted.end());
    double total = 0;
    for (float t : sorted) total += t;
    const double mean = total / sorted.size();
    TogglePlay(e);
    bdg::LogInfo("ai perf test: enemies=50 frames={} avg={:.3f}ms p95={:.3f}ms p99={:.3f}ms max={:.3f}ms walked={:.0f}m sightings={:.0f} under2ms={}",
                 sorted.size(), mean, sorted[sorted.size() * 95 / 100], sorted[sorted.size() * 99 / 100], sorted.back(), moved, seeing,
                 mean < 2.0 ? 1 : 0);
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_AIPERF_TEST", InjectAiPerfTest, nullptr)

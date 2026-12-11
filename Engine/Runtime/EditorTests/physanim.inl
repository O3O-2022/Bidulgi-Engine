// Scripted editor check: physics-driven animation (lane C, queue 7-1b): foot placement on a slope, a ragdoll that a
// script turns on in Play, spring bones. Included by Engine.cpp after animation.inl (TogglePlay, iktest helpers).
//
// BDG_PHYSANIM_TEST=1, BDG_ASSETS = a project's Assets folder. The generated humanoid three times on physics ground:
// "slope" stands on a 12 degree side slope with AnimatorIK (feet on the ground, turned to the slope); "doll" has a
// Ragdoll and a Lua behaviour that calls Ragdoll.Enable(self.gameObject) after 0.3 s; "tail" has SpringBones on its
// left arm and slides 1.2 m sideways, then stops. Played in 1/60 s steps for 3 s. Checks: both feet on the slope
// (their distance to the surface = the rest foot height) and tilted with it; the doll's per-bone setup written through
// the bus (hands off: two bodies fewer); the ragdoll blended in, fell and settled (head low, bodies slow); the spring
// bones swung behind the slide and settled.
namespace physanimtest {
std::string feet = "-", tilt = "-", ragdoll = "-", settle = "-", spring = "-", springSettle = "-", setup = "-";
int playFrame = -1;
float springPeak = 0;
} // namespace physanimtest
void InjectPhysAnimTest(bdg_engine* e, int frame, float) {
  namespace fs = std::filesystem;
  using namespace physanimtest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->sceneView) return;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("physanim test: {} {}: {}", name, target, err);
  };
  const fs::path root = bdg::PathU8(e->assets.Root());
  constexpr float kSlope = 12.f;
  if (frame == 2) {
    std::error_code ec;
    fs::create_directories(root / "Models", ec);
    fs::create_directories(root / "Anim", ec);
    std::ofstream(root / "Models" / "Hero.gltf", std::ios::binary) << bdg::MakeHumanoidGltf();
    std::ofstream(root / "Anim" / "Hero.animgraph", std::ios::binary) << bdg::HumanoidAnimGraph();
    std::ofstream(root / "Die.lua", std::ios::binary)
        << "return Behaviour {\n  t = 0,\n  Update = function(self, dt)\n    self.t = self.t + dt\n"
           "    if self.t > 0.3 and not self.dead then self.dead = true; Ragdoll.Enable(self.gameObject) end\n  end,\n}\n";
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) run("del", id, "{}");
    run("add", "", R"({"id":"ground","name":"Ground"})");
    run("set", "ground", R"({"path":"Transform.position","value":[0,-0.5,0]})");
    run("set", "ground", R"({"path":"Transform.scale","value":[30,1,30]})");
    run("addcomp", "ground", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"bdg:Grid"}})");
    run("addcomp", "ground", R"({"type":"Collider","value":{"shape":"Box"}})");
    run("add", "", R"({"id":"ramp","name":"Slope"})");
    run("set", "ramp", R"({"path":"Transform.position","value":[0,0,0]})");
    run("set", "ramp", std::format(R"({{"path":"Transform.rotation","value":[0,0,{}]}})", kSlope));
    run("set", "ramp", R"({"path":"Transform.scale","value":[2.5,0.2,2]})");
    run("addcomp", "ramp", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_Steel"}})");
    run("addcomp", "ramp", R"({"type":"Collider","value":{"shape":"Box"}})");
    const float top = 0.1f / std::cos(glm::radians(kSlope)); // the slope's surface over its centre
    const std::string heroes[3][2] = {{"slope", std::format("0,{},0", top)}, {"doll", "-2.4,0,0.5"}, {"tail", "2.2,0,0"}};
    for (const auto& h : heroes) {
      run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", h[0], h[0]));
      run("set", h[0], std::format(R"({{"path":"Transform.position","value":[{}]}})", h[1]));
      run("addcomp", h[0], R"({"type":"MeshRenderer","value":{"mesh":"Models/Hero.gltf"}})");
      run("addcomp", h[0], R"({"type":"Animator","value":{"graph":"Anim/Hero.animgraph"}})");
    }
    run("addcomp", "slope", R"({"type":"AnimatorIK","value":{"footIK":true,"alignFeet":true}})");
    run("addcomp", "doll", R"({"type":"Ragdoll","value":{"blendTime":0.15}})");
    run("addcomp", "doll", R"({"type":"LuaBehaviour","value":{"script":"Die.lua"}})");
    run("addcomp", "tail", R"({"type":"SpringBones","value":{"chains":[{"root":"LeftUpperArm","length":3,"stiffness":40,"damping":4,"gravity":0.2}]}})");
    run("add", "", R"({"id":"pacam","name":"Camera"})");
    run("set", "pacam", R"({"path":"Transform.position","value":[0,1.5,5.2]})");
    run("set", "pacam", R"({"path":"Transform.rotation","value":[-10,0,0]})");
    run("addcomp", "pacam", R"({"type":"Camera","value":{}})");
    run("add", "", R"({"id":"pasun","name":"Sun"})");
    run("set", "pasun", R"({"path":"Transform.rotation","value":[-50,30,0]})");
    run("addcomp", "pasun", R"({"type":"Light","value":{"type":"Directional","intensity":3}})");
    m->Select("slope");
  }
  if (frame == 3) { // the per-bone setup through the bus (what the animation editor's Ragdoll section writes): hands off
    std::shared_ptr<const bdg::SkinnedModelData> d = bdg::SkinnedModel(&e->assets, "Models/Hero.gltf");
    if (d) {
      bdg::Ragdoll gen;
      bdg::GenerateRagdollSetup(d->skeleton, gen);
      std::string v = "[";
      for (size_t i = 0; i < gen.bones.size(); ++i)
        v += std::format(R"({}{{"bone":"{}","enabled":{},"radius":{},"swing":{},"twist":{}}})", i ? "," : "", gen.bones[i].bone,
                         gen.bones[i].bone.ends_with("Hand") ? "false" : "true", gen.bones[i].radius, gen.bones[i].swing, gen.bones[i].twist);
      run("set", "doll", R"({"path":"Ragdoll.bones","value":)" + v + "]}");
      const auto* rag = static_cast<const bdg::Ragdoll*>(m->scene.Find("doll")->Find("Ragdoll")->data);
      setup = rag->bones.size() == gen.bones.size() && !rag->bones.empty() && !rag->bones[0].bone.empty() ? "1" : std::format("0({}/{})", rag->bones.size(), gen.bones.size());
    }
  }
  if (frame == 4) {
    TogglePlay(e);
    e->play.SetPaused(true); // stepped: 1/60 s of game time per frame
    playFrame = frame;
    springPeak = 0;
  }
  if (playFrame < 0 || frame <= playFrame || !e->play.Playing()) return;
  auto comp = [&](const char* id, const char* type) -> void* {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* c = o ? o->Find(type) : nullptr;
    return c ? c->data : nullptr;
  };
  const int step = frame - playFrame;
  if (step < 180) { // 3 s
    if (step >= 20 && step < 50) // the tail hero slides 1.2 m sideways in 0.5 s, then stops
      if (auto* t = static_cast<bdg::Transform*>(comp("tail", "Transform"))) t->position.x -= 0.04f;
    if (const auto* sb = static_cast<const bdg::SpringBones*>(comp("tail", "SpringBones"))) springPeak = std::max(springPeak, sb->liveOffset);
    e->play.Step();
    return;
  }
  const bdg::AnimationSystem& anim = e->play.Animation();
  std::shared_ptr<const bdg::SkinnedModelData> keep = bdg::SkinnedModel(&e->assets, "Models/Hero.gltf");
  const auto* ik = static_cast<const bdg::AnimatorIK*>(comp("slope", "AnimatorIK"));
  const bdg::AnimationSystem::Pose* sp = anim.PoseOf("slope");
  if (keep && ik && sp) {
    const bdg::Skeleton& sk = keep->skeleton;
    // the slope's top plane, and each foot's height over it (the rest foot height when it stands on it)
    const glm::mat4 rw = m->scene.WorldMatrix("ramp"), hw = m->scene.WorldMatrix("slope");
    const glm::vec3 n = glm::normalize(glm::vec3(rw * glm::vec4(0, 1, 0, 0))), p0 = glm::vec3(rw * glm::vec4(0, 0.5f, 0, 1));
    float err = 0;
    std::string heights;
    for (const char* f : {"LeftFoot", "RightFoot"}) {
      const int j = sk.Find(f);
      bdg::LocalPose rest;
      bdg::RestPose(sk, rest);
      std::vector<glm::mat4> rm;
      bdg::PoseToModel(sk, rest, rm);
      const float want = rm[j][3].y;
      const float h = glm::dot(glm::vec3(hw * sp->model[j][3]) - p0, n);
      err = std::max(err, std::fabs(h - want));
      heights += std::format(" {:.3f}/{:.3f}", h, want);
    }
    feet = err < 0.025f ? "1" : "0(" + heights + ")";
    tilt = std::fabs(ik->liveLeftTilt - kSlope) < 2.5f && std::fabs(ik->liveRightTilt - kSlope) < 2.5f
               ? "1"
               : std::format("0({:.1f} {:.1f})", ik->liveLeftTilt, ik->liveRightTilt);
    const auto* rag = static_cast<const bdg::Ragdoll*>(comp("doll", "Ragdoll"));
    const bdg::AnimationSystem::Pose* dp = anim.PoseOf("doll");
    const float head = dp ? dp->model[sk.Find("Head")][3].y : 9.f;
    if (setup == "1" && rag && rag->liveBodies != (int)rag->bones.size() - 2) setup = std::format("0(bodies {} of {})", rag->liveBodies, rag->bones.size());
    ragdoll = rag && rag->liveWeight > 0.99f && rag->liveBodies > 8 && head < 0.6f && anim.RagdollActive("doll")
                  ? "1"
                  : std::format("0(w {:.2f} bodies {} head {:.2f})", rag ? rag->liveWeight : -1.f, rag ? rag->liveBodies : -1, head);
    settle = rag && rag->liveSpeed < 0.25f ? "1" : std::format("0({:.2f} m/s)", rag ? rag->liveSpeed : -1.f);
    const auto* sb = static_cast<const bdg::SpringBones*>(comp("tail", "SpringBones"));
    spring = springPeak > 0.04f ? "1" : std::format("0(peak {:.3f})", springPeak);
    springSettle = sb && sb->liveSpeed < 0.3f && sb->liveOffset < springPeak * 0.5f
                       ? "1"
                       : std::format("0(speed {:.2f} offset {:.3f})", sb ? sb->liveSpeed : -1.f, sb ? sb->liveOffset : -1.f);
    bdg::LogInfo("physanim test: feet{} tilt {:.1f}/{:.1f} ragdoll head {:.2f} speed {:.2f} spring peak {:.3f} now {:.3f} ({:.2f} m/s)", heights,
                 ik->liveLeftTilt, ik->liveRightTilt, head, rag ? rag->liveSpeed : -1.f, springPeak, sb ? sb->liveOffset : -1.f,
                 sb ? sb->liveSpeed : -1.f);
  }
  if (frame > 0) e->quitNow = true; // the screenshot (BDG_SCREENSHOT) is this frame, still in Play
  playFrame = -1;
}
void ReportPhysAnimTest(bdg_engine*) {
  using namespace physanimtest;
  bdg::LogInfo("physanim test: feet={} tilt={} setup={} ragdoll={} settle={} spring={} springsettle={}", feet, tilt, setup, ragdoll, settle, spring,
               springSettle);
}
BDG_EDITOR_TEST("BDG_PHYSANIM_TEST", InjectPhysAnimTest, ReportPhysAnimTest)

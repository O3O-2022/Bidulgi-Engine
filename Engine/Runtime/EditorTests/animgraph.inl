// Scripted editor checks: the Anim Graph editor (queue 7-1). Included by Engine.cpp after sequencer.inl.
// New checks: register with BDG_EDITOR_TEST (EditorTests/Registry.h).

// BDG_ANIMGRAPH_TEST=1, BDG_ASSETS = a project's Assets folder. In the Animation workspace: the asset menu's
// "새 애님 그래프 만들기" (the hero's Animator gets it), double-click the State Machine node, right-click the canvas
// twice -> "상태 추가" (renamed Walk / Run), drag from Idle's rim to Walk for a transition, rules Speed > 0.5 (0.25 s),
// Walk -> Run on Speed > 3 (0.2 s), Run -> Idle on the Stop trigger (0.3 s, eased). Play (stepped): Speed 1 -> Walk
// with the blend weight growing 1/0.25 per second, the canvas shows the running state; Speed 4 -> Run; Stop -> Idle
// and the trigger is used up. BDG_ANIMGRAPH_SHOT=1 holds during the Run -> Idle blend for a screenshot.
namespace agtest {
std::string create = "-", open = "-", states = "-", link = "-", fit = "-", walk = "-", blend = "-", running = "-", trigger = "-", debug = "-";
int phase = 0, phaseFrame = 0, sub = 0, fadeFrames = 0;
float fadeErr = 0;
}
void InjectAnimGraphTest(bdg_engine* e, int frame, float scale) {
  namespace fs = std::filesystem;
  using namespace agtest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->editor) return;
  bdg::AnimGraphEditor& ag = e->animGraph;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("animgraph test: {} {}: {}", name, target, err);
  };
  auto ev = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent(bdg::InputEvent{type, x * scale, y * scale, button}); };
  auto click = [&](float x, float y, int button = 1) {
    ev(T::MouseMove, x, y);
    ev(T::MouseDown, x, y, button);
    ev(T::MouseUp, x, y, button);
  };
  auto clickMenu = [&](const std::string& label) {
    const auto& items = e->editor->Menu();
    for (size_t i = 0; i < items.size(); ++i) {
      float mx, my, mw, mh;
      if (items[i].label == label && e->editor->MenuItemRect(i, mx, my, mw, mh)) {
        click(mx + mw * 0.5f, my + mh * 0.5f);
        return true;
      }
    }
    bdg::LogWarn("animgraph test: no menu item \"{}\" ({} items)", label, items.size());
    return false;
  };
  auto next = [&] { ++phase; phaseFrame = frame; sub = 0; };
  static const int shot = std::getenv("BDG_ANIMGRAPH_SHOT") ? std::atoi(std::getenv("BDG_ANIMGRAPH_SHOT")) : 0;
  bdg::Animator* anim = nullptr;
  if (bdg::SceneObject* o = m->scene.Find("hero"))
    if (bdg::Component* c = o->Find("Animator")) anim = static_cast<bdg::Animator*>(c->data);
  const bdg::AnimationSystem* sys = bdg::AnimationSystem::Active();
  const bdg::AnimatorRuntime* rt = sys ? sys->RuntimeOf("hero", 0) : nullptr;
  if (frame == 2) {
    const fs::path root = bdg::PathU8(e->assets.Root());
    std::error_code ec;
    fs::create_directories(root / "Models", ec);
    fs::remove(root / "Anim" / "Hero.animgraph", ec); // a rerun starts clean
    std::ofstream(root / "Models" / "Hero.gltf", std::ios::binary) << bdg::MakeHumanoidGltf();
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) run("del", id, "{}");
    run("add", "", R"({"id":"ground","name":"Ground"})");
    run("set", "ground", R"({"path":"Transform.position","value":[0,-0.5,0]})");
    run("set", "ground", R"({"path":"Transform.scale","value":[10,1,10]})");
    run("addcomp", "ground", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"bdg:Grid"}})");
    run("add", "", R"({"id":"hero","name":"Hero"})");
    run("addcomp", "hero", R"({"type":"MeshRenderer","value":{"mesh":"Models/Hero.gltf"}})");
    run("addcomp", "hero", R"({"type":"Animator"})");
    m->Select("hero");
    phase = 1;
    phaseFrame = frame;
    return;
  }
  if (shot == 1 && phase == 8) return;
  const int since = frame - phaseFrame;
  float x = 0, y = 0, x2 = 0, y2 = 0;
  switch (phase) {
    case 1: // the Animation workspace; its asset menu -> 새 애님 그래프 만들기
      if (since == 1)
        if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 2;
      if (since == 4)
        if (bdg::Widget* d = e->editor->Find("dock"); d && d->dock) d->dock->SelectPanel("anim.graph"); // the Anim Graph tab
      if (since == 6 && ag.ControlCenter("graph", x, y)) click(x, y);
      if (since == 8) {
        clickMenu("새 애님 그래프 만들기");
        next();
      }
      break;
    case 2: // the graph is the hero's; double-click its State Machine node
      if (since == 3) {
        create = !ag.path.empty() && anim && anim->graph == ag.path && ag.Shown() ? "1" : "0";
        if (ag.NodeCenter(0, x, y)) {
          click(x, y);
          click(x, y);
        }
      }
      if (since == 5) {
        open = ag.machine == 0 ? "1" : "0";
        next();
      }
      break;
    case 3: // two states from the canvas menu
      if (since == 1) ag.zoom = 0.6f, ag.panX = 40, ag.panY = 40; // zoomed out (a wheel turn): room to the right of Idle
      if (since == 2 || since == 6) { // right-click two empty spots of the canvas (right of the Idle state)
        float cx, cy, cw, ch;
        if (ag.CanvasRect(cx, cy, cw, ch)) click(cx + cw * 0.8f, cy + ch * (since == 2 ? 0.3f : 0.75f), 3);
      }
      if (since == 4 || since == 8) clickMenu("상태 추가");
      if (since == 10) {
        auto d = ag.Doc();
        states = d && !d->machines.empty() && d->machines[0].states.size() == 3 ? "1" : "0";
        if (states == "1") {
          bdg::AnimGraphDef::State s1 = d->machines[0].states[1], s2 = d->machines[0].states[2];
          s1.name = "Walk", s1.clip = "Walk";
          s2.name = "Run", s2.clip = "Run";
          ag.EditState(*m, 1, s1);
          ag.EditState(*m, 2, s2);
        }
        ag.FitView(); // F: all three in view
        next();
      }
      break;
    case 4: // drag from Idle's rim to Walk: a transition
      if (since == 2 && ag.StateRim(0, x, y) && ag.StateCenter(1, x2, y2)) {
        ev(T::MouseMove, x, y);
        ev(T::MouseDown, x, y, 1);
        for (int k = 1; k <= 4; ++k) ev(T::MouseMove, x + (x2 - x) * k / 4, y + (y2 - y) * k / 4);
        ev(T::MouseUp, x2, y2, 1);
      }
      if (since == 4) {
        auto d = ag.Doc();
        link = d && !d->machines.empty() && d->machines[0].transitions.size() == 1 && d->machines[0].transitions[0].from == 0 && d->machines[0].transitions[0].to == 1 ? "1" : "0";
        bdg::AnimGraphDef::Transition t;
        if (d && !d->machines.empty() && !d->machines[0].transitions.empty()) {
          t = d->machines[0].transitions[0];
          t.when = "Speed > 0.5", t.blend = 0.25f;
          ag.EditTransition(*m, 0, t);
        }
        ag.AddParam(*m, "Stop", bdg::AnimGraphDef::VarType::Trigger);
        const int wr = ag.AddTransition(*m, 1, 2);
        if (wr >= 0) {
          bdg::AnimGraphDef::Transition t2 = ag.Doc()->machines[0].transitions[wr];
          t2.when = "Speed > 3", t2.blend = 0.2f;
          ag.EditTransition(*m, wr, t2);
        }
        const int ri = ag.AddTransition(*m, 2, 0);
        if (ri >= 0) {
          bdg::AnimGraphDef::Transition t3 = ag.Doc()->machines[0].transitions[ri];
          t3.when = "Stop", t3.blend = 0.3f, t3.ease = true;
          ag.EditTransition(*m, ri, t3);
        }
        std::string why;
        fit = ag.Fits(&why) ? "1" : "0";
        if (fit == "0") bdg::LogWarn("animgraph test: does not fit: {}", why);
        next();
      }
      break;
    case 5: // play, stepped
      if (since == 2) {
        ag.FitView();
        TogglePlay(e);
        e->play.SetPaused(true);
        if (bdg::Widget* d = e->editor->Find("dock"); d && d->dock) d->dock->SelectPanel("anim.graph"); // watch the graph while playing
        next();
      }
      break;
    case 6: { // Speed 1 -> Walk, the blend over 0.25 s
      e->play.Step();
      if (since == 3 && anim) anim->SetFloat("Speed", 1.f);
      if (!rt) break;
      if (rt->Fading() && rt->StateName() == "Walk") {
        // after n updates of 1/60 s the weight is n / 60 / 0.25 (the first update starts it at 0)
        fadeErr = std::max(fadeErr, std::fabs(rt->FadeWeight() - fadeFrames / 60.f / 0.25f));
        ++fadeFrames;
        if (ag.DebugState() == "Walk") debug = "1";
      } else if (fadeFrames > 0 && rt->StateName() == "Walk") {
        walk = "1";
        blend = fadeFrames >= 14 && fadeFrames <= 17 && fadeErr < 0.08f ? "1" : "0";
        if (blend == "0") bdg::LogWarn("animgraph test: blend over {} frames, worst error {:.3f}", fadeFrames, fadeErr);
        if (debug != "1") debug = "0";
        anim->SetFloat("Speed", 4.f);
        next();
      } else if (since > 90) next();
      break;
    }
    case 7: // Speed 4 -> Run, then the Stop trigger -> Idle
      e->play.Step();
      if (!rt) break;
      if (sub == 0 && rt->StateName() == "Run" && !rt->Fading()) {
        running = "1";
        anim->SetFloat("Speed", 0.f); // standing still: Idle stays
        anim->SetTrigger("Stop");
        sub = 1;
        phaseFrame = frame;
      } else if (sub == 1 && frame - phaseFrame == 6) next(); // mid-blend: the screenshot holds here
      else if (since > 90 && sub == 0) next();
      break;
    case 8:
      e->play.Step();
      if (rt && rt->StateName() == "Idle" && !rt->Fading()) {
        trigger = rt->Get("Stop") == 0.f ? "1" : "0";
        TogglePlay(e);
        next();
      } else if (since > 90) {
        bdg::LogWarn("animgraph test: after Stop the state is {} (fading {}), Stop = {}", rt ? rt->StateName() : std::string("-"), rt && rt->Fading(), rt ? rt->Get("Stop") : -1.f);
        TogglePlay(e);
        next();
      }
      break;
    default: break;
  }
}
void ReportAnimGraphTest(bdg_engine*) {
  using namespace agtest;
  bdg::LogInfo("animgraph test: create={} open={} states={} link={} fit={} walk={} blend={} run={} trigger={} debug={}", create, open, states, link, fit, walk,
               blend, running, trigger, debug);
}
BDG_EDITOR_TEST("BDG_ANIMGRAPH_TEST", InjectAnimGraphTest, ReportAnimGraphTest)

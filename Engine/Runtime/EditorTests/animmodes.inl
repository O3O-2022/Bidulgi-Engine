// Scripted editor checks: the Animation editor's four modes (lane C, the Unreal-like structure). Included by Engine.cpp
// after animgraph.inl. New checks: register with BDG_EDITOR_TEST (EditorTests/Registry.h).

// BDG_ANIMMODES_TEST=1, BDG_ASSETS = a project's Assets folder. The Animation workspace on a generated humanoid: each mode
// (스켈레톤, 애니메이션, 몽타주, 애님 그래프) shows only its panels (the dock layout holds exactly them), nothing in the
// toolbars, the timeline header or the lists is clipped (Fits), a click on a clip in Assets opens it, a new montage switches
// to 몽타주, and in 애님 그래프 the preview runs the graph: a variable value set in Details (Speed) moves its state machine
// to Run, "내 그래프" lists the machines and the variables.
namespace animmodestest {
std::string skeleton = "-", animation = "-", montage = "-", graph = "-", assets = "-", preview = "-", mine = "-", chips = "-", overlap = "-", arranged = "-", pushed = "-";
int phase = 0, phaseFrame = 0, sub = 0;
std::string graphPath;
bool selected = false; // the Speed variable was picked in "내 그래프" (Details shows it)
}
void InjectAnimModesTest(bdg_engine* e, int frame, float scale) {
  namespace fs = std::filesystem;
  using namespace animmodestest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->sceneView || !e->editor) return;
  bdg::AnimEditor& ed = e->animEditor;
  bdg::AnimGraphEditor& ag = e->animGraph;
  using Mode = bdg::AnimEditor::Mode;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("animmodes test: {} {}: {}", name, target, err);
  };
  auto ev = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent(bdg::InputEvent{type, x * scale, y * scale, button}); };
  auto click = [&](float x, float y) {
    ev(T::MouseMove, x, y);
    ev(T::MouseDown, x, y, 1);
    ev(T::MouseUp, x, y, 1);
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
    return false;
  };
  auto next = [&] { ++phase; phaseFrame = frame; sub = 0; };
  auto has = [&](const char* panel) {
    const bdg::Widget* dw = e->editor->Find("dock");
    return dw && dw->dock && dw->dock->FindLeaf(panel) >= 0;
  };
  // the panels of the layout shown now are exactly the mode's
  auto layoutIs = [&](bool bones, bool timeline, bool assetsP, bool mineP, bool canvas) {
    return has("anim.details") && has("scene") && has("anim.skeleton") == bones && has("anim.timeline") == timeline && has("anim.assets") == assetsP &&
           has("anim.mygraph") == mineP && has("anim.graph") == canvas;
  };
  auto fits = [&](const char* what) {
    std::string why;
    bool ok = ed.Fits(&why);
    if (ok && ed.workMode == Mode::Graph) ok = ag.Fits(&why);
    if (!ok) bdg::LogWarn("animmodes test: {} does not fit: {}", what, why);
    return ok;
  };
  if (frame == 2) {
    const fs::path root = bdg::PathU8(e->assets.Root());
    std::error_code ec;
    fs::create_directories(root / "Models", ec);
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
    run("addcomp", "hero", R"({"type":"Animator","value":{"clip":"Idle"}})");
    m->Select("hero");
    phase = 1;
    phaseFrame = frame;
    return;
  }
  static const int shot = std::getenv("BDG_ANIMMODES_SHOT") ? std::atoi(std::getenv("BDG_ANIMMODES_SHOT")) : 0; // hold on that mode (1 스켈레톤, 4 애니메이션, 2 몽타주, 3 애님 그래프, 5 포즈 그래프, 6 겹침, 7 정렬 뒤, 8 겹치게 추가한 뒤) for a picture
  const int since = frame - phaseFrame;
  float x = 0, y = 0;
  switch (phase) {
    case 1: // the Animation workspace, Skeleton mode: bones | view | Details
      if (since == 1)
        if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 2;
      if (since == 6) ed.SetMode(Mode::Skeleton);
      if (since == 7) ed.SelectBone("Head");
      if (since == 14) {
        skeleton = layoutIs(true, false, false, false, false) && fits("skeleton") && ed.workMode == Mode::Skeleton ? "1" : "0";
        if (skeleton == "0") bdg::LogWarn("animmodes test: skeleton layout wrong (bones {} timeline {} assets {})", has("anim.skeleton"), has("anim.timeline"), has("anim.assets"));
        if (shot == 1) return;
        next();
      }
      break;
    case 2: // Animation mode through the mode switch (chips, or the dropdown when narrow): bones | view over Timeline | Details over Assets
      if (since == 1) {
        if (ed.ControlCenter("mode.animation", x, y)) click(x, y), chips = "1";
        else if (ed.ControlCenter("modes", x, y)) click(x, y), chips = "1", sub = 1;
        else chips = "0";
      }
      if (since == 3 && sub == 1) clickMenu("애니메이션");
      if (since == 12) {
        animation = ed.workMode == Mode::Animation && layoutIs(true, true, true, false, false) && fits("animation") ? "1" : "0";
        if (animation == "0") bdg::LogWarn("animmodes test: animation layout wrong (mode {})", (int)ed.workMode);
        if (shot == 4) return;
        next();
      }
      break;
    case 3: // a click on a clip in Assets opens it; a new montage switches to 몽타주
      if (since == 2) {
        const std::vector<std::string> clips = ed.Clips();
        const std::string pick = clips.size() > 1 ? clips[1] : (clips.empty() ? std::string() : clips[0]);
        if (!pick.empty() && ed.AssetCenter(pick, 0, x, y)) click(x, y), sub = 1;
        else bdg::LogWarn("animmodes test: no Assets row for clip '{}'", pick);
      }
      if (since == 6) {
        const std::vector<std::string> clips = ed.Clips();
        assets = sub == 1 && clips.size() > 1 && ed.clip == clips[1] && ed.workMode == Mode::Animation && ed.montage.empty() ? "1" : "0";
        ed.NewMontage(*m);
      }
      if (since == 12) {
        montage = ed.workMode == Mode::Montage && !ed.montage.empty() && layoutIs(true, true, true, false, false) && fits("montage") ? "1" : "0";
        if (montage == "0") bdg::LogWarn("animmodes test: montage mode {} path '{}' layout bones {} timeline {} assets {}", (int)ed.workMode, ed.montage, has("anim.skeleton"), has("anim.timeline"), has("anim.assets"));
        if (shot == 2) return;
        next();
      }
      break;
    case 4: // a graph: one variable, a second state and the rule (Speed > 0.5); Graph mode from the switch
      if (since == 1) {
        graphPath = ag.NewGraph(*m, "hero");
        ag.OpenMachine(0);
        ag.AddParam(*m, "Speed", bdg::AnimGraphDef::VarType::Float);
        const int run2 = ag.AddState(*m, "Run", 320, 120);
        const int tr = ag.AddTransition(*m, 0, run2);
        if (tr >= 0) {
          bdg::AnimGraphDef::Transition t = ag.Doc()->machines[0].transitions[tr];
          t.when = "Speed > 0.5", t.blend = 0.1f;
          ag.EditTransition(*m, tr, t);
        }
        ag.OpenMachine(-1);
        // the longest node titles and the wires between them: Slot -> Output Pose, Layered Blend per Bone (nothing is cut)
        using Op = bdg::AnimGraphDef::PoseNode::Op;
        const int lay = ag.AddNode(*m, Op::Layered, 260.f, 140.f);
        const int slot = ag.AddNode(*m, Op::Slot, 520.f, 140.f);
        ag.Connect(*m, 0, lay, 0);
        ag.Connect(*m, lay, slot, 0);
        if (auto d = ag.Doc()) ag.Connect(*m, slot, d->OutputNode(), 0);
      }
      if (since == 3) {
        if (ed.ControlCenter("mode.graph", x, y)) click(x, y);
        else if (ed.ControlCenter("modes", x, y)) click(x, y), sub = 1;
      }
      if (since == 5 && sub == 1) clickMenu("애님 그래프");
      if (since == 14) {
        graph = ed.workMode == Mode::Graph && layoutIs(false, false, false, true, true) && fits("graph") && ag.Shown() ? "1" : "0";
        if (graph == "0") bdg::LogWarn("animmodes test: graph layout wrong (mode {} canvas {} mine {})", (int)ed.workMode, has("anim.graph"), has("anim.mygraph"));
        float mx, my;
        const bool rows = ag.MineCenter("Speed", mx, my, false) && ag.MineCenter("Locomotion", mx, my, false) && ag.MineCenter("+var", mx, my, false) && ag.MineCenter("+machine", mx, my, false);
        mine = rows ? "1" : "0";
        if (!rows) bdg::LogWarn("animmodes test: 내 그래프 lacks its rows");
        next(); // (a small window shows only part of the list: the next phase scrolls to the variable)
      }
      break;
    case 5: // pick the variable (scrolling the list when the window is small), then the preview runs the graph
      if (sub == 0) { // 0: pick Speed in "내 그래프"
        if (ag.sel == bdg::AnimGraphEditor::Sel::Var && ag.varName == "Speed") selected = true, sub = 1, phaseFrame = frame;
        else if (since % 3 == 1) {
          float vx, vy, rx, ry, rw, rh;
          if (ag.MineCenter("Speed", vx, vy)) click(vx, vy);
          else if (ag.MineRect(rx, ry, rw, rh)) { // scroll the list down
            bdg::InputEvent wh{T::Wheel, (rx + rw * 0.5f) * scale, (ry + rh * 0.5f) * scale, 0};
            wh.wheel = -1;
            e->window.InjectEvent(wh);
          }
        }
        if (since > 60) bdg::LogWarn("animmodes test: the Speed variable could not be picked in 내 그래프"), sub = 1, phaseFrame = frame;
        break;
      }
      if (sub == 1 && since == 2) {
        ag.OpenMachine(0); // the canvas shows the machine: its running state is marked
        ag.preview["Speed"] = 2.f; // what Details' value field does
        sub = 2;
      }
      if (sub == 2) {
        const bdg::AnimationSystem* sys = ed.PreviewSystem();
        const bdg::AnimatorRuntime* rt = sys ? sys->RuntimeOf("hero", 0) : nullptr;
        // the transition into Run has begun (how long its blend takes depends on the frame rate of the run)
        if (rt && rt->StateName() == "Run" && ag.DebugState() == "Run" && ed.PoseModel().size() > 2) {
          preview = selected ? "1" : "0";
          sub = 3;
        } else if (since > 160) {
          const bdg::AnimatorRuntime* r2 = rt;
          bdg::LogWarn("animmodes test: the preview never reached Run (system {} state '{}' debug '{}' bones {})", sys != nullptr, r2 ? r2->StateName() : "", ag.DebugState(), ed.PoseModel().size());
          sub = 3;
        }
      }
      if (sub == 3) {
        if (shot == 3) return;
        if (shot == 5) { ag.OpenMachine(-1); return; } // the AnimGraph (pose graph) for a picture
        next();
        ag.OpenMachine(-1);
      }
      break;
    case 6: { // nodes over each other: a saved graph with one hides behind another fails Fits; 정렬 (Arrange) spreads them; adding pushes
      auto d = ag.Doc();
      const int out = d ? d->OutputNode() : -1;
      if (!d || out < 0) { next(); break; }
      if ((shot == 6 && since >= 5) || (shot == 7 && since >= 9) || (shot == 8 && since >= 13)) return; // pictures: overlapped, arranged, adding over the Output
      if (since == 1) { // Layered Blend per Bone onto the Output Pose (what the old picture showed)
        for (size_t i = 0; i < d->pose.size(); ++i)
          if (d->pose[i].op == bdg::AnimGraphDef::PoseNode::Op::Layered) {
            bdg::AnimGraphDef::PoseNode n = d->pose[i];
            n.x = d->pose[out].x + 10, n.y = d->pose[out].y + 5;
            ag.EditNode(*m, (int)i, n);
          }
      }
      if (since == 5) {
        std::string why;
        overlap = !ag.Fits(&why) && why.find("over each other") != std::string::npos ? "1" : "0";
        if (overlap == "0") bdg::LogWarn("animmodes test: overlapping nodes were not noticed ({})", why);
        if (ag.ControlCenter("arrange", x, y)) click(x, y); else ag.Arrange(*m);
      }
      if (since == 9) {
        std::string why;
        arranged = ag.Fits(&why) ? "1" : "0";
        if (arranged == "0") bdg::LogWarn("animmodes test: after 정렬: {}", why);
        // adding a node where another one is pushes it (and what follows) to the right: no overlap
        auto d2 = ag.Doc();
        if (d2) {
          const float ox = d2->pose[d2->OutputNode()].x, oy = d2->pose[d2->OutputNode()].y;
          ag.AddNode(*m, bdg::AnimGraphDef::PoseNode::Op::Slot, ox, oy);
        }
      }
      if (since == 13) {
        std::string why;
        pushed = ag.Fits(&why) ? "1" : "0";
        if (pushed == "0") bdg::LogWarn("animmodes test: after adding over the Output: {}", why);
        next();
      }
      break;
    }
    default: break;
  }
}
void ReportAnimModesTest(bdg_engine*) {
  using namespace animmodestest;
  bdg::LogInfo("animmodes test: skeleton={} chips={} animation={} assets={} montage={} graph={} mine={} preview={} overlap={} arranged={} pushed={}", skeleton, chips, animation, assets, montage, graph, mine, preview, overlap, arranged, pushed);
}
BDG_EDITOR_TEST("BDG_ANIMMODES_TEST", InjectAnimModesTest, ReportAnimModesTest)

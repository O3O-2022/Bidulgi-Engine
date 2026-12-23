// UX-2 the Problems tab (BDG_PROBLEMS_TEST=1, run in a project made by `bdg new <dir>` as the working folder, so the
// asset database is open). Three problems are made through the command bus: a lamp with a material that is not in the
// project, a second camera, a player with no collider. The tab must list them ("문제 3"); the lamp's row button fixes it,
// undo brings it back; "모두 고치기" fixes the two sure ones and leaves the two cameras (not sure). =before stops once the
// rows are up (the screenshot of the problems); =1 ends with the fixed scene. Run with --frames 240.
void InjectProblemsTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  static int stage = 0, found = 0, fixed = 0, undone = 0, fixAll = 0, tab = 0, waited = 0;
  const char* which = std::getenv("BDG_PROBLEMS_TEST");
  const bool beforeOnly = which && std::string(which) == "before";
  bdg::Widget* dw = e->editor->Find("dock");
  auto exec = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("problems test: {} {}: {}", name, target, err);
  };
  auto kinds = [&] {
    std::set<std::string> k;
    for (const bdg::Problem& p : e->problems.Problems()) k.insert(p.kind);
    return k;
  };
  auto material = [&]() -> std::string {
    bdg::SceneObject* o = m->scene.Find("ptlamp");
    const bdg::Component* c = o ? o->Find("MeshRenderer") : nullptr;
    return c ? static_cast<const bdg::MeshRenderer*>(c->data)->material : "(none)";
  };
  if (frame == 2) {
    if (dw && dw->dock) dw->dock->SelectPanel("problems");
    m->bus.BeginGroup("problems test", "ui");
    exec("add", "", R"({"name":"Lamp 02","id":"ptlamp"})");
    exec("addcomp", "ptlamp", R"({"type":"MeshRenderer","value":{"mesh":"Cylinder","material":"Brass_Missing"}})");
    exec("set", "ptlamp", R"({"path":"Transform.position","value":[2,0.5,0]})");
    exec("add", "", R"({"name":"Camera 02","id":"ptcam"})");
    exec("addcomp", "ptcam", R"({"type":"Camera"})");
    exec("add", "", R"({"name":"Player","id":"ptplayer"})");
    m->bus.EndGroup();
    stage = 1;
    return;
  }
  if (stage == 1) { // the watcher looks at the scene a few objects a frame
    if (dw && dw->dock) dw->dock->SelectPanel("problems");
    const auto k = kinds();
    if ((k.count("material") && k.count("camera") && k.count("collider")) || ++waited > 120) {
      found = k.count("material") && k.count("camera") && k.count("collider") && e->problems.Problems().size() == 3;
      tab = dw && dw->dock && dw->dock->titles["problems"] == "문제 3" && dw->dock->FindLeaf("problems") >= 0;
      stage = beforeOnly ? 9 : 2;
      if (beforeOnly) bdg::LogInfo("problems test: before found={} tab={}", found, tab);
    }
    return;
  }
  if (stage == 2) {
    const auto& ps = e->problems.Problems();
    for (size_t i = 0; i < ps.size(); ++i)
      if (ps[i].kind == "material" && ps[i].target == "ptlamp") { e->problems.FixAt(*m, i); break; }
    fixed = material().empty();
    m->bus.Undo();
    undone = material() == "Brass_Missing";
    waited = 0;
    stage = 3;
    return;
  }
  if (stage == 3) { // wait for the pass that sees the lamp again
    if (kinds().count("material") || ++waited > 120) {
      const size_t n = e->problems.FixAll(*m);
      bdg::SceneObject* p = m->scene.Find("ptplayer");
      bdg::SceneObject* cam = m->scene.Find("ptcam");
      fixAll = n == 2 && material().empty() && p && p->Find("Collider") && cam && cam->Find("Camera");
      waited = 0;
      stage = 4;
    }
    return;
  }
  if (stage == 4) {
    const auto k = kinds();
    if ((k.size() == 1 && k.count("camera")) || ++waited > 120) {
      fixAll = fixAll && k.size() == 1;
      bdg::LogInfo("problems test: found={} tab={} fixed={} undone={} fixall={} (pass {:.2f} ms, {} passes; {})", found, tab, fixed, undone,
                   fixAll, e->problems.watcher.lastMs, e->problems.watcher.runs, e->problems.Status());
      stage = 9;
    }
  }
}
BDG_EDITOR_TEST("BDG_PROBLEMS_TEST", InjectProblemsTest, nullptr)

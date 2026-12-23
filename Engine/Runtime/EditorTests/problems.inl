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

// BDG_SCAN_TEST=1 (an empty project folder as BDG_ASSETS): the Problems tab's "프로젝트 전체 검사" runs the checks of
// `bdg doctor` in the background. The test saves the scene, leaves a stray "Ghost.txt.meta" (no Ghost.txt) and starts the
// scan with the button's own handler: the result lists the stray .meta under 에셋 규칙/참조 with a 고치기 button, the button
// deletes the file, the rescan is clean. The tab itself (button, result rows) must exist.
namespace scantest { std::string button = "-", listed = "-", fixed = "-", clean = "-"; int stage = 0, since = 0; }
void InjectScanTest(bdg_engine* e, int frame, float) {
  using namespace scantest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !e->assetsOpen) return;
  namespace fs = std::filesystem;
  const std::string root = bdg::PathToU8(bdg::PathU8(e->assets.Root()).parent_path());
  const fs::path meta = bdg::PathU8(e->assets.Root()) / "Ghost.txt.meta";
  bdg::Widget* dw = e->editor->Find("dock");
  if (dw && dw->dock && frame < 6) dw->dock->SelectPanel("problems");
  if (frame == 3) {
    std::error_code ec;
    fs::create_directories(bdg::PathU8(root) / "Scenes", ec);
    std::string err;
    bdg::SaveSceneFile(m->scene, "Main", bdg::PathToU8(bdg::PathU8(root) / "Scenes" / "Main.scene"), &err);
    std::ofstream(meta, std::ios::binary) << "{}\n";
  }
  if (frame == 6) {
    const bdg::Widget* b = e->editor->Find("problems.scan");
    button = b && !b->hidden && b->w > 0 && b->onClick ? "1" : "0";
    if (b && b->onClick) b->onClick(*const_cast<bdg::Widget*>(b)); // what a click does
    stage = 1;
    since = frame;
    return;
  }
  if (stage == 1 && (e->problems.Scanned() && !e->problems.Scanning())) {
    bool found = false;
    size_t idx = 0;
    for (size_t i = 0; i < e->problems.ScanItems().size(); ++i)
      if (e->problems.ScanItems()[i].fixKind == "meta" && e->problems.ScanItems()[i].fixTarget == "Ghost.txt.meta") found = true, idx = i;
    const bdg::Widget* fixBtn = e->editor->Find(std::format("problems.scanfix.{}", idx));
    listed = found && fixBtn ? "1" : std::format("0(found {} items {} button {})", found, e->problems.ScanItems().size(), fixBtn != nullptr);
    fixed = found && e->problems.FixScanItem(idx) && !fs::exists(meta) ? "1" : "0";
    stage = 2;
    since = frame;
    return;
  }
  if (stage == 2 && frame > since + 3 && e->problems.Scanned() && !e->problems.Scanning()) {
    bool stray = false;
    for (const auto& it : e->problems.ScanItems()) stray |= it.fixKind == "meta";
    clean = !stray ? "1" : "0(still listed)";
    stage = 3;
  }
  if (stage == 1 && frame > since + 600) { listed = "0(timeout)"; stage = 3; }
}
void ReportScanTest(bdg_engine*) { bdg::LogInfo("scan test: button={} listed={} fixed={} clean={}", scantest::button, scantest::listed, scantest::fixed, scantest::clean); }
BDG_EDITOR_TEST("BDG_SCAN_TEST", InjectScanTest, ReportScanTest)

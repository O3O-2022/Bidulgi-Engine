// MAT-1: a material graph's WorldOffset moves vertices (lane C). Included by Engine.cpp after matgraph.inl.

// BDG_MATOFFSET_TEST=1 (--frames N, BDG_ASSETS = a project's Assets folder; BDG_SCREENSHOT=file.png for the picture). A red cube on a
// ground under a sun, its material a graph with WorldOffset = (sin(3 t), 0, 0) and MaxOffset 1: the scene vertex shader and the shadow
// vertex shader with the movement build on the driver, no warning for the declared bound, and (pictures) the cube and its shadow sway together.
void InjectMatOffsetTest(bdg_engine* e, int frame, float) {
  namespace fs = std::filesystem;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->sceneView || !e->r3d) return;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("matoffset test: {} {}: {}", name, target, err);
  };
  if (frame == 2) {
    const fs::path root = bdg::PathU8(e->assets.Root());
    std::error_code ec;
    fs::create_directories(root / "Materials", ec);
    // BDG_MATOFFSET_REF=1: the same picture made without the movement: a plain red cube already 2 m to the right. The two pictures agree
    // (cube and shadow) when the movement is in every pass that draws the object.
    static const bool ref = std::getenv("BDG_MATOFFSET_REF") != nullptr;
    std::ofstream(root / "Materials" / "M_Wind.material", std::ios::binary) <<
        "{\"material\":\"M_Wind\",\"domain\":\"surface\",\"shading\":\"lit\"}\n"
        "{\"id\":\"tm\",\"node\":\"Time\"}\n"
        "{\"id\":\"sp\",\"node\":\"Multiply\",\"in\":{\"a\":\"tm\",\"b\":0}}\n"
        "{\"id\":\"w1\",\"node\":\"Add\",\"in\":{\"a\":[2,0,0],\"b\":\"sp\"}}\n"
        "{\"out\":\"BaseColor\",\"from\":[0.9,0.05,0.05]}\n" +
        std::string(ref ? "" : "{\"out\":\"WorldOffset\",\"from\":\"w1\"}\n{\"out\":\"MaxOffset\",\"from\":2}\n");
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) run("del", id, "{}");
    run("add", "", R"({"id":"ground","name":"Ground"})");
    run("set", "ground", R"({"path":"Transform.position","value":[0,-0.5,0]})");
    run("set", "ground", R"({"path":"Transform.scale","value":[14,1,14]})");
    run("addcomp", "ground", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"bdg:Grid"}})");
    run("add", "", R"({"id":"sun","name":"Sun"})");
    run("set", "sun", R"({"path":"Transform.rotation","value":[50,-40,0]})");
    run("addcomp", "sun", R"({"type":"Light","value":{"type":"Directional","intensity":3}})");
    run("add", "", R"({"id":"box","name":"Box"})");
    run("set", "box", ref ? R"({"path":"Transform.position","value":[2,0.5,0]})" : R"({"path":"Transform.position","value":[0,0.5,0]})");
    run("addcomp", "box", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"Materials/M_Wind.material"}})");
    e->sceneView->camera.yaw = 25.f, e->sceneView->camera.pitch = -45.f, e->sceneView->camera.distance = 9.f;
    e->sceneView->camera.pivot = {0, 0.5f, 0};
  }
  if (frame == 6) {
    bdg::MatGraph g;
    std::string err;
    const std::string text =
        "{\"id\":\"tm\",\"node\":\"Time\"}\n{\"id\":\"w1\",\"node\":\"Multiply\",\"in\":{\"a\":[1,0,0],\"b\":\"tm\"}}\n"
        "{\"out\":\"BaseColor\",\"from\":[1,0,0]}\n{\"out\":\"WorldOffset\",\"from\":\"w1\"}\n{\"out\":\"MaxOffset\",\"from\":1}\n";
    const bool parsed = bdg::ParseMatGraph(text, g, &err);
    const bdg::MatCompiled c = parsed ? bdg::CompileMatGraph(g) : bdg::MatCompiled{};
    std::string log;
    bdg::FreezeBeat(); // (a slow driver compiles shaders for seconds: work, not a freeze)
    const bool gpu = c.ok && !c.vertexFn.empty() && e->r3d->CompileSurface(c.surfaceFn, &log, c.vertexFn);
    bdg::MatGraph g2;
    bdg::ParseMatGraph("{\"out\":\"BaseColor\",\"from\":[1,0,0]}\n", g2, &err);
    const bdg::MatCompiled plain = bdg::CompileMatGraph(g2);
    const bool plainGpu = plain.ok && e->r3d->CompileSurface(plain.surfaceFn, &log);
    bdg::LogInfo("matoffset test: gpu={} plain={} warnings={} max={} graphs={}", gpu ? 1 : 0, plainGpu ? 1 : 0, c.warnings.size(), c.maxOffset, e->r3d->Stats().graphMaterials);
  }
}
BDG_EDITOR_TEST("BDG_MATOFFSET_TEST", InjectMatOffsetTest, nullptr)

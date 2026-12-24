// Material graphs in the renderer (BDG_MATRENDER_TEST=<mode>, BDG_ASSETS = a project's Assets folder, --frames 90, BDG_SCREENSHOT for the picture):
//   standard / graph   one sphere with the same material written as the standard parameters or as a graph (BaseColor, Metallic, Roughness
//                      parameters passed straight to the outputs): the two screenshots must show the same picture (CI compares them);
//   perf-standard / perf-graph   50 spheres with 50 materials (5 different graphs, parameters of their own) or 50 standard materials:
//                      the average frame time over frames 30..89 is logged ("matrender test: mode=.. avg_ms=.."), CI compares the two.
namespace matrendertest {
std::chrono::steady_clock::time_point last;
double sumMs = 0;
int counted = 0, pendingSeen = 0;
bool built = false;
} // namespace matrendertest
void InjectMatRenderTest(bdg_engine* e, int frame, float) {
  namespace fs = std::filesystem;
  using namespace matrendertest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->sceneView) return;
  const std::string mode = std::getenv("BDG_MATRENDER_TEST");
  const bool perf = mode.rfind("perf", 0) == 0, graph = mode.find("graph") != std::string::npos;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("matrender test: {} {}: {}", name, target, err);
  };
  if (frame == 2) {
    const fs::path dir = bdg::PathU8(e->assets.Root()) / "Materials";
    std::error_code ec;
    fs::create_directories(dir, ec);
    auto write = [&](const std::string& name, const std::string& color, float metal, float rough, int variant) {
      std::string t = std::format("{{\"material\":\"{}\",\"shading\":\"lit\",\"blend\":\"opaque\"}}\n"
                                  "{{\"param\":\"BaseColor\",\"type\":\"color\",\"value\":\"{}\"}}\n{{\"param\":\"Metallic\",\"type\":\"float\",\"value\":{}}}\n"
                                  "{{\"param\":\"Roughness\",\"type\":\"float\",\"value\":{}}}\n", name, color, metal, rough);
      if (graph) {
        if (variant == 0) t += "{\"out\":\"BaseColor\",\"from\":\"BaseColor\"}\n";
        else t += std::format("{{\"id\":\"k\",\"node\":\"Multiply\",\"in\":{{\"a\":\"BaseColor\",\"b\":{}}}}}\n{{\"out\":\"BaseColor\",\"from\":\"k\"}}\n", 1.0 + 0.0 * variant);
        t += "{\"out\":\"Metallic\",\"from\":\"Metallic\"}\n{\"out\":\"Roughness\",\"from\":\"Roughness\"}\n";
        if (variant >= 2) t += std::format("{{\"id\":\"f\",\"node\":\"Fresnel\",\"in\":{{\"exponent\":{}}}}}\n{{\"out\":\"Emissive\",\"from\":\"f\"}}\n", variant);
      }
      std::ofstream(dir / (name + ".material"), std::ios::binary) << t;
    };
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) run("del", id, "{}");
    run("add", "", R"({"id":"ground","name":"Ground"})");
    run("set", "ground", R"({"path":"Transform.position","value":[0,-0.5,0]})");
    run("set", "ground", R"({"path":"Transform.scale","value":[40,1,40]})");
    run("addcomp", "ground", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"bdg:Grid"}})");
    if (!perf) {
      write("M_Ball", "#c0402a", 0.3f, 0.4f, 0);
      run("add", "", R"({"id":"ball","name":"Ball"})");
      run("set", "ball", R"({"path":"Transform.position","value":[0,1,0]})");
      run("addcomp", "ball", R"({"type":"MeshRenderer","value":{"mesh":"Sphere","material":"Materials/M_Ball.material"}})");
    } else {
      for (int i = 0; i < 50; ++i) {
        const std::string name = std::format("M_P{}", i);
        write(name, std::format("#{:02x}{:02x}{:02x}", 60 + i * 3, 200 - i * 2, 90 + (i % 7) * 20), (i % 4) * 0.25f, 0.2f + (i % 5) * 0.15f, i % 5);
        const std::string id = std::format("s{}", i);
        run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
        run("set", id, std::format(R"({{"path":"Transform.position","value":[{},0.6,{}]}})", (i % 10) * 1.6 - 7.2, (i / 10) * 1.6 - 3.2));
        run("addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"Sphere","material":"Materials/{}.material"}}}})", name));
      }
    }
    e->assets.Refresh();
    built = true;
  }
  const auto now = std::chrono::steady_clock::now();
  if (frame >= 30 && frame < 90) {
    sumMs += std::chrono::duration<double, std::milli>(now - last).count();
    ++counted;
  }
  last = now;
  if (frame == 89 && built) {
    bdg::LogInfo("matrender test: mode={} avg_ms={:.2f} frames={}", mode, counted ? sumMs / counted : 0.0, counted);
  }
}
BDG_EDITOR_TEST("BDG_MATRENDER_TEST", InjectMatRenderTest, nullptr)

// Scripted editor check: fast C++ iteration (lane C, queue 4-6). Included by Engine.cpp after animation.inl (TogglePlay).
//
// BDG_CPPRELOAD_TEST=1, BDG_ASSETS = a project's Assets folder. Writes <project>/Native/Probe/{Probe.cpp,Probe.h}, a game
// C++ module that counts its Update calls in its State and writes Transform.position of the object "probe" (x = its
// version, y = the count). In Play:
//   1. the watcher builds and loads it (x = 1);
//   2. Probe.cpp is edited (x = 2): rebuilt and swapped while playing, the count goes on (state kept), the scene edit
//      made before (scale 2) is still there;
//   3. Probe.cpp gets a syntax error: the build fails with the compiler's line, the last good module keeps running
//      (x is set to 0 by the test and the module puts 2 back);
//   4. fixed through the header (Probe.h, x = 4): rebuilt and swapped.
// Reports the edit -> running times (the .cpp edit and the header edit). BDG_CPPRELOAD_STOP=error ends the run right after
// step 3 (a screenshot of the error in the Console).
namespace cppreloadtest {
std::string build = "-", load = "-", reload = "-", state = "-", scene = "-", rollback = "-", error = "-", header = "-";
int phase = 0, failuresBefore = 0, ticksBefore = 0;
double cppMs = 0, headerMs = 0;
std::chrono::steady_clock::time_point deadline;
} // namespace cppreloadtest
void InjectCppReloadTest(bdg_engine* e, int frame, float) {
  namespace fs = std::filesystem;
  using namespace cppreloadtest;
  bdg::EditorModel* m = e->model.get();
  if (phase == 0 && frame > 600) { // the project never opened: end instead of running to the frame cap
    bdg::LogError("cppreload test: no project (BDG_ASSETS)");
    phase = 9;
    e->maxFrames = frame;
  }
  if (!m || !e->assetsOpen) return;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("cppreload test: {} {}: {}", name, target, err);
  };
  const fs::path dir = bdg::PathU8(e->assets.Root()).parent_path() / "Native" / "Probe";
  auto write = [&](const char* file, const std::string& text) { std::ofstream(dir / file, std::ios::binary) << text; };
  auto cpp = [&](const char* x) {
    write("Probe.cpp", std::format("#include <bdg/game.h>\n#include \"Probe.h\"\nstruct ProbeState {{ int ticks = 0; }};\n"
                                   "struct Probe : bdg::Module<ProbeState> {{\n  void Update(double) override {{\n    ++state.ticks;\n"
                                   "    const std::string id = bdg::Find(\"probe\");\n    bdg::Set(id, \"Transform.position.x\", {});\n"
                                   "    bdg::Set(id, \"Transform.position.y\", state.ticks);\n  }}\n}};\nBDG_MODULE(Probe)\n", x));
  };
  auto pos = [&]() -> bdg::Vec3 {
    bdg::SceneObject* o = m->scene.Find("probe");
    bdg::Component* c = o ? o->Find("Transform") : nullptr;
    return c ? static_cast<bdg::Transform*>(c->data)->position : bdg::Vec3{-1, -1, -1};
  };
  auto scale = [&]() -> float {
    bdg::SceneObject* o = m->scene.Find("probe");
    bdg::Component* c = o ? o->Find("Transform") : nullptr;
    return c ? static_cast<bdg::Transform*>(c->data)->scale.x : -1.f;
  };
  const auto now = std::chrono::steady_clock::now();
  const auto& st = e->native.GetStats();
  { // on a slow machine the log must show where the time went: each step's start, and frames that took over a second
    static const auto t0 = now;
    static auto last = now;
    static int seen = -1;
    const double at = std::chrono::duration<double>(now - t0).count(), gap = std::chrono::duration<double>(now - last).count();
    if (seen != phase || gap > 1)
      bdg::LogInfo("cppreload test: step {} frame {} at {:.1f}s, last frame {:.2f}s, x {}, builds {}, failures {}, playing {}", phase, frame, at, gap,
                   pos().x, st.builds, st.failures, m->playing);
    seen = phase;
    last = now;
  }
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) run("del", id, "{}");
    run("add", "", R"({"id":"probe","name":"probe"})");
    run("set", "probe", R"({"path":"Transform.scale","value":[2,2,2]})"); // a scene edit the reloads must not lose
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir, ec);
    write("Probe.h", "#pragma once\nconstexpr int kVersion = 1;\n");
    cpp("kVersion");
    TogglePlay(e);
    deadline = now + std::chrono::seconds(90); // the first build also finds MSVC (vcvars)
    phase = 1;
    return;
  }
  if (phase == 0 || phase == 9) return;
  if (now > deadline) {
    bdg::LogError("cppreload test: timed out in step {} (builds {}, failures {}, x {})", phase, st.builds, st.failures, pos().x);
    phase = 9;
    e->maxFrames = frame; // the last frame: the report and the screenshot (BDG_SCREENSHOT)
    return;
  }
  const bdg::Vec3 p = pos();
  if (phase == 1 && bdg::NativeModules::Instance().Has("Probe") && p.x == 1.f && p.y >= 5.f) {
    build = load = "1";
    ticksBefore = (int)p.y;
    cpp("kVersion + 1"); // step 2: a .cpp edit
    deadline = now + std::chrono::seconds(30);
    phase = 2;
  } else if (phase == 2 && p.x == 2.f) {
    reload = bdg::NativeModules::Instance().Reloads() >= 1 ? "1" : "0";
    state = p.y > ticksBefore ? "1" : "0"; // the count went on (a fresh State would start at 1)
    scene = scale() == 2.f && m->scene.Find("probe") ? "1" : "0";
    cppMs = st.lastEditToRunMs;
    failuresBefore = st.failures;
    write("Probe.cpp", "#include <bdg/game.h>\nstruct Broken : bdg::Module<int> {\n  void Update(double) override { this is not C++ }\n};\nBDG_MODULE(Broken)\n");
    phase = 3;
  } else if (phase == 3 && st.failures > failuresBefore) {
    const std::string first = st.lastErrors.empty() ? std::string() : st.lastErrors[0];
    error = first.find("Probe.cpp(3)") != std::string::npos && first.find("error C") != std::string::npos ? "1" : "0";
    run("set", "probe", R"({"path":"Transform.position.x","value":0})"); // the last good module must put 2 back
    deadline = now + std::chrono::seconds(10);
    phase = 4;
  } else if (phase == 4 && p.x == 2.f) {
    rollback = "1";
    if (const char* stop = std::getenv("BDG_CPPRELOAD_STOP"); stop && std::string(stop) == "error") {
      phase = 9;
      e->maxFrames = frame; // the last frame: the report and the screenshot (BDG_SCREENSHOT)
      return;
    }
    cpp("kVersion + 1");
    write("Probe.h", "#pragma once\nconstexpr int kVersion = 3;\n"); // step 4: fixed, and a header edit
    deadline = now + std::chrono::seconds(30);
    phase = 5;
  } else if (phase == 5 && p.x == 4.f) {
    headerMs = st.lastEditToRunMs;
    header = "1";
    bdg::LogInfo("cppreload test: edit->running cpp {:.2f}s header {:.2f}s (last build {:.2f}s, swap {:.1f}ms, builds {}, failures {})", cppMs / 1000,
                 headerMs / 1000, st.lastBuildMs / 1000, st.lastSwapMs, st.builds, st.failures);
    phase = 9;
    e->maxFrames = frame; // the last frame: the report and the screenshot (BDG_SCREENSHOT)
  }
}
void ReportCppReloadTest(bdg_engine*) {
  using namespace cppreloadtest;
  bdg::LogInfo("cppreload test: build={} load={} reload={} state={} scene={} error={} rollback={} header={}", build, load, reload, state, scene, error,
               rollback, header);
}
BDG_EDITOR_TEST("BDG_CPPRELOAD_TEST", InjectCppReloadTest, ReportCppReloadTest)

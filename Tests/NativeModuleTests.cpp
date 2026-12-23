// Game C++ modules (4-6): swap a module DLL while it runs, keep its state, keep the last good one on failure.
#include "Core/Command.h"
#include "Scene/Components.h"
#include "Scripting/NativeBuild.h"
#include "Scripting/NativeModule.h"
#include "bdg_test.h"
#include <cstdio>
#include <filesystem>
#include <fstream>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
std::string TestModule(int v) { return (fs::path(BDG_TEST_MODULE_DIR) / ("BdgTestModule" + std::to_string(v) + ".dll")).string(); }
Vec3 Pos(Scene& s) { return static_cast<Transform*>(s.Find("g1")->Find("Transform")->data)->position; }
} // namespace

TEST_CASE("native modules: reload keeps state, a failed load keeps the last good module, a crash stops it") {
  Scene s;
  s.Create("g1", "probe");
  s.AddComponent("g1", Transform::StaticType());
  CommandBus bus(s);
  NativeModules& m = NativeModules::Instance();
  m.UnloadAll();
  m.shadowDir = (fs::temp_directory_path() / "bdg-native-tests").string();
  m.Attach(&s, &bus);
  std::string err;
  CHECK(m.Load("Probe", TestModule(1), &err));
  CHECK(m.Has("Probe"));
  m.Play(true);
  for (int i = 0; i < 3; ++i) m.Update(1.0 / 60);
  CHECK_EQ(Pos(s).x, 10.f);
  CHECK_EQ(Pos(s).y, 3.f);
  CHECK_EQ(Pos(s).z, 101.f); // played once, loaded once

  CHECK(m.Load("Probe", TestModule(2), &err)); // a new build: state carried over, OnPlay not run again
  CHECK_EQ(m.Reloads(), 1);
  m.Update(1.0 / 60);
  CHECK_EQ(Pos(s).x, 20.f);
  CHECK_EQ(Pos(s).y, 4.f);
  CHECK_EQ(Pos(s).z, 102.f);

  CHECK(m.Load("Probe", TestModule(3), &err)); // State grew: starts from State{} (and is still playing)
  m.Update(1.0 / 60);
  CHECK_EQ(Pos(s).x, 30.f);
  CHECK_EQ(Pos(s).y, 1.f);

  CHECK(!m.Load("Probe", TestModule(5), &err)); // no BDG_MODULE: refused, version 3 keeps running
  CHECK(err.find("bdg_module_load") != std::string::npos);
  CHECK(!m.Load("Probe", TestModule(99), &err)); // no such file
  m.Update(1.0 / 60);
  CHECK_EQ(Pos(s).x, 30.f);
  CHECK_EQ(Pos(s).y, 2.f);
  CHECK_EQ(m.Count(), 1);

  CHECK(m.Load("Probe", TestModule(4), &err)); // crashes in Update: stopped, not called again
  m.Update(1.0 / 60);
  CHECK(m.Stopped("Probe"));
  m.Update(1.0 / 60);
  CHECK(m.Load("Probe", TestModule(2), &err)); // the fixed build runs again
  CHECK(!m.Stopped("Probe"));
  m.Update(1.0 / 60);
  CHECK_EQ(Pos(s).x, 20.f);

  m.Play(false);
  m.UnloadAll();
  m.Attach(nullptr, nullptr);
  CHECK_EQ(m.Count(), 0);
}

TEST_CASE("native modules: a built game loads Native/modules.txt; missing and mismatched modules are explained") {
  Scene s;
  s.Create("g1", "probe");
  s.AddComponent("g1", Transform::StaticType());
  CommandBus bus(s);
  NativeModules& m = NativeModules::Instance();
  m.UnloadAll();
  m.shadowDir = (fs::temp_directory_path() / "bdg-native-tests").string();
  m.Attach(&s, &bus);
  const fs::path dir = fs::temp_directory_path() / "bdg-native-shipped";
  std::error_code ec;
  fs::remove_all(dir, ec);
  fs::create_directories(dir);
  fs::copy_file(TestModule(1), dir / "Probe.dll");
  fs::copy_file(TestModule(5), dir / "Old.dll"); // only the ABI export: built against something else
  std::ofstream(dir / "modules.txt", std::ios::binary) << "# list\nProbe\nOld\nGone\n";
  std::vector<std::string> problems;
  CHECK_EQ(m.LoadShipped(dir.string(), &problems), 1);
  CHECK(m.Has("Probe") && !m.Has("Old") && !m.Has("Gone"));
  CHECK_EQ(problems.size(), (size_t)2);
  CHECK(problems.size() == 2 && problems[0].find("Old") != std::string::npos && problems[0].find("다시 빌드") != std::string::npos);
  CHECK(problems.size() == 2 && problems[1].find("Gone") != std::string::npos && problems[1].find("없습니다") != std::string::npos);
  m.Play(true);
  m.Update(1.0 / 60);
  CHECK_EQ(Pos(s).x, 10.f); // the shipped module runs
  m.Play(false);
  m.UnloadAll();
  fs::remove(dir / "modules.txt", ec); // no list: every .dll in the folder
  problems.clear();
  CHECK_EQ(m.LoadShipped(dir.string(), &problems), 1);
  CHECK_EQ(problems.size(), (size_t)1);
  m.UnloadAll();
  m.Attach(nullptr, nullptr);
  fs::remove_all(dir, ec);
}

TEST_CASE("native modules: compiler error lines") {
  const std::string out = "Probe.cpp\r\nC:\\p\\Native\\Probe\\Probe.cpp(12): error C2065: 'x': undeclared identifier\r\n"
                          "C:\\p\\Native\\Probe\\Probe.cpp(3): warning C4100: unused\r\nLINK : fatal error LNK1104: cannot open file 'a.dll'\r\n";
  const auto e = NativeErrorLines(out);
  CHECK_EQ(e.size(), (size_t)2);
  CHECK(e[0].find("error C2065") != std::string::npos);
  CHECK(e[1].find("LNK1104") != std::string::npos);
}

TEST_CASE("native modules: build with MSVC, only changed files compile, errors are reported") {
  const fs::path root = fs::temp_directory_path() / "bdg-native-build-test";
  std::error_code ec;
  fs::remove_all(root, ec);
  const fs::path dir = root / "Native" / "Spin";
  fs::create_directories(dir);
  auto write = [&](const char* file, const char* text) { std::ofstream(dir / file, std::ios::binary) << text; };
  write("Spin.cpp", "#include <bdg/game.h>\n#include \"Speed.h\"\nstruct S { float a = 0; };\n"
                    "struct Spin : bdg::Module<S> { void Update(double dt) override { state.a += float(kSpeed * dt); } };\nBDG_MODULE(Spin)\n");
  write("Speed.h", "#pragma once\nconstexpr double kSpeed = 90;\n");
  write("Other.cpp", "int SpinOther() { return 1; }\n");
  std::vector<std::string> env;
  std::string err;
  const std::string sdk = NativeSdkInclude();
  CHECK(!sdk.empty());
  if (!NativeToolchain((root / "cache").string(), env, &err)) {
    std::printf("       native build: skipped (%s)\n", err.c_str());
    return;
  }
  const std::string out = (root / "out").string();
  NativeBuildResult r = BuildNativeModule(dir.string(), out, sdk, env);
  if (!r.ok) std::printf("%s\n", r.output.c_str());
  CHECK(r.ok);
  CHECK_EQ(r.compiled, 2);
  CHECK(fs::exists(r.dll));
  r = BuildNativeModule(dir.string(), out, sdk, env); // nothing changed: link only
  CHECK(r.ok);
  CHECK_EQ(r.compiled, 0);
  fs::last_write_time(dir / "Other.cpp", fs::file_time_type::clock::now() + std::chrono::seconds(2));
  r = BuildNativeModule(dir.string(), out, sdk, env);
  CHECK_EQ(r.compiled, 1); // just the edited file
  write("Spin.cpp", "#include <bdg/game.h>\nint broken( { return }\n");
  r = BuildNativeModule(dir.string(), out, sdk, env);
  CHECK(!r.ok);
  CHECK(!r.errors.empty() && r.errors[0].find("Spin.cpp") != std::string::npos && r.errors[0].find("error C") != std::string::npos);
  std::printf("       native build: first %d file(s), error: %s\n", 2, r.errors.empty() ? "" : r.errors[0].c_str());
  fs::remove_all(root, ec);
}

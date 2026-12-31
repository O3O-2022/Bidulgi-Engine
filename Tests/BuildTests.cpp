// Game builds (queues 7-4, 7-4b): .bpak archives, zip, the build of a small project, and the pre-check that
// explains every problem of a deliberately broken project.
#include "Assets/ModelImport.h"
#include "Build/Build.h"
#include "Render3D/LodBuilder.h"
#include "Render3D/MeshGen.h"
#include "Build/Pak.h"
#include "Core/Image.h"
#include "Project/ProjectSettings.h"
#include "Scripting/NativeBuild.h"
#include "bdg_test.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
fs::path Fresh(const char* name) {
  const fs::path d = fs::temp_directory_path() / name;
  std::error_code ec;
  fs::remove_all(d, ec);
  fs::create_directories(d, ec);
  return d;
}
std::string S(const fs::path& p) {
  const std::u8string u = p.generic_u8string();
  return std::string(u.begin(), u.end());
}
void Write(const fs::path& p, const std::string& text) {
  fs::create_directories(p.parent_path());
  std::ofstream(p, std::ios::binary) << text;
}
const char* kScene = R"({"v":1,"defaults":"1.0","scene":"Main","mode":"3d"}
{"id":"cam","name":"Main Camera","pos":[0,1.5,-6],"Camera":{}}
{"id":"box","name":"Box","MeshRenderer":{"mesh":"Cube","material":"M_Rock"}}
)";
bool Has(const BuildResult& r, const std::string& step, const std::string& text, bool error = true) {
  return std::any_of(r.problems.begin(), r.problems.end(), [&](const BuildProblem& p) {
    return p.error == error && p.step == step && (p.what + " " + p.cause).find(text) != std::string::npos && !p.fix.empty();
  });
}
} // namespace

TEST_CASE("bpak: files round-trip, compression, hashes, damage is caught (queue 7-4)") {
  const fs::path d = Fresh("bdg_pak");
  std::vector<uint8_t> big(100000), small{'h', 'i'};
  for (size_t i = 0; i < big.size(); ++i) big[i] = (uint8_t)(i % 7);
  PakWriter w;
  std::string err;
  CHECK(w.Open(S(d / "a.bpak"), &err));
  CHECK(w.Add("Scenes/Main.scene", big, true, &err));
  CHECK(w.Add("Data/한글.txt", small, true, &err));
  CHECK(w.Add("empty.txt", {}, true, &err));
  CHECK(!w.Add("../evil.txt", small, true, &err) && err.find("relative") != std::string::npos);
  CHECK(!w.Add("empty.txt", small, true, &err) && err.find("twice") != std::string::npos);
  CHECK(w.Finish(&err));
  CHECK(w.Entries()[0].method == 1 && w.Entries()[0].stored < 2000); // compressible: zstd
  CHECK(w.Entries()[1].method == 0);                                  // tiny: stored
  PakReader r;
  CHECK(r.Open(S(d / "a.bpak"), &err) && r.Entries().size() == 3);
  std::vector<uint8_t> out;
  CHECK(r.Find("Scenes/Main.scene") && r.Read(*r.Find("Scenes/Main.scene"), out, &err) && out == big);
  CHECK(r.Find("Data/한글.txt") && r.Read(*r.Find("Data/한글.txt"), out, &err) && out == small);
  size_t written = 0;
  CHECK(r.ExtractAll(S(d / "x"), &err, &written) && written == 3 && fs::file_size(d / "x" / "Scenes" / "Main.scene") == big.size());
  CHECK(r.ExtractAll(S(d / "x"), &err, &written) && written == 0); // unchanged files are not written again
  const uint64_t hash = r.ContentHash();
  // a flipped byte in the data: reading that file fails (hash), the archive still opens
  {
    std::fstream f(d / "a.bpak", std::ios::in | std::ios::out | std::ios::binary);
    f.seekp((std::streamoff)r.Find("Data/한글.txt")->offset);
    f.put('X');
  }
  r.Close();
  PakReader r2;
  CHECK(r2.Open(S(d / "a.bpak"), &err) && r2.ContentHash() == hash);
  CHECK(!r2.Read(*r2.Find("Data/한글.txt"), out, &err) && err.find("damaged") != std::string::npos);
  Write(d / "not.bpak", "hello");
  PakReader r3;
  CHECK(!r3.Open(S(d / "not.bpak"), &err) && err.find("not a .bpak") != std::string::npos);
  std::error_code ec;
  fs::remove_all(d, ec);
}

TEST_CASE("build: a small project becomes a player folder with a pack, report and zip (queue 7-4)") {
  const fs::path d = Fresh("bdg_build_ok");
  const fs::path proj = d / "Game";
  Write(proj / "Scenes" / "Main.scene", kScene);
  Write(proj / "Data" / "Weapons.table.jsonl", "{\"id\":\"rifle\",\"damage\":12}\n");
  Write(proj / "Assets" / "Materials" / "M_Rock.material", "{\"material\":\"M_Rock\"}\n{\"param\":\"BaseColor\",\"type\":\"color\",\"value\":\"#806040\"}\n");
  Write(proj / "Assets" / "Unused" / "Old.material", R"({"baseColor":[1,0,0,1]})");
  std::vector<uint8_t> px(64 * 64 * 4, 200);
  CHECK(WritePNG(S(proj / "Icon.png").c_str(), 64, 64, px.data(), false));
  ProjectSettings s;
  s.description.name = "Test Game";
  s.description.icon = "Icon.png";
  s.packaging.zipBuild = true;
  CHECK(SaveProjectSettings(S(proj / "ProjectSettings" / "Project.json"), s));
  BuildOptions o;
  o.project = S(proj);
  o.output = S(d / "Out");
  const BuildResult r = BuildGame(o);
  for (const BuildProblem& p : r.problems) std::printf("  %s\n", p.Line().c_str());
  CHECK(r.ok && r.Errors() == 0);
  CHECK(fs::exists(d / "Out" / "Test Game.exe") && fs::exists(d / "Out" / "Content" / "game.bpak"));
  CHECK(fs::exists(d / "Out" / "THIRD-PARTY-NOTICES.txt") && fs::exists(r.zipPath));
  CHECK(Has(r, "아이콘", "작음", false)); // 64 px icon: a warning, still built
  std::string report;
  {
    std::ifstream in(d / "Out" / "build-report.txt", std::ios::binary);
    report.assign(std::istreambuf_iterator<char>(in), {});
  }
  CHECK(report.find("Test Game") != std::string::npos && report.find("Scenes/Main.scene") != std::string::npos);
  CHECK(report.find("Assets/Unused/Old.material") != std::string::npos); // listed as left out
  PakReader pak;
  std::string err;
  CHECK(pak.Open(S(d / "Out" / "Content" / "game.bpak"), &err));
  CHECK(pak.Find("ProjectSettings/Project.json") && pak.Find("Scenes/Main.scene") && pak.Find("Data/Weapons.table.jsonl"));
  CHECK(pak.Find("Assets/Materials/M_Rock.material") && pak.Find("Assets/Materials/M_Rock.material.meta"));
  CHECK(!pak.Find("Assets/Unused/Old.material")); // nothing uses it: stripped
  pak.Close();
  // building again replaces the previous build; a foreign non-empty folder is refused
  const BuildResult again = BuildGame(o);
  for (const BuildProblem& p : again.problems) if (p.error) std::printf("  %s\n", p.Line().c_str());
  CHECK(again.ok);
  Write(d / "Foreign" / "keep.txt", "mine");
  o.output = S(d / "Foreign");
  const BuildResult foreign = BuildGame(o);
  CHECK(!foreign.ok && Has(foreign, "출력", "비어 있지 않은") && fs::exists(d / "Foreign" / "keep.txt"));
  std::error_code ec;
  fs::remove_all(d, ec);
}

TEST_CASE("build: game C++ modules are compiled into Native/ with a list; a compile error fails the build (4-6)") {
  const fs::path d = Fresh("bdg_build_native");
  const fs::path proj = d / "Game";
  Write(proj / "Scenes" / "Main.scene", kScene);
  Write(proj / "Native" / "Hello" / "Hello.cpp",
        "#include <bdg/game.h>\nstruct H {};\nstruct Hello : bdg::Module<H> { void OnPlay() override { bdg::Log(\"hello\"); } };\nBDG_MODULE(Hello)\n");
  Write(proj / "Native" / "Notes" / "readme.txt", "no .cpp here: not a module");
  std::vector<std::string> env;
  std::string why;
  if (!NativeToolchain(S(proj / ".cache" / "Native"), env, &why)) {
    std::printf("       build native: skipped (%s)\n", why.c_str());
    return;
  }
  BuildOptions o;
  o.project = S(proj);
  o.output = S(d / "Out");
  const BuildResult r = BuildGame(o);
  for (const BuildProblem& p : r.problems) if (p.error) std::printf("  %s\n", p.Line().c_str());
  CHECK(r.ok);
  CHECK(fs::exists(d / "Out" / "Native" / "Hello.dll"));
  CHECK(!fs::exists(d / "Out" / "Native" / "Notes.dll"));
  std::string list, report;
  {
    std::ifstream in(d / "Out" / "Native" / "modules.txt", std::ios::binary);
    list.assign(std::istreambuf_iterator<char>(in), {});
    std::ifstream rin(d / "Out" / "build-report.txt", std::ios::binary);
    report.assign(std::istreambuf_iterator<char>(rin), {});
  }
  CHECK(list.find("\nHello\n") != std::string::npos);
  CHECK(report.find("C++ 모듈 1개: Hello") != std::string::npos);
  // a compile error: the build fails with the compiler's line and the previous build is left as it was
  Write(proj / "Native" / "Hello" / "Hello.cpp", "#include <bdg/game.h>\nint broken( {\n");
  const BuildResult bad = BuildGame(o);
  CHECK(!bad.ok);
  CHECK(Has(bad, "C++", "Native\\Hello\\Hello.cpp("));
  CHECK(Has(bad, "C++", "error C"));
  CHECK(fs::exists(d / "Out" / "Native" / "Hello.dll"));
  std::error_code ec;
  fs::remove_all(d, ec);
}

TEST_CASE("build --check: a deliberately broken project reports every problem with its cause and fix (queue 7-4b)") {
  const fs::path d = Fresh("bdg_build_broken");
  const fs::path proj = d / "Broken";
  // 1 version, 2 identifier (settings), 3 executable name, 4 icon file, 5 output inside Assets, 6 scene listed but
  // missing, 7 unreadable scene, 8 unknown component, 9 missing mesh, 10 no camera in the start scene,
  // 11 material naming a missing texture, 12 script assembly missing, 13 data table rows (warning), 14 sound
  Write(proj / "Scenes" / "Main.scene", R"({"v":1,"defaults":"1.0","scene":"Main","mode":"3d"}
{"id":"box","name":"Box","MeshRenderer":{"mesh":"Statue.glb"},"Spinnner":{},"AudioSource":{"clip":"Boom.wav"}}
)");
  Write(proj / "Scenes" / "Bad.scene", "this is not a scene\n{{{\n");
  Write(proj / "Assets" / "M_Wall.material", "{\"material\":\"M_Wall\",\"shading\":\"lit\"}\n"
                                             "{\"param\":\"BaseColorMap\",\"type\":\"texture\",\"value\":\"Textures/Wall_D.png\"}\n");
  Write(proj / "Data" / "Items.table.jsonl", "{\"id\":\"a\"}\n{\"id\":\"a\"}\n");
  ProjectSettings s;
  s.description.version = "one";
  s.description.identifier = "Not An Id";
  s.description.icon = "Art/Icon.png";
  s.packaging.executableName = "My:Game";
  s.packaging.outputFolder = "Assets/Builds";
  s.maps.scenesInBuild = "Scenes/Main.scene;Scenes/Bad.scene;Scenes/Gone.scene";
  CHECK(SaveProjectSettings(S(proj / "ProjectSettings" / "Project.json"), s));
  BuildOptions o;
  o.project = S(proj);
  o.scriptDlls = {S(d / "NoSuch.dll")};
  const BuildResult r = CheckBuild(o);
  for (const BuildProblem& p : r.problems) std::printf("  %s\n", p.Line().c_str());
  CHECK(!r.ok);
  CHECK(Has(r, "설정", "버전"));
  CHECK(Has(r, "설정", "식별자"));
  CHECK(Has(r, "설정", "My:Game"));
  CHECK(Has(r, "아이콘", "파일이 없음"));
  CHECK(Has(r, "출력", "Assets/ 안"));
  CHECK(Has(r, "장면", "Gone.scene"));
  CHECK(Has(r, "장면", "Bad.scene"));
  CHECK(Has(r, "장면", "Spinnner"));
  CHECK(Has(r, "에셋", "Statue.glb"));
  CHECK(Has(r, "장면", "Camera"));
  CHECK(Has(r, "에셋", "Wall_D.png"));
  CHECK(Has(r, "스크립트", "NoSuch.dll"));
  CHECK(Has(r, "데이터", "twice", false));
  CHECK(Has(r, "에셋", "Boom.wav")); // 14: a sound file that is not there (6-3)
  CHECK(r.Errors() >= 13);
  CHECK(!fs::exists(proj / "Assets" / "Builds")); // a check writes nothing
  std::error_code ec;
  fs::remove_all(d, ec);
}

TEST_CASE("build: a model's levels of detail are made into the pack, under the name the player looks for") {
  const fs::path d = Fresh("bdg_build_lods");
  const fs::path proj = d / "Game";
  const MeshData ball = MakeSphere(1.f, 64, 48);
  std::string obj;
  for (const Vertex3D& v : ball.vertices) obj += std::format("v {} {} {}\nvn {} {} {}\n", v.px, v.py, v.pz, v.nx, v.ny, v.nz);
  for (size_t i = 0; i < ball.indices.size(); i += 3)
    obj += std::format("f {0}//{0} {1}//{1} {2}//{2}\n", ball.indices[i] + 1, ball.indices[i + 1] + 1, ball.indices[i + 2] + 1);
  Write(proj / "Assets" / "Models" / "ball.obj", obj);
  Write(proj / "Scenes" / "Main.scene", "{\"v\":1,\"defaults\":\"1.0\",\"scene\":\"Main\",\"mode\":\"3d\"}\n"
                                        "{\"id\":\"cam\",\"name\":\"Main Camera\",\"pos\":[0,0,5],\"Camera\":{}}\n"
                                        "{\"id\":\"b\",\"name\":\"Ball\",\"MeshRenderer\":{\"mesh\":\"Models/ball.obj\"}}\n");
  BuildOptions o;
  o.project = S(proj);
  o.output = S(d / "Out");
  const BuildResult r = BuildGame(o);
  CHECK(r.ok);
  ImportedModel im;
  std::string err;
  CHECK(ImportModel(proj / "Assets" / "Models" / "ball.obj", im, &err));
  CHECK_EQ(im.primitives.size(), size_t(1));
  PakReader pak;
  CHECK(pak.Open(S(d / "Out" / "Content" / "game.bpak"), &err));
  CHECK(!im.primitives.empty() && pak.Find(".cache/lods/" + LodFileName(im.primitives[0].mesh)) != nullptr);
}

// The default build strips unused assets: what is named only inside a model, a UI screen, a graph, an effect or a data
// file is used too, and what nothing names is still left out.
TEST_CASE("build: assets named only inside models and other documents are packed, unused ones are left out") {
  const fs::path d = Fresh("bdg_build_refs");
  const fs::path proj = d / "Game";
  const fs::path a = proj / "Assets";
  std::vector<uint8_t> px(4 * 4 * 4, 200);
  auto png = [&](const fs::path& p) {
    fs::create_directories(p.parent_path());
    CHECK(WritePNG(S(p).c_str(), 4, 4, px.data(), false));
  };
  // an ASCII FBX whose texture paths are the artist's machine's: found by the path next to it, or by file name alone
  Write(a / "Models" / "house.fbx",
        "; FBX 7.4.0 project file\nFBXHeaderExtension:  {\n\tFBXVersion: 7400\n}\nObjects:  {\n"
        "\tTexture: 1001, \"Texture::wall\", \"\" {\n\t\tFileName: \"D:/artist/tex/wall.png\"\n\t\tRelativeFilename: \"tex\\wall.png\"\n\t}\n"
        "\tTexture: 1002, \"Texture::roof\", \"\" {\n\t\tFileName: \"D:/artist/roof.png\"\n\t\tRelativeFilename: \"D:/artist/roof.png\"\n\t}\n}\n");
  png(a / "Models" / "tex" / "wall.png");
  png(a / "Models" / "roof.png");
  Write(a / "Models" / "rock.obj", "mtllib rock.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nusemtl stone\nf 1/1 2/1 3/1\n");
  Write(a / "Models" / "rock.mtl", "newmtl stone\nmap_Kd rock_d.png\n");
  png(a / "Models" / "rock_d.png");
  Write(a / "Models" / "cup.gltf", R"({"asset":{"version":"2.0"},"buffers":[{"uri":"cup.bin","byteLength":4}],"images":[{"uri":"cup%20d.png"}]})");
  Write(a / "Models" / "cup.bin", "1234");
  png(a / "Models" / "cup d.png");
  png(a / "UI" / "frame.png");
  Write(a / "UI" / "Hud.ui", "{\"v\":1,\"prefab\":\"Hud\"}\n{\"id\":\"root\",\"name\":\"Hud\",\"UIElement\":{\"image\":\"UI/frame.png\"}}\n");
  Write(a / "Audio" / "hit.wav", "RIFF");
  Write(a / "Audio" / "step.wav", "RIFF2");
  Write(a / "Audio" / "data.wav", "RIFF3");
  Write(a / "Logic" / "Door.graph", "{\"v\":1}\n{\"id\":\"p\",\"op\":\"Api.Audio.Play\",\"in\":{\"clip\":\"'Audio/hit.wav'\"}}\n");
  Write(a / "Fx" / "Dust.vfx", "{\n  \"texture\": \"Assets\\\\Fx\\\\dust.png\"\n}\n"); // indented JSON, Windows path
  png(a / "Fx" / "dust.png");
  Write(a / "Audio" / "Steps.lua", "-- unused script names still count\nlocal s = 'Audio/step.wav'\n");
  Write(proj / "Data" / "Sounds.csv", "id,clip\nboom,Audio/data.wav\n");
  png(a / "Unused" / "nobody.png");
  Write(a / "Unused" / "Old.gltf", R"({"asset":{"version":"2.0"},"images":[{"uri":"old.png"}]})");
  png(a / "Unused" / "old.png");
  Write(proj / "Scenes" / "Main.scene",
        "{\"v\":1,\"defaults\":\"1.0\",\"scene\":\"Main\",\"mode\":\"3d\"}\n"
        "{\"id\":\"cam\",\"name\":\"Main Camera\",\"pos\":[0,0,5],\"Camera\":{}}\n"
        "{\"id\":\"h\",\"name\":\"House\",\"MeshRenderer\":{\"mesh\":\"Models/house.fbx\"}}\n"
        "{\"id\":\"r\",\"name\":\"Rock\",\"MeshRenderer\":{\"mesh\":\"rock.obj\"}}\n"
        "{\"id\":\"c\",\"name\":\"Cup\",\"MeshRenderer\":{\"mesh\":\"Models/cup.gltf\"}}\n"
        "{\"id\":\"g\",\"name\":\"Door\",\"GraphBehaviour\":{\"graph\":\"Logic/Door.graph\"}}\n");
  Write(proj / "Data" / "Screens.csv", "id,file\nhud,UI/Hud.ui\ndust,Fx/Dust.vfx\n");
  BuildOptions o;
  o.project = S(proj);
  o.output = S(d / "Out");
  const BuildResult r = BuildGame(o);
  for (const BuildProblem& p : r.problems) std::printf("  %s\n", p.Line().c_str());
  PakReader pak;
  std::string err;
  CHECK(pak.Open(S(d / "Out" / "Content" / "game.bpak"), &err));
  for (const char* used : {"Models/house.fbx", "Models/tex/wall.png", "Models/roof.png", "Models/rock.mtl", "Models/rock_d.png", "Models/cup.bin",
                           "Models/cup d.png", "UI/frame.png", "Audio/hit.wav", "Audio/step.wav", "Audio/data.wav", "Fx/dust.png"}) {
    if (!pak.Find(std::string("Assets/") + used)) std::printf("  left out: %s\n", used);
    CHECK(pak.Find(std::string("Assets/") + used) != nullptr);
  }
  for (const char* unused : {"Unused/nobody.png", "Unused/Old.gltf", "Unused/old.png"}) CHECK(pak.Find(std::string("Assets/") + unused) == nullptr);
  pak.Close();
  std::error_code ec;
  fs::remove_all(d, ec);
}

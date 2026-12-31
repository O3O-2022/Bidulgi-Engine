// Editor icons: every component type has its own icon, and every icon name the code uses has a drawing in all sizes.
#include "Core/Reflection.h"
#include "UI/IconAtlas.h"
#include "bdg_test.h"
#include <algorithm>
#include <filesystem>
#include <format>
#include <string>

using namespace bdg;

namespace {
bool Drawn(const std::string& name) {
  const std::filesystem::path dir = "Assets/Icons";
  bool ok = std::filesystem::exists(dir / (name + ".png"));
  for (const char* size : {"16", "24", "32"}) ok = ok && std::filesystem::exists(dir / size / (name + ".png"));
  return ok;
}
}

TEST_CASE("icons: every engine component has its own icon, drawn in every size") {
  int seen = 0;
  std::string missing;
  for (const TypeInfo* t : Registry::Instance().Types()) {
    if (std::find(t->tags.begin(), t->tags.end(), "Component") == t->tags.end()) continue;
    if (t->name.find("Test") != std::string::npos) continue; // components of this test program
    ++seen;
    const std::string icon = ComponentIconName(t->name);
    if (icon == "comp-component" || !Drawn(icon)) missing += t->name + " ";
  }
  CHECK(seen > 40);
  CHECK_EQ(missing, std::string());
}

TEST_CASE("icons: panels, files and plain objects") {
  CHECK(Drawn("brand")); // the logo in the menu bar
  for (const char* id : {"hierarchy", "scene", "game", "inspector", "project", "console", "buildlog", "profiler", "history", "settings", "ai", "vfx",
                         "sequencer", "runtimestate", "graphhistory", "graphsentence", "guide", "packages", "problems", "anim.skeleton",
                         "anim.timeline", "anim.details", "anim.graph"}) {
    const char* icon = PanelIconName(id);
    CHECK(icon && Drawn(icon));
  }
  for (const char* f : {"a.cs", "a.lua", "a.py", "a.cpp", "a.h", "a.graph", "a.animgraph", "a.anim", "a.montage", "a.sequence", "a.vfx", "a.terrain", "a.ui",
                        "a.material", "a.matinst", "a.scene", "a.prefab", "a.cube", "a.json", "a.hlsl", "a.ttf", "a.md", "a.csv", "a.wav", "a.png", "a.glb"}) {
    const std::string icon = FileIconName(f);
    CHECK(icon != "file" && Drawn(icon));
  }
  CHECK_EQ(std::string(ObjectIconName({"Transform"}, false)), std::string("obj-object"));
  CHECK_EQ(std::string(ObjectIconName({"Transform"}, true)), std::string("obj-group"));
  CHECK_EQ(std::string(ObjectIconName({"Transform", "Collider", "MeshRenderer"}, false)), std::string("comp-mesh"));
  CHECK_EQ(std::string(ObjectIconName({"Transform", "MyScript"}, false)), std::string("comp-script"));
}

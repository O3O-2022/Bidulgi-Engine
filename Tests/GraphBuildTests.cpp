// GX-2: the nodes a dropped wire offers all really connect (every pin kind), and Korean words find nodes.
#include "Assets/AssetDatabase.h"
#include "Core/Utf8Path.h"
#include "Graph/GraphDoc.h"
#include "Runtime/EditorModel.h"
#include "Runtime/GraphEditor.h"
#include "bdg_test.h"
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>

using namespace bdg;
namespace fs = std::filesystem;

namespace {
struct Studio {
  fs::path root;
  AssetDatabase db;
  EditorModel model;
  GraphEditor g;
  Studio() {
    root = fs::temp_directory_path() / "bdg-graphbuild-test";
    std::error_code ec;
    fs::remove_all(root, ec);
    fs::create_directories(root / "Assets", ec);
    db.Open(PathToU8(root / "Assets"));
    model.assets = &db;
    g.Open(model, "t.graph", true);
  }
  ~Studio() {
    GraphDocs::Instance().Close("t.graph");
    std::error_code ec;
    fs::remove_all(root, ec);
  }
};
} // namespace

TEST_CASE("GX-2: every node the link list offers really connects, for every pin kind") {
  Studio s;
  GraphEditor& g = s.g;
  CHECK(g.Doc() != nullptr);
  if (!g.Doc()) return;
  CHECK(g.CatalogSize() > 80);
  // one of every node, so each pin kind and type exists somewhere in the document
  std::vector<std::string> ops;
  for (const GraphEditor::LinkChoice& c : g.LinkChoices("", "", GraphEditor::LinkSide::ExecIn)) ops.push_back(c.op); // (empty: nothing yet)
  CHECK(ops.empty());
  float y = 0;
  std::vector<std::string> ids;
  for (const char* op : {"Event.Update", "Branch", "For", "Set", "Log", "Expr", "Op.+", "Op.<", "Op.And", "Op.Not", "Op.Clamp", "Api.Game.Spawn", "Api.Input.Pressed", "Api.Physics.Raycast",
                         "Health.Damage", "Health.Ratio", "Health.Get current", "Health.Set current", "Transform.Get position", "Transform.Set position"}) {
    const std::string id = g.AddNode(s.model, op, 0, y);
    y += 120;
    if (!id.empty()) ids.push_back(id);
  }
  CHECK(ids.size() >= 17); // (a library node may not exist in a build without that component)
  std::set<std::string> done; // each side + type once
  int tried = 0, bad = 0;
  for (const std::string& id : ids)
    for (const GraphEditor::PinRef& p : g.PinsOf(id)) {
      const std::string key = std::to_string((int)p.side) + p.type;
      if (!done.insert(key).second) continue;
      const std::vector<GraphEditor::LinkChoice> choices = g.LinkChoices(p.node, p.pin, p.side);
      CHECK(!choices.empty());
      for (const GraphEditor::LinkChoice& c : choices) {
#ifdef BDG_ASAN // about 10 minutes for all of them under AddressSanitizer: every 9th there, all in the normal build
        static size_t turn = 0;
        if (turn++ % 9) continue;
#endif
        ++tried;
        const std::string made = g.AddLinked(s.model, c, p.node, p.pin, p.side, 400, 40);
        const bool ok = !made.empty() && g.Linked(made, c, p.node, p.pin, p.side);
        if (!ok && ++bad <= 5) std::printf("  does not connect: %s -> %s %s (%s, side %d)\n", c.op.c_str(), p.node.c_str(), p.pin.c_str(), p.type.c_str(), (int)p.side);
        CHECK(s.model.bus.Undo()); // one undo step took it all back
      }
    }
  std::printf("  link list: %d choices tried over %zu pin kinds, %d did not connect\n", tried, done.size(), bad);
  CHECK(tried > 300);
  CHECK(done.size() >= 8);
  CHECK_EQ(bad, 0);
}

TEST_CASE("GX-2: a bool input is offered bool nodes, not Branch or Log; an exec output only offers nodes with an exec input") {
  Studio s;
  GraphEditor& g = s.g;
  const std::string br = g.AddNode(s.model, "Branch", 0, 0);
  auto has = [](const std::vector<GraphEditor::LinkChoice>& v, const char* op) {
    return std::any_of(v.begin(), v.end(), [&](const auto& c) { return c.op == op; });
  };
  const auto cond = g.LinkChoices(br, "cond", GraphEditor::LinkSide::In);
  CHECK(has(cond, "Op.>"));
  CHECK(has(cond, "Op.And"));
  CHECK(!has(cond, "Op.+")); // a number into a true / false pin
  CHECK(!has(cond, "Branch"));
  CHECK(!has(cond, "Log"));
  const auto next = g.LinkChoices(br, "true", GraphEditor::LinkSide::ExecOut);
  CHECK(has(next, "Log"));
  CHECK(has(next, "Set"));
  CHECK(!has(next, "Op.+"));
  CHECK(!has(next, "Event.Update"));
  const auto before = g.LinkChoices(br, "", GraphEditor::LinkSide::ExecIn);
  CHECK(has(before, "Event.Update"));
  CHECK(has(before, "Log"));
  CHECK(!has(before, "Op.+"));
}

TEST_CASE("GX-2: the node list finds nodes by Korean words") {
  Studio s;
  GraphEditor& g = s.g;
  auto finds = [&](const char* q, const char* op) {
    g.SetListFilter(q);
    const auto ops = g.ListOps();
    return std::find(ops.begin(), ops.end(), op) != ops.end();
  };
  CHECK(finds("곱하기", "Op.*"));
  CHECK(finds("multiply", "Op.*"));
  CHECK(finds("더하기", "Op.+"));
  CHECK(finds("만약", "Branch"));
  CHECK(finds("반복", "For"));
  CHECK(finds("시작", "Event.Start"));
  CHECK(finds("체력", "Health.Damage") || finds("Health", "Health.Damage")); // the component's own name always works
  CHECK(!finds("곱하기", "Op.+"));
  g.SetListFilter("");
  CHECK(g.ListOps().size() > 80);
  // a favourite is listed first and survives in the set
  g.ToggleFavorite("Op.*");
  CHECK(g.Favorites().count("Op.*") == 1);
  CHECK(g.ListOps().front() == "Op.*");
  g.ToggleFavorite("Op.*");
  CHECK(g.Favorites().empty());
}

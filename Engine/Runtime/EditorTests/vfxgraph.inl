// 6-VFX P-5: the graph screen of a Custom module (BDG_VFXGRAPH_TEST=1, BDG_ASSETS = a scratch folder, --frames 90,
// run at both UI scales). An effect with a Custom module opens in the VFX tab; "그래프 편집" (a real click) shows its
// nodes and the particle output node in the Graph tab:
//   opened   the nodes of the module, no error
//   nodes    the link list offers only nodes the CPU can run too (Add yes, TextureSample no)
//   follow   an edit that compiles reaches the .vfx by itself, the other lines unchanged; one undo takes it back
//   error    a broken input is an error on that node and the file keeps the last good graph
//   preview  the effect's picture is drawn beside the graph (a canvas too small for the panel has none)
namespace edtest_vfxgraph {
int opened = 0, nodes = 0, follow = 0, undo = 0, error = 0, preview = 0;
std::string key, before;
std::string File(bdg_engine* e) {
  std::ifstream f(bdg::PathU8(e->assets.Root() + "/Effects/G.vfx"), std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
} // namespace edtest_vfxgraph

void InjectVfxGraphTest(bdg_engine* e, int frame, float scale) {
  using namespace edtest_vfxgraph;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::GraphEditor& g = e->graphEditor;
  if (frame == 3) {
    std::filesystem::create_directories(bdg::PathU8(e->assets.Root() + "/Effects"));
    std::ofstream(bdg::PathU8(e->assets.Root() + "/Effects/G.vfx"), std::ios::binary)
        << R"({"vfx":"G"}
{"emitter":"E","max":500}
{"stage":"emitter-update","module":"SpawnRate","rate":200}
{"stage":"particle-spawn","module":"Lifetime","value":2}
{"stage":"particle-spawn","module":"VelocityCone","angle":20,"speed":2}
{"stage":"particle-spawn","module":"Size","value":0.1}
{"stage":"particle-update","module":"Custom","nodes":[{"id":"push","node":"Multiply","in":{"a":[0,6,0],"b":"dt"}},{"id":"v","node":"Add","in":{"a":"velocity","b":"push"}}],"out":{"Velocity":"v"}}
{"stage":"render","module":"Sprite","blend":"additive"}
)";
    if (m->assets) m->assets->Refresh();
    bdg::AnimAssets::Instance().Clear();
    e->vfxEditor.Open(*m, "Effects/G.vfx");
    OpenVfxTab(e);
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("vfx");
  }
  if (frame == 8) {
    e->vfxEditor.emitter = 0;
    e->vfxEditor.module = 4;
    if (bdg::Widget* d = e->editor->Find("vfx.details"); d && d->hidden) // a narrow tab: the details are behind "상세"
      if (float x, y; e->vfxEditor.ControlCenter("view.details", x, y))
        for (auto type : {bdg::InputEvent::Type::MouseMove, bdg::InputEvent::Type::MouseDown, bdg::InputEvent::Type::MouseUp})
          e->window.InjectEvent(bdg::InputEvent{type, x * scale, y * scale, 1});
  }
  if (frame == 14) {
    if (bdg::Widget* b = e->editor->Find("vfx.d.edit"); b && !b->hidden && b->w > 1)
      for (auto type : {bdg::InputEvent::Type::MouseMove, bdg::InputEvent::Type::MouseDown, bdg::InputEvent::Type::MouseUp})
        e->window.InjectEvent(bdg::InputEvent{type, (b->x + b->w * 0.5f) * scale, (b->y + b->h * 0.5f) * scale, 1});
    else bdg::LogWarn("vfxgraph test: no edit button");
  }
  if (frame == 22) {
    const bdg::GraphDoc* d = g.Doc();
    opened = d && d->vfx && d->graph->nodes.size() == 3 && d->graph->Find("out") && d->graph->Find("v") && g.ErrorNodes() == 0;
    if (!opened) return;
    g.SetListOpen(false);
    g.fitPending_ = true;
    key = g.DocKey();
    before = File(e);
    bool add = false, tex = false;
    for (const auto& c : g.LinkChoices("out", "Color", bdg::GraphEditor::LinkSide::In)) add |= c.op == "Mat.Add", tex |= c.op == "Mat.TextureSample";
    nodes = add && !tex;
  }
  if (!opened) return;
  if (frame == 30) g.SetInput(*m, "push", "a", "[0,-9,0]");
  if (frame == 38) {
    const std::string text = File(e);
    follow = text.find("[0,-9,0]") != std::string::npos && text.find("\"module\":\"SpawnRate\",\"rate\":200}") != std::string::npos;
    std::string err;
    m->bus.Undo(&err);
  }
  if (frame == 46) {
    undo = File(e).find("[0,6,0]") != std::string::npos;
    g.SetInput(*m, "v", "b", "ghost");
  }
  if (frame == 54) {
    const bdg::GraphDoc* d = g.Doc();
    const bdg::GraphNode *v = d->graph->Find("v"), *push = d->graph->Find("push");
    error = v && v->error.find("ghost") != std::string::npos && push && push->error.empty() && File(e).find("ghost") == std::string::npos;
    g.SetInput(*m, "v", "b", "push");
  }
  if (frame == 80) {
    float x, y, w, h;
    preview = !g.PreviewRect(x, y, w, h) || g.PreviewDrawn();
  }
}
void ReportVfxGraphTest(bdg_engine* e) {
  using namespace edtest_vfxgraph;
  float x = 0, y = 0, w = 0, h = 0;
  const bool panel = e->graphEditor.PreviewRect(x, y, w, h);
  bdg::LogInfo("vfxgraph test: opened={} nodes={} follow={} undo={} error={} preview={} (panel {})", opened, nodes, follow, undo, error, preview,
               panel ? 1 : 0);
}
BDG_EDITOR_TEST("BDG_VFXGRAPH_TEST", InjectVfxGraphTest, ReportVfxGraphTest)

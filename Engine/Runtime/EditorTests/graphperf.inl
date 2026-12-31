// A big graph (BDG_GRAPH_PERF_TEST=1, run in a project made by `bdg new <dir>`, --frames 80): 600 nodes of every
// common kind, drawn close (names and value boxes) and fitted (far). Logs the canvas's CPU time per frame and that
// no pin name, value box or output name overlap on the drawn rows.
namespace graphperftest {
std::string line = "(not run)";
}
void InjectGraphPerfTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  bdg::GraphEditor& g = e->graphEditor;
  static float close = 0, away = 0;
  static int clash = 0, shown = 0;
  if (frame == 3) {
    const std::string dir = e->assets.Root() + "/Graphs";
    std::filesystem::create_directories(bdg::PathU8(dir));
    std::ofstream f(bdg::PathU8(dir + "/Big.graph"), std::ios::binary);
    f << R"({"v":1,"vars":{"hp":{"type":"float","default":30}}})" << "\n";
    const char* const lines[] = {R"("op":"Event.Update")", R"("op":"Branch","in":{"cond":"hp<3"})", R"("op":"For","in":{"from":0,"to":3})",
                                 R"("op":"Set","in":{"var":"hp","value":"hp-1"})", R"("op":"Op.Max","in":{"a":"hp","b":2})", R"("op":"Api.Audio.Play","in":{"clip":"Hit.wav"})"};
    for (int i = 0; i < 600; ++i)
      f << std::format(R"({{"id":"n{}",{},"pos":[{},{}]}})", i, lines[i % 6], (i % 30) * 260, (i / 30) * 140) << "\n";
  }
  if (frame == 5) {
    if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1;
    e->assets.Refresh();
    g.Open(*m, "Graphs/Big.graph");
  }
  if (frame == 15) g.zoom = 1, g.panX = 20, g.panY = 20, g.SetListOpen(false); // the canvas alone
  if (frame >= 20 && frame < 40) close += g.DrawMs() / 20;
  if (frame == 30) clash = g.Clashes(*e->editor), shown = g.VisibleNodes();
  if (frame == 40) g.zoom = 0.2f;
  if (frame >= 45 && frame < 65) away += g.DrawMs() / 20;
  if (frame == 67) { // a variable renamed: the nodes and expressions that read it follow, one undo step takes it all back
    auto text = [&](const char* id, const char* pin) {
      const bdg::GraphNode* n = g.Doc()->graph->Find(id);
      const bdg::GraphNodeIn* in = n ? n->Input(pin) : nullptr;
      return in ? in->text : std::string();
    };
    bool ok = g.RenameVariable(*m, "hp", "health") && text("n1", "cond") == "health<3" && text("n3", "var") == "health" && text("n3", "value") == "health-1" &&
              g.Doc()->graph->vars.size() == 1 && g.Doc()->graph->vars[0].name == "health" && !g.RenameVariable(*m, "health", "time");
    m->bus.Undo();
    ok = ok && text("n1", "cond") == "hp<3" && text("n3", "var") == "hp" && g.Doc()->graph->vars[0].name == "hp";
    bdg::LogInfo("graph perf test: rename={}", ok ? 1 : 0);
  }
  if (frame == 66)
    bdg::LogInfo("graph perf test: clash={} shown={} of 600 close={:.2f}ms far={:.2f}ms ({} nodes drawn far)", clash, shown, close, away, g.VisibleNodes());
}
BDG_EDITOR_TEST("BDG_GRAPH_PERF_TEST", InjectGraphPerfTest, nullptr)

// Material graph editor (BDG_MATEDIT_TEST=1, run in a project made by `bdg new <dir>` as the working folder, --frames 150). A .material
// opens in the Graph tab as nodes and wires (the same canvas, node list, link search and small map as scripts): the nodes of the file
// and an output node, nothing red; a wire let go of the output's BaseColor offers only nodes that can feed it, and the choice is wired;
// the file saves with the header and parameter lines untouched and the new node in it (one undo step takes it back); a broken input
// puts its error on that node (the file still saves, the renderer keeps its last good shader). =before: the file open, nothing done.
void InjectMatEditTest(bdg_engine* e, int frame, float) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  static int stage = 0, stageFrame = 0, opened = 0, red = 0, link = 0, saved = 0, undo = 0, error = 0, node = 0, follow = 0, details = 0, drawn = 0, param = 0, nodeDetails = 0, ballWhite = 0, ballParam = 0;
  static std::string newId;
  const char* which = std::getenv("BDG_MATEDIT_TEST");
  const bool beforeOnly = which && std::string(which) == "before";
  bdg::GraphEditor& g = e->graphEditor;
  auto next = [&](int s) { stage = s; stageFrame = frame; };
  const int since = frame - stageFrame;
  const std::string rel = "Materials/M_Edit.material";
  const std::string file = e->assets.Root() + "/" + rel;
  auto readFile = [&] {
    std::ifstream f(bdg::PathU8(file), std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
  };
  switch (stage) {
  case 0:
    if (frame == 5) {
      std::filesystem::create_directories(bdg::PathU8(e->assets.Root() + "/Materials"));
      std::ofstream f(bdg::PathU8(file), std::ios::binary);
      f << "{\"material\":\"M_Edit\",\"domain\":\"surface\",\"shading\":\"lit\",\"blend\":\"opaque\"}\n"
           "{\"param\":\"BaseTint\",\"type\":\"color\",\"value\":\"#b8b2a6\"}\n{\"param\":\"Rough\",\"type\":\"float\",\"value\":0.8}\n"
           "{\"id\":\"n1\",\"node\":\"Fresnel\",\"in\":{\"exponent\":4},\"pos\":[40,40]}\n"
           "{\"id\":\"c1\",\"node\":\"Multiply\",\"in\":{\"a\":\"BaseTint\",\"b\":\"n1\"},\"pos\":[300,20]}\n"
           "{\"out\":\"BaseColor\",\"from\":\"c1\"}\n{\"out\":\"Roughness\",\"from\":\"Rough\"}\n";
      f.close();
      if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1;
      if (m->assets) m->assets->Refresh();
      g.Open(*m, rel);
      g.SetListOpen(false);
      next(1);
    }
    break;
  case 1:
    if (since == 4) {
      const bdg::GraphDoc* d = g.Doc();
      opened = d && d->material && d->graph->nodes.size() == 3 && d->graph->Find("out") && d->graph->Find("c1");
      red = d && g.ErrorNodes() == 0;
      node = g.CatalogSize() > 25;
      if (beforeOnly) { bdg::LogInfo("matedit test: before opened={} red={}", opened, red); next(9); break; }
      next(2);
    }
    break;
  case 2: { // a wire let go of BaseColor: only what can feed it; the choice is wired
    if (since == 2) {
      const auto choices = g.LinkChoices("out", "BaseColor", bdg::GraphEditor::LinkSide::In);
      bool add = false, tex = false;
      for (const auto& c : choices) { add |= c.op == "Mat.Add"; tex |= c.op == "Mat.TextureSample"; }
      for (const auto& c : choices)
        if (c.op == "Mat.Lerp") {
          newId = g.AddLinked(*m, c, "out", "BaseColor", bdg::GraphEditor::LinkSide::In, 600, 200);
          link = !newId.empty() && g.Linked(newId, c, "out", "BaseColor", bdg::GraphEditor::LinkSide::In) && add && tex;
        }
    }
    if (since == 4) {
      const bdg::GraphNodeIn* in = g.Doc()->graph->Find("out")->Input("BaseColor");
      link = link && in && in->text == newId && g.ErrorNodes() == 0;
      std::string err;
      saved = bdg::GraphDocs::Instance().Save(g.DocKey(), &err) ? 1 : 0;
      const std::string text = readFile();
      saved = saved && text.find("\"material\":\"M_Edit\"") != std::string::npos && text.find("\"param\":\"Rough\"") != std::string::npos &&
              text.find("\"id\":\"" + newId + "\",\"node\":\"Lerp\"") != std::string::npos && text.find("\"pos\":[300,20]") != std::string::npos;
      std::string e2;
      m->bus.Undo(&e2); // the node and its wire: one step
      undo = g.Doc()->graph->Find(newId) == nullptr && g.Doc()->graph->Find("out")->Input("BaseColor")->text == "c1";
      next(3);
    }
    break;
  }
  case 3: // a broken input: the error is on its node, the file still saves
    if (since == 2) g.SetInput(*m, "c1", "a", "ghost");
    if (since == 4) {
      const bdg::GraphNode* c1 = g.Doc()->graph->Find("c1");
      error = c1 && c1->error.find("ghost") != std::string::npos && g.Doc()->graph->Find("n1")->error.empty();
      std::string err;
      error = error && bdg::GraphDocs::Instance().Save(g.DocKey(), &err);
      g.SetInput(*m, "c1", "a", "BaseTint");
      bdg::LogInfo("matedit test: opened={} red={} node={} link={} saved={} undo={} error={}", opened, red, node, link, saved, undo, error);
      next(4);
    }
    break;
  case 4: // an edit that compiles reaches the file by itself (the preview and Details follow), the preview is drawn, Details shows the material
    if (since == 1) { g.fitPending_ = true; g.SetInput(*m, "c1", "b", "0.5"); }
    if (since == 12) {
      follow = readFile().find("\"b\":0.5") != std::string::npos;
      details = m->InspectedAsset() == rel;
      float px, py, pw, ph;
      drawn = g.PreviewDrawn() || !g.PreviewRect(px, py, pw, ph); // (a small canvas has no preview panel)
      bdg::LogInfo("matedit test: preview={} details={} follow={}", drawn, details, follow);
      next(5);
    }
    break;
  case 5: // Details lists the parameters; a value typed there reaches the file, and a later graph edit does not put the old one back
    if (since == 2) {
      bdg::Widget* f = e->editor->Find("insp.mp.Rough");
      if (f && f->onCommit) { f->text2 = "0.3"; f->onCommit(*f); }
      else bdg::LogInfo("matedit test: no Rough field in Details");
    }
    if (since == 6) g.SetInput(*m, "c1", "b", "0.6");
    if (since == 14) {
      const std::string text = readFile();
      const size_t at = text.find("\"param\":\"Rough\"");
      const size_t end = at == std::string::npos ? at : text.find('\n', at);
      param = at != std::string::npos && text.substr(at, end - at).find("0.3") != std::string::npos && text.find("\"b\":0.6") != std::string::npos;
      bdg::LogInfo("matedit test: param={}", param);
      if (!param) { std::string t2 = text; for (char& ch : t2) if (ch == '\n') ch = '|'; bdg::LogInfo("matedit file: {}", t2); }
      next(6);
    }
    break;
  case 6: // a selected node: Details lists its inputs, a value typed there goes to the node
    if (since == 1) g.SelectNode("c1");
    if (since == 6) {
      bdg::Widget* f = e->editor->Find("insp.node.a");
      if (f && f->onCommit) { f->text2 = "0.25"; f->onCommit(*f); }
    }
    if (since == 12) {
      const bdg::GraphNodeIn* in = g.Doc()->graph->Find("c1")->Input("a");
      nodeDetails = in && in->text == "0.25" && e->editor->Find("insp.node.b") && e->editor->Find("insp.mp.Rough");
      g.SetInput(*m, "c1", "a", "BaseTint");
      bdg::LogInfo("matedit test: node={}", nodeDetails);
      next(7);
    }
    break;
  case 7: // the ball is lit well enough to read: white constants and then the colour parameter, the middle of the picture is not black
    if (since == 1) { g.SetInput(*m, "c1", "a", "1"); g.SetInput(*m, "c1", "b", "1"); }
    if (since == 10 || since == 24) {
      int32_t w = 0, h = 0;
      std::vector<uint8_t> px;
      e->previews.ReadLive(w, h, px);
      long sum = 0, n = 0;
      for (int32_t y = h / 2 - 8; y < h / 2 + 8 && w > 16 && h > 16; ++y)
        for (int32_t x = w / 2 - 8; x < w / 2 + 8; ++x) { const size_t i = ((size_t)y * w + x) * 4; sum += px[i] + px[i + 1] + px[i + 2]; n += 3; }
      (since == 10 ? ballWhite : ballParam) = n ? (int)(sum / n) : -1;
      if (since == 10) g.SetInput(*m, "c1", "a", "BaseTint");
      if (since == 24) bdg::LogInfo("matedit test: ball={} (white {} param {})", ballWhite > 120 && ballParam > 60, ballWhite, ballParam);
    }
    if (since == 25) { m->Select("g5"); g.SetPreviewShape(2); } // the scene's ground (a Plane or a model): the preview on the selected object's mesh
    if (since == 32) { float px, py, pw, ph; bdg::LogInfo("matedit test: selmesh={}", g.PreviewDrawn() || !g.PreviewRect(px, py, pw, ph)); }
    if (since == 36) next(9);
    break;
  default: break;
  }
}
BDG_EDITOR_TEST("BDG_MATEDIT_TEST", InjectMatEditTest, nullptr)

// GX-3 a graph as sentences, the overview and the small map (BDG_GRAPH_SENTENCE_TEST=1, run in a project made by
// `bdg new <dir>` as the working folder, --frames 260). The "문장으로 보기" tab shows the graph in words; a click on a value chip
// types a new value (the graph node changes, nothing else moves), a click on a comparison chip picks another kind from a menu,
// both are single undo steps, a "그래프에서 보기" link shows a node the words cannot say, the overview lists events and variables,
// and a click in the small map moves the view. =before: the same graph without the new tab (its screenshot).
void InjectGraphSentenceTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  static int stage = 0, stageFrame = 0, shown = 0, links = 0, value = 0, kind = 0, kept = 0, undo = 0, link = 0, overview = 0, varsel = 0, map = 0, mapclick = 0;
  static std::map<std::string, std::pair<float, float>> placed;
  static float panBefore = 0;
  const char* which = std::getenv("BDG_GRAPH_SENTENCE_TEST");
  const bool beforeOnly = which && std::string(which) == "before";
  using T = bdg::InputEvent::Type;
  bdg::GraphEditor& g = e->graphEditor;
  bdg::UIContext& ui = *e->editor;
  auto at = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent({type, x * scale, y * scale, button}); };
  auto tap = [&](float x, float y) {
    at(T::MouseMove, x, y);
    at(T::MouseDown, x, y, 1);
    at(T::MouseUp, x, y, 1);
  };
  auto key = [&](bdg::Key k) {
    bdg::InputEvent ev{T::KeyDown};
    ev.key = k;
    e->window.InjectEvent(ev);
    bdg::InputEvent up{T::KeyUp};
    up.key = k;
    e->window.InjectEvent(up);
  };
  auto text = [&](const char* s) {
    bdg::InputEvent ev{T::Text};
    ev.text = s;
    e->window.InjectEvent(ev);
  };
  auto next = [&](int s) { stage = s; stageFrame = frame; };
  auto node = [&](const char* id) -> const bdg::GraphNode* { return g.Doc() ? g.Doc()->graph->Find(id) : nullptr; };
  auto item = [&](const char* part) -> int {
    const auto& items = ui.Menu();
    for (size_t i = 0; i < items.size(); ++i)
      if (items[i].label.find(part) != std::string::npos) return (int)i;
    return -1;
  };
  bdg::GraphSentencePanel& p = e->graphSentence;
  const int since = frame - stageFrame;
  float x = 0, y = 0, w = 0, h = 0;
  switch (stage) {
  case 0:
    if (frame == 5) {
      std::filesystem::create_directories(bdg::PathU8(e->assets.Root() + "/Graphs"));
      std::ofstream f(bdg::PathU8(e->assets.Root() + "/Graphs/Enemy.graph"), std::ios::binary);
      f << "{\"v\":1,\"vars\":{\"Health\":{\"type\":\"float\",\"default\":100},\"Speed\":{\"type\":\"float\",\"default\":4.5}}}\n"
           R"({"id":"up","op":"Event.Update","pos":[0,0]})" "\n"
           R"({"id":"st","op":"Event.Start","pos":[0,300]})" "\n"
           R"({"id":"low","op":"Op.<","in":{"a":"Health","b":20},"pos":[220,170]})" "\n"
           R"({"id":"mul","op":"Op.*","in":{"a":"Speed","b":1.5},"pos":[460,250]})" "\n"
           R"({"id":"br","op":"Branch","after":"up","in":{"cond":"low"},"true":"flee","false":"idle","pos":[220,0]})" "\n"
           R"({"id":"flee","op":"Set","in":{"var":"Speed","value":"mul"},"pos":[480,0]})" "\n"
           R"({"id":"idle","op":"Log","in":{"text":"'calm'"},"pos":[480,120]})" "\n"
           R"({"id":"odd","op":"Nonsense.Thing","after":"st","pos":[220,330]})" "\n";
      f.close();
      if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1;
      if (m->assets) m->assets->Refresh();
      g.Open(*m, "Graphs/Enemy.graph");
      g.SetListOpen(true); // (closed again before the map: a small window has no room for both)
      g.listMode = beforeOnly ? 0 : 1; // the overview
      next(1);
    }
    break;
  case 1:
    if (since == 4 && !beforeOnly)
      if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("graphsentence");
    if (beforeOnly) { if (since == 10) next(9); break; }
    if (since == 8) {
      shown = p.LineCount() >= 8 && p.LineText(0) == "매 프레임";
      bool found = false;
      for (int i = 0; i < p.LineCount(); ++i) found |= p.LineText(i) == "만약 Health 가 20 보다 작으면";
      shown = shown && found;
      links = p.LinkCount() == 1;
      if (!shown) for (int i = 0; i < p.LineCount(); ++i) bdg::LogInfo("graph sentence test: line {}: {}", i, p.LineText(i));
      for (const bdg::GraphNode& n : g.Doc()->graph->nodes) placed[n.id] = {n.x, n.y};
      next(2);
    }
    break;
  case 2: // the 20 chip: click, type 25, Enter
    if (since == 3 && p.ChipPos("low", "b", bdg::SentenceSeg::Value, x, y)) tap(x, y);
    if (since == 5 && p.Editing()) {
      key(bdg::Key::Backspace);
      key(bdg::Key::Backspace);
      text("25");
    }
    if (since == 7) key(bdg::Key::Enter);
    if (since == 10) {
      const bdg::GraphNodeIn* in = node("low") ? node("low")->Input("b") : nullptr;
      value = in && in->text == "25" && !p.Editing();
      bool line = false;
      for (int i = 0; i < p.LineCount(); ++i) line |= p.LineText(i) == "만약 Health 가 25 보다 작으면";
      value = value && line;
      next(3);
    }
    break;
  case 3: // the comparison chip: a menu of kinds
    if (since == 3 && p.ChipPos("low", "", bdg::SentenceSeg::Compare, x, y)) tap(x, y);
    if (since == 5) {
      if (ui.MenuOpen() && item("보다 크면") >= 0) {
        float mw, mh;
        if (ui.MenuItemRect((size_t)item("보다 크면"), x, y, mw, mh)) tap(x + mw * 0.5f, y + mh * 0.5f);
      } else bdg::LogInfo("graph sentence test: no kind menu (open {})", ui.MenuOpen());
    }
    if (since == 8) {
      kind = node("low") && node("low")->op == "Op.>";
      bool line = false;
      for (int i = 0; i < p.LineCount(); ++i) line |= p.LineText(i) == "만약 Health 가 25 보다 크면";
      kind = kind && line;
      kept = true; // every node is where it was, and every other node is as it was
      for (const bdg::GraphNode& n : g.Doc()->graph->nodes)
        if (placed.count(n.id)) kept = kept && placed[n.id].first == n.x && placed[n.id].second == n.y;
      kept = kept && g.Doc()->graph->nodes.size() == placed.size();
      std::string err;
      m->bus.Undo(&err); // the kind
      m->bus.Undo(&err); // the value
      undo = node("low") && node("low")->op == "Op.<" && node("low")->Input("b") && node("low")->Input("b")->text == "20";
      next(4);
    }
    break;
  case 4: // a node the words cannot say: a link that shows it in the graph
    if (since == 1) p.ScrollTo(1e6f); // a small panel: the end of the list
    if (since == 3 && p.LinkCount() == 1) {
      bool ok = false;
      for (int i = 0; i < p.LineCount(); ++i)
        if (p.LineText(i).find("그래프에서 보기") != std::string::npos) ok = true;
      if (ok && p.ChipPos("odd", "", bdg::SentenceSeg::Link, x, y)) tap(x, y);
    }
    if (since == 6) {
      link = g.Selected().count("odd") == 1;
      next(5);
    }
    break;
  case 5: // the overview: an event row shows its node, a variable row selects what uses it
    if (since == 3 && g.OverviewRowPos("event", "매 프레임", x, y)) tap(x, y);
    if (since == 5) {
      overview = g.listMode == 1 && g.Selected().count("up") == 1;
      if (g.OverviewRowPos("var", "Health", x, y)) tap(x, y);
    }
    if (since == 7) {
      varsel = g.Selected().count("low") == 1 && g.Selected().count("flee") == 0;
      next(6);
    }
    break;
  case 6: // the small map: shown, every node in it, a click moves the view
    if (since == 1) { const bdg::Widget* sc = e->editor->Find("scene"); if (sc && sc->w < 760) g.SetListOpen(false); }
    if (since == 3) {
      map = g.MinimapRect(x, y, w, h) && g.MinimapNodes() == (int)g.Doc()->graph->nodes.size();
      panBefore = g.panX;
      if (g.MinimapClickPoint("flee", x, y)) tap(x, y);
    }
    if (since == 6) {
      mapclick = std::fabs(g.panX - panBefore) > 5;
      bdg::LogInfo("graph sentence test: shown={} links={} value={} kind={} kept={} undo={} link={} overview={} varsel={} map={} mapclick={}", shown, links, value, kind,
                   kept, undo, link, overview, varsel, map, mapclick);
      if (g.listMode == 1) g.listMode = 1;
      next(7);
    }
    break;
  case 7: // the last frame: sentences, overview, map
    if (since == 2) { g.SelectNode("low"); }
    if (since == 6) next(9);
    break;
  default: break;
  }
}
BDG_EDITOR_TEST("BDG_GRAPH_SENTENCE_TEST", InjectGraphSentenceTest, nullptr)

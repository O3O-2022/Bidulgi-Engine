// GX-2 building a graph faster (BDG_GRAPH_BUILD_TEST=1, run in a project made by `bdg new <dir>` as the working folder,
// --frames 260). A wire let go on the empty canvas opens a list with only what can join that pin, the hot item shows a dashed
// ghost, "값 직접 쓰기" / "새 변수로 만들기" are in it (the variable is one undo step), exec outputs and inputs open lists too,
// Korean words find nodes, and the node list on the left takes a favourite, a click and a drag. =before: the same graph with the
// list closed, no popup (its screenshot).
void InjectGraphBuildTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  static int stage = 0, stageFrame = 0, menu = 0, hint = 0, ghost = 0, joined = 0, var = 0, varundo = 0, execout = 0, execin = 0, korean = 0, direct = 0,
             list = 0, fav = 0, dragrow = 0, click = 0;
  static size_t nodesBefore = 0, varsBefore = 0;
  static bool wide = true;
  const char* which = std::getenv("BDG_GRAPH_BUILD_TEST");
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
  auto drag = [&](float x0, float y0, float x1, float y1) {
    at(T::MouseMove, x0, y0);
    at(T::MouseDown, x0, y0, 1);
    for (int i = 1; i <= 4; ++i) at(T::MouseMove, x0 + (x1 - x0) * (float)i / 4, y0 + (y1 - y0) * (float)i / 4);
    at(T::MouseUp, x1, y1, 1);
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
  auto node = [&](const char* id) -> const bdg::GraphNode* { return g.Doc() ? g.Doc()->graph->Find(id) : nullptr; };
  auto next = [&](int s) { stage = s; stageFrame = frame; };
  auto item = [&](const char* part, bool exclude = false, const char* not_ = "") -> int { // a menu item whose label has `part`
    const auto& items = ui.Menu();
    for (size_t i = 0; i < items.size(); ++i)
      if (!items[i].header && items[i].label.find(part) != std::string::npos && !(exclude && items[i].label.find(not_) != std::string::npos)) return (int)i;
    return -1;
  };
  auto itemPos = [&](int i, float& x, float& y) {
    float w = 0, h = 0;
    return i >= 0 && ui.MenuItemRect((size_t)i, x, y, w, h) && ((x += w * 0.5f), (y += h * 0.5f), true);
  };
  auto spot = [&](float fx, float fy, float& x, float& y) { // a free place on the canvas near (fx, fy) of it: no node, note or map under it
    float cx, cy, cw, ch;
    if (!g.CanvasRect(cx, cy, cw, ch)) return false;
    const float px = cx + cw * fx, py = cy + ch * fy;
    float best = 1e9f;
    for (float gy = cy + 12; gy < cy + ch - 12; gy += 10)
      for (float gx = cx + 12; gx < cx + cw - 12; gx += 10) {
        if (g.OverNode(gx, gy, 14)) continue;
        const float d2 = (gx - px) * (gx - px) + (gy - py) * (gy - py);
        if (d2 < best) { best = d2; x = gx; y = gy; }
      }
    return best < 1e9f;
  };
  const int since = frame - stageFrame;
  float x = 0, y = 0, x2 = 0, y2 = 0;
  switch (stage) {
  case 0:
    if (frame == 5) {
      std::filesystem::create_directories(bdg::PathU8(e->assets.Root() + "/Graphs"));
      std::ofstream f(bdg::PathU8(e->assets.Root() + "/Graphs/Build.graph"), std::ios::binary);
      f << "{\"v\":1,\"vars\":{\"n\":{\"type\":\"float\",\"default\":0}}}\n"
           R"({"id":"up","op":"Event.Update","pos":[0,0]})" "\n"
           R"({"id":"br","op":"Branch","after":"up","in":{"cond":"true"},"pos":[200,0]})" "\n"
           R"({"id":"lg","op":"Log","after":"br.true","in":{"text":"'hi'"},"pos":[420,0]})" "\n"
           R"({"id":"fr","op":"For","in":{"from":"0","to":"3"},"pos":[420,120]})" "\n"
           R"({"id":"lg2","op":"Log","in":{"text":"'loose'"},"pos":[420,260]})" "\n";
      f.close();
      if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1;
      if (m->assets) m->assets->Refresh();
      g.Open(*m, "Graphs/Build.graph");
      // a wide view has the node list open the whole time; a small window (the graph view is ~330 units wide) keeps it closed for the
      // wires and opens it for its own steps, so the canvas has room
      const bdg::Widget* sc = e->editor->Find("scene");
      wide = sc && sc->w >= 760;
      g.SetListOpen(!beforeOnly && wide);
      next(1);
    }
    break;
  case 1: // a wire let go on the empty canvas from Branch.cond (a bool input)
    if (beforeOnly) { if (since == 8) next(9); break; }
    if (since == 4 && g.ControlCenter("fit", x, y)) tap(x, y);
    if (since == 8 && g.PinPos("br", "cond", "in", x, y) && spot(0.55f, 0.80f, x2, y2)) drag(x, y, x2, y2);
    if (since == 10) {
      menu = ui.MenuOpen() && item("값 직접 쓰기") >= 0 && item("새 변수로 만들기") >= 0 && item("Greater  >", true, ">=") >= 0 && item("Branch") < 0 && item("Log") < 0 && item("Multiply") < 0;
      hint = ui.MenuHint().find("cond") != std::string::npos;
      if (!menu) bdg::LogInfo("graph build test: menu items {} hint '{}'", ui.Menu().size(), ui.MenuHint());
      if (itemPos(item("Greater  >", true, ">="), x, y)) at(T::MouseMove, x, y);
    }
    if (since == 12) {
      ghost = g.GhostShown() > 0;
      if (itemPos(item("Greater  >", true, ">="), x, y)) tap(x, y);
    }
    if (since == 14) {
      const bdg::GraphNode* br = node("br");
      const bdg::GraphNodeIn* cond = br ? br->Input("cond") : nullptr;
      const std::string id = cond ? cond->text.substr(0, cond->text.find('.')) : std::string();
      const bdg::GraphNode* gt = node(id.c_str());
      joined = gt && gt->op == "Op.>" && gt->error.empty() && cond->text != "true";
      next(2);
    }
    break;
  case 2: // that new node's output let go on the empty canvas: "새 변수로 만들기" makes a variable and a Set node in one undo step
    if (since == 3) {
      varsBefore = g.Doc()->graph->vars.size();
      nodesBefore = g.Doc()->graph->nodes.size();
      const bdg::GraphNode* br = node("br");
      const bdg::GraphNodeIn* cond = br ? br->Input("cond") : nullptr;
      const std::string id = cond ? cond->text.substr(0, cond->text.find('.')) : std::string();
      if (g.PinPos(id, "out", "out", x, y) && spot(0.80f, 0.55f, x2, y2)) drag(x, y, x2, y2);
    }
    if (since == 5) {
      if (itemPos(item("새 변수로 만들기"), x, y)) tap(x, y);
      else bdg::LogError("graph build test: no 새 변수로 만들기 for an output");
    }
    if (since == 7) {
      var = g.Doc()->graph->vars.size() == varsBefore + 1 && g.Doc()->graph->nodes.size() == nodesBefore + 1;
      for (const bdg::GraphNode& n : g.Doc()->graph->nodes)
        if (n.op == "Set" && n.id != "dec") var = var && n.error.empty();
      std::string err;
      m->bus.Undo(&err); // one step takes the variable and the node away
      varundo = g.Doc()->graph->vars.size() == varsBefore && g.Doc()->graph->nodes.size() == nodesBefore;
      next(3);
    }
    break;
  case 3: // Log's "then" (an exec output) let go: only nodes with an exec input; lg2's exec input let go: only nodes that can come before
    if (since == 3 && g.PinPos("lg", "then", "exec-out", x, y) && spot(0.80f, 0.82f, x2, y2)) drag(x, y, x2, y2);
    if (since == 5) {
      const bool ok = ui.MenuOpen() && item("Log") >= 0 && item("Branch") >= 0 && item("Multiply") < 0 && item("시작할 때") < 0;
      if (itemPos(item("로그 남기기"), x, y) && ok) tap(x, y);
      else bdg::LogInfo("graph build test: exec list open {} log {} multiply {}", ui.MenuOpen(), item("Log"), item("Multiply"));
    }
    if (since == 7) {
      for (const bdg::GraphNode& n : g.Doc()->graph->nodes)
        if (n.op == "Log" && n.id != "lg" && n.id != "lg2" && n.after == "lg") execout = n.error.empty();
    }
    if (since == 8) g.fitPending_ = true; // the new node may have grown the graph past a small view
    if (since == 10 && g.PinPos("lg2", "", "exec-in", x, y) && spot(0.50f, 0.93f, x2, y2)) drag(x, y, x2, y2);
    if (since == 12) {
      const bool ok = ui.MenuOpen() && item("시작할 때") >= 0 && item("Log") >= 0 && item("Multiply") < 0;
      if (itemPos(item("시작할 때"), x, y) && ok) tap(x, y);
      else bdg::LogInfo("graph build test: exec-in list open {} start {} at {} {} (pin {})", ui.MenuOpen(), item("시작할 때"), x2, y2, g.PinPos("lg2", "", "exec-in", x, y));
    }
    if (since == 14) {
      const bdg::GraphNode* l2 = node("lg2");
      const std::string from = l2 ? l2->after.substr(0, l2->after.find('.')) : std::string();
      const bdg::GraphNode* ev = node(from.c_str());
      execin = ev && ev->op == "Event.Start";
      next(4);
    }
    break;
  case 4: // For.to (a number input): typing 곱하기 narrows the list to Multiply; Esc closes; 값 직접 쓰기 starts typing in the field
    if (since == 3 && g.PinPos("fr", "to", "in", x, y) && spot(0.60f, 0.40f, x2, y2)) drag(x, y, x2, y2);
    if (since == 5) text("곱하기");
    if (since == 7) {
      korean = ui.MenuOpen() && item("곱하기") >= 0 && item("더하기") < 0 && item("Log") < 0;
      if (!korean) bdg::LogInfo("graph build test: 곱하기 -> {} items", ui.Menu().size());
      key(bdg::Key::Escape);
    }
    if (since == 9 && g.PinPos("fr", "to", "in", x, y) && spot(0.60f, 0.40f, x2, y2)) drag(x, y, x2, y2);
    if (since == 11 && itemPos(item("값 직접 쓰기"), x, y)) tap(x, y);
    if (since == 13) {
      direct = g.Editing();
      key(bdg::Key::Escape);
      next(5);
    }
    break;
  case 5: // the node list: a favourite, a drag onto the canvas, a click (rows are found by their search words)
    if (since == 1) g.SetListOpen(true), g.listMode = 0; // the node list, not 내 그래프
    if (since == 2) g.SetListFilter("더하기");
    if (since == 4) {
      list = g.listOpen && g.ListRowPos("Op.+", x, y);
      if (list) tap(x - 92, y); // its star
    }
    if (since == 6) {
      fav = g.Favorites().count("Op.+") == 1;
      nodesBefore = g.Doc()->graph->nodes.size();
      g.SetListFilter("빼기");
    }
    if (since == 8 && g.ListRowPos("Op.-", x, y) && spot(0.70f, 0.30f, x2, y2)) drag(x, y, x2, y2);
    if (since == 10) {
      const size_t n = g.Doc()->graph->nodes.size();
      dragrow = n == nodesBefore + 1;
      nodesBefore = n;
      g.SetListFilter("큰 쪽");
    }
    if (since == 12 && g.ListRowPos("Op.Max", x, y)) tap(x, y);
    if (since == 14) {
      click = g.Doc()->graph->nodes.size() == nodesBefore + 1;
      g.SetListFilter("");
      bdg::LogInfo("graph build test: menu={} hint={} ghost={} joined={} var={} varundo={} execout={} execin={} korean={} direct={} list={} fav={} dragrow={} click={}",
                   menu, hint, ghost, joined, var, varundo, execout, execin, korean, direct, list, fav, dragrow, click);
      next(6);
    }
    break;
  case 6: // the last frame shows the list open on a number input, the ghost on its hot item
    if (since == 1 && !wide) g.SetListOpen(false);
    if (since == 3 && g.PinPos("fr", "from", "in", x, y) && spot(0.62f, 0.62f, x2, y2)) drag(x, y, x2, y2);
    if (since == 6 && itemPos(item("곱하기"), x, y)) at(T::MouseMove, x, y);
    if (since == 8) next(9);
    break;
  default: break;
  }
}
BDG_EDITOR_TEST("BDG_GRAPH_BUILD_TEST", InjectGraphBuildTest, nullptr)

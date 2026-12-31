// GX-1b the graph editor while the game plays, and note boxes (BDG_GRAPH_DRAW_TEST=1, run in a project made by
// `bdg new <dir>` as the working folder, --frames 260). Two guards use one graph (hp falls each frame; below 20 the
// Branch takes "flee"). Before playing: F9 and a corner click set breakpoints, C puts a note around two nodes, the
// note's title drags them along (one undo step), a click on the title renames it, its corner resizes it. Playing:
// "보는 중" picks Guard 2, the exec lines it ran are thick, data wires carry values, wire colours follow the type,
// the breakpoint on flee stops the game with a "여기서 멈춤" note saying why, 계속 (F5) goes on. =before stops at
// the breakpoint (its screenshot).
void InjectGraphDrawTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  static int stage = 0, stageFrame = 0, bp = 0, corner = 0, note = 0, carry = 0, undo = 0, rename = 0, resize = 0, watch = 0, live = 0,
             chips = 0, colors = 0, why = 0, cont = 0, fit = 1, clash = 0, heldAt = -1;
  static float lowX0 = 0, lowY0 = 0, noteW0 = 0;
  static std::string noteId;
  const char* which = std::getenv("BDG_GRAPH_DRAW_TEST");
  const bool beforeOnly = which && std::string(which) == "before";
  using T = bdg::InputEvent::Type;
  bdg::GraphEditor& g = e->graphEditor;
  bdg::GraphTrace& t = e->graphTrace;
  auto at = [&](T type, float x, float y, int button = 0, bool shift = false) {
    bdg::InputEvent ev{type, x * scale, y * scale, button};
    ev.shift = shift;
    e->window.InjectEvent(ev);
  };
  auto click = [&](float x, float y, bool shift = false) {
    at(T::MouseMove, x, y);
    at(T::MouseDown, x, y, 1, shift);
    at(T::MouseUp, x, y, 1, shift);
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
  auto head = [&](const char* id, float& x, float& y) { // a free spot near a node's top-right corner (not a field or a pin)
    float w, h;
    if (!g.NodeRect(id, x, y, w, h)) return false;
    const bool small = w < 150 * g.zoom; // an operator: no title row, its fields fill the left, the symbol is in the middle of the right part
    // (a pin's hit circle is at least 6 px, so on a small node the spot is the symbol's, away from the output dot at the right edge)
    x += small ? w * 0.72f : w * 0.5f;
    y += small ? h * 0.5f : 12 * g.zoom;
    return true;
  };
  auto node = [&](const char* id) -> const bdg::GraphNode* { return g.Doc() ? g.Doc()->graph->Find(id) : nullptr; };
  auto next = [&](int s) { stage = s; stageFrame = frame; };
  const int since = frame - stageFrame;
  float x = 0, y = 0, w = 0, h = 0;
  switch (stage) {
  case 0:
    if (frame == 5) {
      std::filesystem::create_directories(bdg::PathU8(e->assets.Root() + "/Graphs"));
      std::ofstream f(bdg::PathU8(e->assets.Root() + "/Graphs/Guard.graph"), std::ios::binary);
      f << "{\"v\":1,\"vars\":{\"hp\":{\"type\":\"float\",\"default\":30},\"speed\":{\"type\":\"float\",\"default\":0}}}\n"
           R"({"id":"up","op":"Event.Update","pos":[0,0]})" "\n"
           R"({"id":"dec","op":"Set","after":"up","in":{"var":"hp","value":"0*hp*hp*hp+0*hp+0*hp+hp-1"},"pos":[240,0]})" "\n"
           R"({"id":"low","op":"Op.<","in":{"a":"hp","b":20},"pos":[240,170]})" "\n"
           R"({"id":"mul","op":"Op.*","in":{"a":"hp","b":1.5},"pos":[480,250]})" "\n"
           R"({"id":"br","op":"Branch","after":"dec","in":{"cond":"low"},"true":"flee","false":"idle","pos":[480,0]})" "\n"
           R"({"id":"flee","op":"Set","in":{"var":"speed","value":"mul"},"pos":[740,0]})" "\n"
           R"({"id":"idle","op":"Set","in":{"var":"speed","value":"0"},"pos":[740,150]})" "\n";
      f.close();
      std::string err;
      for (const char* id : {"gd1", "gd2"}) {
        m->bus.Execute(bdg::Command{"add", "", std::format(R"({{"name":"Guard {}","id":"{}"}})", id[2], id)}, &err);
        m->bus.Execute(bdg::Command{"addcomp", id, R"({"type":"GraphBehaviour","value":{"graph":"Graphs/Guard.graph"}})"}, &err);
      }
      if (!err.empty()) bdg::LogWarn("graph draw test: {}", err);
      m->Select("gd1"); // the history tab would watch this one: the picker changes it
      if (bdg::Widget* tabs = e->editor->Find("ws.tabs")) tabs->selectedIndex = 1;
      if (m->assets) m->assets->Refresh();
      g.Open(*m, "Graphs/Guard.graph");
      next(1);
    }
    break;
  case 1: // breakpoints: F9 on the selected flee, then a click on idle's corner (on) and again (off)
    if (since == 4 && head("flee", x, y)) { click(x, y); key(bdg::Key::F9); }
    if (since == 7) {
      bp = t.breakpoints.count("flee") > 0;
      if (g.NodeRect("idle", x, y, w, h)) click(x + 1, y + 1);
    }
    if (since == 9) {
      corner = t.breakpoints.count("idle") > 0;
      if (g.NodeRect("idle", x, y, w, h)) click(x + 1, y + 1);
    }
    if (since == 11) {
      corner = corner && !t.breakpoints.count("idle");
      // a note around low and mul: click one, shift-click the other, C
      if (head("low", x, y)) click(x, y);
    }
    if (since == 12 && head("mul", x, y)) click(x, y, true); // one click a frame (two in one frame read as a double-click)
    if (since == 13) key(bdg::Key::C);
    if (since == 15) {
      const bdg::GraphDoc* d = g.Doc();
      for (const bdg::GraphNode& n : d->graph->nodes)
        if (n.op == "Note") noteId = n.id;
      float nx = 0, ny = 0, nw = 0, nh = 0;
      note = !noteId.empty() && g.NoteRect(noteId, nx, ny, nw, nh) && node(noteId.c_str())->error.empty();
      if (!note) bdg::LogInfo("graph draw test: note '{}' rect {} selected {}", noteId, g.NoteRect(noteId, nx, ny, nw, nh), g.Selected().size());
      for (const char* id : {"low", "mul"})
        if (!g.NodeRect(id, x, y, w, h) || !(x >= nx && y >= ny && x + w <= nx + nw && y + h <= ny + nh)) note = 0;
      lowX0 = node("low")->x;
      lowY0 = node("low")->y;
      noteW0 = nw;
      drag(nx + 60, ny + std::min(12.f, 15 * g.zoom), nx + 120, ny + std::min(12.f, 15 * g.zoom) + 40); // the title (30 units high at zoom 1, 9 px at 0.3), 60 x 40 px on screen
    }
    if (since == 18) {
      const float dx = 60 / g.zoom, dy = 40 / g.zoom;
      carry = std::fabs(node("low")->x - lowX0 - dx) < 1.5f && std::fabs(node("low")->y - lowY0 - dy) < 1.5f && std::fabs(node("mul")->x - 480 - dx) < 1.5f;
      std::string err;
      m->bus.Undo(&err); // one step: the note and both nodes back
    }
    if (since == 20) {
      undo = std::fabs(node("low")->x - lowX0) < 0.5f && std::fabs(node("mul")->x - 480) < 0.5f;
      float nx = 0, ny = 0, nw = 0, nh = 0;
      if (g.NoteRect(noteId, nx, ny, nw, nh)) click(nx + 60, ny + std::min(12.f, 15 * g.zoom)); // selected already: renames
    }
    if (since == 22) {
      key(bdg::Key::Backspace);
      key(bdg::Key::Backspace);
      text("체력 낮음");
      key(bdg::Key::Enter);
    }
    if (since == 24) {
      const bdg::GraphNodeIn* in = node(noteId.c_str()) ? node(noteId.c_str())->Input("text") : nullptr;
      rename = in && in->text == "체력 낮음";
      float nx = 0, ny = 0, nw = 0, nh = 0;
      if (g.NoteRect(noteId, nx, ny, nw, nh)) drag(nx + nw - 4, ny + nh - 4, nx + nw + 36, ny + nh + 26);
    }
    if (since == 27) {
      float nx = 0, ny = 0, nw = 0, nh = 0;
      resize = g.NoteRect(noteId, nx, ny, nw, nh) && std::fabs(nw - noteW0 - 40) < 2.f;
      m->Select("gd1");
      TogglePlay(e);
      next(2);
    }
    break;
  case 2: // the picker lists both guards; pick Guard 2
    if (since == 3) // the user looks at the graph while it plays (play brings the Game tab to the front)
      if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("scene");
    if (since == 6) {
      if (g.ControlCenter("watch", x, y)) click(x, y);
      else bdg::LogInfo("graph draw test: no picker (targets {})", g.WatchTargets(*m).size());
    }
    if (since == 8) {
      const auto& items = e->editor->Menu();
      for (size_t i = 0; i < items.size(); ++i)
        if (items[i].label == "Guard 2" && e->editor->MenuItemRect(i, x, y, w, h)) click(x + w * 0.5f, y + h * 0.5f);
    }
    if (since == 10) {
      watch = t.object == "gd2" && g.WatchTargets(*m).size() == 2;
      next(3);
    }
    if (since > 60) next(3);
    break;
  case 3: // live: before hp < 20 the false side runs (thick exec lines, grey true), data wires have values
    if (since == 1 && g.zoom < 0.5f) { g.zoom = 0.6f; g.panX = 12; g.panY = 12; } // a small window fits the graph at 0.3, where chips are left out: look closer
    if (since >= 3 && g.Live()) {
      live = g.TakenWires() >= 2;
      chips = g.ValueChips() >= 2 && g.ChipsOverSymbols() == 0; // and none covers an operator's < or *
      if (g.ChipsOverSymbols()) bdg::LogInfo("graph draw test: {} value chips cover an operator symbol", g.ChipsOverSymbols());
      colors = g.WireType("br", "cond") == "bool" && g.WireType("flee", "value") == "number" && g.WireType("dec", "") == "exec";
      g.fitPending_ = true; // (the whole graph again for the stop note)
      next(4);
    } else if (since > 60) next(4);
    break;
  case 4: // hp < 20: held at flee, paused, the note says why
    if (e->play.Graphs().Held() > 0 && e->play.Paused()) {
      if (heldAt < 0) heldAt = frame;
      if (frame - heldAt < 4) break;
      why = g.WhyNote().find("여기서 멈춤") != std::string::npos && g.WhyNote().find("low = True 이라서 True") != std::string::npos;
      if (!why) bdg::LogInfo("graph draw test: why note = {}", g.WhyNote());
      const bdg::Widget* scene = e->editor->Find("scene");
      for (const char* id : {"file", "save", "find", "fit", "menu", "watch", "step", "continue"})
        if (!g.ControlCenter(id, x, y) || !scene || x > scene->x + scene->w) fit = 0;
      clash += g.Clashes(*e->editor) + g.DetailsClashes(*e->editor); // pin rows; Details lines inside the panel
      if (beforeOnly) {
        bdg::LogInfo("graph draw test: before bp={} live={} chips={} why={}", bp, live, chips, why);
        next(9);
        break;
      }
      t.breakpoints.clear();
      if (g.ControlCenter("continue", x, y)) click(x, y);
      next(5);
    } else if (since > 120) next(5);
    break;
  case 5:
    if (since >= 10) {
      cont = e->play.Graphs().Held() == 0 && !e->play.Paused();
      bdg::LogInfo("graph draw test: bp={} corner={} note={} carry={} undo={} rename={} resize={} watch={} live={} chips={} colors={} why={} cont={} fit={} clash={}",
                   bp, corner, note, carry, undo, rename, resize, watch, live, chips, colors, why, cont, fit, clash);
      next(9);
    }
    break;
  default: break;
  }
}
BDG_EDITOR_TEST("BDG_GRAPH_DRAW_TEST", InjectGraphDrawTest, nullptr)

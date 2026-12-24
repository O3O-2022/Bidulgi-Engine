// GX-1 the 실행 기록 tab (BDG_GRAPH_HISTORY_TEST=1, run in a project made by `bdg new <dir>` as the working folder,
// --frames 240). A "Bot" with a small graph (a counter and a Branch) plays with a breakpoint on the Branch's true
// side: the tab watches Bot, the game pauses there and the tab comes to the front with where and why; a click on an
// older frame shows that frame's values; 한 노드 (F10) runs one node; 계속 (F5) without the breakpoint lets the game
// go on. =before stops at the breakpoint (its screenshot).
void InjectGraphHistoryTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  static int stage = 0, stageFrame = 0, watch = 0, hit = 0, why = 0, replay = 0, stepped = 0, cont = 0, fit = 1, picked = -1, hitAt = -1;
  static std::string bot;
  const char* which = std::getenv("BDG_GRAPH_HISTORY_TEST");
  const bool beforeOnly = which && std::string(which) == "before";
  using T = bdg::InputEvent::Type;
  auto click = [&](const std::string& id) {
    const bdg::Widget* w = e->editor->Find(id);
    if (!w || w->hidden || w->w <= 0) {
      bdg::LogWarn("graph history test: no widget {}", id);
      return false;
    }
    const float x = (w->x + w->w * 0.5f) * scale, y = (w->y + w->h * 0.5f) * scale;
    e->window.InjectEvent(bdg::InputEvent{T::MouseMove, x, y, 0});
    e->window.InjectEvent(bdg::InputEvent{T::MouseDown, x, y, 1});
    e->window.InjectEvent(bdg::InputEvent{T::MouseUp, x, y, 1});
    return true;
  };
  auto next = [&](int s) { stage = s; stageFrame = frame; };
  const int since = frame - stageFrame;
  bdg::GraphRunner& g = e->play.Graphs();
  bdg::GraphTrace& t = e->graphTrace;
  switch (stage) {
  case 0: // a graph file and an object that uses it, then play
    if (frame == 5) {
      std::filesystem::create_directories(bdg::PathU8(e->assets.Root() + "/Graphs"));
      std::ofstream f(bdg::PathU8(e->assets.Root() + "/Graphs/Bot.graph"), std::ios::binary);
      f << "{\"v\":1,\"vars\":{\"n\":{\"type\":\"float\",\"default\":0},\"m\":{\"type\":\"float\",\"default\":0}}}\n"
           R"({"id":"up","op":"Event.Update"})" "\n"
           R"({"id":"inc","op":"Set","after":"up","in":{"var":"n","value":"n+1"}})" "\n"
           R"({"id":"br","op":"Branch","after":"inc","in":{"cond":"n>=20"},"true":"big","false":"small"})" "\n"
           R"({"id":"big","op":"Set","in":{"var":"m","value":"n*10"},"then":"done"})" "\n"
           R"({"id":"done","op":"Set","in":{"var":"k","value":"1"}})" "\n"
           R"({"id":"small","op":"Set","in":{"var":"m","value":"n"}})" "\n";
      f.close();
      std::string err;
      bot = "ghbot";
      m->bus.Execute(bdg::Command{"add", "", R"({"name":"Bot","id":"ghbot"})"}, &err);
      m->bus.Execute(bdg::Command{"addcomp", bot, R"({"type":"GraphBehaviour","value":{"graph":"Graphs/Bot.graph"}})"}, &err);
      if (!err.empty()) bdg::LogWarn("graph history test: {}", err);
      m->Select(bot);
      t.breakpoints = {"big"};
      TogglePlay(e);
      next(1);
    }
    break;
  case 1: // watching Bot, frames piling up
    if (t.object == bot && t.History().size() >= 3) {
      const bdg::Widget* dw = e->editor->Find("dock");
      watch = dw && dw->dock && dw->dock->FindLeaf("graphhistory") >= 0 && e->editor->Find("graphhistory.watch")->text.find("Bot") != std::string::npos;
      next(2);
    } else if (since > 120) next(9);
    break;
  case 2: // n reaches 20: held at big, paused, the tab in front with where and why
    if (g.Held() > 0 && e->play.Paused()) {
      if (hitAt < 0) hitAt = frame;
      if (frame - hitAt < 4) break; // let the tab rebuild
      const bdg::Widget* dw = e->editor->Find("dock");
      const int leaf = dw->dock->FindLeaf("graphhistory");
      const bdg::Widget* stop = e->editor->Find("graphhistory.stop");
      hit = t.StoppedAt() == "big" && dw->dock->nodes[leaf].sel < (int)dw->dock->nodes[leaf].tabs.size() &&
            dw->dock->nodes[leaf].tabs[(size_t)dw->dock->nodes[leaf].sel] == "graphhistory";
      why = stop && !e->editor->Find("graphhistory.stoprow")->hidden && stop->text.find("br: cond = 1 → true → big") != std::string::npos;
      const bdg::Widget* panel = e->editor->Find("graphhistory");
      for (const char* id : {"graphhistory.pick", "graphhistory.step", "graphhistory.continue"})
        if (const bdg::Widget* b = e->editor->Find(id); !b || !panel || b->x + b->w > panel->x + panel->w + 0.5f) fit = 0;
      if (beforeOnly) {
        bdg::LogInfo("graph history test: before watch={} hit={} why={}", watch, hit, why);
        next(9);
        break;
      }
      // an older frame, the nearest one that is a row on screen (a small window shows only the first rows)
      picked = t.History()[t.History().size() - 3].frame;
      for (int k = (int)t.History().size() - 2; k >= 0; --k) {
        const bdg::GraphTraceFrame& cand = t.History()[(size_t)k];
        const bdg::Widget* row = e->editor->Find(std::format("graphhistory.frame.{}", cand.frame));
        const bdg::Widget* dwh = e->editor->Find("dock");
        const int leafh = dwh && dwh->dock ? dwh->dock->FindLeaf("graphhistory") : -1;
        if (leafh < 0) break;
        const auto& r = dwh->dock->nodes[(size_t)leafh].rect; // the group's visible area: a row below it cannot be clicked
        if (row && row->y >= r.y && row->y + row->h <= r.y + r.h && cand.Value("br.cond")) { picked = cand.frame; break; }
      }
      // the click on that row; when the dock is so short that no older row is on screen (a 480 px window shows one row), the same
      // thing the click does: Pick (the rows below the fold are reached with the 더 오래된 button, which is off screen too)
      const bdg::Widget* pr = e->editor->Find(std::format("graphhistory.frame.{}", picked));
      const bdg::Widget* dwp = e->editor->Find("dock");
      const int lp = dwp && dwp->dock ? dwp->dock->FindLeaf("graphhistory") : -1;
      const bool onScreen = pr && lp >= 0 && pr->y >= dwp->dock->nodes[(size_t)lp].rect.y && pr->y + pr->h <= dwp->dock->nodes[(size_t)lp].rect.y + dwp->dock->nodes[(size_t)lp].rect.h;
      if (onScreen) click(std::format("graphhistory.frame.{}", picked));
      else e->graphHistory.Pick(picked);
      next(3);
    } else if (since > 150) next(9);
    break;
  case 3:
    if (since >= 4) {
      const bdg::GraphTraceFrame* f = e->graphHistory.Shown(t);
      const bdg::Widget* title = e->editor->Find("graphhistory.title");
      replay = e->graphHistory.Viewing() == picked && f && f->frame == picked && f->Value("br.cond") &&
               title && title->text.find(std::format("프레임 {}", picked)) != std::string::npos;
      click("graphhistory.step"); // F10: big runs, held at done
      next(4);
    }
    break;
  case 4:
    if (since >= 4) {
      stepped = g.Held() == 1 && t.StoppedAt() == "done" && e->play.Paused();
      t.breakpoints.clear();
      click("graphhistory.continue"); // F5
      next(5);
    }
    break;
  case 5:
    if (since >= 10) {
      cont = g.Held() == 0 && !e->play.Paused() && g.VarsJson(bot).find("\"k\":1") != std::string::npos;
      bdg::LogInfo("graph history test: watch={} hit={} why={} replay={} step={} cont={} fit={}", watch, hit, why, replay, stepped, cont, fit);
      next(9);
    }
    break;
  default: break;
  }
}
BDG_EDITOR_TEST("BDG_GRAPH_HISTORY_TEST", InjectGraphHistoryTest, nullptr)

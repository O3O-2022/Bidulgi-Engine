// UX-2 the guide tab (BDG_GUIDE_TEST=1 with BDG_TUTORIAL=1, run in a project made by `bdg new <dir>` as the working folder).
// The guide opens by itself as the first left tab ("6개 중 0개 완료"); 위치 보기 outlines the GameObject menu with a
// bubble; 대신 해 줘 on five steps in a row each ticks one more step (the panel follows the scene); one undo takes the last
// one back; 가이드 닫기 removes the tab; Help > 가이드 brings it back. =before stops with the bubble up (its screenshot).
// Run with --frames 200.
void InjectGuideTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor) return;
  static int stage = 0, stageFrame = 0, opened = 0, point = 0, doit = 0, undo = 0, closed = 0, reopen = 0, fit = 1, did = 0;
  const char* which = std::getenv("BDG_GUIDE_TEST");
  const bool beforeOnly = which && std::string(which) == "before";
  using T = bdg::InputEvent::Type;
  auto click = [&](const char* id) {
    const bdg::Widget* w = e->editor->Find(id);
    if (!w || w->hidden || w->w <= 0) {
      bdg::LogWarn("guide test: no widget {}", id);
      return false;
    }
    const float x = (w->x + w->w * 0.5f) * scale, y = (w->y + w->h * 0.5f) * scale;
    e->window.InjectEvent(bdg::InputEvent{T::MouseMove, x, y, 0});
    e->window.InjectEvent(bdg::InputEvent{T::MouseDown, x, y, 1});
    e->window.InjectEvent(bdg::InputEvent{T::MouseUp, x, y, 1});
    return true;
  };
  auto shown = [&](const char* id) {
    const bdg::Widget* w = e->editor->Find(id);
    return w && !w->hidden && w->w > 0;
  };
  auto next = [&](int s) { stage = s; stageFrame = frame; };
  const int since = frame - stageFrame;
  bdg::Tutorial& t = e->tutorial;
  switch (stage) {
  case 0: // the guide opened by itself, as the first tab beside Hierarchy
    if (shown("guide.close") && shown("guide.show")) {
      const bdg::Widget* dw = e->editor->Find("dock");
      const int leaf = dw && dw->dock ? dw->dock->FindLeaf("guide") : -1;
      // the first tab of the left-most group (beside Hierarchy when it is there; a narrow layout keeps Hierarchy on the right)
      const bdg::Widget* scene = e->editor->Find("scene");
      const bool left = scene && e->editor->Find("guide.close")->x < scene->x;
      opened = t.active && t.doneCount == 0 && leaf >= 0 && dw->dock->nodes[leaf].tabs.front() == "guide" && left &&
               e->editor->Find("guide.progress")->text == "6개 중 0개 완료";
      click("guide.show");
      next(1);
    } else if (frame > 120) next(9);
    break;
  case 1: // 위치 보기: the GameObject menu with its bubble
    if (since >= 3) {
      point = t.pointing == 0 && (shown("menu.gameobject") || shown("menu.more")); // (a narrow window folds the menus behind one button)
      fit = fit && t.Fits();
      next(beforeOnly ? 9 : 2);
      if (beforeOnly) bdg::LogInfo("guide test: before opened={} point={}", opened, point);
    }
    break;
  case 2: // 대신 해 줘, five times: one more step done each time
    if (since >= 4) {
      if (did > 0 && t.doneCount != (size_t)did) bdg::LogWarn("guide test: after {} 대신 해 줘, {} steps done", did, t.doneCount);
      if (did == 5) {
        doit = t.doneCount == 5 && t.step == 5 && t.pointing < 0;
        m->bus.Undo();
        next(3);
      } else if (click("guide.do")) ++did, stageFrame = frame;
    }
    break;
  case 3: // one undo: the last step (the score) is open again
    if (since >= 3) {
      undo = t.doneCount == 4 && t.step == 4 && shown("guide.do");
      m->bus.Redo();
      click("guide.close");
      next(4);
    }
    break;
  case 4: // closed: the tab is gone
    if (since >= 3) {
      const bdg::Widget* dw = e->editor->Find("dock");
      closed = !t.active && t.skipped && dw && dw->dock && dw->dock->FindLeaf("guide") < 0;
      t.Start(TutorialSignals(e)); // Help > 가이드
      next(5);
    }
    break;
  case 5:
    if (since >= 3) {
      reopen = t.active && shown("guide.close") && t.doneCount == 5;
      bdg::LogInfo("guide test: opened={} point={} doit={} undo={} closed={} reopen={} fit={} ({})", opened, point, doit, undo, closed, reopen, fit,
                   e->guide.Status());
      next(9);
    }
    break;
  default: break;
  }
}
BDG_EDITOR_TEST("BDG_GUIDE_TEST", InjectGuideTest, nullptr)

// Scripted editor checks: the project hub and the first-run tutorial (1.0). Included by Engine.cpp after animgraph.inl.
// New checks: register with BDG_EDITOR_TEST (EditorTests/Registry.h).

// BDG_HUB_TEST=1 with BDG_HUB=1, BDG_RECENTS=<file>, BDG_HUB_DIR=<empty folder>, BDG_HUB_NOLAUNCH=1, BDG_TUTORIAL=1 and
// no project: the hub shows at start (a second project "HubOther" is on the recent list); 새 프로젝트 -> the FPS card ->
// name HubFps -> 만들기: the editor opens <dir>/HubFps (its Main.scene), the guide tab shows and 가이드 닫기 ends it, the
// project's picture is written; File > 프로젝트 허브 lists HubFps first (template fps); a click on it goes back to the
// editor (it is the open one); a click on HubOther asks for a new editor (relaunch logged); × takes HubOther off the
// list. Nothing is clipped on either page (hub.Fits) nor the tutorial box. BDG_HUB_SHOT=1 stops on the template cards.
namespace hubtest {
std::string hub = "-", created = "-", opened = "-", tutorial = "-", recent = "-", thumb = "-", reopen = "-", relaunch = "-", removed = "-", fit = "-";
int phase = 0, phaseFrame = 0, viaMore = 0;
bool scrolled = false; // viaMore: a narrow window folds the menus into one button (1: opened, 2: File picked)
std::string dir, other;
}
void InjectHubTest(bdg_engine* e, int frame, float scale) {
  namespace fs = std::filesystem;
  using namespace hubtest;
  using T = bdg::InputEvent::Type;
  auto ev = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent(bdg::InputEvent{type, x * scale, y * scale, button}); };
  auto click = [&](float x, float y) {
    ev(T::MouseMove, x, y);
    ev(T::MouseDown, x, y, 1);
    ev(T::MouseUp, x, y, 1);
  };
  auto clickWidget = [&](bdg::UIContext& ui, const char* id) {
    const bdg::Widget* w = ui.Find(id);
    if (!w || w->hidden || w->w <= 0) {
      bdg::LogWarn("hub test: no widget {}", id);
      return false;
    }
    click(w->x + w->w * 0.5f, w->y + w->h * 0.5f);
    return true;
  };
  auto next = [&] { ++phase; phaseFrame = frame; };
  auto fitNote = [&](bool ok, const std::string& what) {
    if (!ok) bdg::LogWarn("hub test: {} does not fit", what);
    if (fit == "-" || fit == "1") fit = ok ? "1" : "0";
  };
  const int since = frame - phaseFrame;
  if (since < 3) return; // let the last clicks land and the screen lay out
  if (phase == 2 && std::getenv("BDG_HUB_SHOT")) return; // BDG_HUB_SHOT=1: hold on 새 프로젝트 with the FPS card picked
  switch (phase) {
    case 0: { // the hub at start; a second project on the list
      dir = bdg::PathToU8(bdg::PathU8(e->hubScreen.DefaultLocation()) / "HubFps");
      other = bdg::PathToU8(bdg::PathU8(e->hubScreen.DefaultLocation()) / "HubOther");
      std::error_code ec;
      fs::remove_all(bdg::PathU8(dir), ec); // a rerun starts clean
      fs::remove_all(bdg::PathU8(other), ec);
      std::string err;
      if (!bdg::CreateProject("basic3d", other, "HubOther", false, &err)) bdg::LogError("hub test: HubOther: {}", err);
      bdg::RecentProjects r;
      r.Load();
      r.Touch(other, "HubOther", "basic3d", bdg::RecentProjects::Now() - 3 * 86400);
      r.Save();
      e->hubScreen.Refresh();
      hub = e->showHub && !e->assetsOpen ? "1" : "0";
      std::string why;
      fitNote(e->hubScreen.Fits(&why), "projects page " + why);
      clickWidget(*e->hub, "hub.nav.new");
      next();
      break;
    }
    case 1: { // the FPS card
      std::string why;
      fitNote(e->hubScreen.Fits(&why), "new page " + why);
      float x, y;
      if (e->hubScreen.CardCenter("fps", x, y)) {
        click(x, y);
        next();
      } else if (const bdg::Widget* cards = e->hub->Find("hub.cards"); cards && since < 40) { // below: the wheel brings it
        bdg::InputEvent wheel{T::Wheel, (cards->x + cards->w * 0.5f) * scale, (cards->y + cards->h * 0.5f) * scale};
        wheel.wheel = -1;
        e->window.InjectEvent(wheel);
        phaseFrame = frame - 2; // look again next frame
      } else {
        bdg::LogWarn("hub test: no fps card ({} templates)", e->hubScreen.Templates().size());
        next();
      }
      break;
    }
    case 2: // name it, 만들기
      if (e->hubScreen.selectedTemplate != "fps") bdg::LogWarn("hub test: template {} selected", e->hubScreen.selectedTemplate);
      if (bdg::Widget* n = e->hub->Find("hub.name")) n->text2 = "HubFps";
      clickWidget(*e->hub, "hub.create");
      next();
      break;
    case 3: // made and opened (the scripts build meanwhile: frames wait)
      if (e->assetsOpen && !e->showHub) {
        std::error_code ec;
        created = fs::exists(bdg::PathU8(dir) / "Assets", ec) && fs::exists(bdg::PathU8(dir) / "Scenes" / "Main.scene", ec) ? "1" : "0";
        const std::string root = bdg::PathToU8(bdg::PathU8(e->assets.Root()).parent_path());
        opened = bdg::RecentProjects::SamePath(root, dir) && e->model && bdg::RecentProjects::SamePath(e->model->scenePath, bdg::PathToU8(bdg::PathU8(dir) / "Scenes" / "Main.scene")) &&
                         e->model->scene.ObjectCount() > 5
                     ? "1"
                     : "0";
        next();
      } else if (since > 600) {
        bdg::LogWarn("hub test: the project did not open (status \"{}\")", e->hubScreen.status);
        phase = 99;
      }
      break;
    case 4: { // the guide tab shows (UX-2: the tutorial became the guide); close it. A narrow window scrolls the tab: the wheel
              // (ScrollIntoView) brings 가이드 닫기 into view, then it must fit
      const bdg::Widget* close = e->editor ? e->editor->Find("guide.close") : nullptr;
      if (e->tutorial.active && close && !close->hidden && close->w > 0) {
        const bdg::Widget* root = e->editor->Root();
        const bool inside = close->x + close->w <= root->w + 0.5f && close->y + close->h <= root->h + 0.5f;
        if (!inside && !scrolled) {
          e->editor->ScrollIntoView(*close);
          scrolled = true;
          phaseFrame = frame - 1; // look again after the next layout
          break;
        }
        fitNote(inside, "guide tab");
        clickWidget(*e->editor, "guide.close");
        next();
      } else if (since > 60) {
        bdg::LogWarn("hub test: no guide");
        next();
      }
      break;
    }
    case 5: // skipped; the picture comes ~30 frames after the project opened
      tutorial = e->tutorial.skipped && !e->tutorial.active ? "1" : "0";
      if (e->thumbCountdown <= 0 || since > 120) {
        std::error_code ec;
        thumb = fs::exists(bdg::PathU8(dir) / ".cache" / "ProjectThumb.png", ec) ? "1" : "0";
        const bdg::Widget* file = e->editor->Find("menu.file");
        if (file && !file->hidden && file->w > 0) clickWidget(*e->editor, "menu.file");
        else if (clickWidget(*e->editor, "menu.more")) viaMore = 1; // the way a user gets to File in a narrow window
        next();
      }
      break;
    case 6: { // File > 프로젝트 허브 (narrow: "File ▸" in the one menu button first)
      const auto& items = e->editor->Menu();
      if (viaMore == 1) {
        for (size_t i = 0; i < items.size(); ++i) {
          float mx, my, mw, mh;
          if (items[i].label.rfind("File", 0) == 0 && e->editor->MenuItemRect(i, mx, my, mw, mh)) click(mx + mw * 0.5f, my + mh * 0.5f);
        }
        viaMore = 2;
        phaseFrame = frame; // the File list opens: wait, then look again
        break;
      }
      bool found = false;
      for (size_t i = 0; i < items.size() && !found; ++i) {
        float mx, my, mw, mh;
        if (items[i].label == "프로젝트 허브" && e->editor->MenuItemRect(i, mx, my, mw, mh)) click(mx + mw * 0.5f, my + mh * 0.5f), found = true;
      }
      if (!found) bdg::LogWarn("hub test: no 프로젝트 허브 in the File menu ({} items)", items.size());
      next();
      break;
    }
    case 7: { // HubFps first on the list; click it (the open one: back to the editor)
      const auto& list = e->hubScreen.recents.List();
      recent = e->showHub && list.size() >= 2 && bdg::RecentProjects::SamePath(list[0].path, dir) && list[0].templ == "fps" && list[0].name == "HubFps" ? "1" : "0";
      if (recent != "1") bdg::LogWarn("hub test: recent list {} item(s), first {}", list.size(), list.empty() ? std::string("-") : list[0].path + " " + list[0].templ);
      float x, y;
      if (e->hubScreen.RowCenter(0, x, y)) click(x, y);
      next();
      break;
    }
    case 8: // back in the editor with HubFps; the hub again, HubOther (row 1): a new editor for it
      reopen = !e->showHub && e->assetsOpen && bdg::RecentProjects::SamePath(bdg::PathToU8(bdg::PathU8(e->assets.Root()).parent_path()), dir) ? "1" : "0";
      ShowHub(e);
      next();
      break;
    case 9: {
      float x, y;
      if (e->hubScreen.RowCenter(1, x, y)) click(x, y);
      next();
      break;
    }
    case 10: { // relaunch asked for HubOther; × on its row
      relaunch = bdg::RecentProjects::SamePath(e->relaunchPath, other) ? "1" : "0";
      float x, y;
      if (e->hubScreen.RemoveCenter(1, x, y)) {
        ev(T::MouseMove, x, y);
        click(x, y);
      }
      next();
      break;
    }
    case 11: {
      bdg::RecentProjects r; // what was saved
      r.Load();
      bool gone = true;
      for (const bdg::RecentProject& p : r.List()) gone &= !bdg::RecentProjects::SamePath(p.path, other);
      std::error_code ec;
      removed = gone && fs::exists(bdg::PathU8(other) / "Assets", ec) && r.List().size() == 1 ? "1" : "0"; // the folder stays
      next();
      break;
    }
    default: break;
  }
}
void ReportHubTest(bdg_engine*) {
  using namespace hubtest;
  bdg::LogInfo("hub test: hub={} created={} opened={} tutorial={} thumb={} recent={} reopen={} relaunch={} removed={} fit={}", hub, created, opened, tutorial, thumb,
               recent, reopen, relaunch, removed, fit);
}
BDG_EDITOR_TEST("BDG_HUB_TEST", InjectHubTest, ReportHubTest)

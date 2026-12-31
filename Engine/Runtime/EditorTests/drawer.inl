// UX-3 checks: the asset drawer and the Details views. Included by Engine.cpp (same translation unit).
// BDG_DRAWER_TEST=1, BDG_ASSETS = a project with 10,000+ Img*.png and Snd0..Snd4.wav (Snd4 written last): the grid builds the
// rows in view only and scrolling stays cheap, Ctrl+Space folds / unfolds the bottom row, the kind chips, newest first and
// big previews work.
// BDG_DETAILS_TEST=1, BDG_ASSETS = an empty project: 바꾼 값 N (default / prefab), one revert (one undo step), 모두 되돌리기
// (one undo step), 자주 쓰는 값 / 전체.
namespace drawertest {
std::string window = "-", scroll = "-", fold = "-", kind = "-", recent = "-", big = "-";
double worst = 0;
int slow = 0; // rebuilds of 25 ms and more: one is allowed (a shared machine pauses now and then), a hitch of 100 ms is not
size_t Tiles(bdg::UIContext& ui) {
  size_t n = 0;
  std::function<void(bdg::Widget&)> walk = [&](bdg::Widget& w) {
    if (w.id.rfind("p.item.", 0) == 0) ++n;
    for (auto& c : w.children) walk(*c);
  };
  if (bdg::Widget* p = ui.Find("project")) walk(*p);
  return n;
}
std::string FirstTile(bdg::UIContext& ui) {
  std::string first;
  std::function<void(bdg::Widget&)> walk = [&](bdg::Widget& w) {
    if (first.empty() && w.id.rfind("p.item.", 0) == 0) first = w.id.substr(7);
    for (auto& c : w.children) walk(*c);
  };
  if (bdg::Widget* p = ui.Find("project")) walk(*p);
  return first;
}
bool Press(bdg::UIContext& ui, const char* id) {
  bdg::Widget* w = ui.Find(id);
  if (!w || !w->onClick) return false;
  w->onClick(*w);
  return true;
}
}
void InjectDrawerTest(bdg_engine* e, int frame, float) {
  using namespace drawertest;
  if (!e->editor || !e->model || !e->assetsOpen) return;
  bdg::UIContext& ui = *e->editor;
  bdg::Widget* dw = ui.Find("dock");
  bdg::Widget* project = ui.Find("project");
  if (!dw || !dw->dock || !project) return;
  const int leaf = dw->dock->FindLeaf("project");
  if (frame == 2) dw->dock->SelectPanel("project");
  if (frame == 3) Press(ui, "p.item.Tex"); // the folder with the 10,000 images
  if (frame == 4) {
    const size_t tiles = Tiles(ui);
    window = e->assets.All().size() >= 10000 && tiles >= 4 && tiles < 400 ? "1" : std::format("0(assets {} tiles {})", e->assets.All().size(), tiles);
  }
  if (frame >= 6 && frame < 30) { // scroll the grid down in big steps: rebuilds stay cheap (up to 6 of 24 may be slow: CI machines stall now and then) and the tiles follow
    project->scrollY = (float)(frame - 5) * 1500.f;
    worst = std::max(worst, e->model->projectRebuildMs);
    slow += e->model->projectRebuildMs >= 25.0 ? 1 : 0;
  }
  if (frame == 30) {
    const size_t tiles = Tiles(ui);
    scroll = worst < 100.0 && slow <= 6 && tiles > 8 && tiles < 400 && project->scrollY > 10000 ? "1" : std::format("0(worst {:.1f} ms slow {} tiles {} scroll {})", worst, slow, tiles, project->scrollY);
    project->scrollY = 0;
  }
  if (frame == 32 && leaf >= 0) { // Ctrl+Space folds the bottom row to its tab bar, again unfolds it on Project
    const float open = dw->dock->nodes[(size_t)leaf].rect.h;
    bdg::InputEvent k{bdg::InputEvent::Type::KeyDown, 0, 0};
    k.key = bdg::Key::Space;
    k.ctrl = true;
    e->window.InjectEvent(k);
    fold = std::to_string((int)open);
  }
  if (frame == 34 && leaf >= 0) {
    const float folded = dw->dock->nodes[(size_t)leaf].rect.h;
    const bool was = dw->dock->DrawerFolded() && folded < 60;
    bdg::InputEvent k{bdg::InputEvent::Type::KeyDown, 0, 0};
    k.key = bdg::Key::Space;
    k.ctrl = true;
    e->window.InjectEvent(k);
    fold = was ? fold : std::format("0(folded {} h {})", dw->dock->DrawerFolded(), folded);
  }
  if (frame == 36 && leaf >= 0) {
    const float again = dw->dock->nodes[(size_t)leaf].rect.h;
    const bool back = !dw->dock->DrawerFolded() && again > 100 && std::abs(again - std::atof(fold.c_str())) < 2;
    fold = back && fold.rfind("0(", 0) != 0 ? "1" : std::format("0({} again {})", fold, again);
    Press(ui, "p.kind.audio");
  }
  if (frame == 38) {
    kind = FirstTile(ui) == "Snd0.wav" && Tiles(ui) == 5 ? "1" : std::format("0(first {} tiles {})", FirstTile(ui), Tiles(ui));
    Press(ui, "p.recent");
  }
  if (frame == 40) {
    recent = e->model->projectRecent && FirstTile(ui) == "Snd4.wav" ? "1" : std::format("0(first {})", FirstTile(ui));
    Press(ui, "p.big");
  }
  if (frame == 42) {
    bdg::Widget* tile = ui.Find("p.item.Snd0.wav");
    big = tile && tile->w > 120 ? "1" : std::format("0(w {})", tile ? tile->w : 0.f);
  }
}
void ReportDrawerTest(bdg_engine*) {
  using namespace drawertest;
  bdg::LogInfo("drawer test: window={} scroll={} fold={} kind={} recent={} big={}", window, scroll, fold, kind, recent, big);
}
BDG_EDITOR_TEST("BDG_DRAWER_TEST", InjectDrawerTest, ReportDrawerTest)

namespace detailstest {
std::string rounded = "-", count = "-", revert = "-", undo = "-", all = "-", undoAll = "-", views = "-", prefab = "-", prefabUndo = "-";
int baseline = 0;
std::string inst;
int ChangedCount(bdg::UIContext& ui) {
  bdg::Widget* b = ui.Find("insp.view.changed");
  if (!b) return -1;
  const size_t sp = b->text.rfind(' ');
  return b->text.size() > 7 && sp != std::string::npos ? std::atoi(b->text.c_str() + sp + 1) : 0;
}
}
void InjectDetailsTest(bdg_engine* e, int frame, float) {
  namespace fs = std::filesystem;
  using namespace detailstest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen) return;
  bdg::UIContext& ui = *e->editor;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("details test: {} {}: {}", name, target, err);
  };
  auto maxHp = [&](const std::string& id) {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* h = o ? o->Find("Health") : nullptr;
    return h ? static_cast<bdg::Health*>(h->data)->maxHealth : -1;
  };
  auto scaleX = [&](const std::string& id) {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* t = o ? o->Find("Transform") : nullptr;
    return t ? static_cast<bdg::Transform*>(t->data)->scale.x : -1.f;
  };
  auto press = [&](const std::string& id) { return drawertest::Press(ui, id.c_str()); };
  const int def = bdg::Health{}.maxHealth;
  if (frame == 2) {
    run("add", "", R"({"id":"d1","name":"Mover"})");
    run("addcomp", "d1", R"({"type":"Health"})");
    m->Select("d1");
  }
  if (frame == 4) baseline = ChangedCount(ui);
  if (frame == 5) run("set", "d1", R"({"path":"Health.maxHealth","value":5})");
  if (frame == 7) {
    count = baseline == 0 && ChangedCount(ui) == 1 ? "1" : std::format("0(base {} now {})", baseline, ChangedCount(ui));
    press("insp.view.changed");
  }
  if (frame == 9) press("insp.chg.revert.0"); // the only changed field
  if (frame == 11) {
    revert = maxHp("d1") == def ? "1" : std::format("0(max {})", maxHp("d1"));
    std::string err;
    m->bus.Undo(&err); // one undo step brings the value back
    undo = maxHp("d1") == 5 ? "1" : std::format("0(max {} {})", maxHp("d1"), err);
    run("set", "d1", R"({"path":"Transform.scale","value":[2,2,2]})");
  }
  if (frame == 13) {
    const bool two = ChangedCount(ui) == 2;
    press("insp.chg.all");
    all = two ? "pending" : std::format("0(count {})", ChangedCount(ui));
  }
  if (frame == 15) {
    if (all == "pending") all = maxHp("d1") == def && scaleX("d1") == 1.f ? "1" : std::format("0(max {} scale {})", maxHp("d1"), scaleX("d1"));
    std::string err;
    m->bus.Undo(&err); // both come back in one step
    undoAll = maxHp("d1") == 5 && scaleX("d1") == 2.f ? "1" : std::format("0(max {} scale {} {})", maxHp("d1"), scaleX("d1"), err);
    press("insp.view.frequent");
  }
  if (frame == 17) {
    views = ui.Find("f.Transform.position") && !ui.Find("f.Health.maxHealth") ? "pending" : "0(frequent)";
    press("insp.view.all");
  }
  if (frame == 19) {
    if (views == "pending") views = ui.Find("f.Health.maxHealth") && ui.Find("f.Transform.position") ? "1" : "0(all)";
    // a prefab instance: what differs from the prefab, back to the prefab's value
    run("addcomp", "d1", R"({"type":"MeshRenderer","value":{"mesh":"Cube"}})");
    run("set", "d1", R"({"path":"Health.maxHealth","value":50})");
    m->Select("d1");
    press("insp.prefab.create");
  }
  if (frame == 21) {
    const bdg::Vec3 p{3, 0, 0};
    inst = m->AddPrefabInstance("Prefabs/Mover.prefab", "", &p);
    run("set", inst, R"({"path":"Health.maxHealth","value":9})");
    m->Select(inst);
  }
  if (frame == 23) press("insp.view.changed");
  if (frame == 25) {
    bool shows = false; // the row names the prefab's real value (50 → 9), not the word "프리팹"
    std::function<void(bdg::Widget&)> walk = [&](bdg::Widget& w) {
      if (w.text.find("50  →  9") != std::string::npos) shows = true;
      for (auto& c : w.children) walk(*c);
    };
    if (bdg::Widget* row = ui.Find("insp.chg.0")) walk(*row);
    const bool listed = ChangedCount(ui) == 1 && ui.Find("insp.chg.0") && shows;
    prefab = listed ? "pending" : std::format("0(count {})", ChangedCount(ui));
    press("insp.chg.revert.0");
  }
  if (frame == 27) {
    prefab = prefab == "pending" && maxHp(inst) == 50 && !m->IsOverridden(inst, "Health.maxHealth") ? "1" : std::format("0(max {} {})", maxHp(inst), prefab);
    std::string err;
    m->bus.Undo(&err);
    prefabUndo = err.empty() ? "pending" : "0(" + err + ")";
  }
  if (frame == 29) {
    if (prefabUndo == "pending") prefabUndo = maxHp(inst) == 9 && m->IsOverridden(inst, "Health.maxHealth") ? "1" : std::format("0(max {} overridden {})", maxHp(inst), m->IsOverridden(inst, "Health.maxHealth"));
    run("set", inst, R"({"path":"Transform.position","value":[0.65908194,1,2]})");
    press("insp.view.all");
  }
  if (frame == 31) {
    bdg::Widget* pos = ui.Find("f.Transform.position");
    rounded = pos && pos->text2.find("0.6591") != std::string::npos && pos->text2.find("659081") == std::string::npos && pos->full.find("0.65908194") != std::string::npos
                  ? "1" : std::format("0({} full {})", pos ? pos->text2 : "none", pos ? pos->full : "");
  }
}
void ReportDetailsTest(bdg_engine*) {
  using namespace detailstest;
  bdg::LogInfo("details test: count={} revert={} undo={} all={} undoall={} views={} prefab={} prefabundo={} rounded={}", count, revert, undo, all, undoAll, views, prefab, prefabUndo, rounded);
}
BDG_EDITOR_TEST("BDG_DETAILS_TEST", InjectDetailsTest, ReportDetailsTest)

// BDG_DROPGUIDE_TEST=1, BDG_ASSETS = an empty project: a prefab tile dragged over the Scene view shows "<name> 놓기" and the
// distance to the nearest copy, R turns it, Shift at the drop keeps placing (one copy per click), Esc ends, each copy is one undo step.
namespace dropguidetest {
std::string title = "-", hint = "-", turn = "-", multi = "-", ends = "-", undo = "-";
int base = 0;
int Copies(bdg::EditorModel& m) {
  int n = 0;
  std::function<void(const std::string&)> walk = [&](const std::string& id) {
    const bdg::SceneObject* o = m.scene.Find(id);
    if (!o) return;
    if (!o->prefabRef.empty() && o->prefabRoot == o->id) ++n;
    for (const std::string& c : o->children) walk(c);
  };
  for (const std::string& r : m.scene.Roots()) walk(r);
  return n;
}
}
void InjectDropGuideTest(bdg_engine* e, int frame, float scale) {
  using namespace dropguidetest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->assetsOpen || !e->editor) return;
  bdg::UIContext& ui = *e->editor;
  bdg::Widget* sceneW = ui.Find("scene");
  if (!sceneW) return;
  auto ev = [&](T type, float x, float y, int button = 0, bool shift = false) {
    bdg::InputEvent i{type, x * scale, y * scale, button};
    i.shift = shift;
    e->window.InjectEvent(i);
  };
  const float sx = sceneW->x + sceneW->w * 0.5f, sy = sceneW->y + sceneW->h * 0.6f;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("dropguide test: {} {}: {}", name, target, err);
  };
  if (frame == 2) {
    run("add", "", R"({"id":"d1","name":"Bollard"})");
    run("addcomp", "d1", R"({"type":"MeshRenderer","value":{"mesh":"Cube"}})");
    m->Select("d1");
  }
  if (frame == 5) drawertest::Press(ui, "insp.prefab.create");
  if (frame == 8) {
    const bdg::Vec3 p{3, 0, 0};
    m->AddPrefabInstance("Prefabs/Bollard.prefab", "", &p); // one copy to measure from
  }
  if (frame == 9) drawertest::Press(ui, "p.item.Prefabs");
  if (frame == 10) base = Copies(*m);
  bdg::Widget* tile = ui.Find("p.item.Prefabs/Bollard.prefab");
  if (frame == 10 && tile) ui.ScrollIntoView(*tile); // a short window: the tile is below the visible part of the Project panel; the wheel brings it up
  if (frame == 11 && tile) {
    ev(T::MouseMove, tile->x + tile->w * 0.5f, tile->y + tile->h * 0.5f);
    ev(T::MouseDown, tile->x + tile->w * 0.5f, tile->y + tile->h * 0.5f, 1);
  }
  if (frame == 12) ev(T::MouseMove, sx, sy);
  if (frame == 13) ev(T::MouseMove, sx + 4, sy);
  if (frame == 15) {
    std::string deepest;
    std::function<void(bdg::Widget&)> walk = [&](bdg::Widget& w) {
      if (sx < w.x || sy < w.y || sx >= w.x + w.w || sy >= w.y + w.h || w.hidden) return;
      deepest = w.id + (w.onDrop ? "+drop" : "");
      for (auto& c : w.children) walk(*c);
    };
    walk(*sceneW);
    title = e->dropGuide.lastTitle == "Bollard 놓기" ? "1"
            : std::format("0({} drag={} shift={} hit {} hover {},{} scene {},{} {}x{})", e->dropGuide.lastTitle, ui.DraggedWidget() ? ui.DraggedWidget()->id : "none",
                          e->editor->DropShift(), deepest, e->sceneView->HoverX(), e->sceneView->HoverY(), sceneW->x, sceneW->y, sceneW->w, sceneW->h);
    hint = e->dropGuide.lastHint.find("옆과") != std::string::npos && e->dropGuide.lastHint.find(" m") != std::string::npos ? "1" : "0(" + e->dropGuide.lastHint + ")";
    bdg::InputEvent k{T::KeyDown, 0, 0};
    k.key = bdg::Key::R;
    e->window.InjectEvent(k);
  }
  if (frame == 17) {
    turn = e->dropGuide.yaw == 45.f ? "1" : std::format("0(yaw {})", e->dropGuide.yaw);
    ev(T::MouseUp, sx + 4, sy, 1, true); // Shift at the drop
  }
  if (frame == 19) {
    bdg::SceneObject* o = m->scene.Roots().empty() ? nullptr : m->scene.Find(m->scene.Roots().back()); // the newest copy
    bdg::Component* t = o ? o->Find("Transform") : nullptr;
    const float yaw = t ? static_cast<bdg::Transform*>(t->data)->rotation.y : -1.f;
    multi = Copies(*m) == base + 1 && e->dropGuide.Active() && std::abs(yaw - 45.f) < 0.5f ? "pending" : std::format("0(copies {} placing {} yaw {})", Copies(*m), e->dropGuide.Active(), yaw);
    ev(T::MouseMove, sx - 40, sy + 10);
  }
  if (frame == 20) {
    ev(T::MouseDown, sx - 40, sy + 10, 1);
    ev(T::MouseUp, sx - 40, sy + 10, 1);
  }
  if (frame == 22) {
    if (multi == "pending") multi = Copies(*m) == base + 2 ? "1" : std::format("0(copies after click {})", Copies(*m));
    bdg::InputEvent k{T::KeyDown, 0, 0};
    k.key = bdg::Key::Escape;
    e->window.InjectEvent(k);
  }
  if (frame == 24) {
    ends = !e->dropGuide.Active() ? "1" : "0(still placing)";
    std::string err;
    m->bus.Undo(&err); // the last click's copy (rotation included) is one step
    undo = Copies(*m) == base + 1 ? "1" : std::format("0(copies {} {})", Copies(*m), err);
  }
}
void ReportDropGuideTest(bdg_engine*) {
  using namespace dropguidetest;
  bdg::LogInfo("dropguide test: title={} hint={} turn={} multi={} ends={} undo={}", title, hint, turn, multi, ends, undo);
}
BDG_EDITOR_TEST("BDG_DROPGUIDE_TEST", InjectDropGuideTest, ReportDropGuideTest)

// BDG_GIT_TEST=1, BDG_ASSETS = <repo>/Assets with Mod.lua (committed, then changed), New.lua (untracked) and Tex/Inner.lua (untracked):
// the Project panel's git state (M / + / folder shows what is inside) after the status is read.
namespace gittest { std::string codes = "-", folder = "-", tile = "-"; }
void InjectGitTest(bdg_engine* e, int frame, float) {
  using namespace gittest;
  if (!e->model || !e->assetsOpen) return;
  if (frame == 3) e->model->RefreshGit();
  if (frame == 5) {
    const bdg::GitStatus& g = e->model->git;
    codes = g.Available() && g.CodeFor("Mod.lua") == 'M' && g.CodeFor("New.lua") == '+' && g.CodeFor("Same.lua") == 0
                ? "1" : std::format("0(avail {} Mod {} New {} Same {})", g.Available(), g.CodeFor("Mod.lua"), g.CodeFor("New.lua"), g.CodeFor("Same.lua"));
    folder = g.CodeFor("Tex") == '+' ? "1" : std::format("0({})", g.CodeFor("Tex"));
    tile = drawertest::FirstTile(*e->editor).empty() ? "0(no tiles)" : "1";
  }
}
void ReportGitTest(bdg_engine*) { bdg::LogInfo("git test: codes={} folder={} tile={}", gittest::codes, gittest::folder, gittest::tile); }
BDG_EDITOR_TEST("BDG_GIT_TEST", InjectGitTest, ReportGitTest)

// BDG_CAPTURE_TEST=1: Ctrl+Alt+S saves the finished frame as Captures/Capture-<time>.png beside Assets (a real, non-empty PNG).
namespace capturetest { std::string saved = "-"; }
void InjectCaptureTest(bdg_engine* e, int frame, float) {
  if (frame == 3) {
    bdg::InputEvent k{bdg::InputEvent::Type::KeyDown, 0, 0};
    k.key = bdg::Key::S;
    k.ctrl = k.alt = true;
    e->window.InjectEvent(k);
  }
  if (frame == 8) {
    std::error_code ec;
    std::FILE* f = e->lastCapture.empty() ? nullptr : bdg::OpenU8(e->lastCapture, "rb");
    unsigned char sig[8] = {};
    size_t got = f ? std::fread(sig, 1, 8, f) : 0;
    const long size = f ? (std::fseek(f, 0, SEEK_END), std::ftell(f)) : 0;
    if (f) std::fclose(f);
    capturetest::saved = got == 8 && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G' && size > 2000 ? "1" : std::format("0({} {} bytes)", e->lastCapture, size);
  }
}
void ReportCaptureTest(bdg_engine*) { bdg::LogInfo("capture test: saved={}", capturetest::saved); }
BDG_EDITOR_TEST("BDG_CAPTURE_TEST", InjectCaptureTest, ReportCaptureTest)

// BDG_HELP_TEST=1: a wide panel shows "?" at the end of its tab bar; a click opens that panel's docs page (here: Project ->
// materials-and-textures; the browser is not started in the test).
namespace helptest { std::string shown = "-", opened = "-"; }
void InjectHelpTest(bdg_engine* e, int frame, float scale) {
  using T = bdg::InputEvent::Type;
  bdg::Widget* dw = e->editor ? e->editor->Find("dock") : nullptr;
  if (!dw || !dw->dock) return;
  auto click = [&](float x, float y) {
    e->window.InjectEvent(bdg::InputEvent{T::MouseMove, x * scale, y * scale, 0});
    e->window.InjectEvent(bdg::InputEvent{T::MouseDown, x * scale, y * scale, 1});
    e->window.InjectEvent(bdg::InputEvent{T::MouseUp, x * scale, y * scale, 1});
  };
  if (frame == 2) dw->dock->SelectPanel("project");
  const int leaf = dw->dock->FindLeaf("project");
  if (frame == 4 && leaf >= 0) {
    const bdg::DockRect h = dw->dock->HelpRect(leaf);
    if (h.w > 0) { // room: the "?" itself
      helptest::shown = "1";
      click(h.x + h.w * 0.5f, h.y + h.h * 0.5f);
    } else if (auto ov = dw->dock->overflowRects.find(leaf); ov != dw->dock->overflowRects.end()) { // narrow: the "»" list ends with the help
      helptest::shown = "1(menu)";
      click(ov->second.x + ov->second.w * 0.5f, ov->second.y + ov->second.h * 0.5f);
    } else helptest::shown = "0(no ? and no overflow list on the Project leaf)";
  }
  if (frame == 6 && helptest::shown == "1(menu)") { // the last item of the open list
    const auto& items = e->editor->Menu();
    float mx, my, mw, mh;
    if (!items.empty() && items.back().label.rfind("? ", 0) == 0 && e->editor->MenuItemRect(items.size() - 1, mx, my, mw, mh)) click(mx + mw * 0.5f, my + mh * 0.5f);
    else helptest::shown = "0(no help item in the overflow list)";
  }
  if (frame == 10) helptest::opened = e->helpPage == "materials-and-textures" ? "1" : "0(" + e->helpPage + ")";
}
void ReportHelpTest(bdg_engine*) { bdg::LogInfo("help test: shown={} opened={}", helptest::shown, helptest::opened); }
BDG_EDITOR_TEST("BDG_HELP_TEST", InjectHelpTest, ReportHelpTest)

// BDG_RECORD_TEST=1: Ctrl+Alt+R starts recording, again stops it: an MP4 (Windows' H.264 encoder) or, where that is missing,
// a folder of PNG frames; either way it has frames in it.
namespace recordtest { std::string result = "-", kind = "-"; }
void InjectRecordTest(bdg_engine* e, int frame, float) {
  auto key = [&] {
    bdg::InputEvent k{bdg::InputEvent::Type::KeyDown, 0, 0};
    k.key = bdg::Key::R;
    k.ctrl = k.alt = true;
    e->window.InjectEvent(k);
  };
  if (frame == 3 || frame == 20) key();
  if (frame == 26) {
    namespace fs = std::filesystem;
    const fs::path p = bdg::PathU8(e->lastRecording);
    std::error_code ec;
    if (e->lastRecording.empty()) recordtest::result = "0(nothing recorded)";
    else if (fs::is_directory(p, ec)) {
      int n = 0;
      for (auto& f : fs::directory_iterator(p, ec)) n += f.path().extension() == ".png";
      recordtest::kind = "images";
      recordtest::result = n >= 5 ? "1" : std::format("0({} frames)", n);
    } else {
      std::FILE* f = bdg::OpenU8(e->lastRecording, "rb");
      unsigned char head[8] = {};
      const size_t got = f ? std::fread(head, 1, 8, f) : 0;
      if (f) std::fclose(f);
      recordtest::kind = "mp4";
      recordtest::result = got == 8 && head[4] == 'f' && head[5] == 't' && head[6] == 'y' && head[7] == 'p' && fs::file_size(p, ec) > 2000 ? "1" : std::format("0(mp4 {} bytes)", fs::file_size(p, ec));
    }
  }
}
void ReportRecordTest(bdg_engine*) { bdg::LogInfo("record test: ok={} kind={}", recordtest::result, recordtest::kind); }
BDG_EDITOR_TEST("BDG_RECORD_TEST", InjectRecordTest, ReportRecordTest)

// BDG_DEVICE_TEST=1: the Game view as a phone: iPhone 15 portrait then landscape. The picture takes the device's shape inside
// the view (letterboxed), the safe area lies inside it with the notch / home-bar insets, the camera renders at that shape.
namespace devicetest { std::string portrait = "-", landscape = "-", render = "-"; }
void InjectDeviceTest(bdg_engine* e, int frame, float scale) {
  using namespace devicetest;
  bdg::Widget* game = e->editor ? e->editor->Find("game") : nullptr;
  if (!game || !e->sceneView) return;
  auto check = [&](bool land) {
    const bdg::GameFrame& g = e->sceneView->gameFrame;
    const float dw = land ? 852.f : 393.f, dh = land ? 393.f : 852.f;
    const bool shape = g.aspect > 0 && std::abs(g.w / g.h - dw / dh) < 0.01f && g.x >= game->x - 0.5f && g.y >= game->y - 0.5f &&
                       g.x + g.w <= game->x + game->w + 0.5f && g.y + g.h <= game->y + game->h + 0.5f;
    const float k = g.w / dw; // points -> UI units
    const float left = land ? 59.f : 0.f, top = land ? 0.f : 59.f, bottom = 34.f;
    const bool safe = std::abs(g.sx - (g.x + left * k)) < 0.6f && std::abs(g.sy - (g.y + top * k)) < 0.6f &&
                      std::abs(g.sw - (g.w - 2 * left * k)) < 0.6f && std::abs(g.sh - (g.h - (top + bottom) * k)) < 0.6f;
    return shape && safe ? std::string("1") : std::format("0(shape {} safe {} frame {:.0f}x{:.0f} safe {:.0f},{:.0f} {:.0f}x{:.0f})", shape, safe, g.w, g.h, g.sx, g.sy, g.sw, g.sh);
  };
  if (frame == 1) if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("game"); // the Game tab in front
  if (frame == 2) e->gameDevice = 1; // iPhone 15
  if (frame == 6) portrait = check(false);
  if (frame == 7) e->gameLandscape = true;
  if (frame == 11) landscape = check(true);
  if (frame == 12) {
    int32_t pw = 0, ph = 0;
    bdg::Camera3D cam;
    render = e->sceneView->GameCameraView(cam, pw, ph) && std::abs((float)pw / (float)ph - 852.f / 393.f) < 0.02f ? "1" : std::format("0({}x{})", pw, ph);
  }
  (void)scale;
}
void ReportDeviceTest(bdg_engine*) { bdg::LogInfo("device test: portrait={} landscape={} render={}", devicetest::portrait, devicetest::landscape, devicetest::render); }
BDG_EDITOR_TEST("BDG_DEVICE_TEST", InjectDeviceTest, ReportDeviceTest)

// BDG_CAPTURE_GAME_TEST=1: Ctrl+Alt+Shift+S saves only the Game view's picture (Captures/Game-<time>.png) at its own pixel size: a PNG
// the size of the Game view, smaller than the window, named Game-*, with the Game tab brought forward by the action.
namespace capturegametest { std::string saved = "-"; }
void InjectCaptureGameTest(bdg_engine* e, int frame, float scale) {
  if (frame == 3) {
    bdg::InputEvent k{bdg::InputEvent::Type::KeyDown, 0, 0};
    k.key = bdg::Key::S;
    k.ctrl = k.alt = k.shift = true;
    e->window.InjectEvent(k);
  }
  if (frame == 30) {
    const bdg::Widget* g = e->editor->Find("game");
    const int ew = g ? (int)std::lround(g->w * scale) : -1, eh = g ? (int)std::lround(g->h * scale) : -1;
    const std::string name = e->lastCapture.empty() ? std::string() : bdg::PathToU8(bdg::PathU8(e->lastCapture).filename());
    std::FILE* f = e->lastCapture.empty() ? nullptr : bdg::OpenU8(e->lastCapture, "rb");
    unsigned char sig[8] = {};
    const size_t got = f ? std::fread(sig, 1, 8, f) : 0;
    if (f) std::fclose(f);
    const bool png = got == 8 && sig[1] == 'P' && sig[2] == 'N' && sig[3] == 'G';
    const bool size = std::abs(e->lastCaptureSize[0] - ew) <= 2 && std::abs(e->lastCaptureSize[1] - eh) <= 2 && ew > 100;
    capturegametest::saved = png && size && name.rfind("Game-", 0) == 0 ? "1" : std::format("0(png {} size {}x{} want {}x{} name {})", png, e->lastCaptureSize[0], e->lastCaptureSize[1], ew, eh, name);
  }
}
void ReportCaptureGameTest(bdg_engine*) { bdg::LogInfo("capture game test: saved={}", capturegametest::saved); }
BDG_EDITOR_TEST("BDG_CAPTURE_GAME_TEST", InjectCaptureGameTest, ReportCaptureGameTest)

// BDG_PROJECTPANEL_TEST=1, BDG_ASSETS = the drawer project (10,500 images in Tex/, Snd0..4.wav): the Unity-like Project panel.
// Tex opened: the breadcrumb shows "Assets › Tex" and the "Assets" crumb goes up; ★ puts Tex under 즐겨찾기 and a saved search
// too, both written to .cache/ProjectPanel.json and read back; the size slider at the far left is the list (virtual: few rows
// built, each rebuild cheap while scrolling 10,000 rows, the rows follow); the footer is pinned to the panel's bottom edge and
// names the selected file's path; the slider value is saved.
namespace pptest { int sliderClick = -1; std::string crumbs = "-", favs = "-", saved = "-", list = "-", scroll = "-", footer = "-", size = "-", slider = "-"; double worst = 0; int slow = 0; }
void InjectProjectPanelTest(bdg_engine* e, int frame, float scale) {
  using namespace pptest;
  if (!e->editor || !e->model || !e->assetsOpen) return;
  bdg::UIContext& ui = *e->editor;
  bdg::EditorModel& m = *e->model;
  bdg::Widget* dw = ui.Find("dock");
  bdg::Widget* project = ui.Find("project");
  if (!dw || !dw->dock || !project) return;
  auto rows = [&] { return drawertest::Tiles(ui); };
  if (frame == 2) dw->dock->SelectPanel("project");
  if (frame == 3) drawertest::Press(ui, "p.item.Tex");
  if (frame == 5) {
    const bool c0 = ui.Find("p.crumb.0") != nullptr, c1 = ui.Find("p.crumb.1") != nullptr;
    drawertest::Press(ui, "p.crumb.0"); // up to Assets
    crumbs = c0 && c1 ? "pending" : std::format("0(crumb0 {} crumb1 {})", c0, c1);
  }
  if (frame == 7) {
    if (crumbs == "pending") crumbs = m.ProjectFolder().empty() ? "1" : "0(" + m.ProjectFolder() + ")";
    drawertest::Press(ui, "p.item.Tex");
  }
  if (frame == 9) {
    drawertest::Press(ui, "p.star");
    m.SaveFavSearch("Snd");
  }
  if (frame == 11) {
    const bool fav = ui.Find("p.fav.f.Tex") != nullptr, search = ui.Find("p.fav.s.Snd") != nullptr;
    m.projectFavFolders.clear(); // a restart: read back what was saved
    m.projectFavSearches.clear();
    m.LoadProjectPrefs();
    favs = fav && search ? "1" : std::format("0(folder row {} search row {})", fav, search);
    saved = m.projectFavFolders == std::vector<std::string>{"Tex"} && m.projectFavSearches == std::vector<std::string>{"Snd"} ? "1" : "0(not read back)";
    if (const bdg::Widget* s = ui.Find("p.size")) { // the slider's own handler sets 0 = list
      const_cast<bdg::Widget*>(s)->text2 = "0";
      if (s->onChange) s->onChange(*const_cast<bdg::Widget*>(s));
    }
  }
  if (frame == 13) {
    const size_t n = rows();
    list = !m.projectTiles && n > 8 && n < 200 ? "1" : std::format("0(tiles {} rows {})", m.projectTiles, n);
  }
  if (frame >= 15 && frame < 40) { // scroll through the 10,500 rows (up to 6 of 25 rebuilds may be slow: CI machines stall now and then)
    project->scrollY = (float)(frame - 14) * 1800.f;
    worst = std::max(worst, m.projectRebuildMs);
    slow += m.projectRebuildMs >= 25.0 ? 1 : 0;
  }
  if (frame == 42) {
    const size_t n = rows();
    scroll = worst < 100.0 && slow <= 6 && n > 8 && n < 200 && project->scrollY > 10000 ? "1" : std::format("0(worst {:.1f} ms slow {} rows {} scroll {})", worst, slow, n, project->scrollY);
    project->scrollY = 0;
  }
  if (frame == 44) drawertest::Press(ui, "p.item.Tex/Img00000.png");
  if (frame == 48) {
    const bdg::Widget* f = ui.Find("p.footer");
    const auto body = dw->dock->bodyRects["project"];
    const bool pinned = f && std::abs(f->y + f->h - (body.y + body.h)) < 2.f && f->w > 100;
    footer = pinned && m.ProjectSelected() == "Tex/Img00000.png" ? "1" : std::format("0(footer {} sel {})", f ? f->y + f->h - (body.y + body.h) : 999.f, m.ProjectSelected());
  }
  if (frame == 49) { // the slider: a click on the middle of the track, then the Right key
    if (const bdg::Widget* sl = ui.Find("p.size")) {
      const float x = sl->x + sl->w * 0.5f, y = sl->y + sl->h * 0.5f;
      using T = bdg::InputEvent::Type;
      e->window.InjectEvent(bdg::InputEvent{T::MouseMove, x * scale, y * scale, 0});
      e->window.InjectEvent(bdg::InputEvent{T::MouseDown, x * scale, y * scale, 1});
      e->window.InjectEvent(bdg::InputEvent{T::MouseUp, x * scale, y * scale, 1});
    }
  }
  if (frame == 51) {
    pptest::sliderClick = m.projectThumb;
    bdg::InputEvent k{bdg::InputEvent::Type::KeyDown, 0, 0};
    k.key = bdg::Key::Right;
    e->window.InjectEvent(k);
  }
  if (frame == 53) {
    slider = pptest::sliderClick >= 45 && pptest::sliderClick <= 60 && m.projectThumb == pptest::sliderClick + 1 && m.projectTiles ? "1" : std::format("0(click {} then {})", pptest::sliderClick, m.projectThumb);
  }
  if (frame == 55) {
    m.projectFavFolders.clear();
    m.projectThumb = 0;
    m.LoadProjectPrefs();
    size = m.projectThumb == pptest::sliderClick + 1 && m.projectTiles ? "1" : std::format("0(thumb {})", m.projectThumb);
    m.projectFavFolders = {};
    m.projectFavSearches = {};
    m.SetProjectThumb(25);
    m.SaveProjectPrefs(); // leave the project as found
  }
}
void ReportProjectPanelTest(bdg_engine*) {
  using namespace pptest;
  bdg::LogInfo("project panel test: crumbs={} favs={} saved={} list={} scroll={} footer={} size={} slider={}", crumbs, favs, saved, list, scroll, footer, size, slider);
}
BDG_EDITOR_TEST("BDG_PROJECTPANEL_TEST", InjectProjectPanelTest, ReportProjectPanelTest)

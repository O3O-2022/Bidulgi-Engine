// UX-3 checks: the asset drawer and the Details views. Included by Engine.cpp (same translation unit).
// BDG_DRAWER_TEST=1, BDG_ASSETS = a project with 10,000+ Img*.png and Snd0..Snd4.wav (Snd4 written last): the grid builds the
// rows in view only and scrolling stays cheap, Ctrl+Space folds / unfolds the bottom row, the kind chips, newest first and
// big previews work.
// BDG_DETAILS_TEST=1, BDG_ASSETS = an empty project: 諛붽씔 媛?N (default / prefab), one revert (one undo step), 紐⑤몢 ?섎룎由ш린
// (one undo step), ?먯＜ ?곕뒗 媛?/ ?꾩껜.
namespace drawertest {
std::string window = "-", scroll = "-", fold = "-", kind = "-", recent = "-", big = "-";
double worst = 0;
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
    window = e->assets.All().size() >= 10000 && tiles > 8 && tiles < 400 ? "1" : std::format("0(assets {} tiles {})", e->assets.All().size(), tiles);
  }
  if (frame >= 6 && frame < 30) { // scroll the grid down in big steps: every rebuild stays cheap and the tiles follow
    project->scrollY = (float)(frame - 5) * 1500.f;
    worst = std::max(worst, e->model->projectRebuildMs);
  }
  if (frame == 30) {
    const size_t tiles = Tiles(ui);
    scroll = worst < 25.0 && tiles > 20 && tiles < 400 && project->scrollY > 10000 ? "1" : std::format("0(worst {:.1f} ms tiles {} scroll {})", worst, tiles, project->scrollY);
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
    const bool listed = ChangedCount(ui) == 1 && ui.Find("insp.chg.0");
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

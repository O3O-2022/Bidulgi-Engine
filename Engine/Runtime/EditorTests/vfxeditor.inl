// 6-VFX P-2: the VFX editor builds an effect from nothing (BDG_VFX_EDITOR_TEST=1, BDG_ASSETS = an empty assets folder,
// --frames 110): a new effect (the tab opens beside Scene), an emitter added with a real click, modules added from the
// stage "+" menus, a module switched off and on with its box, a life-curve key added by clicking the curve box, a
// gradient edited, one undo / redo, the live preview shows particles (pixels brighter than after it is emptied), the
// file on disk reads back into the same effect and the controls fit.
namespace edtest_vfxeditor {
int ok[10] = {};
double lit = -1, dark = -1;
std::string note;
} // namespace edtest_vfxeditor

void InjectVfxEditorTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  bdg::VfxEditor& v = e->vfxEditor;
  using T = bdg::InputEvent::Type;
  auto ev = [&](T type, float x, float y, int button = 0) { e->window.InjectEvent(bdg::InputEvent{type, x * scale, y * scale, button}); };
  auto click = [&](float x, float y, int button = 1) {
    ev(T::MouseMove, x, y);
    ev(T::MouseDown, x, y, button);
    ev(T::MouseUp, x, y, button);
  };
  auto clickMenu = [&](const std::string& label) {
    const auto& items = e->editor->Menu();
    for (size_t i = 0; i < items.size(); ++i) {
      float mx, my, mw, mh;
      if (items[i].label == label && e->editor->MenuItemRect(i, mx, my, mw, mh)) {
        click(mx + mw * 0.5f, my + mh * 0.5f);
        return true;
      }
    }
    bdg::LogWarn("vfx editor test: no menu item \"{}\" ({} items)", label, items.size());
    return false;
  };
  auto control = [&](const std::string& name) {
    float x, y;
    if (v.ControlCenter(name, x, y)) click(x, y);
    else bdg::LogWarn("vfx editor test: no control {}", name);
  };
  auto moduleIndex = [&](bdg::vfx::Kind k) {
    if (auto d = v.Doc(); d && !d->emitters.empty())
      for (size_t i = 0; i < d->emitters[0].modules.size(); ++i)
        if (d->emitters[0].modules[i].kind == k) return (int)i;
    return -1;
  };
  auto luma = [&] {
    int32_t w = 0, h = 0;
    std::vector<uint8_t> px;
    if (!v.ReadPreview(e->rhi, w, h, px)) return -1.0;
    double sum = 0;
    for (size_t i = 0; i + 3 < px.size(); i += 4) sum += 0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2];
    return sum / std::max<size_t>(1, px.size() / 4);
  };
  using edtest_vfxeditor::ok;
  using edtest_vfxeditor::lit;
  using edtest_vfxeditor::dark;
  using edtest_vfxeditor::note;
  static std::string created;
  static size_t modulesBefore = 0;
  if (frame == 3) {
    NewVfxEffect(e);
    created = v.path;
  }
  if (frame == 8) {
    ok[0] = created == "Effects/NewEffect.vfx" && v.Shown() && v.Doc() && v.Doc()->emitters.empty();
    control("stack.emitter");
  }
  if (frame == 12) {
    ok[1] = v.Doc() && v.Doc()->emitters.size() == 1 && v.Doc()->emitters[0].modules.size() == 6;
    control("stack.add.0.2"); // Particle Update "+"
  }
  if (frame == 14) clickMenu("Gravity");
  if (frame == 16) control("stack.add.0.2");
  if (frame == 18) clickMenu("ColorOverLife");
  if (frame == 20) control("stack.add.0.2");
  if (frame == 22) clickMenu("SizeOverLife");
  if (frame == 26) {
    ok[2] = moduleIndex(bdg::vfx::Kind::Gravity) >= 0 && moduleIndex(bdg::vfx::Kind::ColorOverLife) >= 0 && moduleIndex(bdg::vfx::Kind::SizeOverLife) >= 0;
    float x, y;
    if (v.RowPoint(0, moduleIndex(bdg::vfx::Kind::SizeOverLife), false, x, y)) click(x, y);
  }
  if (frame == 32) {
    float x, y;
    if (v.CurvePoint(0.5f, 0.9f, x, y)) click(x, y);
    else bdg::LogWarn("vfx editor test: no curve box");
  }
  if (frame == 36) {
    const int i = moduleIndex(bdg::vfx::Kind::SizeOverLife);
    ok[3] = i >= 0 && v.Doc()->emitters[0].modules[i].curve.size() == 3 && std::abs(v.Doc()->emitters[0].modules[i].curve[1].first - 0.5f) < 0.05f;
    float x, y;
    if (v.RowPoint(0, moduleIndex(bdg::vfx::Kind::ColorOverLife), false, x, y)) click(x, y);
  }
  if (frame == 42) {
    float x, y;
    if (v.CurvePoint(0.5f, 0.5f, x, y)) click(x, y);
  }
  if (frame == 46) {
    const int i = moduleIndex(bdg::vfx::Kind::ColorOverLife);
    ok[4] = i >= 0 && v.Doc()->emitters[0].modules[i].gradient.size() == 3;
    float x, y;
    if (v.RowPoint(0, moduleIndex(bdg::vfx::Kind::Gravity), true, x, y)) click(x, y); // off
  }
  if (frame == 50) {
    const int i = moduleIndex(bdg::vfx::Kind::Gravity);
    const bool off = i >= 0 && !v.Doc()->emitters[0].modules[i].enabled;
    v.ToggleModule(*m, 0, i);
    ok[5] = off && v.Doc()->emitters[0].modules[i].enabled;
    modulesBefore = v.Doc()->emitters[0].modules.size();
    v.RemoveModule(*m, 0, i);
  }
  if (frame == 54) {
    const bool removed = v.Doc()->emitters[0].modules.size() == modulesBefore - 1;
    m->bus.Undo();
    const bool undone = v.Doc()->emitters[0].modules.size() == modulesBefore;
    ok[6] = removed && undone;
    v.EditModule(*m, 0, moduleIndex(bdg::vfx::Kind::SpawnRate), [](bdg::vfx::Module& x) { x.value = {120, 120}; }, "rate");
  }
  if (frame == 96) v.Advance(1.5f); // 120/s for 1.5 s, lifetimes around 1 s
  if (frame == 100) {
    lit = luma();
    note = std::format("alive={} ms={:.3f}", v.PreviewAlive(), v.PreviewMs());
    ok[7] = v.PreviewAlive() > 20;
    std::string text;
    bdg::vfx::EffectDef back;
    std::vector<std::string> problems;
    const std::string file = bdg::PathToU8(bdg::PathU8(e->assets.Root()) / bdg::PathU8(created));
    ok[8] = bdg::vfx::LoadEffectFile(file, back, &problems) && problems.empty() && bdg::vfx::SaveEffect(back) == bdg::vfx::SaveEffect(*v.Doc());
    std::string why;
    ok[9] = v.Fits(&why);
    if (!ok[9]) note += " " + why;
    v.playing = false;
    v.Restart(); // nothing alive: the picture without particles
  }
  if (frame == 105) {
    dark = luma();
    v.playing = true;
    v.Advance(1.5f); // the last picture (screenshots) shows the effect again
  }
}
void ReportVfxEditorTest(bdg_engine*) {
  using namespace edtest_vfxeditor;
  const int lights = lit > dark + 0.5; // particles make the preview brighter
  bdg::LogInfo("vfx editor test: new={} emitter={} modules={} curve={} gradient={} toggle={} undo={} preview={} pixels={} roundtrip={} fits={} ({} lit={:.2f} dark={:.2f})",
               ok[0], ok[1], ok[2], ok[3], ok[4], ok[5], ok[6], ok[7], lights, ok[8], ok[9], note, lit, dark);
}
BDG_EDITOR_TEST("BDG_VFX_EDITOR_TEST", InjectVfxEditorTest, ReportVfxEditorTest)

// A real effect in the editor, for pictures and the narrow-window layout (BDG_VFX_SHOT=1, --frames 60, run from the
// repo root): the Explosion example is opened, a module picked, the preview stopped shortly after the blast.
// Reports whether the stack and view controls fit.
namespace edtest_vfxeditor {
int shotOpen = 0, shotFits = 0;
std::string shotWhy;
} // namespace edtest_vfxeditor

void InjectVfxShot(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  bdg::VfxEditor& v = e->vfxEditor;
  if (frame == 3) {
    const std::filesystem::path to = bdg::PathU8(e->assets.Root()) / "Effects";
    std::error_code ec;
    std::filesystem::create_directories(to, ec);
    std::filesystem::copy_file("Templates/fps/Assets/Effects/Explosion.vfx", to / "Explosion.vfx",
                               std::filesystem::copy_options::overwrite_existing, ec);
    OpenVfxTab(e);
    v.Open(*m, "Effects/Explosion.vfx");
  }
  if (frame == 30) { // the flash's colour over life: its gradient shows in the details
    float x, y;
    if (auto d = v.Doc(); d && !d->emitters.empty())
      for (size_t i = 0; i < d->emitters[0].modules.size(); ++i)
        if (d->emitters[0].modules[i].kind == bdg::vfx::Kind::ColorOverLife && v.RowPoint(0, (int)i, false, x, y)) {
          using T = bdg::InputEvent::Type;
          for (T type : {T::MouseMove, T::MouseDown, T::MouseUp}) e->window.InjectEvent(bdg::InputEvent{type, x * scale, y * scale, 1});
        }
  }
  if (frame == 50) {
    v.playing = false;
    v.Restart();
    v.Advance(0.12f);
    edtest_vfxeditor::shotOpen = v.Doc() && v.Doc()->emitters.size() == 3 && v.PreviewAlive() > 30;
    edtest_vfxeditor::shotFits = v.Fits(&edtest_vfxeditor::shotWhy);
    float x, y;
    if (!v.ControlCenter("view.details", x, y)) edtest_vfxeditor::shotFits = 0, edtest_vfxeditor::shotWhy = "no details toggle";
  }
}
void ReportVfxShot(bdg_engine*) {
  using namespace edtest_vfxeditor;
  bdg::LogInfo("vfx shot: open={} fits={} {}", shotOpen, shotFits, shotWhy);
}
BDG_EDITOR_TEST("BDG_VFX_SHOT", InjectVfxShot, ReportVfxShot)


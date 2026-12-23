// UX-1 quick actions (BDG_QUICKBAR_TEST=1, run in a project made by `bdg new <dir>` as the working folder,
// --frames 200). A flat slab and a tilted ramp (cubes without colliders) and two boxes above them: the row shows over
// the picked box, clear of the gizmo; 바닥에 rests the box on the slab (one undo step); Shift+End lays the second box
// on the ramp's slope; the row stays inside the view with the box at a corner and with two picked; a right-drag
// (fly) hides it; the palette opens with "선택한 …에" and 바닥에 붙이기 (End) on top. =before stops before the click.
void InjectQuickBarTest(bdg_engine* e, int frame, float scale) {
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->editor || !e->sceneView) return;
  static int stage = 0, stageFrame = 0, shown = 0, clear = 1, ground = 0, undo = 0, slope = 0, edge = 1, multi = 0, hide = 0, palette = 0, light = 0;
  const char* which = std::getenv("BDG_QUICKBAR_TEST");
  const bool beforeOnly = which && std::string(which) == "before";
  using T = bdg::InputEvent::Type;
  bdg::SceneView& sv = *e->sceneView;
  auto next = [&](int s) { stage = s; stageFrame = frame; };
  const int since = frame - stageFrame;
  auto exec = [&](const char* name, const std::string& target, const std::string& args) {
    std::string err;
    if (!m->bus.Execute(bdg::Command{name, target, args}, &err)) bdg::LogWarn("quick bar test: {} {}", name, err);
  };
  auto bottom = [&](const std::string& id) { // lowest point of the object's box, as the view sees it
    glm::vec3 lo, hi;
    return sv.ObjectBounds(*m, id, lo, hi) ? lo.y : -99.f;
  };
  auto inView = [&](const bdg::SceneView::LegendRect& r) {
    bdg::GizmoView v;
    sv.LastView(v);
    return r.x >= v.x - 0.5f && r.y >= v.y - 0.5f && r.x + r.w <= v.x + v.w + 0.5f && r.y + r.h <= v.y + v.h + 0.5f;
  };
  auto clickChip = [&](const std::string& name) {
    float x, y;
    if (!sv.ChipCenter(name, x, y)) { bdg::LogWarn("quick bar test: no chip {}", name); return false; }
    e->window.InjectEvent(bdg::InputEvent{T::MouseMove, x * scale, y * scale, 0});
    e->window.InjectEvent(bdg::InputEvent{T::MouseDown, x * scale, y * scale, 1});
    e->window.InjectEvent(bdg::InputEvent{T::MouseUp, x * scale, y * scale, 1});
    return true;
  };
  auto placeAt = [&](const std::string& id, float fx, float fy) { // the object where the view shows (fx, fy) of its size
    bdg::GizmoView v;
    sv.LastView(v);
    glm::vec3 o, d;
    v.Ray({v.x + v.w * fx, v.y + v.h * fy}, o, d);
    const glm::vec3 p = o + d * 9.f;
    exec("set", id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", p.x, p.y, p.z));
  };
  bdg::SceneView::LegendRect r{};
  switch (stage) {
  case 0:
    if (frame == 5) {
      exec("add", "", R"({"name":"Slab","id":"qslab"})");
      exec("addcomp", "qslab", R"({"type":"MeshRenderer","value":{"mesh":"Cube"}})");
      exec("set", "qslab", R"({"path":"Transform.position","value":[0,0.5,0]})");
      exec("set", "qslab", R"({"path":"Transform.scale","value":[3,1,3]})");
      exec("add", "", R"({"name":"Ramp","id":"qramp"})");
      exec("addcomp", "qramp", R"({"type":"MeshRenderer","value":{"mesh":"Cube"}})");
      exec("set", "qramp", R"({"path":"Transform.position","value":[5,0.5,0]})");
      exec("set", "qramp", R"({"path":"Transform.rotation","value":[0,0,20]})");
      exec("set", "qramp", R"({"path":"Transform.scale","value":[3,0.4,3]})");
      exec("add", "", R"({"name":"QBox","id":"qbox"})");
      exec("addcomp", "qbox", R"({"type":"MeshRenderer","value":{"mesh":"Cube"}})");
      exec("set", "qbox", R"({"path":"Transform.position","value":[0.3,4,0.2]})");
      exec("set", "qbox", R"({"path":"Transform.scale","value":[0.5,0.5,0.5]})");
      exec("add", "", R"({"name":"QBox2","id":"qbox2"})");
      exec("addcomp", "qbox2", R"({"type":"MeshRenderer","value":{"mesh":"Cube"}})");
      exec("set", "qbox2", R"({"path":"Transform.position","value":[5,4,0]})");
      exec("set", "qbox2", R"({"path":"Transform.scale","value":[0.5,0.5,0.5]})");
      m->SetSelection({"qslab", "qramp", "qbox", "qbox2"}); // framed once drawn and picked (frame 8)
    } else if (frame == 8) {
      sv.Frame(*m);
      m->Select("qbox");
      next(1);
    }
    break;
  case 1: // the row over the box, clear of the gizmo
    if (since < 10) break;
    shown = sv.QuickBarRect(r) && inView(r);
    { // 바닥에 is light like the active tool, not orange (orange is Play and a dialog's OK)
      const bdg::Color f = sv.QuickMainFill(), a = e->theme.C("accent"), fg = e->theme.C("fg");
      light = std::fabs(f.r - fg.r) + std::fabs(f.g - fg.g) + std::fabs(f.b - fg.b) < 0.01f && std::fabs(f.r - a.r) + std::fabs(f.g - a.g) + std::fabs(f.b - a.b) > 0.1f;
    }
    {
      bdg::GizmoMode gm;
      bdg::GizmoFrame gf;
      bdg::GizmoView gv;
      if (sv.CurrentGizmo(*m, gm, gf, gv))
        for (int k = -1; k < 3; ++k) {
          float x, y;
          if (sv.ProjectUI(k < 0 ? gf.origin : gf.origin + gf.axes[k] * gf.size, x, y) && x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) clear = 0;
        }
    }
    if (beforeOnly) {
      bdg::LogInfo("quick bar test: before shown={} clear={}", shown, clear);
      next(20);
      break;
    }
    clickChip("qa.ground");
    next(2);
    break;
  case 2: // on the slab (top at y = 1, no collider), then undo puts it back
    if (since == 3) {
      ground = std::abs(bottom("qbox") - 1.f) < 0.02f;
      std::string err;
      m->bus.Undo(&err);
    } else if (since == 6) {
      undo = std::abs(bottom("qbox") - (4.f - 0.25f)) < 0.02f;
      m->Select("qbox2"); // selection lands next frame
    } else if (since == 9) {
      DropToGround(e, true); // Shift+End
      next(3);
    }
    break;
  case 3: // laid on the ramp: its up is the ramp's up, its bottom on the slope
    if (since == 3) {
      const glm::vec3 up = glm::normalize(glm::vec3(m->scene.WorldMatrix("qbox2")[1]));
      const glm::vec3 rampUp = glm::normalize(glm::vec3(m->scene.WorldMatrix("qramp")[1]));
      // its bottom face on the ramp's top face: the gap along the ramp's up is ~0
      const glm::vec3 rampTop = glm::vec3(m->scene.WorldMatrix("qramp") * glm::vec4(0, 0.5f, 0, 1));
      const glm::vec3 boxBottom = glm::vec3(m->scene.WorldMatrix("qbox2") * glm::vec4(0, -0.5f, 0, 1));
      const float gap = glm::dot(boxBottom - rampTop, rampUp);
      slope = glm::dot(up, rampUp) > 0.995f && std::abs(gap) < 0.02f;
      bdg::LogInfo("quick bar test: slope dot={} gap={}", glm::dot(up, rampUp), gap);
      m->Select("qbox");
    } else if (since == 5) {
      placeAt("qbox", 0.02f, 0.03f); // the top-left corner
      next(4);
    }
    break;
  case 4: // corners and two picked: never cut off
    if (since == 4) {
      if (!sv.QuickBarRect(r) || !inView(r)) edge = 0;
      placeAt("qbox", 0.98f, 0.97f); // bottom-right
    } else if (since == 8) {
      if (!sv.QuickBarRect(r) || !inView(r)) edge = 0;
      placeAt("qbox", 0.5f, 0.5f);
      m->SetSelection({"qbox", "qbox2"});
    } else if (since == 13) {
      multi = sv.QuickBarRect(r) && inView(r) && !sv.ChipCenter("qa.prefab", r.x, r.y); // single-object buttons go
      bdg::GizmoView v;
      sv.LastView(v);
      const float x = (v.x + v.w * 0.5f) * scale, y = (v.y + v.h * 0.6f) * scale;
      e->window.InjectEvent(bdg::InputEvent{T::MouseMove, x, y, 0});
      e->window.InjectEvent(bdg::InputEvent{T::MouseDown, x, y, 3}); // right-drag: fly
      e->window.InjectEvent(bdg::InputEvent{T::MouseMove, x + 20, y + 4, 0});
    } else if (since == 16) {
      hide = !sv.QuickBarRect(r);
      bdg::GizmoView v;
      sv.LastView(v);
      e->window.InjectEvent(bdg::InputEvent{T::MouseUp, (v.x + v.w * 0.5f + 20) * scale, (v.y + v.h * 0.6f + 4) * scale, 3});
      next(5);
    }
    break;
  case 5: // the palette: the pick's actions first
    if (since == 4) {
      if (!sv.QuickBarRect(r)) hide = 0; // back after the drag
      m->Select("qbox");
    } else if (since == 7) {
      OpenPalette(e, false);
    } else if (since == 9) {
      palette = e->editor->MenuOpen() && e->editor->MenuLabel(0) == "선택한 QBox에" && e->editor->MenuLabel(1) == "바닥에 붙이기" &&
                e->editor->MenuKeys(1) == "End" && e->editor->MenuKeys(2) == "Shift+End";
      e->editor->CloseMenu();
      next(20);
    }
    break;
  case 20:
    if (since == 1 && !beforeOnly)
      bdg::LogInfo("quick bar test: shown={} clear={} ground={} undo={} slope={} edge={} multi={} hide={} palette={} light={}", shown, clear, ground,
                   undo, slope, edge, multi, hide, palette, light);
    break;
  }
}
BDG_EDITOR_TEST("BDG_QUICKBAR_TEST", InjectQuickBarTest, nullptr)

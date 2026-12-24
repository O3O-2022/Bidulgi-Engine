// Scripted editor check of the spline tools (queue 6-5c). Included by Engine.cpp after hub.inl.
// New checks: register with BDG_EDITOR_TEST (EditorTests/Registry.h).

// BDG_SPLINE_TEST=1 (any project or none; run with --frames 120): a new 3D scene; N picks the Spline tool; four clicks
// on the ground draw a spline (the first click makes the "Spline" object; the points sit on the ground); Alt + drag on
// the curve inserts a point (one undo step: undo takes it away, redo puts it back); dragging a point moves it; the
// spline is raised 2 m and gets a SplineMesh road (drawn: its bounds follow the curve) and fence posts from the panel's
// 배치 button (SplineScatter). In Play a cart with a SplineFollower drives along the curve and a crate dropped on the
// road lands on its mesh collider (not on the ground 2 m below). The point panel fits in the Scene view.
// BDG_SPLINE_SHOT=1 stops before Play with the tool showing (a screenshot with BDG_SCREENSHOT).
namespace splinetest {
int draw = 0, shortcut = 0, insert = 0, undo = 0, drag = 0, road = 0, scatter = 0, collider = 0, follow = 0, crate = 0, panel = 0;
int playAt = 0;
std::string id, note;
glm::vec3 cart0{0}, cart1{0}, crateAt{0};
float roadY = 0;
}
void InjectSplineTest(bdg_engine* e, int frame, float scale) {
  using namespace splinetest;
  bdg::EditorModel* m = e->model.get();
  if (!m || !e->sceneView) return;
  using T = bdg::InputEvent::Type;
  bdg::SceneView& sv = *e->sceneView;
  bdg::SplineTool& tool = sv.SplineEditTool();
  auto ev = [&](T type, float x, float y, bool alt = false) {
    bdg::InputEvent in{type, x * scale, y * scale, type == T::MouseMove ? 0 : 1};
    in.alt = alt;
    e->window.InjectEvent(in);
  };
  auto click = [&](float x, float y) {
    ev(T::MouseMove, x, y);
    ev(T::MouseDown, x, y);
    ev(T::MouseUp, x, y);
  };
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("spline test: {} {}: {}", name, target, err);
  };
  auto spline = [&]() -> const bdg::Spline* {
    bdg::SceneObject* o = m->scene.Find(id);
    bdg::Component* c = o ? o->Find("Spline") : nullptr;
    return c ? static_cast<const bdg::Spline*>(c->data) : nullptr;
  };
  auto curve = [&]() { return spline() ? bdg::SplineCurve::Of(*spline(), m->scene.WorldMatrix(id)) : bdg::SplineCurve(); };
  auto ui = [&](const glm::vec3& w, float& x, float& y) { return sv.ProjectUI(w, x, y); };
  static const glm::vec3 targets[4] = {{-12, 0, 4}, {-4, 0, -4}, {4, 0, 4}, {12, 0, -3}};
  static const bool shot = std::getenv("BDG_SPLINE_SHOT") != nullptr;
  if (frame == 2) {
    bdg::SetLogHook([](bdg::LogLevel, std::string_view l) {
      if (l.rfind("physics: spline ", 0) == 0) collider = 1;
    });
    m->NewScene(bdg::SceneTemplate::Basic3D);
    if (bdg::Widget* dw = e->editor->Find("dock"); dw && dw->dock) dw->dock->SelectPanel("scene");
    sv.frameEaseSeconds = 0;
    sv.camera.pivot = {0, 0, 0};
    sv.camera.distance = 34;
    sv.camera.pitch = -55;
    sv.camera.yaw = 0;
    m->ClearSelection();
  }
  if (frame == 4) { // N: the Spline tool
    bdg::InputEvent k{T::KeyDown};
    k.key = bdg::Key::N;
    e->window.InjectEvent(k);
    k.type = T::KeyUp;
    e->window.InjectEvent(k);
  }
  if (frame == 6) {
    shortcut = m->tool == "spline" ? 1 : 0;
    m->tool = "spline";
  }
  for (int k = 0; k < 4; ++k)
    if (frame == 7 + 2 * k) { // one click a frame, so each lands on the view drawn after the last
      float x, y;
      if (ui(targets[k], x, y)) click(x, y);
      if (k == 0) id.clear();
    }
  if (frame == 15) {
    id = m->Selected();
    const bdg::Spline* sp = spline();
    bool onTarget = sp && sp->points.size() == 4;
    for (int k = 0; onTarget && k < 4; ++k) {
      const glm::vec3 w = glm::vec3(m->scene.WorldMatrix(id) * glm::vec4(sp->points[k].position.x, sp->points[k].position.y, sp->points[k].position.z, 1.f));
      onTarget = glm::distance(w, targets[k]) < 0.4f;
    }
    draw = onTarget && tool.added == 4 && m->scene.Find(id) && m->scene.Find(id)->name == "Spline" ? 1 : 0;
    if (!draw) note += std::format(" draw: {} points, added {}", sp ? sp->points.size() : 0, tool.added);
    // Alt + drag on the middle of the second segment: a new point there, dragged a little
    const bdg::SplineCurve c = curve();
    if (c.Segments() >= 3) {
      float x, y;
      if (ui(c.AtDistance((c.SegmentStart(1) + c.SegmentStart(2)) * 0.5f), x, y)) {
        ev(T::MouseMove, x, y);
        ev(T::MouseDown, x, y, true);
        ev(T::MouseMove, x, y + 10, true);
        ev(T::MouseMove, x, y + 20, true);
        ev(T::MouseUp, x, y + 20, true);
      }
    }
  }
  if (frame == 18) {
    const size_t after = spline() ? spline()->points.size() : 0;
    std::string err;
    const bool undone = m->bus.Undo(&err) && spline() && spline()->points.size() == 4;
    const bool redone = m->bus.Redo(&err) && spline() && spline()->points.size() == 5;
    insert = after == 5 && tool.inserted == 1 && tool.selectedPoint == 2 ? 1 : 0;
    undo = undone && redone ? 1 : 0;
    if (!insert) note += std::format(" insert: {} points, inserted {}", after, tool.inserted);
    // drag the last point 40 units to the right
    float x, y;
    const bdg::Spline* sp = spline();
    if (sp && ui(glm::vec3(m->scene.WorldMatrix(id) * glm::vec4(sp->points.back().position.x, sp->points.back().position.y, sp->points.back().position.z, 1.f)), x, y)) {
      ev(T::MouseMove, x, y);
      ev(T::MouseDown, x, y);
      for (int k = 1; k <= 4; ++k) ev(T::MouseMove, x + 10.f * k, y);
      ev(T::MouseUp, x + 40, y);
    }
  }
  if (frame == 21) {
    const bdg::Spline* sp = spline();
    const glm::vec3 last = sp ? glm::vec3(m->scene.WorldMatrix(id) * glm::vec4(sp->points.back().position.x, 0, sp->points.back().position.z, 1.f)) : glm::vec3(0);
    drag = sp && tool.moved > 0 && last.x > targets[3].x + 1.f && std::fabs(sp->points.back().position.y) < 0.3f ? 1 : 0;
    if (!drag) note += std::format(" drag: moved {} x {:.2f}", tool.moved, last.x);
    // up 2 m, a road and fence posts
    const glm::vec3 p(m->scene.WorldMatrix(id)[3]);
    run("set", id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", p.x, p.y + 2, p.z));
    run("addcomp", id, R"({"type":"SplineMesh","value":{"shape":"Road","width":4,"thickness":0.3}})");
    run("addcomp", id, R"({"type":"SplineScatter","value":{"mesh":"bdg:Cylinder","spacing":2.5,"sideOffset":2.4,"scale":[0.18,1.2,0.18]}})");
  }
  if (frame == 24) { // the road is drawn along the curve
    glm::vec3 lo, hi;
    const bdg::SplineCurve c = curve();
    roadY = c.Valid() ? c.AtDistance(0).y : 0;
    road = sv.ObjectBounds(*m, id, lo, hi) && hi.x - lo.x > 24 && hi.y > roadY - 0.1f && lo.y > roadY - 1.f ? 1 : 0;
    if (!road) note += std::format(" road: x {:.1f}..{:.1f} y {:.2f}..{:.2f}", lo.x, hi.x, lo.y, hi.y);
    float x, y;
    if (tool.ChipCenter("scatter", x, y)) click(x, y); // 배치
    else note += " no scatter button";
  }
  if (frame == 27) {
    const bdg::SceneObject* o = m->scene.Find(id);
    const bdg::SceneObject* g = nullptr;
    for (const std::string& ch : o ? o->children : std::vector<std::string>{})
      if (const bdg::SceneObject* c = m->scene.Find(ch); c && c->name == "Scatter") g = c;
    scatter = g && g->children.size() >= 8 ? 1 : 0;
    if (!scatter) note += std::format(" scatter: {}", g ? g->children.size() : 0);
    bdg::Widget* sw = e->editor->Find("scene");
    panel = sw && tool.PanelFits(*sw) ? 1 : 0;
    if (!panel && sw) note += std::format(" panel: view {:.0f}x{:.0f}", sw->w, sw->h);
    m->Select(id);
    tool.selectedPoint = 2;
    if (shot) { // a lower view along the road for the picture (the mouse off the buttons)
      bdg::Widget* scw = e->editor->Find("scene");
      if (scw) ev(T::MouseMove, scw->x + scw->w * 0.6f, scw->y + scw->h * 0.8f);
      sv.camera.pivot = {0, 1.5f, 0};
      sv.camera.distance = 30;
      sv.camera.pitch = -32;
      sv.camera.yaw = 25;
      return;
    }
    // a cart that follows the spline, a crate above the road's middle
    const bdg::SplineCurve c = curve();
    const glm::vec3 mid = c.Evaluate(0.5f);
    run("add", "", R"({"id":"sp_cart","name":"Cart"})");
    run("addcomp", "sp_cart", R"({"type":"MeshRenderer","value":{"mesh":"bdg:Cube"}})");
    run("addcomp", "sp_cart", std::format(R"({{"type":"SplineFollower","value":{{"spline":"{}","speed":6,"heightOffset":0.5}}}})", id));
    run("add", "", R"({"id":"sp_crate","name":"Crate"})");
    run("set", "sp_crate", std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", mid.x, mid.y + 4, mid.z));
    run("addcomp", "sp_crate", R"({"type":"MeshRenderer","value":{"mesh":"bdg:Cube"}})");
    run("addcomp", "sp_crate", R"({"type":"Rigidbody","value":{"type":"Dynamic"}})");
    run("addcomp", "sp_crate", R"({"type":"Collider","value":{"shape":"Box"}})");
  }
  if (shot) return; // hold here: the tool, the road and the posts on screen
  if (frame == 30) {
    TogglePlay(e);
    playAt = frame;
  }
  if (e->play.Playing()) std::this_thread::sleep_for(std::chrono::milliseconds(20));
  if (playAt && frame == playAt + 4) cart0 = glm::vec3(m->scene.WorldMatrix("sp_cart")[3]);
  if (playAt && frame == playAt + 70 && e->play.Playing()) {
    cart1 = glm::vec3(m->scene.WorldMatrix("sp_cart")[3]);
    crateAt = glm::vec3(m->scene.WorldMatrix("sp_crate")[3]);
    const bdg::SplineCurve c = curve();
    glm::vec3 q;
    c.ClosestDistance(cart1, &q);
    follow = glm::distance(cart0, cart1) > 2.f && glm::distance(q, cart1) < 0.7f ? 1 : 0;
    crate = crateAt.y > roadY && crateAt.y < roadY + 1.5f ? 1 : 0; // on the road, not the ground 2 m below
    TogglePlay(e);
  }
}
void ReportSplineTest(bdg_engine*) {
  using namespace splinetest;
  bdg::SetLogHook({});
  bdg::LogInfo("spline test: draw={} shortcut={} insert={} undo={} drag={} road={} scatter={} panel={} collider={} follow={} crate={} (cart {:.1f},{:.1f},{:.1f} -> "
               "{:.1f},{:.1f},{:.1f}; crate y {:.2f}, road y {:.2f};{})",
               draw, shortcut, insert, undo, drag, road, scatter, panel, collider, follow, crate, cart0.x, cart0.y, cart0.z, cart1.x, cart1.y, cart1.z, crateAt.y,
               roadY, note);
}
BDG_EDITOR_TEST("BDG_SPLINE_TEST", InjectSplineTest, ReportSplineTest)

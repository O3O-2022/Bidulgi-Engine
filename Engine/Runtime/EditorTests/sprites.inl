// 2D-1 sprites (BDG_SPRITE_TEST=1, --frames 30). CI makes a project with two images and sprites "back" and "front" on the same
// spot (front: higher order), plus "lone" elsewhere:
//   drawn   every Sprite of the scene is a quad and the view drew them in batches
//   pick    the cursor over the overlap picks the sprite with the higher order; over "lone" picks lone
//   bounds  a selected sprite has a box (the gizmo's pivot) of its image size / pixelsPerUnit
//   drop    an image dropped on the view makes an object with a Sprite on the z = 0 plane; one undo removes it
//   flip    flipX turns the quad's u range round
//   ortho   in the 2D view a sprite 4 units further away is drawn as wide as "lone"; in the perspective view it is narrower
namespace edtest_sprite {
std::string drawn = "?", pick = "?", bounds = "?", drop = "?", flip = "?", ortho = "?", persp = "?", sheet = "?";
}
void InjectSpriteTest(bdg_engine* e, int frame, float) {
  using namespace edtest_sprite;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv) return;
  if (frame == 1) {
    sv->camera.pivot = {0, 0, 0};
    sv->camera.yaw = 0;
    sv->camera.pitch = 0;
    sv->camera.distance = std::getenv("BDG_SPRITE_STATS") ? 80.f : 6.f; // the timing run sees the whole grid
  }
  if (frame == 8) {
    size_t sprites = 0;
    std::function<void(const std::string&)> walk = [&](const std::string& id) {
      if (const bdg::SceneObject* o = m->scene.Find(id)) {
        for (const bdg::Component& c : o->components) sprites += c.type == &bdg::Sprite::StaticType();
        for (const std::string& k : o->children) walk(k);
      }
    };
    for (const std::string& r : m->scene.Roots()) walk(r);
    const size_t quads = sv->Sprites().Quads().size();
    drawn = quads == sprites && quads >= 3 && sv->Sprites().LastDrawCalls() >= 1 ? "1" : std::format("0(sprites {} quads {} calls {})", sprites, quads, sv->Sprites().LastDrawCalls());
    auto centreOf = [&](const char* id, float& x, float& y) {
      for (const auto& q : sv->Sprites().Quads())
        if (q.owner == id) return sv->ProjectUI(q.centre, x, y);
      return false;
    };
    float fx = 0, fy = 0, lx = 0, ly = 0;
    const bool haveFront = centreOf("front", fx, fy), haveLone = centreOf("lone", lx, ly);
    const int icons = std::exchange(sv->iconSize, 0); // the sun's icon may cover the sprites in a small view, and rightly wins
    const std::string over = haveFront ? sv->Pick(*m, fx, fy) : "?", alone = haveLone ? sv->Pick(*m, lx, ly) : "?";
    sv->iconSize = icons;
    pick = over == "front" && alone == "lone" ? "1" : std::format("0(overlap {} lone {})", over, alone);
    glm::vec3 lo{0}, hi{0};
    bounds = "0";
    if (m->scene.Find("lone") && sv->ObjectBounds(*m, "lone", lo, hi)) {
      const auto* sp = static_cast<const bdg::Sprite*>(m->scene.Find("lone")->Find("Sprite")->data);
      const float want = 16.f / sp->pixelsPerUnit; // the test image is 16 px wide
      bounds = std::fabs((hi.x - lo.x) - want) < 0.01f ? "1" : std::format("0(w {:.3f} want {:.3f})", hi.x - lo.x, want);
    }
    if (haveLone) { // drop: an object at the cursor, then undo
      const size_t before = m->scene.ObjectCount();
      const std::string id = sv->PlaceSprite(*m, "coin_px.png", lx, ly);
      const bdg::SceneObject* o = m->scene.Find(id);
      const bdg::Component* c = o ? const_cast<bdg::SceneObject*>(o)->Find("Sprite") : nullptr;
      const bool made = c && static_cast<const bdg::Sprite*>(c->data)->image == "coin_px.png" && std::fabs(m->scene.WorldPosition(id).z) < 1e-5f;
      m->bus.Undo();
      drop = made && m->scene.ObjectCount() == before ? "1" : std::format("0(made {} count {} before {})", made, m->scene.ObjectCount(), before);
    }
    sheet = "0"; // a 4 x 2 sheet showing cell 5 (column 1, row 1): the quad is one cell wide and the uv is that cell
    for (const auto& q : sv->Sprites().Quads())
      if (q.owner == "sheet") {
        const bool uv = std::fabs(q.uv.x - 0.25f) < 1e-4f && std::fabs(q.uv.z - 0.5f) < 1e-4f && std::fabs(q.uv.y - 0.5f) < 1e-4f && std::fabs(q.uv.w - 1.f) < 1e-4f;
        const bool size = std::fabs(glm::length(q.ex) - 16.f / 16.f) < 1e-3f && std::fabs(glm::length(q.ey) - 16.f / 16.f) < 1e-3f; // 64 x 32 px image, cells 16 x 16, 16 px per unit
        sheet = uv && size ? "1" : std::format("0(uv {:.2f} {:.2f} {:.2f} {:.2f} ex {:.2f})", q.uv.x, q.uv.y, q.uv.z, q.uv.w, glm::length(q.ex));
      }
    if (const bdg::SceneObject* fo = m->scene.Find("flipper")) {
      const auto* sp = static_cast<const bdg::Sprite*>(const_cast<bdg::SceneObject*>(fo)->Find("Sprite")->data);
      flip = "0";
      for (const auto& q : sv->Sprites().Quads())
        if (q.owner == "flipper") flip = sp->flipX && q.uv.x > q.uv.z && !sp->flipY && q.uv.y < q.uv.w ? "1" : "0(uv)";
    }
  }
  auto width = [&](const char* id) {
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    for (const auto& q : sv->Sprites().Quads())
      if (q.owner == id && sv->ProjectUI(q.Corner(0), x0, y0) && sv->ProjectUI(q.Corner(1), x1, y1)) return std::fabs(x1 - x0);
    return -1.f;
  };
  if (frame == 12) { sv->camera.twoD = true; sv->camera.pivot = {0, 0, 0}; }
  if (frame == 18) {
    const float a = width("lone"), b = width("deep");
    ortho = a > 4 && std::fabs(a - b) < 1.f && sv->camera.ToCamera().orthoSize > 0 ? "1" : std::format("0({:.1f} vs {:.1f})", a, b);
    sv->camera.twoD = false;
  }
  if (frame == 24) {
    const float a = width("lone"), b = width("deep");
    persp = a > 4 && b > 0 && b < a * 0.9f ? "1" : std::format("0({:.1f} vs {:.1f})", a, b);
  }
}
void ReportSpriteTest(bdg_engine*) {
  using namespace edtest_sprite;
  bdg::LogInfo("sprite test: drawn={} pick={} bounds={} drop={} flip={} ortho={} persp={} sheet={}", drawn, pick, bounds, drop, flip, ortho, persp, sheet);
}
BDG_EDITOR_TEST("BDG_SPRITE_TEST", InjectSpriteTest, ReportSpriteTest)

// 2D-4 tilemap (BDG_TILEMAP_TEST=1, --frames 60). CI makes a project with stone.png and a Tilemap object "map" (palette "#" stone):
//   brush    a drag across three tiles paints them; one undo takes the whole stroke back
//   eraser   a click on a painted tile clears it
//   rect     a drag from one corner to the other fills the rectangle
//   add      "+ 이미지" puts the image selected in the Project panel into the palette
//   panel    every chip of the tile row is inside the view (narrow windows wrap to a second row)
//   drawn    the painted tiles are quads of the Sprite renderer
namespace edtest_tilemap {
std::string brush = "?", undo = "?", eraser = "?", rect = "?", add = "?", panel = "?", drawn = "?";
}
void InjectTilemapTest(bdg_engine* e, int frame, float) {
  using namespace edtest_tilemap;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv) return;
  const float s = e->editor->Scale();
  auto tile = [&]() -> bdg::Tilemap* {
    bdg::SceneObject* o = m->scene.Find("map");
    bdg::Component* c = o ? o->Find("Tilemap") : nullptr;
    return c ? static_cast<bdg::Tilemap*>(c->data) : nullptr;
  };
  auto at = [&](int tx, int ty, float& x, float& y) { return sv->ProjectUI(glm::vec3((float)tx + 0.5f, (float)ty + 0.5f, 0.f), x, y); };
  auto mouse = [&](T type, int tx, int ty) {
    float x = 0, y = 0;
    if (!at(tx, ty, x, y)) return;
    if (type == T::MouseMove) e->window.InjectEvent({type, x * s, y * s});
    else e->window.InjectEvent({type, x * s, y * s, 1});
  };
  auto at2 = [&](int f, int tx, int ty, int tx2, int ty2) { // press at (tx, ty), drag to (tx2, ty2), release: frames f .. f + 3
    if (frame == f) mouse(T::MouseMove, tx, ty);
    if (frame == f + 1) mouse(T::MouseDown, tx, ty);
    if (frame == f + 2) mouse(T::MouseMove, tx2, ty2);
    if (frame == f + 3) mouse(T::MouseUp, tx2, ty2);
  };
  if (frame == 1) {
    sv->camera.twoD = true;
    sv->camera.yaw = sv->camera.pitch = 0;
    sv->camera.pivot = {1.5f, 1.5f, 0};
    sv->camera.distance = 14; // wide enough for a narrow Scene view
    m->tool = "tilemap";
    m->Select("map");
  }
  bdg::Tilemap* tm = tile();
  if (!tm) return;
  at2(6, 0, 0, 2, 0);
  if (frame == 11) {
    brush = bdg::TileAt(*tm, 0, 0) == '#' && bdg::TileAt(*tm, 1, 0) == '#' && bdg::TileAt(*tm, 2, 0) == '#' && bdg::TileAt(*tm, 3, 0) == '.' ? "1"
            : std::format("0({}{}{})", bdg::TileAt(*tm, 0, 0), bdg::TileAt(*tm, 1, 0), bdg::TileAt(*tm, 2, 0));
    size_t quads = 0;
    for (const auto& q : sv->Sprites().Quads()) quads += q.owner == "map";
    drawn = quads == 3 ? "1" : std::format("0(quads {})", quads);
    m->bus.Undo(); // one stroke, one undo step
  }
  if (frame == 13) {
    undo = bdg::TileAt(*tm, 0, 0) == '.' && bdg::TileAt(*tm, 1, 0) == '.' && bdg::TileAt(*tm, 2, 0) == '.' && tm->chunks.empty() ? "1" : "0";
    m->bus.Redo();
  }
  if (frame == 15) { // the eraser on the middle one
    sv->TilemapTool().mode = bdg::TileTool::Mode::Eraser;
    mouse(T::MouseMove, 1, 0);
  }
  if (frame == 16) mouse(T::MouseDown, 1, 0);
  if (frame == 17) mouse(T::MouseUp, 1, 0);
  if (frame == 19) {
    eraser = bdg::TileAt(*tm, 0, 0) == '#' && bdg::TileAt(*tm, 1, 0) == '.' && bdg::TileAt(*tm, 2, 0) == '#' ? "1" : "0";
    sv->TilemapTool().mode = bdg::TileTool::Mode::Rect;
  }
  at2(21, 0, 1, 2, 2);
  if (frame == 27) {
    int n = 0;
    bdg::ForEachTile(*tm, [&](int, int, char) { ++n; });
    bool box = true;
    for (int y = 1; y <= 2; ++y)
      for (int x = 0; x <= 2; ++x) box = box && bdg::TileAt(*tm, x, y) == '#';
    rect = box && n == 2 + 6 ? "1" : std::format("0(n {})", n); // 2 left of the first row + the 3 x 2 rectangle
    sv->TilemapTool().mode = bdg::TileTool::Mode::Brush;
    m->SelectProjectItem("gem.png"); // an image in the Project panel
  }
  if (frame == 29) {
    float x = 0, y = 0;
    if (sv->TilemapTool().ChipCenter("add", x, y)) e->window.InjectEvent({T::MouseMove, x * s, y * s}), e->window.InjectEvent({T::MouseDown, x * s, y * s, 1}), e->window.InjectEvent({T::MouseUp, x * s, y * s, 1});
  }
  if (frame == 33) {
    add = tm->palette.size() == 2 && tm->palette[1].image == "gem.png" && tm->palette[1].symbol == "=" ? "1" : std::format("0(palette {})", tm->palette.size());
    bdg::Widget* scene = e->editor->Find("scene");
    panel = scene && sv->TilemapTool().PanelFits(*scene) ? "1" : "0";
  }
}
void ReportTilemapTest(bdg_engine*) {
  using namespace edtest_tilemap;
  bdg::LogInfo("tilemap test: brush={} undo={} eraser={} rect={} add={} panel={} drawn={}", brush, undo, eraser, rect, add, panel, drawn);
}
BDG_EDITOR_TEST("BDG_TILEMAP_TEST", InjectTilemapTest, ReportTilemapTest)

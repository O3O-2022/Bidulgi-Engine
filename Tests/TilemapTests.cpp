// Tilemap (queue 2D-4): cells and chunks, merged colliders, the file format, and a body resting on the merged boxes.
#include "Physics/PhysicsWorld.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include "Scene/SceneFile.h"
#include "Tilemap/TilemapData.h"
#include "bdg_test.h"
#include <cmath>

using namespace bdg;

namespace {
Tilemap Map() {
  Tilemap m;
  TilePaletteEntry stone;
  stone.symbol = "#";
  stone.image = "stone.png";
  TilePaletteEntry water;
  water.symbol = "~";
  water.image = "water.png";
  water.solid = false;
  m.palette = {stone, water};
  return m;
}
}

TEST_CASE("tilemap: tiles live in 16 x 16 chunks, negative coordinates included, empty chunks disappear (2D-4)") {
  Tilemap m = Map();
  CHECK_EQ(TileAt(m, 3, 4), '.');
  SetTile(m, 3, 4, '#');
  SetTile(m, -1, -1, '#'); // the chunk below and left of the first
  SetTile(m, 16, 0, '~');
  CHECK_EQ((int)m.chunks.size(), 3);
  CHECK_EQ(TileAt(m, 3, 4), '#');
  CHECK_EQ(TileAt(m, -1, -1), '#');
  CHECK_EQ(TileAt(m, 16, 0), '~');
  CHECK_EQ(TileAt(m, 15, 0), '.');
  // rows are written top first: tile (3, 4) of chunk (0, 0) is row 15 - 4 = 11, column 3
  const TileChunk* c00 = nullptr;
  for (const TileChunk& c : m.chunks)
    if (c.x == 0 && c.y == 0) c00 = &c;
  CHECK(c00 != nullptr);
  CHECK_EQ((int)c00->rows.size(), 16);
  CHECK_EQ(c00->rows[11][3], '#');
  SetTile(m, -1, -1, '.');
  SetTile(m, 16, 0, '.');
  CHECK_EQ((int)m.chunks.size(), 1);
  int count = 0;
  ForEachTile(m, [&](int x, int y, char s) { ++count; CHECK(x == 3 && y == 4 && s == '#'); });
  CHECK_EQ(count, 1);
}

TEST_CASE("tilemap: solid tiles merge into few rectangles that cover exactly the solid tiles (2D-4)") {
  Tilemap m = Map();
  for (int y = 0; y < 2; ++y)
    for (int x = 0; x < 4; ++x) SetTile(m, x, y, '#'); // a 4 x 2 block
  CHECK_EQ((int)MergeSolidTiles(m).size(), 1);
  SetTile(m, 4, 0, '#'); // one more at the foot: an L shape
  SetTile(m, 6, 0, '~'); // water is not solid
  const std::vector<TileRect> r = MergeSolidTiles(m);
  CHECK_EQ((int)r.size(), 2);
  int area = 0;
  for (const TileRect& t : r) area += t.w * t.h;
  CHECK_EQ(area, 9); // 8 + 1
  for (const TileRect& t : r) // no overlap with water
    for (int y = t.y; y < t.y + t.h; ++y)
      for (int x = t.x; x < t.x + t.w; ++x) CHECK_EQ(TileAt(m, x, y), '#');
  CHECK((int)MergeSolidTiles(Map()).size() == 0);
}

TEST_CASE("tilemap: the scene file keeps the chunks as text rows and reads them back (2D-4)") {
  Scene a;
  a.Create("ground", "Ground");
  auto* tm = static_cast<Tilemap*>(a.AddComponent("ground", Tilemap::StaticType()));
  *tm = Map();
  SetTile(*tm, 0, 0, '#');
  SetTile(*tm, 1, 0, '#');
  NormalizeChunks(*tm);
  const std::string text = WriteSceneText(a, "Main");
  CHECK(text.find(R"("palette":[{"symbol":"#","image":"stone.png")") != std::string::npos);
  CHECK(text.find(R"("rows":[)") != std::string::npos);
  CHECK(text.find("................") != std::string::npos);
  CHECK(text.find("##..............") != std::string::npos);
  CHECK(text.find(R"("tileSize")") == std::string::npos); // defaults are left out
  Scene b;
  std::string err;
  CHECK(ReadSceneText(b, text, nullptr, nullptr, &err));
  const auto* back = static_cast<const Tilemap*>(b.Find("ground")->Find("Tilemap")->data);
  CHECK_EQ(TileAt(*back, 0, 0), '#');
  CHECK_EQ(TileAt(*back, 1, 0), '#');
  CHECK_EQ(TileAt(*back, 2, 0), '.');
  CHECK_EQ(WriteSceneText(b, "Main"), text);
}

TEST_CASE("tilemap: a ball dropped on a tilemap floor comes to rest on top of it (merged Box2D colliders, 2D-4)") {
  Scene s;
  s.Create("map", "Floor");
  s.AddComponent("map", Transform::StaticType());
  auto* tm = static_cast<Tilemap*>(s.AddComponent("map", Tilemap::StaticType()));
  *tm = Map();
  for (int x = -4; x < 4; ++x) SetTile(*tm, x, 0, '#'); // top face at y = 1
  s.Create("ball", "Ball");
  auto* t = static_cast<Transform*>(s.AddComponent("ball", Transform::StaticType()));
  t->position = {0.f, 4.f, 0.f};
  s.AddComponent("ball", Rigidbody2D::StaticType());
  s.AddComponent("ball", Collider2D::StaticType(), R"({"shape":"Circle","radius":0.5})");
  PhysicsWorld w;
  w.Begin(s, {}, nullptr);
  for (int i = 0; i < 240; ++i) w.Step(s, 1.f / 60.f);
  const float y = static_cast<const Transform*>(s.Find("ball")->Find("Transform")->data)->position.y;
  CHECK(std::fabs(y - 1.5f) < 0.05f); // tile top 1 + radius 0.5
  w.End();
  // the same with the collider switched off: it falls through
  tm->collider = false;
  t->position = {0.f, 4.f, 0.f};
  PhysicsWorld w2;
  w2.Begin(s, {}, nullptr);
  for (int i = 0; i < 240; ++i) w2.Step(s, 1.f / 60.f);
  CHECK(static_cast<const Transform*>(s.Find("ball")->Find("Transform")->data)->position.y < 0.f);
  w2.End();
}

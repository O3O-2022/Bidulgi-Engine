#include "Tilemap/TilemapData.h"
#include <algorithm>
#include <map>
#include <set>

namespace bdg {
namespace {
int FloorDiv(int a, int b) { return a >= 0 ? a / b : -((-a + b - 1) / b); }
const TileChunk* FindChunk(const Tilemap& m, int cx, int cy) {
  for (const TileChunk& c : m.chunks)
    if (c.x == cx && c.y == cy) return &c;
  return nullptr;
}
bool Empty(const TileChunk& c) {
  for (const std::string& r : c.rows)
    for (char ch : r)
      if (ch != kTileEmpty && ch != ' ') return false;
  return true;
}
} // namespace

char TileAt(const Tilemap& m, int x, int y) {
  const int cx = FloorDiv(x, kTileChunk), cy = FloorDiv(y, kTileChunk);
  const TileChunk* c = FindChunk(m, cx, cy);
  if (!c) return kTileEmpty;
  const int col = x - cx * kTileChunk, row = kTileChunk - 1 - (y - cy * kTileChunk);
  if (row >= (int)c->rows.size() || col >= (int)c->rows[(size_t)row].size()) return kTileEmpty;
  const char ch = c->rows[(size_t)row][(size_t)col];
  return ch == ' ' ? kTileEmpty : ch;
}

void SetTile(Tilemap& m, int x, int y, char symbol) {
  const int cx = FloorDiv(x, kTileChunk), cy = FloorDiv(y, kTileChunk);
  TileChunk* chunk = nullptr;
  for (TileChunk& c : m.chunks)
    if (c.x == cx && c.y == cy) chunk = &c;
  if (!chunk) {
    if (symbol == kTileEmpty) return;
    m.chunks.push_back({});
    chunk = &m.chunks.back();
    chunk->x = cx;
    chunk->y = cy;
  }
  chunk->rows.resize(kTileChunk, std::string(kTileChunk, kTileEmpty));
  for (std::string& r : chunk->rows) r.resize(kTileChunk, kTileEmpty);
  chunk->rows[(size_t)(kTileChunk - 1 - (y - cy * kTileChunk))][(size_t)(x - cx * kTileChunk)] = symbol;
  if (Empty(*chunk)) m.chunks.erase(m.chunks.begin() + (chunk - m.chunks.data()));
}

const TilePaletteEntry* TilePaletteFor(const Tilemap& m, char symbol) {
  for (const TilePaletteEntry& e : m.palette)
    if (!e.symbol.empty() && e.symbol[0] == symbol) return &e;
  return nullptr;
}

std::vector<TileRect> MergeSolidTiles(const Tilemap& m) {
  std::set<std::pair<int, int>> solid; // (y, x): sorted by row, then column
  ForEachTile(m, [&](int x, int y, char s) {
    const TilePaletteEntry* e = TilePaletteFor(m, s);
    if (e && e->solid) solid.insert({y, x});
  });
  std::vector<TileRect> out;
  std::set<std::pair<int, int>> used;
  for (const auto& [y, x] : solid) {
    if (used.count({y, x})) continue;
    int w = 1;
    while (solid.count({y, x + w}) && !used.count({y, x + w})) ++w;
    int h = 1;
    for (;; ++h) { // stack rows above while they have the same run
      bool all = true;
      for (int k = 0; k < w && all; ++k) all = solid.count({y + h, x + k}) && !used.count({y + h, x + k});
      if (!all) break;
    }
    for (int j = 0; j < h; ++j)
      for (int k = 0; k < w; ++k) used.insert({y + j, x + k});
    out.push_back({x, y, w, h});
  }
  return out;
}

void NormalizeChunks(Tilemap& m) {
  for (TileChunk& c : m.chunks) {
    c.rows.resize(kTileChunk, std::string(kTileChunk, kTileEmpty));
    for (std::string& r : c.rows) r.resize(kTileChunk, kTileEmpty);
  }
  m.chunks.erase(std::remove_if(m.chunks.begin(), m.chunks.end(), Empty), m.chunks.end());
  std::sort(m.chunks.begin(), m.chunks.end(), [](const TileChunk& a, const TileChunk& b) { return a.y != b.y ? a.y < b.y : a.x < b.x; });
}
} // namespace bdg

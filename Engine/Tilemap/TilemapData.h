#pragma once
// Reading and changing the tiles of a Tilemap component (queue 2D-4): cells by tile coordinates, the merged colliders.
#include "Scene/Components.h"
#include <vector>

namespace bdg {
constexpr int kTileChunk = 16; // tiles per chunk side
constexpr char kTileEmpty = '.';

// The letter at tile (x, y), kTileEmpty when nothing is painted there.
char TileAt(const Tilemap& map, int x, int y);
// Paints a letter (kTileEmpty erases): creates the chunk when needed, drops a chunk that became empty.
void SetTile(Tilemap& map, int x, int y, char symbol);
// The palette entry for a letter, or nullptr.
const TilePaletteEntry* TilePaletteFor(const Tilemap& map, char symbol);
// Every painted tile: calls fn(x, y, symbol).
template <class Fn> void ForEachTile(const Tilemap& map, Fn&& fn) {
  for (const TileChunk& c : map.chunks)
    for (size_t r = 0; r < c.rows.size() && r < (size_t)kTileChunk; ++r)
      for (size_t k = 0; k < c.rows[r].size() && k < (size_t)kTileChunk; ++k)
        if (c.rows[r][k] != kTileEmpty && c.rows[r][k] != ' ') fn(c.x * kTileChunk + (int)k, c.y * kTileChunk + (kTileChunk - 1 - (int)r), c.rows[r][k]);
}
struct TileRect { int x = 0, y = 0, w = 0, h = 0; }; // tiles: lower left tile and size
// The solid tiles as few rectangles as a greedy sweep finds: runs along x, stacked while the next row has the same run.
// Deterministic (sorted by y, then x).
std::vector<TileRect> MergeSolidTiles(const Tilemap& map);
// Replaces the chunk list by a normalised copy (rows padded to 16 x 16, empty chunks removed, sorted by y then x).
void NormalizeChunks(Tilemap& map);
} // namespace bdg

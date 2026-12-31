#include "Tilemap/TileTool.h"
#include "Core/Command.h"
#include "Core/Log.h"
#include "Render2D/Batch2D.h"
#include "Runtime/EditorModel.h"
#include "Tilemap/TilemapData.h"
#include "UI/Theme.h"
#include "UI/UI.h"
#include <algorithm>
#include <cmath>
#include <format>

namespace bdg {
namespace {
constexpr float kRow = 22.f;
Color Alpha(Color c, float a) { return {c.r, c.g, c.b, a}; }
std::string Esc(const std::string& in) {
  std::string out;
  for (char ch : in) {
    if (ch == '"' || ch == '\\') out += '\\';
    out += ch;
  }
  return out;
}
bool Run(EditorModel& model, const char* name, const std::string& target, const std::string& args) {
  Command c;
  c.name = name;
  c.target = target;
  c.args = args;
  std::string err;
  if (!model.bus.Execute(c, &err)) {
    LogWarn("tilemap: {}", err);
    return false;
  }
  return true;
}
const Tilemap* MapOf(const SceneObject* o) {
  if (!o) return nullptr;
  for (const Component& c : o->components)
    if (c.type == &Tilemap::StaticType()) return static_cast<const Tilemap*>(c.data);
  return nullptr;
}
bool IsImage(const std::string& path) {
  const size_t dot = path.find_last_of('.');
  if (dot == std::string::npos) return false;
  std::string e = path.substr(dot);
  for (char& c : e) c = (char)std::tolower((unsigned char)c);
  return e == ".png" || e == ".jpg" || e == ".jpeg";
}
void Ray(const Widget& v, const Camera3D& cam, float x, float y, glm::vec3& from, glm::vec3& dir) {
  const float aspect = std::max(v.w, 1.f) / std::max(v.h, 1.f);
  const glm::mat4 inv = glm::inverse(cam.Projection(aspect) * cam.View());
  const float nx = (x - v.x) / std::max(v.w, 1.f) * 2 - 1, ny = 1 - (y - v.y) / std::max(v.h, 1.f) * 2;
  const glm::vec4 a = inv * glm::vec4(nx, ny, -1, 1), b = inv * glm::vec4(nx, ny, 1, 1);
  from = glm::vec3(a) / a.w;
  dir = glm::normalize(glm::vec3(b) / b.w - from);
}
} // namespace

std::string TileTool::ChunksJson(const std::vector<TileChunk>& chunks) {
  std::string out = "[";
  for (size_t i = 0; i < chunks.size(); ++i) {
    out += std::format("{}{{\"x\":{},\"y\":{},\"rows\":[", i ? "," : "", chunks[i].x, chunks[i].y);
    for (size_t r = 0; r < chunks[i].rows.size(); ++r) out += std::format("{}\"{}\"", r ? "," : "", Esc(chunks[i].rows[r]));
    out += "]}";
  }
  return out + "]";
}

std::string TileTool::PaletteJson(const std::vector<TilePaletteEntry>& palette) {
  std::string out = "[";
  for (size_t i = 0; i < palette.size(); ++i) {
    const TilePaletteEntry& e = palette[i];
    out += std::format("{}{{\"symbol\":\"{}\",\"image\":\"{}\",\"columns\":{},\"rows\":{},\"frame\":{},\"solid\":{}}}", i ? "," : "", Esc(e.symbol),
                       Esc(e.image), e.columns, e.rows, e.frame, e.solid ? "true" : "false");
  }
  return out + "]";
}

std::string TileTool::Target(const EditorModel& model) const {
  for (const std::string& id : model.Selection())
    if (MapOf(model.scene.Find(id))) return id;
  return {};
}

bool TileTool::TileUnder(const Widget& view, const Camera3D& cam, const EditorModel& model, float x, float y, int& tx, int& ty) const {
  const std::string id = Target(model);
  const Tilemap* map = MapOf(model.scene.Find(id));
  if (!map) return false;
  glm::vec3 from, dir;
  Ray(view, cam, x, y, from, dir);
  const glm::mat4 inv = glm::inverse(model.scene.WorldMatrix(id));
  const glm::vec3 lo = glm::vec3(inv * glm::vec4(from, 1)), ld = glm::vec3(inv * glm::vec4(dir, 0)); // the tile plane is local z = 0
  if (std::fabs(ld.z) < 1e-6f) return false;
  const float t = -lo.z / ld.z;
  if (t < 0) return false;
  const glm::vec3 p = lo + ld * t;
  const float ts = std::max(map->tileSize, 1e-3f);
  tx = (int)std::floor(p.x / ts);
  ty = (int)std::floor(p.y / ts);
  return true;
}

char TileTool::Painted(const Tilemap& map) const {
  if (mode == Mode::Eraser) return kTileEmpty;
  if (symbol && TilePaletteFor(map, symbol)) return symbol;
  return map.palette.empty() || map.palette[0].symbol.empty() ? '#' : map.palette[0].symbol[0];
}

void TileTool::Apply(Tilemap& map, int x0, int y0, int x1, int y1) const {
  const char ch = Painted(map);
  if (mode == Mode::Rect) {
    for (int y = std::min(y0, y1); y <= std::max(y0, y1); ++y)
      for (int x = std::min(x0, x1); x <= std::max(x0, x1); ++x) SetTile(map, x, y, ch);
    return;
  }
  // a line of tiles from the last one to this one (a fast drag leaves no gaps)
  const int n = std::max(std::abs(x1 - x0), std::abs(y1 - y0));
  for (int i = 0; i <= n; ++i) {
    const float f = n ? (float)i / (float)n : 0.f;
    SetTile(map, (int)std::lround((float)x0 + (float)(x1 - x0) * f), (int)std::lround((float)y0 + (float)(y1 - y0) * f), ch);
  }
}

bool TileTool::Handle(const InputEvent& e, const Widget& view, const Camera3D& cam, EditorModel& model) {
  using T = InputEvent::Type;
  if (e.type == T::MouseMove) { mouseX_ = e.x; mouseY_ = e.y; }
  const std::string target = Target(model);
  if (target != object_ && !stroke_) object_ = target;
  Tilemap* map = nullptr;
  if (SceneObject* so = model.scene.Find(object_))
    if (Component* c = so->Find("Tilemap")) map = static_cast<Tilemap*>(c->data);
  const bool inView = e.x >= view.x && e.y >= view.y && e.x < view.x + view.w && e.y < view.y + view.h;
  if (e.type == T::MouseDown && e.button == 1) {
    if (!inView) return false;
    for (const Chip& c : chips_)
      if (e.x >= c.x && e.y >= c.y && e.x < c.x + c.w && e.y < c.y + c.h) return ChipClick(c.name, model) || true;
    if (!map) return false;
    int tx, ty;
    if (!TileUnder(view, cam, model, e.x, e.y, tx, ty)) return true;
    stroke_ = true;
    before_ = map->chunks;
    startX_ = lastX_ = tx;
    startY_ = lastY_ = ty;
    Apply(*map, tx, ty, tx, ty);
    return true;
  }
  if (stroke_ && e.type == T::MouseMove && map) {
    int tx, ty;
    if (!TileUnder(view, cam, model, e.x, e.y, tx, ty) || (tx == lastX_ && ty == lastY_)) return true;
    if (mode == Mode::Rect) { // the preview: from the chunks before the stroke
      map->chunks = before_;
      Apply(*map, startX_, startY_, tx, ty);
    } else Apply(*map, lastX_, lastY_, tx, ty);
    lastX_ = tx;
    lastY_ = ty;
    return true;
  }
  if (stroke_ && e.type == T::MouseUp && e.button == 1) {
    stroke_ = false;
    if (!map) return true;
    NormalizeChunks(*map);
    const std::vector<TileChunk> after = map->chunks;
    map->chunks = before_; // put back: the command below changes it, and undo restores exactly this
    std::vector<TileChunk> was = before_;
    Tilemap check;
    check.chunks = was;
    NormalizeChunks(check);
    if (TileTool::ChunksJson(after) != TileTool::ChunksJson(check.chunks)) {
      Run(model, "set", object_, std::format(R"({{"path":"Tilemap.chunks","value":{}}})", ChunksJson(after)));
      ++strokes;
    }
    return true;
  }
  return false;
}

std::vector<TileTool::Chip> TileTool::Chips(const UIContext& ui, const Widget& view, const Tilemap* map, float rightEdge) const {
  std::vector<Chip> out;
  struct Item { std::string name, label, tip; bool on; };
  std::vector<Item> items;
  if (!map) {
    items.push_back({"info", "타일맵을 고르세요", "Hierarchy에서 Tilemap이 있는 오브젝트를 고르거나 새로 만듭니다", false});
    items.push_back({"new", "새 타일맵", "빈 Tilemap 오브젝트를 만듭니다", false});
  } else {
    items.push_back({"brush", "붓", "클릭이나 드래그로 칠합니다", mode == Mode::Brush});
    items.push_back({"eraser", "지우개", "클릭이나 드래그로 지웁니다", mode == Mode::Eraser});
    items.push_back({"rect", "사각형", "드래그한 사각형을 채웁니다", mode == Mode::Rect});
    const char cur = Painted(*map);
    items.push_back({"tile", std::format("타일 {}", cur == kTileEmpty ? '-' : cur), "칠할 타일(팔레트)을 고릅니다", false});
    items.push_back({"add", "+ 이미지", "Project에서 고른 이미지를 팔레트에 새 타일로 넣습니다", false});
  }
  const float fs = ui.Tokens().FontSize("overlay", 11);
  const float right = std::min(view.x + view.w - 8, rightEdge);
  float x = view.x + 8, y = view.y + 36;
  for (const Item& it : items) {
    const float w = ui.Measure(fs, it.label) + 18;
    if (x + w > right && x > view.x + 8) { // the row is full: the next chips go on a second row
      x = view.x + 8;
      y += kRow + 4;
    }
    out.push_back({it.name, it.label, it.tip, x, y, w, kRow, it.on});
    x += w + 3;
  }
  return out;
}

bool TileTool::ChipClick(const std::string& name, EditorModel& model) {
  const Tilemap* map = MapOf(model.scene.Find(object_));
  if (name == "info") return true;
  if (name == "new") {
    std::string id;
    for (int k = 1; id.empty() || model.scene.Find(id); ++k) id = std::format("tilemap{}", k);
    model.bus.BeginGroup("새 타일맵", "ui");
    Run(model, "add", "", std::format(R"({{"id":"{}","name":"Tilemap"}})", id));
    Run(model, "addcomp", id, R"({"type":"Tilemap"})");
    model.bus.EndGroup();
    model.Select(id);
    return true;
  }
  if (!map) return false;
  if (name == "brush") mode = Mode::Brush;
  else if (name == "eraser") mode = Mode::Eraser;
  else if (name == "rect") mode = Mode::Rect;
  else if (name == "tile") {
    if (!ui_ || map->palette.empty()) return true;
    std::vector<UIContext::MenuItem> items;
    for (const TilePaletteEntry& e : map->palette) {
      if (e.symbol.empty()) continue;
      const char s = e.symbol[0];
      const std::string file = e.image.substr(e.image.find_last_of('/') == std::string::npos ? 0 : e.image.find_last_of('/') + 1);
      items.push_back({std::format("{}  {}", s, file), [this, s] { symbol = s; if (mode == Mode::Eraser) mode = Mode::Brush; }, true, s == Painted(*map)});
    }
    for (const Chip& c : chips_)
      if (c.name == "tile") ui_->OpenMenu(c.x, c.y + c.h + 2, std::move(items));
  } else if (name == "add") {
    const std::string& image = model.ProjectSelected();
    if (!IsImage(image)) {
      LogWarn("tilemap: select an image in the Project panel first");
      return true;
    }
    std::vector<TilePaletteEntry> palette = map->palette;
    for (const TilePaletteEntry& e : palette)
      if (e.image == image) return true; // already there
    const std::string letters = "#=%@&*+^~0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
    char pick = 0;
    for (char ch : letters) {
      bool used = false;
      for (const TilePaletteEntry& e : palette) used = used || (!e.symbol.empty() && e.symbol[0] == ch);
      if (!used) { pick = ch; break; }
    }
    if (!pick) return true;
    TilePaletteEntry entry;
    entry.symbol = std::string(1, pick);
    entry.image = image;
    palette.push_back(entry);
    Run(model, "set", object_, std::format(R"({{"path":"Tilemap.palette","value":{}}})", PaletteJson(palette)));
    symbol = pick;
    mode = Mode::Brush;
  }
  return true;
}

void TileTool::Draw(UIContext& ui, const Widget& view, const Camera3D& cam, const EditorModel& model, const Project& project, float rightEdge) const {
  Batch2D& b = ui.Batch();
  const Theme& t = ui.Tokens();
  ui_ = &ui;
  const std::string id = Target(model);
  const Tilemap* map = MapOf(model.scene.Find(id));
  if (map) { // the tile under the pointer (a brush), or the rectangle being dragged
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool have = false;
    if (stroke_ && mode == Mode::Rect) { x0 = startX_; y0 = startY_; x1 = lastX_; y1 = lastY_; have = true; }
    else if (!stroke_ && mouseX_ >= view.x && mouseY_ >= view.y && mouseX_ < view.x + view.w && mouseY_ < view.y + view.h)
      have = TileUnder(view, cam, model, mouseX_, mouseY_, x0, y0) && (x1 = x0, y1 = y0, true);
    if (have) {
      const float ts = std::max(map->tileSize, 1e-3f);
      const glm::mat4 W = model.scene.WorldMatrix(id);
      const float lx = (float)std::min(x0, x1) * ts, hx = (float)(std::max(x0, x1) + 1) * ts, ly = (float)std::min(y0, y1) * ts, hy = (float)(std::max(y0, y1) + 1) * ts;
      const glm::vec3 corner[4] = {{lx, ly, 0}, {hx, ly, 0}, {hx, hy, 0}, {lx, hy, 0}};
      float px[4], py[4];
      bool ok = true;
      for (int k = 0; k < 4; ++k) ok = ok && project(glm::vec3(W * glm::vec4(corner[k], 1)), px[k], py[k]);
      if (ok)
        for (int k = 0; k < 4; ++k) b.Line(px[k], py[k], px[(k + 1) % 4], py[(k + 1) % 4], 2.f, mode == Mode::Eraser ? t.C("warn") : t.C("accent"));
    }
  }
  chips_ = Chips(ui, view, map, rightEdge);
  const float fs = t.FontSize("overlay", 11);
  const Chip* hover = nullptr;
  for (const Chip& c : chips_) {
    const bool info = c.name == "info";
    b.Rect(c.x, c.y, c.w, c.h, info ? Alpha(t.C("win"), 0.92f) : c.on ? Alpha(t.C("accent"), 0.9f) : Alpha(t.C("win"), 0.85f), t.N("radius-md", 4), 1, t.C("line"));
    const Color fg = c.on ? t.C("on-accent") : info ? t.C("fg-dim") : t.C("fg");
    const float tw = ui.Measure(fs, c.label);
    ui.Text(c.x + std::max((c.w - tw) * 0.5f, 4.f), c.y + 4, fs, fg, c.label);
    if (mouseX_ >= c.x && mouseY_ >= c.y && mouseX_ < c.x + c.w && mouseY_ < c.y + c.h) hover = &c;
  }
  if (hover) {
    const float tw = ui.Measure(fs, hover->tip) + 16;
    const float x = std::clamp(hover->x, view.x + 4, std::max(view.x + 4, view.x + view.w - tw - 4));
    b.Rect(x, hover->y + kRow + 4, tw, kRow, Alpha(t.C("sunk"), 0.95f), t.N("radius-md", 4), 1, t.C("line"));
    ui.Text(x + 8, hover->y + kRow + 8, fs, t.C("fg"), hover->tip);
  }
}

bool TileTool::ChipCenter(const std::string& name, float& x, float& y) const {
  for (const Chip& c : chips_)
    if (c.name == name) {
      x = c.x + c.w * 0.5f;
      y = c.y + c.h * 0.5f;
      return true;
    }
  return false;
}

bool TileTool::PanelFits(const Widget& view) const {
  for (const Chip& c : chips_)
    if (c.x < view.x || c.y < view.y || c.x + c.w > view.x + view.w + 0.5f || c.y + c.h > view.y + view.h + 0.5f) return false;
  return !chips_.empty();
}
} // namespace bdg

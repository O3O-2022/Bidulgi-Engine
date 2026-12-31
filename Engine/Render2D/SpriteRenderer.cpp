#include "Render2D/SpriteRenderer.h"
#include "Assets/TextureCooker.h"
#include "Core/Image.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include "Tilemap/TilemapData.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <sstream>

namespace bdg {
namespace {
// One record per sprite (the quad's corner (0..1) is the only per-vertex data): origin, the two edges, the image's
// u0 v0 u1 v1 and the tint. 68 bytes a sprite instead of six 36-byte vertices.
struct Instance { float origin[3], ex[3], ey[3], uv[4], color[4]; };

const char* kVs = R"(#version 450
layout(location = 0) in vec2 aCorner;
layout(location = 1) in vec3 aOrigin;
layout(location = 2) in vec3 aEx;
layout(location = 3) in vec3 aEy;
layout(location = 4) in vec4 aUv;
layout(location = 5) in vec4 aColor;
layout(std140, binding = 10) uniform SpriteFrame { mat4 uViewProj; };
layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;
void main() {
  vUv = vec2(mix(aUv.x, aUv.z, aCorner.x), mix(aUv.w, aUv.y, aCorner.y)); // v = 1 at the bottom row
  vColor = aColor;
  gl_Position = uViewProj * vec4(aOrigin + aEx * aCorner.x + aEy * aCorner.y, 1.0);
}
)";
// Straight alpha: the image's colour (sRGB decoded by the texture format) times the tint; unlit.
const char* kFs = R"(#version 450
layout(location = 0) in vec2 vUv;
layout(location = 1) in vec4 vColor;
layout(binding = 0) uniform sampler2D uImage;
layout(location = 0) out vec4 oColor;
void main() {
  vec4 c = texture(uImage, vUv) * vColor;
  if (c.a < 0.004) discard;
  oColor = c;
}
)";
}

void SpriteRenderer::ReloadImages() {
  for (Image& i : images_) i.tried = false;
}

void SpriteRenderer::SetAssetRoot(const std::string& root) {
  if (root == root_) return;
  root_ = root;
  for (Image& i : images_) i.tried = false; // read again from the new root (textures are replaced in Load)
}

int SpriteRenderer::ImageIndex(RHI& rhi, const std::string& path) {
  auto it = byPath_.find(path);
  if (it == byPath_.end()) {
    images_.push_back({path, {}, 0, 0, false, false});
    it = byPath_.emplace(path, (int)images_.size() - 1).first;
  }
  Image& img = images_[(size_t)it->second];
  if (!img.tried) Load(rhi, img);
  return it->second;
}

void SpriteRenderer::Load(RHI& rhi, Image& img) {
  img.tried = true;
  if (img.texture.Valid()) { rhi.DestroyTexture(img.texture); img.texture = {}; }
  if (img.path.empty() || root_.empty()) return;
  int32_t w = 0, h = 0;
  std::vector<uint8_t> rgba;
  const std::filesystem::path file = PathU8(root_) / PathU8(img.path);
  if (!LoadImageRGBA(file, w, h, rgba)) {
    LogWarn("sprite: image {} not found under {}", img.path, root_);
    return;
  }
  std::string meta;
  ReadTextU8(PathToU8(file) + ".meta", meta);
  const TextureSettings settings = ParseTextureSettings(meta, img.path);
  img.nearest = settings.preset == TexturePreset::Pixel;
  TextureDesc d;
  d.w = w;
  d.h = h;
  d.format = TextureFormat::SRGBA8;
  d.mipmaps = !img.nearest;
  d.nearest = img.nearest;
  img.texture = rhi.CreateTexture(d, rgba.data());
  img.w = w;
  img.h = h;
}

void SpriteRenderer::Begin() {
  addMs_ = 0;
  quads_.clear();
  lastIndex_ = -1;
  lastKey_.clear();
}

void SpriteRenderer::Add(RHI& rhi, const std::string& owner, const Sprite& sp, const glm::mat4& world) {
  static const bool timed = std::getenv("BDG_SPRITE_STATS") != nullptr;
  const auto t0 = timed ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
  AddOne(rhi, owner, sp, world);
  if (timed) addMs_ += std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

void SpriteRenderer::AddTiles(RHI& rhi, const std::string& owner, const Tilemap& map, const glm::mat4& world) {
  if (map.palette.empty() || map.chunks.empty() || map.color.a <= 0) return;
  struct Look { int image = -1; int cols = 1, rows = 1, cell = 0; };
  Look look[256];
  bool have[256] = {};
  const float ts = std::max(map.tileSize, 1e-3f);
  const glm::vec3 right(world[0]), up(world[1]), at(world[3]);
  const glm::vec4 color{map.color.r, map.color.g, map.color.b, map.color.a};
  ForEachTile(map, [&](int x, int y, char symbol) {
    const unsigned char key = (unsigned char)symbol;
    if (!have[key]) {
      have[key] = true;
      if (const TilePaletteEntry* e = TilePaletteFor(map, symbol); e && !e->image.empty()) {
        const int idx = ImageIndex(rhi, e->image);
        if (images_[(size_t)idx].w > 0) {
          look[key].image = idx;
          look[key].cols = std::max(e->columns, 1);
          look[key].rows = std::max(e->rows, 1);
          look[key].cell = std::clamp(e->frame, 0, look[key].cols * look[key].rows - 1);
        }
      }
    }
    const Look& l = look[key];
    if (l.image < 0) return;
    Quad& q = quads_.emplace_back();
    q.image = l.image;
    q.owner = owner;
    q.layer = map.layer;
    q.order = map.order;
    q.color = color;
    const float cu = 1.f / (float)l.cols, cv = 1.f / (float)l.rows, u0 = (float)(l.cell % l.cols) * cu, v0 = (float)(l.cell / l.cols) * cv;
    q.uv = {u0, v0, u0 + cu, v0 + cv};
    q.origin = at + right * ((float)x * ts) + up * ((float)y * ts);
    q.ex = right * ts;
    q.ey = up * ts;
    q.centre = q.origin + (q.ex + q.ey) * 0.5f;
    q.radius = glm::length(q.ex + q.ey) * 0.5f;
  });
}

void SpriteRenderer::AddOne(RHI& rhi, const std::string& owner, const Sprite& sp, const glm::mat4& world) {
  if (sp.image.empty() || sp.color.a <= 0) return;
  if (lastIndex_ < 0 || sp.image != lastKey_) {
    lastIndex_ = ImageIndex(rhi, sp.image);
    lastKey_ = sp.image;
  }
  const Image& img = images_[(size_t)lastIndex_];
  if (img.w <= 0) return; // missing or not loaded
  Quad& q = quads_.emplace_back();
  q.image = lastIndex_;
  q.owner = owner;
  q.layer = sp.layer;
  q.order = sp.order;
  q.color = {sp.color.r, sp.color.g, sp.color.b, sp.color.a};
  const int cols = std::max(sp.columns, 1), rows = std::max(sp.rows, 1), cell = std::clamp(sp.frame, 0, cols * rows - 1);
  { // the cell's rectangle in the image (v = 0 at the top row), then the flips
    const float cu = 1.f / (float)cols, cv = 1.f / (float)rows, u0 = (float)(cell % cols) * cu, v0 = (float)(cell / cols) * cv;
    q.uv = {sp.flipX ? u0 + cu : u0, sp.flipY ? v0 + cv : v0, sp.flipX ? u0 : u0 + cu, sp.flipY ? v0 : v0 + cv};
  }
  const float inv = 1.f / std::max(sp.pixelsPerUnit, 1e-3f), w = (float)img.w / (float)cols * inv, h = (float)img.h / (float)rows * inv;
  const float x0 = -sp.pivot.x * w, x1 = (1 - sp.pivot.x) * w, y0 = -sp.pivot.y * h, y1 = (1 - sp.pivot.y) * h;
  const glm::vec3 right(world[0]), up(world[1]), at(world[3]);
  q.origin = at + right * x0 + up * y0;
  q.ex = right * (x1 - x0);
  q.ey = up * (y1 - y0);
  q.centre = at + right * ((x0 + x1) * 0.5f) + up * ((y0 + y1) * 0.5f);
  q.radius = std::max(glm::length(q.origin - q.centre), glm::length(q.origin + q.ex - q.centre));
}

size_t SpriteRenderer::Draw(RHI& rhi, const glm::mat4& view, const glm::mat4& proj) {
  const auto t0 = std::chrono::steady_clock::now();
  drawCalls_ = 0;
  if (quads_.empty() || failed_) return 0;
  if (!pipeline_.Valid()) {
    PipelineDesc d;
    d.vertexSource = kVs;
    d.fragmentSource = kFs;
    d.attrs[0] = {0, 2, 0};
    d.attrs[1] = {1, 3, offsetof(Instance, origin), 1};
    d.attrs[2] = {2, 3, offsetof(Instance, ex), 1};
    d.attrs[3] = {3, 3, offsetof(Instance, ey), 1};
    d.attrs[4] = {4, 4, offsetof(Instance, uv), 1};
    d.attrs[5] = {5, 4, offsetof(Instance, color), 1};
    d.attrCount = 6;
    d.stride = 2 * sizeof(float);
    d.instanceStride = sizeof(Instance);
    d.depthTest = true;
    d.depthWrite = false;
    d.alphaBlend = true;
    d.debugName = "sprites";
    pipeline_ = rhi.CreatePipeline(d);
    frame_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(glm::mat4), true);
    const float corners[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    const uint32_t indices[6] = {0, 1, 2, 0, 2, 3};
    quadVertices_ = rhi.CreateBuffer(BufferUsage::Vertex, corners, sizeof corners, false);
    quadIndices_ = rhi.CreateBuffer(BufferUsage::Index, indices, sizeof indices, false);
    if (!pipeline_.Valid()) { failed_ = true; return 0; }
  }
  // visible only: the six planes of the view volume against each quad's sphere (a 2D scene is mostly off screen)
  const glm::mat4 vpm = proj * view;
  glm::vec4 planes[6];
  for (int k = 0; k < 3; ++k)
    for (int s2 = 0; s2 < 2; ++s2) {
      const float sign = s2 ? 1.f : -1.f;
      planes[k * 2 + s2] = glm::vec4(vpm[0][3] + sign * vpm[0][k], vpm[1][3] + sign * vpm[1][k], vpm[2][3] + sign * vpm[2][k], vpm[3][3] + sign * vpm[3][k]);
      planes[k * 2 + s2] /= glm::length(glm::vec3(planes[k * 2 + s2]));
    }
  std::vector<Key>& keys = keys_;
  keys.clear();
  for (uint32_t i = 0; i < quads_.size(); ++i) {
    const Quad& q = quads_[i];
    bool out = false;
    for (const glm::vec4& pl : planes)
      if (glm::dot(glm::vec3(pl), q.centre) + pl.w < -q.radius) { out = true; break; }
    if (out) continue;
    // far to near in steps of 1 mm: sprites at the same depth (a flat 2D scene) group by image, so a layer of 10,000
    // sprites from one or two images is one or two draw calls
    const float z = (view * glm::vec4(q.centre, 1)).z;
    keys.push_back({q.layer, q.order, (int)std::lround(std::max(z, -1e6f) * 1000.f), q.image, i});
  }
  std::sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) {
    if (a.layer != b.layer) return a.layer < b.layer;
    if (a.order != b.order) return a.order < b.order;
    if (a.step != b.step) return a.step < b.step;
    if (a.image != b.image) return a.image < b.image;
    return a.index < b.index;
  });
  culled_ = quads_.size() - keys.size();
  static std::vector<Instance> inst; // (kept between frames: no allocation once it has grown)
  inst.clear();
  inst.reserve(keys.size());
  struct Run { int image; uint32_t first, count; };
  static std::vector<Run> runs;
  runs.clear();
  for (const Key& key : keys) {
    const Quad& q = quads_[key.index];
    const Image& img = images_[(size_t)q.image];
    if (!img.texture.Valid() || img.w <= 0) continue;
    if (runs.empty() || runs.back().image != q.image) runs.push_back({q.image, (uint32_t)inst.size(), 0});
    inst.push_back({{q.origin.x, q.origin.y, q.origin.z}, {q.ex.x, q.ex.y, q.ex.z}, {q.ey.x, q.ey.y, q.ey.z}, {q.uv.x, q.uv.y, q.uv.z, q.uv.w},
                    {q.color.r, q.color.g, q.color.b, q.color.a}});
    ++runs.back().count;
  }
  if (inst.empty()) return 0;
  if (inst.size() > capacity_) {
    if (instances_.Valid()) rhi.DestroyBuffer(instances_);
    capacity_ = std::max<size_t>(inst.size() + inst.size() / 2, 1024);
    instances_ = rhi.CreateBuffer(BufferUsage::Vertex, nullptr, capacity_ * sizeof(Instance), true);
  }
  rhi.UpdateBuffer(instances_, inst.data(), inst.size() * sizeof(Instance));
  const glm::mat4 vp = proj * view;
  rhi.UpdateBuffer(frame_, &vp, sizeof vp);
  rhi.BindUniformBuffer(10, frame_);
  for (const Run& r : runs) {
    rhi.BindTexture(0, images_[(size_t)r.image].texture);
    rhi.DrawIndexedInstanced(pipeline_, quadVertices_, quadIndices_, 6, r.count, r.first, instances_);
    ++drawCalls_;
  }
  drawMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
  if (static const bool stats = std::getenv("BDG_SPRITE_STATS") != nullptr; stats && ++frames_ % 30 == 0) {
    // the GPU's share: wait for everything queued so far (a one pixel read-back), minus what the same wait costs with
    // almost nothing drawn (run the check once with 10,000 sprites and once with one)
    const auto g0 = std::chrono::steady_clock::now();
    std::vector<uint8_t> px;
    rhi.ReadPixels(1, 1, px);
    const float syncMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - g0).count();
    LogInfo("sprites: {} drawn ({} culled) in {} draw call(s); gather {:.2f} ms + draw path {:.2f} ms (CPU: cull, sort, upload); GPU wait {:.2f} ms", inst.size(), culled_,
            drawCalls_, addMs_, drawMs_, syncMs);
  }
  return inst.size();
}

std::string SpriteRenderer::Pick(const glm::vec3& o, const glm::vec3& d, float& tOut) const {
  std::string best;
  float bestKey = 1e30f;
  int bestLayer = -1000000, bestOrder = -1000000;
  for (const Quad& q : quads_) {
    // the plane through corner 0 with the quad's normal; inside when the hit lies within the parallelogram
    const glm::vec3 e1 = q.ex, e2 = q.ey;
    const glm::vec3 n = glm::cross(e1, e2);
    const float denom = glm::dot(n, d);
    if (std::fabs(denom) < 1e-9f) continue;
    const float t = glm::dot(n, q.origin - o) / denom;
    if (t < 0) continue;
    const glm::vec3 p = o + d * t - q.origin;
    const float u = glm::dot(p, e1) / std::max(glm::dot(e1, e1), 1e-12f), v = glm::dot(p, e2) / std::max(glm::dot(e2, e2), 1e-12f);
    if (u < 0 || u > 1 || v < 0 || v > 1) continue;
    // the sprite drawn on top wins: higher layer, higher order, then the nearer one
    const bool better = best.empty() || q.layer > bestLayer || (q.layer == bestLayer && (q.order > bestOrder || (q.order == bestOrder && t < bestKey)));
    if (better) { best = q.owner; bestKey = t; bestLayer = q.layer; bestOrder = q.order; tOut = t; }
  }
  return best;
}

bool SpriteRenderer::Bounds(const std::string& owner, glm::vec3& lo, glm::vec3& hi) const {
  bool any = false;
  for (const Quad& q : quads_) {
    if (q.owner != owner) continue;
    for (int k = 0; k < 4; ++k) {
      const glm::vec3 c = q.Corner(k);
      lo = any ? glm::min(lo, c) : c;
      hi = any ? glm::max(hi, c) : c;
      any = true;
    }
  }
  return any;
}

void SpriteRenderer::Shutdown(RHI& rhi) {
  for (Image& i : images_)
    if (i.texture.Valid()) rhi.DestroyTexture(i.texture);
  images_.clear();
  byPath_.clear();
  if (instances_.Valid()) rhi.DestroyBuffer(instances_);
  if (quadVertices_.Valid()) rhi.DestroyBuffer(quadVertices_);
  if (quadIndices_.Valid()) rhi.DestroyBuffer(quadIndices_);
  if (frame_.Valid()) rhi.DestroyBuffer(frame_);
  instances_ = quadVertices_ = quadIndices_ = {};
  capacity_ = 0;
  frame_ = {};
  pipeline_ = {};
}
} // namespace bdg

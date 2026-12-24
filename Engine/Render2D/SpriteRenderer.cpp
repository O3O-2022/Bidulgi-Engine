#include "Render2D/SpriteRenderer.h"
#include "Assets/TextureCooker.h"
#include "Core/Image.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include "Scene/Components.h"
#include "Scene/Scene.h"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <cmath>
#include <fstream>
#include <sstream>

namespace bdg {
namespace {
struct Vertex { float pos[3]; float uv[2]; float color[4]; };

const char* kVs = R"(#version 450
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in vec4 aColor;
layout(std140, binding = 10) uniform SpriteFrame { mat4 uViewProj; };
layout(location = 0) out vec2 vUv;
layout(location = 1) out vec4 vColor;
void main() {
  vUv = aUv;
  vColor = aColor;
  gl_Position = uViewProj * vec4(aPos, 1.0);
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

void SpriteRenderer::Collect(RHI& rhi, const Scene& scene) {
  const auto t0 = std::chrono::steady_clock::now();
  quads_.clear();
  std::vector<std::string> stack(scene.Roots().rbegin(), scene.Roots().rend());
  while (!stack.empty()) {
    const std::string id = std::move(stack.back());
    stack.pop_back();
    const SceneObject* o = scene.Find(id);
    if (!o) continue;
    for (auto c = o->children.rbegin(); c != o->children.rend(); ++c) stack.push_back(*c);
    const Sprite* sp = nullptr;
    for (const Component& c : o->components)
      if (c.type == &Sprite::StaticType()) { sp = static_cast<const Sprite*>(c.data); break; }
    if (!sp || sp->image.empty() || sp->color.a <= 0) continue;
    Quad q;
    q.image = ImageIndex(rhi, sp->image);
    q.owner = id;
    q.layer = sp->layer;
    q.order = sp->order;
    q.color = {sp->color.r, sp->color.g, sp->color.b, sp->color.a};
    q.uv = {sp->flipX ? 1.f : 0.f, sp->flipY ? 1.f : 0.f, sp->flipX ? 0.f : 1.f, sp->flipY ? 0.f : 1.f};
    const glm::mat4 world = scene.WorldMatrix(id);
    const Image& img = images_[(size_t)q.image];
    const float w = (float)img.w / std::max(sp->pixelsPerUnit, 1e-3f), h = (float)img.h / std::max(sp->pixelsPerUnit, 1e-3f);
    const float x0 = -sp->pivot.x * w, x1 = (1 - sp->pivot.x) * w, y0 = -sp->pivot.y * h, y1 = (1 - sp->pivot.y) * h;
    const glm::vec2 local[4] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    for (int k = 0; k < 4; ++k) q.corner[k] = glm::vec3(world * glm::vec4(local[k], 0, 1));
    q.centre = glm::vec3(world * glm::vec4((x0 + x1) * 0.5f, (y0 + y1) * 0.5f, 0, 1));
    quads_.push_back(std::move(q));
  }
  collectMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
}

size_t SpriteRenderer::Draw(RHI& rhi, const glm::mat4& view, const glm::mat4& proj) {
  const auto t0 = std::chrono::steady_clock::now();
  drawCalls_ = 0;
  if (quads_.empty() || failed_) return 0;
  if (!pipeline_.Valid()) {
    PipelineDesc d;
    d.vertexSource = kVs;
    d.fragmentSource = kFs;
    d.attrs[0] = {0, 3, offsetof(Vertex, pos)};
    d.attrs[1] = {1, 2, offsetof(Vertex, uv)};
    d.attrs[2] = {2, 4, offsetof(Vertex, color)};
    d.attrCount = 3;
    d.stride = sizeof(Vertex);
    d.depthTest = true;
    d.depthWrite = false;
    d.alphaBlend = true;
    d.debugName = "sprites";
    pipeline_ = rhi.CreatePipeline(d);
    frame_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(glm::mat4), true);
    if (!pipeline_.Valid()) { failed_ = true; return 0; }
  }
  // sort: layer, order, then far to near along the view direction
  order_.resize(quads_.size());
  for (uint32_t i = 0; i < order_.size(); ++i) order_[i] = i;
  std::vector<float> depth(quads_.size());
  for (size_t i = 0; i < quads_.size(); ++i) depth[i] = (view * glm::vec4(quads_[i].centre, 1)).z; // most negative = farthest
  // far to near in steps of 1 mm: sprites at the same depth (a flat 2D scene) group by image, so a layer of 10,000
  // sprites from one or two images is one or two draw calls
  std::vector<int> step(quads_.size());
  for (size_t i = 0; i < quads_.size(); ++i) step[i] = (int)std::lround(std::max(depth[i], -1e6f) * 1000.f);
  std::stable_sort(order_.begin(), order_.end(), [&](uint32_t a, uint32_t b) {
    const Quad &qa = quads_[a], &qb = quads_[b];
    if (qa.layer != qb.layer) return qa.layer < qb.layer;
    if (qa.order != qb.order) return qa.order < qb.order;
    if (step[a] != step[b]) return step[a] < step[b];
    return qa.image < qb.image;
  });
  std::vector<Vertex> verts;
  verts.reserve(order_.size() * 6);
  struct Run { int image; uint32_t first, count; };
  std::vector<Run> runs;
  for (uint32_t i : order_) {
    const Quad& q = quads_[i];
    const Image& img = images_[(size_t)q.image];
    if (!img.texture.Valid() || img.w <= 0) continue;
    const glm::vec2 uv[4] = {{q.uv.x, q.uv.w}, {q.uv.z, q.uv.w}, {q.uv.z, q.uv.y}, {q.uv.x, q.uv.y}}; // v = 1 at the bottom row
    auto v = [&](int k) { return Vertex{{q.corner[k].x, q.corner[k].y, q.corner[k].z}, {uv[k].x, uv[k].y}, {q.color.r, q.color.g, q.color.b, q.color.a}}; };
    if (runs.empty() || runs.back().image != q.image) runs.push_back({q.image, (uint32_t)verts.size(), 0});
    for (int k : {0, 1, 2, 0, 2, 3}) verts.push_back(v(k));
    runs.back().count += 6;
  }
  if (verts.empty()) return 0;
  if (verts.size() > capacity_) {
    if (vertices_.Valid()) rhi.DestroyBuffer(vertices_);
    capacity_ = std::max<size_t>(verts.size() + verts.size() / 2, 6 * 1024);
    vertices_ = rhi.CreateBuffer(BufferUsage::Vertex, nullptr, capacity_ * sizeof(Vertex), true);
  }
  rhi.UpdateBuffer(vertices_, verts.data(), verts.size() * sizeof(Vertex));
  const glm::mat4 vp = proj * view;
  rhi.UpdateBuffer(frame_, &vp, sizeof vp);
  rhi.BindUniformBuffer(10, frame_);
  for (const Run& r : runs) {
    rhi.BindTexture(0, images_[(size_t)r.image].texture);
    rhi.Draw(pipeline_, vertices_, r.count, r.first);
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
    LogInfo("sprites: {} drawn in {} draw call(s); collect {:.2f} ms, draw {:.2f} ms (CPU); GPU wait {:.2f} ms", verts.size() / 6, drawCalls_, collectMs_,
            drawMs_, syncMs);
  }
  return verts.size() / 6;
}

std::string SpriteRenderer::Pick(const glm::vec3& o, const glm::vec3& d, float& tOut) const {
  std::string best;
  float bestKey = 1e30f;
  int bestLayer = -1000000, bestOrder = -1000000;
  for (const Quad& q : quads_) {
    // the plane through corner 0 with the quad's normal; inside when the hit lies within the parallelogram
    const glm::vec3 e1 = q.corner[1] - q.corner[0], e2 = q.corner[3] - q.corner[0];
    const glm::vec3 n = glm::cross(e1, e2);
    const float denom = glm::dot(n, d);
    if (std::fabs(denom) < 1e-9f) continue;
    const float t = glm::dot(n, q.corner[0] - o) / denom;
    if (t < 0) continue;
    const glm::vec3 p = o + d * t - q.corner[0];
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
    for (const glm::vec3& c : q.corner) {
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
  if (vertices_.Valid()) rhi.DestroyBuffer(vertices_);
  if (frame_.Valid()) rhi.DestroyBuffer(frame_);
  vertices_ = {};
  frame_ = {};
  pipeline_ = {};
}
} // namespace bdg

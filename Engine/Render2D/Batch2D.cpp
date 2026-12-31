#include "Render2D/Batch2D.h"
#include "Core/Log.h"
#include <algorithm>
#include <cmath>

namespace bdg {
namespace {
const char* kVS = R"(#version 450 core
layout(std140, binding = 0) uniform Frame { vec4 uViewport; vec4 uMask; vec4 uMaskRadius; };
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aLocal;
layout(location = 2) in vec2 aHalf;
layout(location = 3) in vec2 aShape;   // x = radius, y = border
layout(location = 4) in vec4 aFill;
layout(location = 5) in vec4 aBorder;
layout(location = 6) in vec4 aUVMode;  // uv, mode, blur
layout(location = 7) in vec4 aClip;    // x0, y0, x1, y1
out vec2 vLocal; out vec2 vHalf; out vec2 vShape; out vec4 vFill; out vec4 vBorder; out vec4 vUVMode;
out vec2 vPos; flat out vec4 vClip;
void main() {
  vLocal = aLocal; vHalf = aHalf; vShape = aShape; vFill = aFill; vBorder = aBorder; vUVMode = aUVMode;
  vPos = aPos; vClip = aClip;
  vec2 ndc = aPos / uViewport.xy * 2.0 - 1.0;
  gl_Position = vec4(ndc.x, -ndc.y, 0.0, 1.0);
}
)";
const char* kFS = R"(#version 450 core
layout(binding = 0) uniform sampler2D uAtlas;
layout(binding = 1) uniform sampler2D uImage;
layout(binding = 2) uniform sampler2D uIcons; // editor icon atlas (mode 4)
in vec2 vLocal; in vec2 vHalf; in vec2 vShape; in vec4 vFill; in vec4 vBorder; in vec4 vUVMode;
in vec2 vPos; flat in vec4 vClip;
out vec4 oColor;
layout(std140, binding = 0) uniform Frame { vec4 uViewport; vec4 uMask; vec4 uMaskRadius; };
float sdRoundBox(vec2 p, vec2 b, float r) {
  vec2 q = abs(p) - b + r;
  return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}
// Signed distance to the triangle (-h.x,-h.y) (-h.x,h.y) (h.x,0): pointing right.
float sdTriangleRight(vec2 p, vec2 h) {
  vec2 a = vec2(-h.x, -h.y), b = vec2(-h.x, h.y), c = vec2(h.x, 0.0);
  vec2 e0 = b - a, e1 = c - b, e2 = a - c;
  vec2 v0 = p - a, v1 = p - b, v2 = p - c;
  vec2 pq0 = v0 - e0 * clamp(dot(v0, e0) / dot(e0, e0), 0.0, 1.0);
  vec2 pq1 = v1 - e1 * clamp(dot(v1, e1) / dot(e1, e1), 0.0, 1.0);
  vec2 pq2 = v2 - e2 * clamp(dot(v2, e2) / dot(e2, e2), 0.0, 1.0);
  float s = sign(e0.x * e2.y - e0.y * e2.x);
  vec2 d = min(min(vec2(dot(pq0, pq0), s * (v0.x * e0.y - v0.y * e0.x)),
                   vec2(dot(pq1, pq1), s * (v1.x * e1.y - v1.y * e1.x))),
                   vec2(dot(pq2, pq2), s * (v2.x * e2.y - v2.y * e2.x)));
  return -sqrt(d.x) * sign(d.y);
}
void shade() {
  // Sample and take derivatives outside any branch (derivatives need uniform control flow).
  float sd = texture(uAtlas, vUVMode.xy).r - 0.5;
  float aa = max(fwidth(sd), 1e-4);
  vec4 img = texture(uImage, vUVMode.xy);
  vec4 ico = texture(uIcons, vUVMode.xy);
  if (vPos.x < vClip.x || vPos.y < vClip.y || vPos.x >= vClip.z || vPos.y >= vClip.w) discard; // clip rect
  if (vUVMode.z > 0.5 && vUVMode.z < 1.5) {               // SDF glyph
    // Small text: a 1px Hangul stroke falls between pixel centres, so a single threshold drops pieces of it. Take
    // four sub-pixel samples (a rotated grid), threshold each against a half-pixel edge and average: area coverage.
    vec2 du = dFdx(vUVMode.xy) * 0.25, dv = dFdy(vUVMode.xy) * 0.25;
    float small0 = clamp((aa - 0.08) / 0.08, 0.0, 1.0);
    float s0 = texture(uAtlas, vUVMode.xy + du + dv * 0.5).r - 0.5;
    float s1 = texture(uAtlas, vUVMode.xy - du - dv * 0.5).r - 0.5;
    float s2 = texture(uAtlas, vUVMode.xy - du * 0.5 + dv).r - 0.5;
    float s3 = texture(uAtlas, vUVMode.xy + du * 0.5 - dv).r - 0.5;
    float e = aa * 0.5;
    float grow = 0.2 * aa * small0; // stem darkening: strokes under a pixel thick (the dash of 추) keep their weight
    float cov = (clamp((s0 + grow) / e + 0.5, 0.0, 1.0) + clamp((s1 + grow) / e + 0.5, 0.0, 1.0) +
                 clamp((s2 + grow) / e + 0.5, 0.0, 1.0) + clamp((s3 + grow) / e + 0.5, 0.0, 1.0)) * 0.25;
    float plain = clamp(sd / aa + 0.5, 0.0, 1.0);
    float small = clamp((aa - 0.08) / 0.08, 0.0, 1.0); // large text keeps the exact single sample
    oColor = vec4(vFill.rgb, vFill.a * mix(plain, cov, small));
    return;
  }
  if (vUVMode.z > 9.5) {                                  // blurred picture: a spiral of taps around each pixel
    vec3 sum = vec3(0.0);
    for (int k = 0; k < 40; ++k) {
      float t = (float(k) + 0.5) / 40.0, a = float(k) * 2.39996323;
      sum += textureLod(uImage, vUVMode.xy + vec2(cos(a), sin(a)) * sqrt(t) * vShape, 0.0).rgb;
    }
    float corner = min(vBorder.x, min(vHalf.x, vHalf.y));
    oColor = vec4(sum / 40.0, vFill.a * clamp(0.5 - sdRoundBox(vLocal, vHalf, corner), 0.0, 1.0));
    return;
  }
  if (vUVMode.z > 8.5) {                                  // drop shadow, the box itself (moved back by vBorder.xy) cut out
    float sr = min(vShape.x, min(vHalf.x, vHalf.y));
    float sd9 = sdRoundBox(vLocal, vHalf, sr);
    float soft = vUVMode.w > 0.0 ? 1.0 - smoothstep(-0.5 * vUVMode.w, 0.5 * vUVMode.w, sd9) : clamp(0.5 - sd9, 0.0, 1.0);
    float cut = clamp(sdRoundBox(vLocal + vBorder.xy, vHalf, sr) + 0.5, 0.0, 1.0);
    oColor = vec4(vFill.rgb, vFill.a * soft * cut);
    return;
  }
  if (vUVMode.z > 7.5) {                                  // grown / softened SDF glyph (outline, shadow)
    float cov = clamp((sd + vShape.x) / max(vShape.y, aa) + 0.5, 0.0, 1.0);
    oColor = vec4(vFill.rgb, vFill.a * cov);
    return;
  }
  if (vUVMode.z > 5.5) {                                  // ring / pie sector (6), or an image cut to one (7)
    float R = vHalf.x, th = vShape.x, sweep = vShape.y, start = vUVMode.w;
    float len = length(vLocal);
    float inner = th > 0.0 ? R - th : -1.0;
    float d = max(len - R, inner - len);
    float sw = abs(sweep);
    if (sw < 6.2831) {
      float a = atan(vLocal.x, -vLocal.y) - start;        // clockwise from 12 o'clock
      if (sweep < 0.0) a = -a;
      a = mod(a, 6.28318531);
      float da = a <= sw ? -min(a, sw - a) * len : min(a - sw, 6.28318531 - a) * len;
      d = max(d, da);
      if (vShape.y != 0.0 && vBorder.x > 0.5 && th > 0.0) { // round ends
        float rm = R - th * 0.5;
        float end = start + sweep;
        vec2 p0 = rm * vec2(sin(start), -cos(start)), p1 = rm * vec2(sin(end), -cos(end));
        d = min(d, min(length(vLocal - p0), length(vLocal - p1)) - th * 0.5);
      }
    }
    vec4 c = vUVMode.z > 6.5 ? img * vFill : vFill;
    oColor = vec4(c.rgb, c.a * clamp(0.5 - d, 0.0, 1.0));
    return;
  }
  if (vUVMode.z > 4.5) { oColor = vec4(vFill.rgb, vFill.a * texture(uAtlas, vUVMode.xy).r); return; } // hinted bitmap glyph
  if (vUVMode.z > 3.5) { oColor = ico * vFill; return; }  // icon
  if (vUVMode.z > 2.5) { oColor = img * vFill; return; }  // image
  if (vUVMode.z > 1.5) {                                  // triangle (+ optional outline)
    float dt = sdTriangleRight(vLocal, vHalf);
    vec4 tc = vShape.y > 0.0 ? mix(vBorder, vFill, clamp(0.5 - (dt + vShape.y), 0.0, 1.0)) : vFill;
    oColor = vec4(tc.rgb, tc.a * clamp(0.5 - dt, 0.0, 1.0));
    return;
  }
  float r = min(vShape.x, min(vHalf.x, vHalf.y));
  float d = sdRoundBox(vLocal, vHalf, r);
  float coverage = clamp(0.5 - d, 0.0, 1.0);              // 1px anti-aliased edge
  if (vUVMode.w > 0.0) coverage = 1.0 - smoothstep(-0.5 * vUVMode.w, 0.5 * vUVMode.w, d); // soft shadow edge
  vec4 color = vFill;
  if (vShape.y > 0.0) {
    vec2 innerHalf = max(vHalf - vShape.y, vec2(0.0));
    float di = sdRoundBox(vLocal, innerHalf, max(r - vShape.y, 0.0));
    color = mix(vBorder, vFill, clamp(0.5 - di, 0.0, 1.0));
  }
  oColor = vec4(color.rgb, color.a * coverage);
}
void main() {
  shade();
  if (uMaskRadius.x > 0.0) oColor.a *= clamp(0.5 - sdRoundBox(vPos - uMask.xy - uMask.zw * 0.5, uMask.zw * 0.5, uMaskRadius.x), 0.0, 1.0);
}
)";
}

bool Batch2D::Init(RHI& rhi) {
  rhi_ = &rhi;
  PipelineDesc pd;
  pd.vertexSource = kVS;
  pd.fragmentSource = kFS;
  pd.attrs[0] = {0, 2, offsetof(Vertex, x)};
  pd.attrs[1] = {1, 2, offsetof(Vertex, lx)};
  pd.attrs[2] = {2, 2, offsetof(Vertex, hw)};
  pd.attrs[3] = {3, 2, offsetof(Vertex, radius)};
  pd.attrs[4] = {4, 4, offsetof(Vertex, r)};
  pd.attrs[5] = {5, 4, offsetof(Vertex, br)};
  pd.attrs[6] = {6, 4, offsetof(Vertex, u)};
  pd.attrs[7] = {7, 4, offsetof(Vertex, cx0)};
  pd.attrCount = 8;
  pd.stride = sizeof(Vertex);
  pd.alphaBlend = true;
  pd.debugName = "batch2d";
  pipeline_ = rhi.CreatePipeline(pd);
  if (!pipeline_.Valid()) return false;

  std::vector<uint32_t> indices(kMaxQuads * 6);
  for (uint32_t q = 0; q < kMaxQuads; ++q) {
    uint32_t v = q * 4, *i = &indices[q * 6];
    i[0] = v; i[1] = v + 1; i[2] = v + 2; i[3] = v; i[4] = v + 2; i[5] = v + 3;
  }
  indexBuffer_ = rhi.CreateBuffer(BufferUsage::Index, indices.data(), indices.size() * sizeof(uint32_t));
  vertexBuffer_ = rhi.CreateBuffer(BufferUsage::Vertex, nullptr, kMaxQuads * 4 * sizeof(Vertex), true);
  uniformBuffer_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(frame_), true);
  const uint8_t zero = 0;
  dummyTexture_ = rhi.CreateTexture2D(1, 1, TextureFormat::R8, &zero);
  vertices_.reserve(kMaxQuads * 4);
  return true;
}

void Batch2D::Shutdown() {
  if (!rhi_) return;
  rhi_->DestroyBuffer(vertexBuffer_);
  rhi_->DestroyBuffer(indexBuffer_);
  rhi_->DestroyBuffer(uniformBuffer_);
  rhi_->DestroyTexture(dummyTexture_);
  rhi_->DestroyPipeline(pipeline_);
  rhi_ = nullptr;
}

void Batch2D::SetTextAtlas(TextureHandle atlas) {
  if (atlas_.Valid() && atlas_.id != atlas.id && !vertices_.empty()) Flush(); // queued glyphs belong to the old one
  atlas_ = atlas;
}

void Batch2D::Ramp(float x, float y, float w, float h, Color to, float degrees) {
  const float a = degrees * 0.01745329252f;
  rampDirX_ = std::cos(a);
  rampDirY_ = std::sin(a);
  rampX_ = x + w * 0.5f;
  rampY_ = y + h * 0.5f;
  const float half = (std::abs(rampDirX_) * w + std::abs(rampDirY_) * h) * 0.5f; // CSS gradient line
  rampMin_ = -half;
  rampLen_ = std::max(2 * half, 1e-3f);
  rampTo_ = to;
  ramp_ = true;
}

void Batch2D::ApplyPaint() {
  for (size_t i = vertices_.size() - 4; i < vertices_.size(); ++i) {
    Vertex& v = vertices_[i];
    if (!ramp_) {
      v.a *= opacity_;
      if (v.mode < 0.5f) v.ba *= opacity_; // only rects use the border colour (arcs keep a flag there)
      continue;
    }
    // not clamped: the colour is linear over the quad (a pixel of anti-aliasing runs past the box by next to nothing)
    const float t = ((v.x - rampX_) * rampDirX_ + (v.y - rampY_) * rampDirY_ - rampMin_) / rampLen_;
    v.r += (rampTo_.r - v.r) * t;
    v.g += (rampTo_.g - v.g) * t;
    v.b += (rampTo_.b - v.b) * t;
    v.a += (rampTo_.a - v.a) * t;
    v.a *= opacity_;
    if (v.mode < 0.5f) v.ba *= opacity_;
  }
}

void Batch2D::RoundRect(float x, float y, float w, float h, const float radii[4], Color fill, float border,
                        Color borderColor, float blur) {
  PushBox(x, y, w, h, radii, fill, border, borderColor, 0.f, blur);
}

void Batch2D::DropShadow(float x, float y, float w, float h, const float radii[4], float dx, float dy, float blur, Color color) {
  PushBox(x + dx, y + dy, w, h, radii, color, 0.f, {dx, dy, 0, 0}, 9.f, blur);
}

void Batch2D::PushBox(float x, float y, float w, float h, const float radii[4], Color fill, float border, Color borderColor,
                      float mode, float blur) {
  const float pad = 1.f + blur, hw = w * 0.5f, hh = h * 0.5f;
  const bool same = radii[0] == radii[1] && radii[1] == radii[2] && radii[2] == radii[3];
  auto part = [&](float lx0, float ly0, float lx1, float ly1, float radius) { // local coordinates, from the centre
    const float l[4][2] = {{lx0, ly0}, {lx1, ly0}, {lx1, ly1}, {lx0, ly1}};
    float c[4][2];
    for (int i = 0; i < 4; ++i) c[i][0] = x + hw + l[i][0], c[i][1] = y + hh + l[i][1];
    PushQuad(c, l, hw, hh, radius, border, fill, borderColor, mode, blur);
  };
  if (same) {
    part(-hw - pad, -hh - pad, hw + pad, hh + pad, radii[0]);
    return;
  }
  part(-hw - pad, -hh - pad, 0, 0, radii[0]); // one quad per corner, each with its own radius
  part(0, -hh - pad, hw + pad, 0, radii[1]);
  part(0, 0, hw + pad, hh + pad, radii[2]);
  part(-hw - pad, 0, 0, hh + pad, radii[3]);
}

void Batch2D::PushArc(float cx, float cy, float radius, float thickness, float start, float sweep, Color color, float mode) {
  if (vertices_.size() >= kMaxQuads * 4) Flush();
  const float e = radius + 1.f;
  const float l[4][2] = {{-e, -e}, {e, -e}, {e, e}, {-e, e}};
  for (int i = 0; i < 4; ++i)
    vertices_.push_back({cx + l[i][0], cy + l[i][1], l[i][0], l[i][1], radius, radius, thickness, sweep,
                         color.r, color.g, color.b, color.a, 0, 0, 0, 0,
                         0.5f + l[i][0] / (2 * radius), 0.5f + l[i][1] / (2 * radius), mode, start,
                         clip_.x0, clip_.y0, clip_.x1, clip_.y1});
  if (Painted()) ApplyPaint();
  ++quadsFrame_;
}

void Batch2D::Arc(float cx, float cy, float radius, float thickness, float start, float sweep, Color color, bool roundCaps) {
  if (radius <= 0 || sweep == 0) return;
  PushArc(cx, cy, radius, thickness, start, sweep, color, 6.f);
  if (roundCaps)
    for (size_t i = vertices_.size() - 4; i < vertices_.size(); ++i) vertices_[i].br = 1.f;
}

void Batch2D::ArcImage(float cx, float cy, float radius, float thickness, float start, float sweep, TextureHandle t, Color tint) {
  if (!t.Valid() || radius <= 0 || sweep == 0) return;
  if (image_.Valid() && image_.id != t.id) Flush();
  image_ = t;
  PushArc(cx, cy, radius, thickness, start, sweep, tint, 7.f);
}

void Batch2D::Blurred(float x, float y, float w, float h, TextureHandle t, float u0, float v0, float u1, float v1, float ru, float rv,
                      float radius) {
  if (!t.Valid()) return;
  if (image_.Valid() && image_.id != t.id) Flush();
  image_ = t;
  if (vertices_.size() >= kMaxQuads * 4) Flush();
  const float hw = w * 0.5f, hh = h * 0.5f;
  const float px[4][2] = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
  const float l[4][2] = {{-hw, -hh}, {hw, -hh}, {hw, hh}, {-hw, hh}};
  const float uv[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
  for (int i = 0; i < 4; ++i)
    vertices_.push_back({px[i][0], px[i][1], l[i][0], l[i][1], hw, hh, ru, rv, 1, 1, 1, opacity_, radius, 0, 0, 0,
                         uv[i][0], uv[i][1], 10, 0, clip_.x0, clip_.y0, clip_.x1, clip_.y1});
  ++quadsFrame_;
}

void Batch2D::PushTextured(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color c, float mode,
                           float radius, float border, float blur) {
  if (vertices_.size() >= kMaxQuads * 4) Flush();
  const float px[4][2] = {{x, y}, {x + w, y}, {x + w, y + h}, {x, y + h}};
  const float uv[4][2] = {{u0, v0}, {u1, v0}, {u1, v1}, {u0, v1}};
  for (int i = 0; i < 4; ++i)
    vertices_.push_back({px[i][0], px[i][1], 0, 0, 0, 0, radius, border, c.r, c.g, c.b, c.a, 0, 0, 0, 0,
                         uv[i][0], uv[i][1], mode, blur, clip_.x0, clip_.y0, clip_.x1, clip_.y1});
  if (Painted()) ApplyPaint();
  ++quadsFrame_;
}

void Batch2D::GlyphStyled(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color c, float grow, float soft) {
  PushTextured(x, y, w, h, u0, v0, u1, v1, c, 8.f, grow, soft);
}

void Batch2D::Begin(int32_t w, int32_t h) {
  std::fill(std::begin(frame_), std::end(frame_), 0.f);
  frame_[0] = (float)w;
  frame_[1] = (float)h;
  UploadFrame();
  vertices_.clear();
  image_ = {};
  quadsFrame_ = flushesFrame_ = 0;
  clips_.clear();
  clip_ = {-1e9f, -1e9f, 1e9f, 1e9f};
  ramp_ = false;
  opacity_ = 1.f;
}

void Batch2D::UploadFrame() {
  rhi_->UpdateBuffer(uniformBuffer_, frame_, sizeof(frame_));
  rhi_->BindUniformBuffer(0, uniformBuffer_);
}

void Batch2D::Mask(float x, float y, float w, float h, float radius) {
  Flush();
  const float m[5] = {x, y, w, h, radius};
  std::copy(m, m + 4, frame_ + 4);
  frame_[8] = m[4];
  UploadFrame();
}

void Batch2D::EndMask() {
  Flush();
  frame_[8] = 0;
  UploadFrame();
}

void Batch2D::PushClip(float x, float y, float w, float h) {
  clips_.push_back(clip_);
  clip_ = {std::max(clip_.x0, x), std::max(clip_.y0, y), std::min(clip_.x1, x + w), std::min(clip_.y1, y + h)};
}

void Batch2D::PopClip() {
  if (clips_.empty()) return;
  clip_ = clips_.back();
  clips_.pop_back();
}

void Batch2D::PushQuad(const float c[4][2], const float l[4][2], float hw, float hh, float radius,
                       float border, Color f, Color b, float mode, float blur) {
  if (vertices_.size() >= kMaxQuads * 4) Flush();
  for (int i = 0; i < 4; ++i)
    vertices_.push_back({c[i][0], c[i][1], l[i][0], l[i][1], hw, hh, radius, border,
                         f.r, f.g, f.b, f.a, b.r, b.g, b.b, b.a, 0, 0, mode, blur, clip_.x0, clip_.y0, clip_.x1, clip_.y1});
  if (Painted()) ApplyPaint();
  ++quadsFrame_;
}

void Batch2D::Rect(float x, float y, float w, float h, Color fill, float radius, float border, Color borderColor) {
  const float pad = 1.f; // room for the anti-aliased edge
  float hw = w * 0.5f, hh = h * 0.5f;
  float c[4][2] = {{x - pad, y - pad}, {x + w + pad, y - pad}, {x + w + pad, y + h + pad}, {x - pad, y + h + pad}};
  float l[4][2] = {{-hw - pad, -hh - pad}, {hw + pad, -hh - pad}, {hw + pad, hh + pad}, {-hw - pad, hh + pad}};
  PushQuad(c, l, hw, hh, radius, border, fill, borderColor);
}

void Batch2D::Shadow(float x, float y, float w, float h, Color color, float radius, float blur) {
  const float pad = 1.f + blur; // the soft edge extends blur/2 outside the box
  float hw = w * 0.5f, hh = h * 0.5f;
  float c[4][2] = {{x - pad, y - pad}, {x + w + pad, y - pad}, {x + w + pad, y + h + pad}, {x - pad, y + h + pad}};
  float l[4][2] = {{-hw - pad, -hh - pad}, {hw + pad, -hh - pad}, {hw + pad, hh + pad}, {-hw - pad, hh + pad}};
  PushQuad(c, l, hw, hh, radius, 0.f, color, color, 0.f, blur > 0.f ? blur : 0.f);
}

void Batch2D::Triangle(float x, float y, float w, float h, Color fill, float border, Color borderColor) {
  const float pad = 1.f;
  float hw = w * 0.5f, hh = h * 0.5f;
  float c[4][2] = {{x - pad, y - pad}, {x + w + pad, y - pad}, {x + w + pad, y + h + pad}, {x - pad, y + h + pad}};
  float l[4][2] = {{-hw - pad, -hh - pad}, {hw + pad, -hh - pad}, {hw + pad, hh + pad}, {-hw - pad, hh + pad}};
  PushQuad(c, l, hw, hh, 0.f, border, fill, borderColor, 2.f);
}

void Batch2D::Quad(const float c[4][2], Color fill) {
  const float l[4][2] = {{0, 0}, {0, 0}, {0, 0}, {0, 0}}; // deep inside a huge box: full coverage everywhere
  PushQuad(c, l, 1e6f, 1e6f, 0.f, 0.f, fill, fill);
}

void Batch2D::Line(float x0, float y0, float x1, float y1, float thickness, Color color) {
  float dx = x1 - x0, dy = y1 - y0, len = std::sqrt(dx * dx + dy * dy);
  if (len <= 0.f) return;
  float ux = dx / len, uy = dy / len, nx = -uy, ny = ux; // along / normal
  const float pad = 1.f;
  float hl = len * 0.5f, ht = thickness * 0.5f, cx = (x0 + x1) * 0.5f, cy = (y0 + y1) * 0.5f;
  float l[4][2] = {{-hl - pad, -ht - pad}, {hl + pad, -ht - pad}, {hl + pad, ht + pad}, {-hl - pad, ht + pad}};
  float c[4][2];
  for (int i = 0; i < 4; ++i) {
    c[i][0] = cx + ux * l[i][0] + nx * l[i][1];
    c[i][1] = cy + uy * l[i][0] + ny * l[i][1];
  }
  PushQuad(c, l, hl, ht, 0.f, 0.f, color, color);
}

void Batch2D::Strip(const float (*p)[2], int n, float thickness, Color color) {
  if (n < 2) return;
  const float ht = thickness * 0.5f, side = ht + 1.f; // one more pixel on each side for the soft edge
  auto normal = [&](int i, float& nx, float& ny) {    // of segment i
    const float dx = p[i + 1][0] - p[i][0], dy = p[i + 1][1] - p[i][1], len = std::max(1e-4f, std::sqrt(dx * dx + dy * dy));
    nx = -dy / len, ny = dx / len;
  };
  const bool closed = std::abs(p[0][0] - p[n - 1][0]) < 0.01f && std::abs(p[0][1] - p[n - 1][1]) < 0.01f;
  auto corner = [&](int i, float& ox, float& oy) { // offset of the side at point i: the mean of its two segments, mitred
    const int before = i > 0 ? i - 1 : closed ? n - 2 : 0, after = i < n - 1 ? i : closed ? 0 : n - 2;
    float ax, ay, bx, by;
    normal(before, ax, ay);
    normal(after, bx, by);
    const float mx = ax + bx, my = ay + by, mm = mx * mx + my * my;
    const float k = mm > 0.4f ? 2.f / mm : 0.f; // a very sharp turn keeps the segment's own side
    ox = (k > 0 ? mx * k : ax) * side, oy = (k > 0 ? my * k : ay) * side;
  };
  float x0, y0;
  corner(0, x0, y0);
  for (int i = 0; i + 1 < n; ++i) {
    float x1, y1;
    corner(i + 1, x1, y1);
    const float c[4][2] = {{p[i][0] - x0, p[i][1] - y0}, {p[i + 1][0] - x1, p[i + 1][1] - y1}, {p[i + 1][0] + x1, p[i + 1][1] + y1}, {p[i][0] + x0, p[i][1] + y0}};
    const float l[4][2] = {{0, -side}, {0, -side}, {0, side}, {0, side}};
    PushQuad(c, l, 1e6f, ht, 0.f, 0.f, color, color);
    x0 = x1, y0 = y1;
  }
}

void Batch2D::Glyph(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color c) {
  PushTextured(x, y, w, h, u0, v0, u1, v1, c, 1.f);
}

void Batch2D::GlyphBitmap(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color c) {
  PushTextured(x, y, w, h, u0, v0, u1, v1, c, 5.f);
}

void Batch2D::Icon(float x, float y, float w, float h, float u0, float v0, float u1, float v1, Color c) {
  if (!icons_.Valid()) return;
  PushTextured(x, y, w, h, u0, v0, u1, v1, c, 4.f);
}

void Batch2D::Image(float x, float y, float w, float h, TextureHandle t, float u0, float v0, float u1, float v1, Color c) {
  if (!t.Valid()) return;
  if (image_.Valid() && image_.id != t.id) Flush(); // one image texture per draw call
  image_ = t;
  PushTextured(x, y, w, h, u0, v0, u1, v1, c, 3.f);
}

void Batch2D::Flush() {
  if (vertices_.empty()) return;
  uint32_t quads = (uint32_t)(vertices_.size() / 4);
  rhi_->UpdateBuffer(vertexBuffer_, vertices_.data(), vertices_.size() * sizeof(Vertex));
  rhi_->BindTexture(0, atlas_.Valid() ? atlas_ : dummyTexture_);
  rhi_->BindTexture(1, image_.Valid() ? image_ : dummyTexture_);
  rhi_->BindTexture(2, icons_.Valid() ? icons_ : dummyTexture_);
  rhi_->DrawIndexed(pipeline_, vertexBuffer_, indexBuffer_, quads * 6);
  vertices_.clear();
  image_ = {};
  ++flushesFrame_;
}

void Batch2D::End() { Flush(); }
}

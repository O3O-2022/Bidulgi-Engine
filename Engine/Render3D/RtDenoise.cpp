#include "Render3D/RtDenoise.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cstring>
#include <string>

namespace bdg {
namespace {
struct Data {
  float invVP[16], prevVP[16], pos[4], fwd[4], prevPos[4], prevFwd[4], p[4], q[4]; // p: width, height, history valid, filter step; q: min weight, room, last step
};

// shared by the three passes
const char* kHead = R"(#version 450 core
layout(std140, binding = 8) uniform Denoise { mat4 uInvVP; mat4 uPrevVP; vec4 uPos; vec4 uFwd; vec4 uPrevPos; vec4 uPrevFwd; vec4 uP; vec4 uQ2; };
layout(binding = 2) uniform sampler2D uGeo;
in vec2 vUV;
out vec4 oColor;
)";
// where this texel's surface point was last frame; false: off the picture, or another surface was there
const char* kBack = R"(
layout(binding = 3) uniform sampler2D uPrevInfo; // history length, depth, spread
bool Back(float depth, out vec2 puv) {
  if (uP.z < 0.5) return false;
  vec4 wp = uInvVP * vec4(vUV * 2.0 - 1.0, 1.0, 1.0);
  vec3 ray = normalize(wp.xyz / wp.w - uPos.xyz);
  vec3 P = uPos.xyz + ray * (depth / dot(ray, uFwd.xyz));
  vec4 pc = uPrevVP * vec4(P, 1.0);
  if (pc.w <= 0.0) return false;
  puv = pc.xy / pc.w * 0.5 + 0.5;
  if (any(lessThan(puv, vec2(0.0))) || any(greaterThan(puv, vec2(1.0)))) return false;
  float was = dot(P - uPrevPos.xyz, uPrevFwd.xyz), stored = texelFetch(uPrevInfo, ivec2(puv * uP.xy), 0).y;
  return abs(stored - was) < 0.05 * was + 0.05;
}
)";
const char* kInfo = R"(
layout(binding = 0) uniform sampler2D uRaw;
void main() {
  vec4 g = textureLod(uGeo, vUV, 0.0);
  float a = texelFetch(uRaw, ivec2(gl_FragCoord.xy), 0).a;
  if (g.w > 60000.0 || a == 0.0) { oColor = vec4(0.0, -1.0, 0.0, 0.0); return; }
  vec2 puv;
  float n = Back(g.w, puv) ? min(texelFetch(uPrevInfo, ivec2(puv * uP.xy), 0).x + 1.0, 64.0) : 1.0;
  float s = abs(a) - 1.0;
  if (uQ2.w > 0.5) { // the penumbra's half width in pixels: the widest any ray nearby that was stopped knows of
    s = 0.0;
    ivec2 top = ivec2(uP.xy) - 1;
    for (int y = -2; y <= 2; ++y)
      for (int x = -2; x <= 2; ++x) {
        float q = texelFetch(uRaw, clamp(ivec2(gl_FragCoord.xy) + ivec2(x, y) * 2, ivec2(0), top), 0).a;
        if (q < 0.0) s = max(s, (-q - 1.0) * 16.0);
      }
  }
  oColor = vec4(n, g.w, s, 0.0);
}
)";
// colour: rgb premultiplied by the share of hits, a = that share
const char* kTemporal = R"(
layout(binding = 0) uniform sampler2D uRaw;
layout(binding = 1) uniform sampler2D uHist;
layout(binding = 4) uniform sampler2D uInfo;
vec4 Sample(ivec2 q) {
  vec4 r = texelFetch(uRaw, q, 0);
  return r.a > 0.0 ? vec4(r.rgb, 1.0) : vec4(0.0);
}
void main() {
  ivec2 p = ivec2(gl_FragCoord.xy), top = ivec2(uP.xy) - 1;
  vec4 info = texelFetch(uInfo, p, 0);
  if (info.y < 0.0) { oColor = vec4(0.0); return; }
  vec4 fresh = Sample(p), mean = vec4(0.0), mean2 = vec4(0.0);
  float n = 0.0;
  int reach = uQ2.w > 0.5 ? 1 : 2;
  for (int y = -reach; y <= reach; ++y)
    for (int x = -reach; x <= reach; ++x) {
      ivec2 q = clamp(p + ivec2(x, y), ivec2(0), top);
      if (texelFetch(uRaw, q, 0).a == 0.0) continue;
      vec4 s = Sample(q);
      mean += s;
      mean2 += s * s;
      n += 1.0;
    }
  mean /= max(n, 1.0);
  vec4 dev = sqrt(max(mean2 / max(n, 1.0) - mean * mean, vec4(0.0)));
  vec2 puv;
  if (info.x > 1.5 && Back(info.y, puv)) {
    vec4 hist = textureLod(uHist, puv, 0.0);
    if (uQ2.w > 0.5 && all(lessThan(abs(puv * uP.xy - gl_FragCoord.xy), vec2(0.1)))) // a still view: reading between texels would
      hist = texelFetch(uHist, p, 0);                                               // spread every shadow edge a little each frame
    // inside what the neighbours show now: a sharp mirror's history follows at once, a rough surface's noise is left its room
    vec4 room = dev * (uQ2.w > 0.5 ? 3.0 : mix(1.25, 3.0, smoothstep(0.05, 0.4, info.z)) * uQ2.y);
    hist = clamp(hist, mean - room, mean + room);
    fresh = mix(hist, fresh, max(1.0 / info.x, uQ2.x));
  }
  oColor = fresh;
}
)";
const char* kFilter = R"(
layout(binding = 0) uniform sampler2D uSrc;
layout(binding = 4) uniform sampler2D uInfo;
void main() {
  ivec2 p = ivec2(gl_FragCoord.xy), top = ivec2(uP.xy) - 1;
  vec4 info = texelFetch(uInfo, p, 0), centre = texelFetch(uSrc, p, 0);
  if (info.y < 0.0) { oColor = vec4(0.0); return; }
  bool last = uP.w >= uQ2.z; // the last pass takes the premultiplication away
  float wide = uP.w < 0.5 ? 0.0 : uQ2.w > 0.5 ? step(3.0, info.z) : smoothstep(0.08, 0.4, info.z); // (step 0: no filter asked for)
  if (wide <= 0.0) { oColor = last ? vec4(centre.rgb / max(centre.a, 1e-4), centre.a) : centre; return; } // a mirror stays sharp
  int gap = uQ2.w > 0.5 ? max(1, int(info.z * 0.25 + 0.5)) : max(1, int(uP.w * wide * (info.x < 8.0 ? 2.5 : 1.0) + 0.5)); // newly seen (short history): mix farther
  vec3 n0 = normalize(textureLod(uGeo, vUV, 0.0).xyz);
  vec4 sum = centre * 4.0;
  float wsum = 4.0;
  for (int y = -1; y <= 1; ++y)
    for (int x = -1; x <= 1; ++x) {
      if (x == 0 && y == 0) continue;
      ivec2 q = clamp(p + ivec2(x, y) * gap, ivec2(0), top);
      vec4 iq = texelFetch(uInfo, q, 0);
      if (iq.y < 0.0) continue;
      vec3 nq = normalize(textureLod(uGeo, (vec2(q) + 0.5) / uP.xy, 0.0).xyz);
      float w = exp(-abs(iq.y - info.y) / max(0.03 * info.y * float(gap), 0.05)) * pow(max(dot(nq, n0), 0.0), 32.0) *
                (x == 0 || y == 0 ? 2.0 : 1.0) * wide;
      sum += texelFetch(uSrc, q, 0) * w;
      wsum += w;
    }
  sum /= wsum;
  oColor = last ? vec4(sum.rgb / max(sum.a, 1e-4), sum.a) : sum;
}
)";
} // namespace

bool RtDenoise::Init(RHI& rhi, PipelineDesc base) {
  rhi_ = &rhi;
  auto make = [&](const std::string& fs, const char* name) {
    base.fragmentSource = fs.c_str();
    base.debugName = name;
    return rhi.CreatePipeline(base);
  };
  info_ = make(std::string(kHead) + kBack + kInfo, "rtdenoise.info");
  temporal_ = make(std::string(kHead) + kBack + kTemporal, "rtdenoise.temporal");
  filter_ = make(std::string(kHead) + kFilter, "rtdenoise.filter");
  ubo_ = rhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(Data), true);
  return info_.Valid() && temporal_.Valid() && filter_.Valid() && ubo_.Valid();
}

void RtDenoise::Shutdown() {
  if (!rhi_) return;
  for (PipelineHandle p : {info_, temporal_, filter_}) rhi_->DestroyPipeline(p);
  rhi_->DestroyBuffer(ubo_);
  rhi_ = nullptr;
}

void RtDenoise::Destroy(View& v) {
  for (RenderTargetHandle t : {v.color[0], v.color[1], v.info[0], v.info[1], v.filter[0], v.filter[1]})
    if (rhi_) rhi_->DestroyRenderTarget(t);
  v = {};
}

TextureHandle RtDenoise::Info(const View& v) const { return rhi_->RenderTargetColor(v.info[v.cur]); }

TextureHandle RtDenoise::Run(View& v, TextureHandle raw, TextureHandle geo, int32_t w, int32_t h, const Camera& cam, bool valid, BufferHandle fullscreen,
                         const Settings& settings) {
  if (v.w != w || v.h != h) {
    Destroy(v);
    for (RenderTargetHandle* t : {&v.color[0], &v.color[1], &v.info[0], &v.info[1], &v.filter[0], &v.filter[1]})
      *t = rhi_->CreateRenderTargetEx(w, h, 1, true, false);
    v.w = w;
    v.h = h;
  }
  Data d{};
  std::memcpy(d.invVP, glm::value_ptr(cam.invViewProj), sizeof(d.invVP));
  std::memcpy(d.prevVP, glm::value_ptr(cam.prevViewProj), sizeof(d.prevVP));
  const glm::vec3 from[4] = {cam.pos, cam.fwd, cam.prevPos, cam.prevFwd};
  float* to[4] = {d.pos, d.fwd, d.prevPos, d.prevFwd};
  for (int i = 0; i < 4; ++i) std::memcpy(to[i], glm::value_ptr(from[i]), sizeof(glm::vec3));
  d.p[0] = (float)w;
  d.p[1] = (float)h;
  d.p[2] = valid && v.valid ? 1.f : 0.f;
  d.q[0] = settings.minWeight;
  d.q[1] = settings.room;
  d.q[3] = settings.penumbra ? 1.f : 0.f;
  d.q[2] = settings.passes > 0 ? (float)(1 << (settings.passes - 1)) : 0.f;
  const int prev = v.cur, next = 1 - v.cur;
  auto pass = [&](RenderTargetHandle target, PipelineHandle pipeline, TextureHandle src, float gap) {
    d.p[3] = gap;
    rhi_->UpdateBuffer(ubo_, &d, sizeof(d));
    rhi_->BindUniformBuffer(8, ubo_);
    rhi_->BeginRenderTarget(target, {0, 0, 0, 0});
    rhi_->BindTexture(0, src);
    rhi_->BindTexture(2, geo);
    rhi_->BindTexture(3, rhi_->RenderTargetColor(v.info[prev]));
    if (pipeline.id == temporal_.id) rhi_->BindTexture(1, rhi_->RenderTargetColor(v.color[prev]));
    if (pipeline.id != info_.id) rhi_->BindTexture(4, rhi_->RenderTargetColor(v.info[next]));
    rhi_->Draw(pipeline, fullscreen, 3);
    rhi_->EndRenderTarget();
  };
  pass(v.info[next], info_, raw, 0);
  pass(v.color[next], temporal_, raw, 0);
  TextureHandle smooth = rhi_->RenderTargetColor(v.color[next]);
  int side = 0;
  for (int i = 0; i < std::max(settings.passes, 1); ++i) {
    side = i & 1;
    pass(v.filter[side], filter_, smooth, settings.passes > 0 ? (float)(1 << i) : 0.f);
    smooth = rhi_->RenderTargetColor(v.filter[side]);
  }
  v.cur = next;
  v.valid = true;
  return smooth;
}
} // namespace bdg

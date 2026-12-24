// Web player, step (b): the engine's RHI (OpenGL ES 3.0 / WebGL2 flavour of RHI_GL.cpp) draws a lit, spinning cube. The shaders are
// GLSL 450 like the engine's own and go through the GlslEs translator inside RHI::CreatePipeline.
#include "RHI/RHI.h"
#include "Platform/Window.h"
#include "Core/Log.h"
#include <SDL3/SDL.h>
#include <emscripten.h>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
using namespace bdg;
SDL_Window* gWindow = nullptr;
RHI gRhi;
PipelineHandle gPipe;
BufferHandle gVb, gIb, gUbo;
int gFrame = 0;

const char* kVs = R"(#version 450 core
layout(location = 0) in vec3 aPos;
layout(location = 1) in vec3 aNrm;
layout(std140, binding = 0) uniform U { mat4 uMvp; mat4 uModel; vec4 uLight; };
out vec3 vN;
void main() { vN = mat3(uModel) * aNrm; gl_Position = uMvp * vec4(aPos, 1.0); }
)";
const char* kFs = R"(#version 450 core
in vec3 vN;
layout(location = 0) out vec4 oColor;
layout(std140, binding = 0) uniform U { mat4 uMvp; mat4 uModel; vec4 uLight; };
void main() {
  vec3 n = normalize(vN);
  float d = max(dot(n, normalize(uLight.xyz)), 0.0);
  vec3 c = vec3(0.90, 0.55, 0.25) * (0.15 + 0.85 * d);
  oColor = vec4(pow(c, vec3(1.0 / 2.2)), 1.0);
}
)";

struct Mat { float m[16]; };
Mat Mul(const Mat& a, const Mat& b) { // column-major a*b
  Mat r{};
  for (int c = 0; c < 4; ++c)
    for (int rr = 0; rr < 4; ++rr)
      for (int k = 0; k < 4; ++k) r.m[c * 4 + rr] += a.m[k * 4 + rr] * b.m[c * 4 + k];
  return r;
}
Mat RotY(float a) { Mat r{}; r.m[0] = std::cos(a); r.m[2] = -std::sin(a); r.m[5] = 1; r.m[8] = std::sin(a); r.m[10] = std::cos(a); r.m[15] = 1; return r; }
Mat RotX(float a) { Mat r{}; r.m[0] = 1; r.m[5] = std::cos(a); r.m[6] = std::sin(a); r.m[9] = -std::sin(a); r.m[10] = std::cos(a); r.m[15] = 1; return r; }
Mat Perspective(float fovy, float aspect, float n, float f) {
  Mat r{};
  const float t = 1.f / std::tan(fovy * 0.5f);
  r.m[0] = t / aspect; r.m[5] = t; r.m[10] = (f + n) / (n - f); r.m[11] = -1; r.m[14] = 2 * f * n / (n - f);
  return r;
}
Mat Translate(float x, float y, float z) { Mat r{}; r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1; r.m[12] = x; r.m[13] = y; r.m[14] = z; return r; }

void MakeCube() {
  // 24 vertices (position, normal), 36 indices
  struct V { float p[3], n[3]; };
  std::vector<V> v;
  std::vector<uint32_t> idx;
  const float nrm[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
  for (int f = 0; f < 6; ++f) {
    const float* n = nrm[f];
    float u[3], w[3]; // tangent axes
    if (f < 2) { u[0] = 0; u[1] = 1; u[2] = 0; w[0] = 0; w[1] = 0; w[2] = 1; }
    else if (f < 4) { u[0] = 1; u[1] = 0; u[2] = 0; w[0] = 0; w[1] = 0; w[2] = 1; }
    else { u[0] = 1; u[1] = 0; u[2] = 0; w[0] = 0; w[1] = 1; w[2] = 0; }
    const uint32_t base = (uint32_t)v.size();
    for (int q = 0; q < 4; ++q) {
      const float su = (q & 1) ? 1.f : -1.f, sw = (q & 2) ? 1.f : -1.f;
      V x{};
      for (int i = 0; i < 3; ++i) { x.p[i] = 0.5f * (n[i] + su * u[i] + sw * w[i]); x.n[i] = n[i]; }
      v.push_back(x);
    }
    // wind counter-clockwise seen from outside: fix by the sign of the face handedness
    const float cx = u[1] * w[2] - u[2] * w[1], cy = u[2] * w[0] - u[0] * w[2], cz = u[0] * w[1] - u[1] * w[0];
    const bool flip = (cx * n[0] + cy * n[1] + cz * n[2]) < 0;
    const uint32_t a[6] = {0, 1, 3, 0, 3, 2};
    for (uint32_t k : a) idx.push_back(base + k);
    if (flip) std::swap(idx[idx.size() - 1], idx[idx.size() - 2]), std::swap(idx[idx.size() - 4], idx[idx.size() - 5]);
  }
  gVb = gRhi.CreateBuffer(BufferUsage::Vertex, v.data(), v.size() * sizeof(V), false);
  gIb = gRhi.CreateBuffer(BufferUsage::Index, idx.data(), idx.size() * 4, false);
}

void Frame() {
  SDL_Event e;
  while (SDL_PollEvent(&e)) {}
  int w = 0, h = 0;
  SDL_GetWindowSizeInPixels(gWindow, &w, &h);
  gRhi.BeginFrame(w, h, Color{0.10f, 0.12f, 0.16f, 1.f});
  const float t = 0.7f + (float)gFrame++ * 0.02f; // starts turned so a still shot shows three faces
  struct U { Mat mvp, model; float light[4]; } u{};
  u.model = Mul(RotY(t), RotX(t * 0.6f));
  u.mvp = Mul(Mul(Perspective(0.9f, (float)w / (float)std::max(h, 1), 0.1f, 20.f), Translate(0, 0, -2.6f)), u.model);
  u.light[0] = 0.5f; u.light[1] = 0.8f; u.light[2] = 0.6f;
  gRhi.UpdateBuffer(gUbo, &u, sizeof(u), 0);
  gRhi.BindUniformBuffer(0, gUbo);
  gRhi.DrawIndexed(gPipe, gVb, gIb, 36);
  gRhi.EndFrame();
  SDL_GL_SwapWindow(gWindow);
}
} // namespace

int main() {
  if (!SDL_Init(SDL_INIT_VIDEO)) { std::printf("SDL_Init failed: %s\n", SDL_GetError()); return 1; }
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
  SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
  SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
  gWindow = SDL_CreateWindow("Bidulgi", 960, 540, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
  if (!gWindow || !SDL_GL_CreateContext(gWindow)) { std::printf("window/context failed: %s\n", SDL_GetError()); return 1; }
  Window dummy; // the GLES backend does not use it (the browser owns the context)
  if (!gRhi.Init(dummy)) return 1;
  PipelineDesc d;
  d.vertexSource = kVs;
  d.fragmentSource = kFs;
  d.attrs[0] = {0, 3, 0};
  d.attrs[1] = {1, 3, 12};
  d.attrCount = 2;
  d.stride = 24;
  d.depthTest = true;
  d.cull = CullMode::Back;
  d.debugName = "web.cube";
  gPipe = gRhi.CreatePipeline(d);
  if (!gPipe.Valid()) { std::printf("bdg-web: pipeline failed\n"); return 1; }
  MakeCube();
  gUbo = gRhi.CreateBuffer(BufferUsage::Uniform, nullptr, sizeof(Mat) * 2 + 16, true);
  std::printf("bdg-web: rhi ready (%s)\n", gRhi.glVersion.c_str());
  emscripten_set_main_loop(Frame, 0, 1);
  return 0;
}

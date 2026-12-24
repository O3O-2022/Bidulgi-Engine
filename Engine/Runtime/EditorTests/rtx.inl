// GFX-9 ray tracing beside OpenGL (BDG_RTX_TEST=1, --frames 8). A machine without a ray tracing GPU reports
// "unsupported" and passes.
//   share    what Vulkan writes into a shared texture is what OpenGL reads, 1000 exchanges, pixel for pixel
//   unsynced 200 exchanges without a readback in between, then the last one read
//   resize   images of many sizes made and dropped, each right
//   lost     after a lost device nothing is submitted and nothing hangs
//   again    everything shut down and set up a second time
#include "Render3D/RayScene.h"
#include "RT/RtDraws.h"
#include "RT/VulkanRT.h"

namespace edtest_rtx {
struct Out {
  int supported = 0, share = 0, unsynced = 0, resize = 0, lost = 0, again = 0, messages = 0, validating = 0, ran = 0;
  double msExchange = 0;
  int surface = 0, holes = 0, same = 0, moved = 0, hits = 0, rays = 0, differ = 0, meshes = 0;
  uint64_t blasBytes = 0;
  double msBuild = 0, msTlas = -1, msCpu = 0;
  std::string why;
};
Out out;

bool Right(bdg::RHI& rhi, const bdg::rt::SharedImage& im, uint32_t frame) {
  std::vector<float> px;
  if (!rhi.ReadTexture(im.texture, im.w, im.h, px)) return false;
  for (int y = 0; y < im.h; ++y)
    for (int x = 0; x < im.w; ++x) {
      const float* p = &px[((size_t)y * im.w + x) * 4];
      if (p[0] != (float)(x % 256) || p[1] != (float)(y % 256) || p[2] != (float)(frame % 1024) || p[3] != 1.f) return false;
    }
  return true;
}

// A scene of many placed meshes, some mirrored, and the same triangles in world space for the CPU tracer.
struct Traced {
  std::vector<bdg::rt::RtInstance> list;
  std::vector<uint32_t> first; // the first CPU triangle of each instance
  bdg::RayScene cpu;
  void Build() {
    std::vector<glm::vec3> corners;
    first.clear();
    for (const auto& i : list) {
      first.push_back((uint32_t)corners.size() / 3);
      if (!i.mesh) continue;
      const bool mirrored = glm::determinant(glm::mat3(i.model)) < 0;
      for (size_t t = 0; t + 2 < i.mesh->indices.size(); t += 3)
        for (int k = 0; k < 3; ++k) {
          const auto& v = i.mesh->vertices[i.mesh->indices[t + (mirrored && k ? 3 - k : k)]];
          corners.push_back(glm::vec3(i.model * glm::vec4(v.px, v.py, v.pz, 1)));
        }
    }
    cpu.Build(std::move(corners));
  }
};

// Both tracers on the same rays: the same distance, triangle and side. Rays that graze an edge may pick either neighbour,
// so a few in ten thousand may differ.
bool Agree(bdg::rt::VulkanRT& rt, Traced& s, int count, uint32_t seed) {
  auto next = [&seed] { return (seed = seed * 1664525u + 1013904223u) / 4294967296.f; };
  std::vector<bdg::rt::RtRay> rays(count);
  for (auto& r : rays) {
    r.origin = {next() * 24 - 12, next() * 10 - 2, next() * 24 - 12};
    const glm::vec3 at(next() * 16 - 8, next() * 4, next() * 16 - 8);
    r.dir = glm::normalize(at - r.origin);
    r.tMax = 60;
  }
  std::vector<bdg::rt::RtHit> hits;
  if (!rt.Trace(rays, hits)) return false;
  int differ = 0, met = 0, wrong = 0;
  for (int i = 0; i < count; ++i) {
    bdg::RayHit c;
    const bool there = s.cpu.Intersect(rays[i].origin, rays[i].dir, rays[i].tMax, c);
    const bdg::rt::RtHit& v = hits[i];
    if (there != (v.t >= 0)) ++differ;
    else if (there) {
      ++met;
      const bool off = std::abs(c.t - v.t) > 1e-3f + c.t * 1e-4f || c.tri != s.first[v.instance] + v.triangle || c.backface != (v.backface != 0);
      differ += off;
      if (!off) { // the surface: the mesh's smooth normal there, and the instance's own colours
        const auto& in = s.list[v.instance];
        const bool mirrored = glm::determinant(glm::mat3(in.model)) < 0;
        const float u = mirrored ? c.v : c.u, w = mirrored ? c.u : c.v; // the CPU triangle's corners were swapped
        glm::vec3 n(0);
        for (int k = 0; k < 3; ++k) {
          const auto& x = in.mesh->vertices[in.mesh->indices[(size_t)v.triangle * 3 + k]];
          n += (k == 0 ? 1 - u - w : k == 1 ? u : w) * glm::vec3(x.nx, x.ny, x.nz);
        }
        n = glm::normalize(glm::transpose(glm::inverse(glm::mat3(in.model))) * n);
        wrong += glm::distance(n, v.normal) > 0.02f || glm::distance(v.albedo, in.material.baseColor) > 1e-3f ||
                 glm::distance(v.emissive, in.material.emissive) > 1e-3f;
      }
    }
  }
  out.rays += count;
  out.hits += met;
  out.differ += differ;
  if (wrong > count / 500) out.surface = 0;
  return met > count / 4 && differ <= count / 2000;
}

// A masked quad with a checkered alpha: a ray stops on an opaque cell and goes on through a clear one.
bool Holes(bdg::RHI& rhi, bdg::rt::VulkanRT& rt) {
  constexpr int kN = 64, kCell = 8;
  std::vector<uint8_t> px((size_t)kN * kN * 4, 255);
  auto clear = [](int x, int y) { return ((x / kCell) + 2 * (y / kCell)) % 3 == 0; };
  for (int y = 0; y < kN; ++y)
    for (int x = 0; x < kN; ++x) px[((size_t)y * kN + x) * 4 + 3] = clear(x, y) ? 0 : 255;
  const bdg::TextureHandle mask = rhi.CreateTexture({kN, kN, bdg::TextureFormat::RGBA8, false, true}, px.data());
  auto quad = std::make_shared<bdg::MeshData>(bdg::MakeQuad(2, 2)); // XY, facing +Z
  bdg::rt::RtInstance in;
  in.mesh = quad;
  in.material.baseMap = mask;
  in.material.masked = true;
  std::vector<bdg::rt::RtRay> rays;
  std::vector<bool> solid;
  for (int y = 0; y < kN; y += 2)
    for (int x = 0; x < kN; x += 2) {
      // the point of the quad where the texture coordinate is this texel's centre, found from the mesh itself
      const float u = (x + 0.5f) / kN, v = (y + 0.5f) / kN;
      glm::vec3 p(0);
      const auto& a = quad->vertices[quad->indices[0]];
      const auto& b = quad->vertices[quad->indices[1]];
      const auto& c = quad->vertices[quad->indices[2]];
      const glm::mat2 uvs(b.u - a.u, b.v - a.v, c.u - a.u, c.v - a.v);
      const glm::vec2 k = glm::inverse(uvs) * glm::vec2(u - a.u, v - a.v);
      p = glm::vec3(a.px, a.py, a.pz) + k.x * glm::vec3(b.px - a.px, b.py - a.py, b.pz - a.pz) + k.y * glm::vec3(c.px - a.px, c.py - a.py, c.pz - a.pz);
      rays.push_back({p + glm::vec3(0, 0, 1), 5, {0, 0, -1}});
      solid.push_back(!clear(x, y));
    }
  std::vector<bdg::rt::RtHit> hits;
  bool right = rt.SetScene({in}) && rt.Trace(rays, hits);
  for (size_t i = 0; right && i < hits.size(); ++i) right = (hits[i].t >= 0) == solid[i];
  rhi.DestroyTexture(mask);
  return right;
}

void Scenes(bdg::rt::VulkanRT& rt) {
  Traced s;
  const std::shared_ptr<const bdg::MeshData> meshes[] = {
      std::make_shared<const bdg::MeshData>(bdg::MakeBox(1, 1, 1)), std::make_shared<const bdg::MeshData>(bdg::MakeSphere(0.6f, 32, 16)),
      std::make_shared<const bdg::MeshData>(bdg::MakeCylinder(0.4f, 1.5f, 24)), std::make_shared<const bdg::MeshData>(bdg::MakePlaneXZ(20, 20))};
  s.list.push_back({meshes[3], glm::translate(glm::mat4(1), glm::vec3(0, -0.01f, 0))});
  for (int i = 0; i < 120; ++i) {
    glm::mat4 m = glm::translate(glm::mat4(1), glm::vec3((i % 11) * 1.45f - 7.2f, 0.7f + (i % 3) * 0.9f, (i / 11) * 1.4f - 7.f));
    m = glm::rotate(m, i * 0.7f, glm::normalize(glm::vec3(1, 2, (float)(i % 5))));
    m = glm::scale(m, glm::vec3(i % 7 == 3 ? -0.8f : 0.8f, 0.6f + (i % 4) * 0.25f, 0.8f));
    s.list.push_back({i % 13 == 5 ? nullptr : meshes[i % 3], m});
    s.list.back().material.baseColor = {(i % 5) / 5.f, (i % 7) / 7.f, (i % 3) / 3.f};
    s.list.back().material.emissive = {0, (i % 11 == 0) * 2.f, 0};
  }
  s.Build();
  if (!rt.SetScene(s.list)) return;
  out.msBuild = rt.Stats().cpuMs;
  out.meshes = (int)rt.Stats().meshes;
  out.blasBytes = rt.Stats().blasBytes;
  out.surface = 1;
  out.same = Agree(rt, s, 40000, 12345u);
  // everything moves, one thing is taken away, one added: only the top level is built again
  for (size_t i = 1; i < s.list.size(); ++i) s.list[i].model = glm::translate(glm::mat4(1), glm::vec3(0.3f, 0.4f, -0.2f)) * s.list[i].model;
  s.list[7].mesh = nullptr;
  s.list.push_back({meshes[0], glm::translate(glm::mat4(1), glm::vec3(0, 4, 0))});
  s.Build();
  for (int i = 0; i < 8; ++i)
    if (!rt.SetScene(s.list) || rt.Stats().built != 0) return;
  out.msCpu = rt.Stats().cpuMs;
  out.msTlas = rt.Stats().tlasMs;
  out.moved = Agree(rt, s, 40000, 999u);
}

void Run(bdg::RHI& rhi) {
  auto rt = bdg::rt::VulkanRT::Create(rhi, out.why);
  out.ran = 1;
  if (!rt) return;
  out.supported = 1;
  Scenes(*rt);
  out.holes = Holes(rhi, *rt);
  bdg::rt::SharedImage im = rt->CreateImage(256, 128);
  if (!im.Valid()) return;
  int good = 0;
  const auto t0 = std::chrono::steady_clock::now();
  for (uint32_t f = 0; f < 1000; ++f) good += rt->DispatchPattern(im, f) && Right(rhi, im, f);
  out.msExchange = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 1000;
  out.share = good == 1000;
  bool sent = true;
  for (uint32_t f = 0; f < 200; ++f) sent = rt->DispatchPattern(im, 5000 + f) && sent;
  out.unsynced = sent && Right(rhi, im, 5199);
  rt->DestroyImage(im);
  int sizes = 0, right = 0;
  for (const glm::ivec2 size : {glm::ivec2(1, 1), {7, 3}, {640, 360}, {1920, 1080}, {333, 777}, {64, 64}, {1280, 720}, {8, 8}})
    for (int again = 0; again < 3; ++again, ++sizes) {
      bdg::rt::SharedImage s = rt->CreateImage(size.x, size.y);
      right += s.Valid() && rt->DispatchPattern(s, (uint32_t)sizes) && Right(rhi, s, (uint32_t)sizes);
      rt->DestroyImage(s);
    }
  out.resize = right == sizes;
  im = rt->CreateImage(32, 32);
  const bool before = rt->DispatchPattern(im, 7) && Right(rhi, im, 7);
  rt->DebugLoseDevice();
  out.lost = before && rt->Lost() && !rt->DispatchPattern(im, 8) && !rt->CreateImage(8, 8).Valid() && Right(rhi, im, 7);
  std::vector<bdg::rt::RtHit> none;
  out.lost = out.lost && !rt->SetScene({}) && !rt->Trace({bdg::rt::RtRay{}}, none) && none.size() == 1 && none[0].t < 0;
  out.validating = rt->Validating();
  out.messages = rt->ValidationMessages();
  rt.reset(); // the image left over goes with it
  rt = bdg::rt::VulkanRT::Create(rhi, out.why);
  if (rt) {
    im = rt->CreateImage(100, 50);
    out.again = rt->DispatchPattern(im, 3) && Right(rhi, im, 3);
    out.messages += rt->ValidationMessages();
  }
}
} // namespace edtest_rtx

void InjectRtxTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_rtx::Run(e->rhi);
}
void ReportRtxTest(bdg_engine*) {
  const auto& o = edtest_rtx::out;
  if (!o.supported) {
    bdg::LogInfo("rtx test: unsupported ({}) ran={}", o.why, o.ran);
    return;
  }
  bdg::LogInfo("rtx test: share={} unsynced={} resize={} lost={} again={} messages={} ran={}", o.share, o.unsynced, o.resize, o.lost, o.again, o.messages, o.ran);
  bdg::LogInfo("rtx test: same={} moved={} surface={} holes={} ({} rays, {} hit, {} differ)", o.same, o.moved, o.surface, o.holes, o.rays, o.hits, o.differ);
  bdg::LogInfo("rtx test: {} meshes {} KiB, first build {:.1f} ms, a moved scene {:.2f} ms CPU, top level {:.3f} ms GPU", o.meshes, o.blasBytes / 1024, o.msBuild, o.msCpu, o.msTlas);
  bdg::LogInfo("rtx test: validation layer {}, one exchange with a full readback {:.2f} ms", o.validating ? "on" : "not installed or not asked for", o.msExchange);
}
BDG_EDITOR_TEST("BDG_RTX_TEST", InjectRtxTest, ReportRtxTest)

// BDG_RTX_SCENE=1 (with BDG_ASSETS / BDG_SCENE_FILE, --frames 200): what keeping a real scene traceable costs each
// frame: the draw list turned into the traced scene, the top level rebuilt and an image handed over and back.
namespace edtest_rtxscene {
std::unique_ptr<bdg::rt::VulkanRT> rt;
bdg::rt::SharedImage image, tiny;
double part[4][2] = {}; // GPU ms and samples: top level + exchange, exchange, 8x8 exchange, nothing
int last = -1;
std::vector<bdg::rt::RtInstance> list;
std::string why;
uint32_t queries[2] = {};
double cpu = 0, tlas = 0, first = 0;
int n = 0;
} // namespace edtest_rtxscene

void InjectRtxSceneTest(bdg_engine* e, int frame, float) {
  using namespace edtest_rtxscene;
  bdg::SceneView* sv = e->sceneView.get();
  if (!sv || frame < 60 || frame > 190) return;
  if (frame == 60) {
    rt = bdg::rt::VulkanRT::Create(e->rhi, why);
    if (rt) image = rt->CreateImage(1920, 1080), tiny = rt->CreateImage(8, 8);
    queries[0] = e->rhi.CreateQuery(), queries[1] = e->rhi.CreateQuery();
  }
  if (!rt) return;
  if (frame == 190) {
    rt->DestroyImage(image), rt->DestroyImage(tiny);
    return;
  }
  uint64_t a = 0, b = 0; // the GL time around last frame's work
  if (last >= 0 && frame > 70 && e->rhi.QueryNs(queries[0], a) && e->rhi.QueryNs(queries[1], b)) part[last][0] += (double)(b - a) / 1e6, part[last][1] += 1;
  last = (frame / 5) % 4;
  e->rhi.ReadPixel(0, 0); // nothing of OpenGL's left to do: the interval is this work only
  e->rhi.Timestamp(queries[0]);
  const auto t0 = std::chrono::steady_clock::now();
  if (last == 0 || frame == 60) {
    bdg::rt::RtInstances(sv->Items(), list);
    rt->SetScene(list);
  }
  if (last < 3) rt->DispatchPattern(last == 2 ? tiny : image, (uint32_t)frame);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  e->rhi.Timestamp(queries[1]);
  e->rhi.ReadPixel(0, 0); // send it now: the driver would otherwise keep the commands until the frame ends
  if (frame == 60) first = ms;
  else if (frame > 70 && last == 0) cpu += ms, tlas += std::max(rt->Stats().tlasMs, 0.0), ++n;
}
void ReportRtxSceneTest(bdg_engine*) {
  using namespace edtest_rtxscene;
  if (!rt) {
    bdg::LogInfo("rtx scene: unsupported ({})", why);
    return;
  }
  size_t skinnedOrBlend = 0;
  for (const auto& i : list) skinnedOrBlend += !i.mesh;
  const bdg::rt::RtStats& s = rt->Stats();
  bdg::LogInfo("rtx scene: {} items, {} traced ({} left out), {} meshes {} KiB, first frame {:.0f} ms", list.size(), s.instances, skinnedOrBlend,
               s.meshes, s.blasBytes / 1024, first);
  auto mean = [](int k) { return part[k][0] / std::max(part[k][1], 1.0); };
  bdg::LogInfo("rtx scene: each frame CPU {:.2f} ms, GPU top level {:.3f} ms", cpu / std::max(n, 1), tlas / std::max(n, 1));
  bdg::LogInfo("rtx scene: OpenGL time across, on an idle GPU: top level + exchange {:.2f} ms, exchange {:.2f}, 8x8 exchange {:.2f}, nothing {:.3f}",
               mean(0), mean(1), mean(2), mean(3));
  rt.reset();
}
BDG_EDITOR_TEST("BDG_RTX_SCENE", InjectRtxSceneTest, ReportRtxSceneTest)

// GFX-14 decals (BDG_DECAL_TEST=1, --frames 12): the Stage of the reflection test (640 x 360, tone mapping off), a floor and a wall.
//   paint    a red decal on the floor turns the floor under it red
//   outside  the rest of the picture is the picture without decals
//   edge     a decal that reaches the wall paints the floor only: the wall, turned 90 degrees from its face, is left alone (no stretching)
//   order    where two decals overlap the one with the higher order is on top, and swapping the orders swaps them
//   normal   a decal with a tilted normal map lights differently from the same decal without one
//   off      no decals again: the picture of the start, pixel for pixel
//   speed    1000 small decals in the picture cost about this many ms a frame (wall clock, an upper bound on a loaded PC)
#include <chrono>
namespace edtest_decal {
using edtest_rtreflect::Stage;
using edtest_rtreflect::At;
using edtest_rtreflect::kW;
using edtest_rtreflect::kH;
using edtest_rtreflect::Linear;
using edtest_rtreflect::MeanDiff;
struct Out {
  int ran = 0, paint = 0, outside = 0, edge = 0, order = 0, normal = 0, off = 0, speed = 0, rough = 0;
  double offDiff = -1, ms = -1, baseMs = -1, edgeDiff = -1, normalDiff = -1, roughDiff = -1, gpuMs = -1, gpuMsAll = -1;
  int inView = 0;
};
Out out;

bdg::Decal3D MakeDecal(glm::vec3 pos, glm::vec3 normal, glm::vec3 size, bdg::Color color, int order) {
  const glm::vec3 z = -glm::normalize(normal);
  const glm::vec3 up = std::fabs(z.y) > 0.99f ? glm::vec3(0, 0, 1) : glm::vec3(0, 1, 0);
  const glm::vec3 x = glm::normalize(glm::cross(up, z)), y = glm::cross(z, x);
  bdg::Decal3D d;
  d.model = glm::mat4(glm::vec4(x * size.x, 0), glm::vec4(y * size.y, 0), glm::vec4(z * size.z, 0), glm::vec4(pos, 1));
  d.color = color;
  d.order = order;
  return d;
}

void Run(bdg::RHI& rhi) {
  Stage s(rhi);
  const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
  s.Add(box, {0, -0.1f, 0}, {20, 0.2f, 20}, {0.7f, 0.7f, 0.7f, 1}, 0.9f, 0.f); // the floor, top at y = 0
  s.Add(box, {0, 2.f, -4.f}, {20, 4, 0.2f}, {0.7f, 0.7f, 0.7f, 1}, 0.9f, 0.f);  // the wall, face at z = -3.9
  s.cam.fovY = 50;
  s.cam.position = {0, 3.f, 3.f};
  s.cam.target = {0, 0.f, -2.5f};
  s.q.ssao = false;
  const glm::mat4 vp = s.ViewProj();
  auto px = [&](glm::vec3 p) {
    const glm::vec4 c = vp * glm::vec4(p, 1);
    return glm::ivec2((int)((c.x / c.w * 0.5f + 0.5f) * kW), (int)((1.f - (c.y / c.w * 0.5f + 0.5f)) * kH));
  };
  auto red = [&](const std::vector<uint8_t>& img, glm::ivec2 p) { const glm::vec3 c = Linear(img, p.x, p.y); return c.x - c.z; };
  const bdg::Color kRed{0.8f, 0.05f, 0.05f, 1}, kBlue{0.05f, 0.05f, 0.8f, 1};
  const std::vector<uint8_t> base = s.Shot(3, bdg::DebugView::Lit);
  { // paint, outside, edge: one decal on the floor that reaches the wall
    s.light.decals = {MakeDecal({0, 0, -3.2f}, {0, 1, 0}, {1.6f, 1.6f, 1.f}, kRed, 0)};
    const std::vector<uint8_t> img = s.Shot(3, bdg::DebugView::Lit);
    edtest_rtreflect::Save(img, "decal-floor");
    edtest_rtreflect::Save(base, "decal-none");
    out.paint = red(img, px({0, 0, -3.2f})) > 0.15 && red(base, px({0, 0, -3.2f})) < 0.05 ? 1 : 0;
    out.outside = MeanDiff(img, base, 0, 0, 120, kH) < 0.0005 ? 1 : 0; // the left strip, far from it
    const glm::ivec2 w0 = px({-0.6f, 0.25f, -3.89f}), w1 = px({0.6f, 0.25f, -3.89f}); // the wall's foot, inside the decal's box
    out.edgeDiff = MeanDiff(img, base, w0.x, w0.y - 2, w1.x, w0.y + 3);
    out.edge = out.edgeDiff < 0.002 ? 1 : 0;
  }
  { // order
    const glm::vec3 at{0, 0, -1.f};
    s.light.decals = {MakeDecal(at, {0, 1, 0}, {1.2f, 1.2f, 1.f}, kRed, 0), MakeDecal(at, {0, 1, 0}, {1.2f, 1.2f, 1.f}, kBlue, 1)};
    const std::vector<uint8_t> a = s.Shot(3, bdg::DebugView::Lit);
    s.light.decals[0].order = 2;
    const std::vector<uint8_t> b = s.Shot(3, bdg::DebugView::Lit);
    edtest_rtreflect::Save(a, "decal-order-a");
    edtest_rtreflect::Save(b, "decal-order-b");
    out.order = red(a, px(at)) < -0.15 && red(b, px(at)) > 0.15 ? 1 : 0;
  }
  { // normal map: a normal tilted 45 degrees toward +x, against none
    const uint8_t tilt[4] = {217, 128, 217, 255};
    const bdg::TextureHandle map = rhi.CreateTexture2D(1, 1, bdg::TextureFormat::RGBA8, tilt);
    const glm::vec3 at{0, 0, -1.f};
    s.light.decals = {MakeDecal(at, {0, 1, 0}, {1.2f, 1.2f, 1.f}, {0.7f, 0.7f, 0.7f, 1}, 0)};
    const std::vector<uint8_t> flat = s.Shot(3, bdg::DebugView::Lit);
    s.light.decals[0].normalMap = map;
    const std::vector<uint8_t> bump = s.Shot(3, bdg::DebugView::Lit);
    const glm::ivec2 c = px(at);
    out.normalDiff = MeanDiff(flat, bump, c.x - 6, c.y - 3, c.x + 6, c.y + 3);
    out.normal = out.normalDiff > 0.01 ? 1 : 0;
    rhi.DestroyTexture(map);
  }
  { // roughness: the same grey decal, its material rough or mirror smooth and metal: the floor under it shines differently
    const glm::vec3 at{0, 0, -1.f};
    bdg::Decal3D d = MakeDecal(at, {0, 1, 0}, {1.2f, 1.2f, 1.f}, {0.7f, 0.7f, 0.7f, 1}, 0);
    d.paintSurface = true;
    d.roughness = 0.9f;
    s.light.decals = {d};
    const std::vector<uint8_t> dull = s.Shot(3, bdg::DebugView::Lit);
    s.light.decals[0].roughness = 0.05f;
    s.light.decals[0].metallic = 1.f;
    const std::vector<uint8_t> shiny = s.Shot(3, bdg::DebugView::Lit);
    edtest_rtreflect::Save(shiny, "decal-shiny");
    const glm::ivec2 c = px(at);
    out.roughDiff = MeanDiff(dull, shiny, c.x - 20, c.y - 8, c.x + 20, c.y + 8);
    out.rough = out.roughDiff > 0.02 ? 1 : 0;
  }
  { // a wet stain: a darker, glossy patch on the dry floor (the picture for the doc)
    const glm::vec3 at{0.5f, 0, -1.f};
    bdg::Decal3D d = MakeDecal(at, {0, 1, 0}, {1.6f, 1.2f, 1.f}, {0.5f, 0.5f, 0.55f, 0.9f}, 0);
    d.paintSurface = true;
    d.roughness = 0.06f;
    s.light.decals = {d};
    edtest_rtreflect::Save(s.Shot(3, bdg::DebugView::Lit), "decal-wet");
  }
  { // off: no decals, the picture of the start
    s.light.decals.clear();
    const std::vector<uint8_t> again = s.Shot(3, bdg::DebugView::Lit);
    out.offDiff = MeanDiff(again, base, 0, 0, kW, kH);
    out.off = out.offDiff < 1e-6 ? 1 : 0;
  }
  { // speed: 1000 small decals over the floor in view
    auto perFrame = [&]() {
      s.Shot(3, bdg::DebugView::Lit);
      double best = 1e9; // the quickest frame: another program on the same PC only ever makes a frame slower
      for (int i = 0; i < 20; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        s.Shot(1, bdg::DebugView::Lit); // one read back a frame: the GPU has finished when the clock stops
        best = std::min(best, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
      }
      return best;
    };
    s.light.decals.clear();
    out.baseMs = perFrame();
    for (int i = 0; i < 1000; ++i) {
      const float x = -3.5f + 7.f * ((i * 37) % 100) / 100.f, z = -3.5f + 4.f * ((i * 53) % 50) / 50.f;
      s.light.decals.push_back(MakeDecal({x, 0, z}, {0, 1, 0}, {0.3f, 0.3f, 0.5f}, {0.1f, 0.1f, 0.1f, 0.8f}, i % 7));
    }
    out.ms = perFrame() - out.baseMs;
    edtest_rtreflect::Save(s.Shot(2, bdg::DebugView::Lit), "decal-1000");
    out.speed = edtest_rtreflect::SoftwareRenderer(rhi) || out.ms < 2.0 ? 1 : 0; // (a software renderer: the number is logged, not judged)
  }
  { // 1000 decals at 1920 x 1080 on the GPU (the pass's own timer; the decals pass is the time between its two marks)
    Stage big(rhi, 1920, 1080);
    const auto* floorBox = big.Mesh(bdg::MakeBox(1, 1, 1));
    big.Add(floorBox, {0, -0.1f, 0}, {40, 0.2f, 40}, {0.7f, 0.7f, 0.7f, 1}, 0.9f, 0.f);
    big.cam = s.cam;
    big.cam.target = {0, 0.f, -2.5f};
    for (int i = 0; i < 1000; ++i) {
      const float x = -3.5f + 7.f * ((i * 37) % 100) / 100.f, z = -3.5f + 4.f * ((i * 53) % 50) / 50.f;
      bdg::Decal3D d = MakeDecal({x, 0, z}, {0, 1, 0}, {0.3f, 0.3f, 0.5f}, {0.1f, 0.1f, 0.1f, 0.8f}, i % 7);
      d.paintSurface = true;
      big.light.decals.push_back(d);
    }
    double sum = 0;
    int n = 0;
    for (int i = 0; i < 40; ++i) {
      big.Shot(1, bdg::DebugView::Lit);
      for (const auto& p : big.r.Stats().passes)
        if (std::string(p.name) == "decals") { if (i >= 10) { sum += p.ms; ++n; } }
    }
    out.gpuMs = n ? sum / n : -1;
    { // the same 1000 decals all in view (a packed patch of floor in the middle of the picture)
      big.light.decals.clear();
      for (int i = 0; i < 1000; ++i) {
        const float x = -2.f + 4.f * ((i * 37) % 100) / 100.f, z = -3.4f + 1.8f * ((i * 53) % 50) / 50.f;
        bdg::Decal3D d = MakeDecal({x, 0, z}, {0, 1, 0}, {0.3f, 0.3f, 0.5f}, {0.1f, 0.1f, 0.1f, 0.8f}, i % 7);
        d.paintSurface = true;
        big.light.decals.push_back(d);
      }
      const glm::mat4 bigVP = big.ViewProj();
      for (const bdg::Decal3D& d : big.light.decals) {
        const glm::vec4 c = bigVP * d.model[3];
        if (c.w > 0 && std::fabs(c.x) < c.w && std::fabs(c.y) < c.w) ++out.inView;
      }
      sum = 0;
      n = 0;
      for (int i = 0; i < 40; ++i) {
        big.Shot(1, bdg::DebugView::Lit);
        for (const auto& p : big.r.Stats().passes)
          if (std::string(p.name) == "decals" && i >= 10) { sum += p.ms; ++n; }
      }
      out.gpuMsAll = n ? sum / n : -1;
    }
  }
  out.ran = 1;
}
} // namespace edtest_decal

void InjectDecalTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_decal::Run(e->rhi);
}
void ReportDecalTest(bdg_engine*) {
  const auto& o = edtest_decal::out;
  bdg::LogInfo("decal test: ran={} paint={} outside={} edge={} order={} normal={} off={} speed={} rough={}", o.ran, o.paint, o.outside, o.edge, o.order, o.normal, o.off, o.speed, o.rough);
  bdg::LogInfo("decal test: wall strip diff {:.4f}, normal map diff {:.4f}, off diff {:.6f}; roughness diff {:.4f}; 1000 decals cost {:.2f} ms a frame at 640x360 (frame {:.2f} ms without; wall clock on a shared PC, an upper bound), {:.3f} ms on the GPU at 1920x1080 (the spread-out set); with all 1000 in view ({} counted by centre): {:.3f} ms", o.edgeDiff, o.normalDiff, o.offDiff, o.roughDiff, o.ms, o.baseMs, o.gpuMs, o.inView, o.gpuMsAll);
}
BDG_EDITOR_TEST("BDG_DECAL_TEST", InjectDecalTest, ReportDecalTest)

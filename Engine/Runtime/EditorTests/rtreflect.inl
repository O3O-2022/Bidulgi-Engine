// GFX-10 reflections of what is off screen (BDG_RTREFLECT_TEST=1, --frames 12). Its own renderer and a 640 x 360 target, tone mapping
// off, the "Reflections" view (every surface a smooth mirror: the radiance a pixel reflects, no Fresnel), compared with a path trace
// (PathReference / RayScene) of the same triangles:
//   floor   the camera looks down at a mirror floor; a box high above the view shows in it (SSR cannot know it)
//   wall    the camera looks at a mirror wall; a box behind the camera shows in it
//   rough   a rough panel (roughness 0.9) is the same picture with the rays on or off
//   off     with the setting off the picture has no trace of the boxes (the test would pass without rays otherwise)
//   edge    SSR on too: no jump across the edge of the picture where SSR gives way to the rays
#include "Render3D/PathReference.h"
namespace edtest_rtreflect {
struct Out {
  int ran = 0, floorOk = 0, wallOk = 0, rough = 0, off = 0, edge = 0;
  double floorErr = -1, wallErr = -1, offErr = -1, roughDiff = -1, edgeStep = -1;
  int floorN = 0, wallN = 0, offscreen = 0;
  double ms = -1, gpuMs = -1;
  std::vector<uint8_t> floorPicture, wallPicture;
  int gpu = 0; // the ray tracing GPU: the same checks passed on it (-1: there is none here)
};
Out out;
constexpr int kW = 640, kH = 360;

struct Stage {
  bdg::RHI& rhi;
  bdg::Renderer3D r;
  bdg::RenderTargetHandle rt;
  std::vector<std::unique_ptr<bdg::Mesh3D>> meshes;
  std::vector<bdg::DrawItem3D> items;
  bdg::Camera3D cam;
  bdg::Light3D light;
  bdg::QualitySettings q = bdg::QualityPreset(bdg::QualityTier::High);
  explicit Stage(bdg::RHI& h) : rhi(h) {
    r.Init(rhi);
    rt = rhi.CreateRenderTarget(kW, kH, 1);
    q.dynamicGI = false;
    q.toneMap = false;
    q.bloom = false;
    q.ssr = false;
    q.ssao = false;
    q.taa = false;
    q.fxaa = false;
    q.msaa = 1;
    q.motionBlurSamples = 0;
    q.occlusionCull = false;
    q.rtReflect = 0;
    light.intensity = 2.f;
    light.toLight = glm::normalize(glm::vec3(0.4f, 1.f, 0.3f));
    light.shadows = true;
    light.sky = {0.35f, 0.4f, 0.5f, 1};
    light.ground = {0.12f, 0.1f, 0.09f, 1};
  }
  ~Stage() {
    for (auto& m : meshes) r.DestroyMesh(*m);
    rhi.DestroyRenderTarget(rt);
    r.Shutdown();
  }
  const bdg::Mesh3D* Mesh(const bdg::MeshData& d) {
    meshes.push_back(std::make_unique<bdg::Mesh3D>(r.CreateMesh(d)));
    return meshes.back().get();
  }
  void Add(const bdg::Mesh3D* m, glm::vec3 at, glm::vec3 size, bdg::Color color, float rough, float metal) {
    bdg::DrawItem3D it;
    it.mesh = m;
    it.model = glm::scale(glm::translate(glm::mat4(1), at), size);
    it.material.baseColor = color;
    it.material.roughness = rough;
    it.material.metallic = metal;
    items.push_back(it);
  }
  std::vector<uint8_t> Shot(int frames, bdg::DebugView view = bdg::DebugView::Reflections) {
    bdg::RenderExtras ex;
    ex.view = view;
    for (int i = 0; i < frames; ++i) r.Render(rt, kW, kH, cam, light, items, {0, 0, 0, 1}, &ex, &q);
    int32_t w = 0, h = 0;
    std::vector<uint8_t> px;
    rhi.ReadRenderTarget(rt, w, h, px);
    return px;
  }
  glm::mat4 ViewProj() const { return cam.Projection((float)kW / kH) * cam.View(); }
};

// ReadRenderTarget gives the bottom row first; x, y here count from the top left like the picture
size_t At(int x, int y) { return ((size_t)(kH - 1 - y) * kW + x) * 4; }
glm::vec3 Linear(const std::vector<uint8_t>& px, int x, int y) {
  const size_t i = At(x, y);
  const bdg::Color c = bdg::SrgbToLinear(px[i], px[i + 1], px[i + 2]);
  return {c.r, c.g, c.b};
}

// The path trace of the same triangles. Items 0 and 1 are the mirrors (not shaded as diffuse by anybody).
struct Reference {
  bdg::PathReference ref;
  std::vector<size_t> firstTri; // per item
  void Build(const Stage& s) {
    ref.Build(s.items);
    size_t at = 0;
    for (const bdg::DrawItem3D& it : s.items) {
      firstTri.push_back(at);
      const size_t tris = it.mesh->source->indices.size() / 3;
      for (size_t t = 0; t < tris; ++t) ref.albedo[at + t] *= 1.f - 0.8f * it.material.metallic; // as the GI tracer counts a metal (the path trace has no mirrors)
      at += tris;
    }
    firstTri.push_back(at);
    ref.light = s.light;
    ref.L = glm::normalize(s.light.toLight);
    ref.sky = [&s](const glm::vec3& d) { // a ray that leaves the scene sees the hemisphere (the forward shader's fallback ambient)
      const bdg::Color& c = d.y >= 0 ? s.light.sky : s.light.ground;
      return glm::vec3(c.r, c.g, c.b);
    };
  }
  int ItemOf(uint32_t tri) const {
    for (size_t i = 0; i + 1 < firstTri.size(); ++i)
      if (tri >= firstTri[i] && tri < firstTri[i + 1]) return (int)i;
    return -1;
  }
};

void Save(const std::vector<uint8_t>& px, const char* name);
// Pixels whose mirror image shows one of the boxes (a ray found a diffuse surface): the engine's value against the path trace's.
// Returns the mean absolute error of the linear colour (0..1 scale) and how many pixels were compared; `inFrame` counts the
// compared pixels whose reflected hit point is also in the picture (SSR could have had it).
void CompareMirror(const Stage& s, Reference& rf, const std::vector<uint8_t>& px, double& err, int& n, int& offscreen, const char* expectedPng = nullptr) {
  std::vector<uint8_t> exp((size_t)kW * kH * 4, 40);
  const glm::mat4 vp = s.ViewProj(), inv = glm::inverse(vp);
  double sum = 0, perItem[8] = {}, shown = 0;
  int perN[8] = {};
  n = 0;
  offscreen = 0;
  for (int y = 2; y < kH - 2; y += 3)
    for (int x = 2; x < kW - 2; x += 3) {
      const glm::vec2 ndc = glm::vec2((x + 0.5f) / kW, 1.f - (y + 0.5f) / kH) * 2.f - 1.f;
      const glm::vec4 farP = inv * glm::vec4(ndc, 1.f, 1.f);
      const glm::vec3 d = glm::normalize(glm::vec3(farP) / farP.w - s.cam.position);
      bdg::RayHit h;
      if (!rf.ref.scene.Intersect(s.cam.position, d, 1e30f, h) || h.backface) continue;
      const int item = rf.ItemOf(h.tri);
      if (item != 0 && item != 1) continue;
      const glm::vec3 nrm = rf.ref.normal[h.tri], p = s.cam.position + d * h.t, R = glm::reflect(d, nrm);
      bdg::RayHit h2;
      if (!rf.ref.scene.Intersect(p + nrm * 0.01f, R, 1e30f, h2) || h2.backface) continue;
      const int item2 = rf.ItemOf(h2.tri);
      if (item2 < 2) continue; // a mirror seen in a mirror: not what this checks
      glm::vec3 e(0.f);
      const int samples = 24;
      for (int k = 0; k < samples; ++k) e += rf.ref.Radiance(p + nrm * 0.01f, R, 11);
      e = glm::min(e / (float)samples, glm::vec3(1.f));
      const glm::vec3 a = Linear(px, x, y);
      sum += (std::fabs(a.x - e.x) + std::fabs(a.y - e.y) + std::fabs(a.z - e.z)) / 3.0;
      for (int dy = 0; dy < 3; ++dy) for (int dx = 0; dx < 3; ++dx) { uint8_t* o = &exp[At(std::min(x + dx, kW - 1), std::min(y + dy, kH - 1))]; for (int c = 0; c < 3; ++c) o[c] = (uint8_t)(std::pow(std::clamp(e[c], 0.f, 1.f), 1.f / 2.2f) * 255); o[3] = 255; }
      ++n;
      perItem[item2 & 7] += (std::fabs(a.x - e.x) + std::fabs(a.y - e.y) + std::fabs(a.z - e.z)) / 3.0;
      ++perN[item2 & 7];
      if (std::getenv("BDG_RTREFLECT_DEBUG") && shown < 12 && (item2 == 2 || item2 == 4) && perN[item2 & 7] % 200 == 1) { ++shown; bdg::LogInfo("rtreflect {} via item {} at {:.2f} {:.2f} {:.2f} (ray {:.2f} {:.2f} {:.2f}) -> item {} px {} {} (bytes {} {} {}) engine {:.3f} {:.3f} {:.3f} expected {:.3f} {:.3f} {:.3f}", expectedPng ? expectedPng : "-", item, p.x, p.y, p.z, d.x, d.y, d.z, item2, x, y, px[At(x, y)], px[At(x, y) + 1], px[At(x, y) + 2], a.x, a.y, a.z, e.x, e.y, e.z); }
      const glm::vec4 hc = vp * glm::vec4(p + nrm * 0.01f + R * h2.t, 1.f);
      if (hc.w <= 0 || std::fabs(hc.x) > hc.w || std::fabs(hc.y) > hc.w) ++offscreen;
    }
  err = n ? sum / n : -1;
  if (expectedPng) Save(exp, expectedPng);
  if (std::getenv("BDG_RTREFLECT_DEBUG")) for (int i = 2; i < 6; ++i) bdg::LogInfo("rtreflect item {}: {} px, mean error {:.3f}", i, perN[i], perN[i] ? perItem[i] / perN[i] : -1.0);
}

double MeanDiff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int x0, int y0, int x1, int y1) {
  double sum = 0;
  int n = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) {
      const glm::vec3 p = Linear(a, x, y), q = Linear(b, x, y);
      sum += (std::fabs(p.x - q.x) + std::fabs(p.y - q.y) + std::fabs(p.z - q.z)) / 3.0;
      ++n;
    }
  return n ? sum / n : 1e9;
}

void Save(const std::vector<uint8_t>& px, const char* name) {
  const char* dir = std::getenv("BDG_RTREFLECT_PNG");
  if (!dir) return;
  std::vector<uint8_t> png;
  bdg::EncodePNG(kW, kH, px.data(), true, png);
  std::ofstream(std::string(dir) + "/" + name + ".png", std::ios::binary).write((const char*)png.data(), (std::streamsize)png.size());
}

// The checks with the rays from the CPU or the ray tracing GPU. false: the GPU source is not there.
bool Check(bdg::RHI& rhi, bool cpu, Out& res) {
  Stage s(rhi);
  s.q.rtReflectCpu = cpu;
  const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
  s.Add(box, {0, -0.1f, 0}, {40, 0.2f, 40}, {0.9f, 0.9f, 0.9f, 1}, 0.02f, 1.f);        // 0: mirror floor
  s.Add(box, {0, 1.f, -8.f}, {8, 2, 0.2f}, {0.9f, 0.9f, 0.9f, 1}, 0.02f, 1.f);        // 1: mirror wall
  s.Add(box, {0, 4.f, -10.f}, {3, 2, 3}, {0.15f, 0.7f, 0.2f, 1}, 0.8f, 0.f);          // 2: high above the view, ahead
  s.Add(box, {0, 1.f, 6.f}, {2, 2, 2}, {0.8f, 0.15f, 0.12f, 1}, 0.8f, 0.f);           // 3: behind the camera
  s.Add(box, {-3.f, 0.75f, -5.f}, {2.5f, 1.5f, 0.2f}, {0.6f, 0.6f, 0.65f, 1}, 0.9f, 0.f); // 4: a rough panel
  Reference rf;
  rf.Build(s);
  s.cam.fovY = 40;
  // floor: looking down at it
  s.cam.position = {0, 1.6f, 2.f};
  s.cam.target = {0, 0, -2.3f};
  const std::vector<uint8_t> floorOff = s.Shot(2);
  s.q.rtReflect = 60;
  const std::vector<uint8_t> floorOn = s.Shot(8);
  if (!cpu && !s.r.Stats().rtReflectGpu) { // no ray tracing here: the setting must then leave the picture alone
    res.off = floorOn == floorOff;
    return false;
  }
  Save(floorOn, "floor-on");
  Save(floorOff, "floor-off");
  CompareMirror(s, rf, floorOn, res.floorErr, res.floorN, res.offscreen, "floor-expected");
  double offErr = 0;
  int offN = 0, offScr = 0;
  CompareMirror(s, rf, floorOff, offErr, offN, offScr);
  // wall: looking at it, a box behind the camera
  s.cam.target = {0, 1.2f, -8.f};
  res.floorPicture = floorOn;
  s.q.rtReflect = 0;
  const std::vector<uint8_t> wallOff = s.Shot(2);
  s.q.rtReflect = 60;
  const std::vector<uint8_t> wallOn = s.Shot(8);
  Save(wallOn, "wall-on");
  Save(wallOff, "wall-off");
  res.wallPicture = wallOn;
  int wallScr = 0;
  CompareMirror(s, rf, wallOn, res.wallErr, res.wallN, wallScr, "wall-expected");
  res.offscreen += wallScr;
  double wallOffErr = 0;
  CompareMirror(s, rf, wallOff, wallOffErr, offN, offScr);
  res.offErr = std::min(offErr, wallOffErr);
  // the rough panel: the same with the rays on or off (the left third of the wall picture, below the wall)
  res.roughDiff = MeanDiff(wallOn, wallOff, 60, 150, 180, 230);
  res.floorOk = res.floorN > 300 && res.floorErr >= 0 && res.floorErr < 0.06;
  res.wallOk = res.wallN > 300 && res.wallErr >= 0 && res.wallErr < 0.06;
  res.off = res.offErr > 0.12;
  res.rough = res.roughDiff < 0.01;
  // edge: a tall red box half out of the picture at the right; its mirror image in the floor is partly one SSR finds (what is on screen)
  // and partly one only the rays find. Lit view, SSR on, with the rays off, only on, and both: no step bigger than the picture already has.
  s.Add(box, {5.4f, 1.5f, -6.f}, {1.6f, 3, 1.6f}, {0.9f, 0.15f, 0.1f, 1}, 0.8f, 0.f);
  s.cam.target = {0, 0, -2.3f};
  auto lit = [&](bool ssr, int rays) {
    s.q.ssr = ssr;
    s.q.rtReflect = rays;
    return s.Shot(10, bdg::DebugView::Lit);
  };
  const std::vector<uint8_t> ssrOnly = lit(true, 0), raysOnly = lit(false, 60), both = lit(true, 60);
  Save(ssrOnly, "edge-ssr");
  Save(raysOnly, "edge-rays");
  Save(both, "edge-both");
  auto maxStep = [&](const std::vector<uint8_t>& px) {
    double worst = 0;
    for (int y = 0; y < kH; ++y)
      for (int x = 0; x + 1 < kW; ++x) {
        const glm::vec3 a = Linear(px, x, y), b = Linear(px, x + 1, y);
        worst = std::max(worst, (double)(std::fabs(a.x - b.x) + std::fabs(a.y - b.y) + std::fabs(a.z - b.z)) / 3.0);
      }
    return worst;
  };
  const double stepBoth = maxStep(both), stepRays = maxStep(raysOnly), stepSsr = maxStep(ssrOnly);
  res.edgeStep = stepBoth - std::max(stepRays, stepSsr);
  { // what the CPU rays cost a frame in this small scene (the setting off is the plain path)
    auto perFrame = [&](int rays) {
      s.q.ssr = true;
      s.q.rtReflect = rays;
      s.Shot(4, bdg::DebugView::Lit);
      const auto t0 = std::chrono::steady_clock::now();
      s.Shot(20, bdg::DebugView::Lit);
      return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20.0;
    };
    const double offMs = perFrame(0), onMs = perFrame(60);
    res.ms = onMs - offMs;
    res.gpuMs = s.r.Stats().rtReflectMs;
  }
  res.edge = res.edgeStep < 0.04 && MeanDiff(both, raysOnly, 0, 0, kW, kH) < 0.05;
  res.ran = 1;
  return true;
}

void Run(bdg::RHI& rhi) {
  Check(rhi, true, out);
  Out g;
  if (!Check(rhi, false, g)) {
    out.gpu = g.off ? -1 : 0;
    return;
  }
  const double floorApart = MeanDiff(out.floorPicture, g.floorPicture, 0, 0, kW, kH), wallApart = MeanDiff(out.wallPicture, g.wallPicture, 0, 0, kW, kH);
  out.gpu = g.floorOk && g.wallOk && g.rough && g.off && g.edge && floorApart < 0.005 && wallApart < 0.005;
  auto apart = [](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    int n = 0, worst = 0;
    for (size_t i = 0; i < a.size(); i += 4) {
      int d = 0;
      for (size_t c = 0; c < 3; ++c) d = std::max(d, std::abs((int)a[i + c] - (int)b[i + c]));
      n += d > 0;
      worst = std::max(worst, d);
    }
    return std::to_string(n) + " pixels, at most " + std::to_string(worst) + "/255";
  };
  bdg::LogInfo("rtreflect test: ray tracing GPU against the CPU source, whole picture: mean difference floor {:.5f}, wall {:.5f}; floor differs in {}, wall in {}", floorApart, wallApart,
               apart(out.floorPicture, g.floorPicture), apart(out.wallPicture, g.wallPicture));
  bdg::LogInfo("rtreflect test: ray tracing GPU: floor={} wall={} rough={} off={} edge={}; error floor {:.4f}, wall {:.4f}, edge step {:.4f}; the rays add {:.1f} ms a frame, dispatch {:.3f} ms",
               g.floorOk, g.wallOk, g.rough, g.off, g.edge, g.floorErr, g.wallErr, g.edgeStep, g.ms, g.gpuMs);
}
} // namespace edtest_rtreflect

void InjectRtReflectTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_rtreflect::Run(e->rhi);
}
void ReportRtReflectTest(bdg_engine*) {
  const auto& o = edtest_rtreflect::out;
  bdg::LogInfo("rtreflect test: ran={} floor={} wall={} rough={} off={} edge={} gpu={}", o.ran, o.floorOk, o.wallOk, o.rough, o.off, o.edge,
               o.gpu < 0 ? "unsupported" : std::to_string(o.gpu));
  bdg::LogInfo("rtreflect test: error against the path trace: floor {:.4f} ({} px), wall {:.4f} ({} px), without rays {:.4f}; rough panel diff {:.4f}; {} compared pixels reflect something off screen; edge step {:.4f}; CPU rays cost {:.1f} ms a frame here (57 600 rays)",
               o.floorErr, o.floorN, o.wallErr, o.wallN, o.offErr, o.roughDiff, o.offscreen, o.edgeStep, o.ms);
}
BDG_EDITOR_TEST("BDG_RTREFLECT_TEST", InjectRtReflectTest, ReportRtReflectTest)

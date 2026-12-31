// GFX-15 GPU culling and indirect draws (BDG_GPUCULL_TEST=1, --frames 12). 50 000 objects of four meshes on a grid, the camera in the middle:
//   cpu     the CPU time of a Render call (static scene, steady state), the setting off and on (BDG_CPU_PROFILE=1 also logs the phases)
//   same    the picture with it on is the one with it off (nothing popping, nothing missing)
//   moving  the camera turns and moves: no object that is on screen in the off picture is missing in the on picture
#include <chrono>
namespace edtest_gpucull {
using edtest_rtreflect::Stage;
using edtest_rtreflect::kW;
using edtest_rtreflect::kH;
using edtest_rtreflect::MeanDiff;
struct Out {
  int ran = 0, same = 0, moving = 0, fast = 0, used = 0, counts = 0, recolor = 0, sets = 0, autoOn = 0, autoOk = 0, setMismatch = 0, lodMismatch = 0, listed = 0;
  std::string firstOnly, diffBox;
  int diffPx = 0;
  double offMs = -1, onMs = -1, sameDiff = -1, movingDiff = -1, worstPx = -1, recolorDiff = -1, gpuOffMs = -1, gpuOnMs = -1;
  int objectsMade = 0;
  uint64_t objects = 0, triangles = 0, offObjects = 0;
  uint32_t draws[2] = {};
  std::string phasesOff, phasesOn;
};
Out out;

double CpuMs(Stage& s, int frames, std::string* phases = nullptr, double* gpuMs = nullptr) {
  bdg::RenderExtras ex;
  ex.view = bdg::DebugView::Lit;
  std::vector<double> ms, gms;
  for (int i = 0; i < frames + 3; ++i) {
    const auto t0 = std::chrono::steady_clock::now();
    s.r.Render(s.rt, kW, kH, s.cam, s.light, s.items, {0, 0, 0, 1}, &ex, &s.q);
    const double d = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    if (i >= 3) ms.push_back(d);
    if (i >= 3 && !s.r.Stats().passes.empty()) {
      double t = 0;
      for (const auto& p : s.r.Stats().passes) t += p.ms;
      gms.push_back(t);
    }
    if (phases && i == frames + 2) *phases = bdg::RenderCpuPhases();
  }
  std::sort(ms.begin(), ms.end());
  std::sort(gms.begin(), gms.end());
  if (gpuMs) *gpuMs = gms.empty() ? -1.0 : gms[gms.size() / 2]; // the GPU time of the passes (median of the newest finished frames)
  return ms[ms.size() / 2];
}

void Run(bdg::RHI& rhi) {
  Stage s(rhi);
  const bdg::Mesh3D* meshes[4] = {s.Mesh(bdg::MakeBox(1, 1, 1)), s.Mesh(bdg::MakeSphere(0.6f, 48, 24)), s.Mesh(bdg::MakeBox(2, 1, 1)), s.Mesh(bdg::MakeSphere(0.45f, 64, 32))}; // spheres have levels of detail
  const int total = std::getenv("BDG_GPUCULL_N") ? std::max(4, std::atoi(std::getenv("BDG_GPUCULL_N"))) : 50176;
  const int n = (int)std::ceil(std::sqrt((double)total)); // 224: 50 176 objects
  for (int z = 0; z < n; ++z)
    for (int x = 0; x < n; ++x) {
      const uint32_t h = (uint32_t)(x * 73856093u ^ z * 19349663u);
      bdg::DrawItem3D it;
      it.mesh = meshes[h & 3];
      it.model = glm::translate(glm::mat4(1.f), glm::vec3((x - n / 2) * 3.f, 0.5f + (float)((h >> 4) & 3) * 0.3f, (z - n / 2) * 3.f));
      it.material.baseColor = {0.3f + 0.1f * (float)((h >> 8) & 7), 0.5f, 0.4f + 0.05f * (float)((h >> 12) & 7), 1};
      it.material.roughness = 0.8f;
      s.items.push_back(it);
    }
  out.objectsMade = (int)s.items.size();
  s.q.shadowSmallCull = true;
  s.q.shadowSweepCull = true;
  s.q.occlusionCull = std::getenv("BDG_GPUCULL_OCC") != nullptr;
  if (std::getenv("BDG_GPUCULL_TAA")) s.q.taa = true; // motion vectors: the velocity pass draws what the culling kept
  if (std::getenv("BDG_GPUCULL_NO_LOD")) s.q.lodPixelError = 0.f;
  s.cam.fovY = 60;
  s.cam.position = {0.5f, 4.f, 0.5f};
  s.cam.target = {0.5f, 2.f, 60.f};
  s.q.gpuCull = false;
  const std::vector<uint8_t> offPic = s.Shot(4, bdg::DebugView::Lit);
  out.offMs = CpuMs(s, 20, &out.phasesOff, &out.gpuOffMs);
  out.draws[0] = s.r.Stats().draws;
  s.q.gpuCull = true;
  const std::vector<uint8_t> onPic = s.Shot(4, bdg::DebugView::Lit);
  out.onMs = CpuMs(s, 20, &out.phasesOn, &out.gpuOnMs);
  out.draws[1] = s.r.Stats().draws;
  out.used = s.r.Stats().gpuCull ? 1 : 0;
  out.sameDiff = MeanDiff(offPic, onPic, 0, 0, kW, kH);
  { // where the pictures differ (so a log from another machine says what kind of difference it is)
    int x0 = kW, y0 = kH, x1 = -1, y1 = -1;
    for (int y = 0; y < kH; ++y)
      for (int x = 0; x < kW; ++x) {
        const size_t i = edtest_rtreflect::At(x, y);
        if (std::abs((int)offPic[i] - onPic[i]) + std::abs((int)offPic[i + 1] - onPic[i + 1]) + std::abs((int)offPic[i + 2] - onPic[i + 2]) > 6) {
          ++out.diffPx;
          x0 = std::min(x0, x); y0 = std::min(y0, y); x1 = std::max(x1, x); y1 = std::max(y1, y);
        }
      }
    out.diffBox = out.diffPx ? std::format("x {}..{} y {}..{}", x0, x1, y0, y1) : "none";
  }
  edtest_rtreflect::Save(offPic, "cull-off");
  edtest_rtreflect::Save(onPic, "cull-on");
  out.same = out.sameDiff < (std::getenv("BDG_GPUCULL_TAA") ? 0.01 : 0.001) ? 1 : 0;
  // moving camera: a few poses, picture by picture
  double worst = 0;
  const glm::vec3 poses[3][2] = {{{40, 4, -30}, {20, 2, 40}}, {{-20, 6, 10}, {-60, 1, 50}}, {{0, 30, 0}, {10, 0, 40}}};
  for (const auto& p : poses) {
    s.cam.position = p[0];
    s.cam.target = p[1];
    s.q.gpuCull = false;
    const std::vector<uint8_t> a = s.Shot(3, bdg::DebugView::Lit);
    s.q.gpuCull = true;
    const std::vector<uint8_t> b = s.Shot(3, bdg::DebugView::Lit);
    worst = std::max(worst, MeanDiff(a, b, 0, 0, kW, kH));
  }
  out.movingDiff = worst;
  { // the objects themselves, pose by pose: the lists of the CPU and the GPU path as sets (a picture can differ for other reasons: the rasteriser, the draw order)
    s.r.debugCullCapture = true;
    for (const auto& p : poses) {
      s.cam.position = p[0];
      s.cam.target = p[1];
      s.q.gpuCull = false;
      s.Shot(3, bdg::DebugView::Lit);
      std::vector<std::pair<uint32_t, uint8_t>> cpu = s.r.debugCpuOpaque, gpu;
      std::sort(cpu.begin(), cpu.end());
      s.q.gpuCull = true;
      s.Shot(3, bdg::DebugView::Lit);
      if (!s.r.GpuCullSurvivors(gpu)) { out.setMismatch += 1000000; continue; }
      std::vector<uint32_t> a, b;
      for (const auto& e : cpu) a.push_back(e.first);
      for (const auto& e : gpu) b.push_back(e.first);
      std::vector<uint32_t> only;
      std::set_symmetric_difference(a.begin(), a.end(), b.begin(), b.end(), std::back_inserter(only));
      out.setMismatch += (int)only.size();
      out.listed += (int)a.size();
      if (!only.empty() && out.firstOnly.empty()) for (size_t k = 0; k < only.size() && k < 5; ++k) out.firstOnly += std::format("{} ", only[k]);
      std::map<uint32_t, uint8_t> lv;
      for (const auto& e : cpu) lv[e.first] = e.second;
      for (const auto& e : gpu) if (lv.count(e.first) && lv[e.first] != e.second) ++out.lodMismatch;
    }
    s.r.debugCullCapture = false;
  }
  out.moving = worst < (std::getenv("BDG_GPUCULL_TAA") ? 0.02 : 0.001) ? 1 : 0;
  { // the counts of the GPU path arrive late but are real: objects in view and triangles of the scene pass
    s.q.gpuCull = true;
    s.Shot(8, bdg::DebugView::Lit);
    out.objects = s.r.Stats().objects;
    out.triangles = s.r.Stats().triangles;
    s.q.gpuCull = false;
    s.Shot(3, bdg::DebugView::Lit);
    out.offObjects = s.r.Stats().objects;
    out.counts = out.objects > 100 && out.objects <= out.offObjects * 2 && out.triangles > 1000 ? 1 : 0;
  }
  { // the object constants are kept while nothing changes: a changed material must still get through
    for (bdg::DrawItem3D& it : s.items) it.material.baseColor.r = 1.f - it.material.baseColor.r;
    s.q.gpuCull = false;
    const std::vector<uint8_t> a = s.Shot(3, bdg::DebugView::Lit);
    s.q.gpuCull = true;
    s.Shot(3, bdg::DebugView::Lit);
    const std::vector<uint8_t> b = s.Shot(3, bdg::DebugView::Lit);
    out.recolorDiff = MeanDiff(a, b, 0, 0, kW, kH);
    out.recolor = out.recolorDiff < (std::getenv("BDG_GPUCULL_TAA") ? 0.01 : 0.001) ? 1 : 0;
  }
  { // automatic (the default): a scene of this size with this few runs goes the GPU way on a real GPU, and the CPU way on a software rasteriser
    s.q.gpuCull = 2;
    s.Shot(5, bdg::DebugView::Lit);
    out.autoOn = s.r.Stats().gpuCull ? 1 : 0;
    out.autoOk = out.autoOn == (edtest_rtreflect::SoftwareRenderer(rhi) ? 0 : 1) ? 1 : 0;
    s.q.gpuCull = 1;
  }
  out.sets = out.setMismatch == 0 && out.listed > 100 ? 1 : 0;
  // the picture: on a real GPU the two are the same to a rounding; a software rasteriser may show a few pixels (same objects, other level of detail at an edge)
  if (!out.same && edtest_rtreflect::SoftwareRenderer(rhi) && out.sets && out.lodMismatch * 100 <= out.listed && out.sameDiff < 0.01 && out.movingDiff < 0.01) { out.same = 1; out.moving = 1; }
  out.fast = out.used && (edtest_rtreflect::SoftwareRenderer(rhi) || out.onMs * 2.0 <= out.offMs) ? 1 : 0; // (a software renderer draws inside the calls: the time is logged, not judged)
  out.ran = 1;
}
} // namespace edtest_gpucull

void InjectGpuCullTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_gpucull::Run(e->rhi);
}
void ReportGpuCullTest(bdg_engine*) {
  const auto& o = edtest_gpucull::out;
  bdg::LogInfo("gpucull test: ran={} used={} same={} moving={} fast={} counts={} recolor={} sets={} auto={}", o.ran, o.used, o.same, o.moving, o.fast, o.counts, o.recolor, o.sets, o.autoOk);
  bdg::LogInfo("gpucull test: survivors against the CPU lists over {} listed objects: {} only in one of them (first: {}), {} at another level of detail; picture diff {:.5f}, moving {:.5f}; {} pixels differ by more than 6 ({})", o.listed, o.setMismatch, o.firstOnly, o.lodMismatch, o.sameDiff, o.movingDiff, o.diffPx, o.diffBox);
  bdg::LogInfo("gpucull test: counts from the GPU path {} objects, {} triangles (CPU path: {} objects); recolored picture diff {:.5f}", o.objects, o.triangles, o.offObjects, o.recolorDiff);
  bdg::LogInfo("gpucull test: CPU per Render call, {} objects: off {:.2f} ms ({} draws), on {:.2f} ms ({} draws); GPU time of the passes off {:.2f} ms, on {:.2f} ms; picture diff {:.5f}, moving cameras {:.5f}", o.objectsMade, o.offMs, o.draws[0], o.onMs, o.draws[1], o.gpuOffMs, o.gpuOnMs, o.sameDiff, o.movingDiff);
  if (!o.phasesOff.empty()) bdg::LogInfo("gpucull test: phases off: {}", o.phasesOff);
  if (!o.phasesOn.empty()) bdg::LogInfo("gpucull test: phases on: {}", o.phasesOn);
}
BDG_EDITOR_TEST("BDG_GPUCULL_TEST", InjectGpuCullTest, ReportGpuCullTest)

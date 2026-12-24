// GFX-8 temporal upscaling, the picture itself (BDG_TAAU_TEST=1, --frames 12; BDG_UPSCALE_TEST checks it through the
// editor). Its own renderer and 1920x1080 target.
//   close    at 67% the rebuilt picture is nearer the native one than the same small picture only stretched
//   half     the same at 50%
//   steady   thin rails and posts do not flicker from frame to frame at 67%
//   glass    a moving pane (no motion vectors) leaves no long trail
//   dynamic  a tight target frame time drops the share to 50%, a loose one brings it back to 100%
//   off      scale 1 and no target: the same picture as the tier's own
// BDG_TAAU_PNG=<dir> saves native, 67%, 50% and the stretched 67%.
namespace edtest_upscale {
struct Out {
  int close = 0, half = 0, steady = 0, glass = 0, dynamic = 0, off = 0, ghost = 0, ran = 0;
  int left[2] = {}, stopped[2] = {}; // pixels still wrong where a thing started from and where it stopped (native, 67%)
  double up67 = 0, plain67 = 0, up50 = 0, plain50 = 0, flicker = 0, flickerNative = 0, trail = 0;
  double msNative = -1, ms67 = -1, ms50 = -1, msResolve = -1;
};
Out out;
constexpr int kW = 1920, kH = 1080;

struct Stage {
  bdg::RHI& rhi;
  bdg::Renderer3D r;
  bdg::RenderTargetHandle rt;
  std::vector<std::unique_ptr<bdg::Mesh3D>> meshes;
  std::vector<bdg::DrawItem3D> items;
  bdg::TextureHandle checker;
  bdg::Camera3D cam;
  bdg::Light3D light;
  bdg::QualitySettings q = bdg::QualityPreset(bdg::QualityTier::High);
  explicit Stage(bdg::RHI& h) : rhi(h) {
    r.Init(rhi);
    rt = rhi.CreateRenderTarget(kW, kH, 1);
    q.dynamicGI = false; // its sweeps are sized by measured time: two renders of one scene would differ
    light.toLight = {0.5f, 0.75f, 0.45f};
    light.intensity = 3;
    cam.position = {0, 2.2f, 7};
    cam.target = {0, 1, 0};
    constexpr int kN = 512;
    std::vector<uint8_t> px((size_t)kN * kN * 4, 255);
    for (int y = 0; y < kN; ++y)
      for (int x = 0; x < kN; ++x) {
        const bool a = ((x / 32) + (y / 32)) % 2, line = x % 64 < 3 || y % 64 < 3;
        uint8_t* p = &px[((size_t)y * kN + x) * 4];
        p[0] = line ? 30 : a ? 200 : 120;
        p[1] = line ? 30 : a ? 180 : 110;
        p[2] = line ? 40 : a ? 150 : 100;
      }
    checker = rhi.CreateTexture({kN, kN, bdg::TextureFormat::SRGBA8, true, true}, px.data());
    // a textured floor, a textured wall, thin rails and posts, a few solids
    const auto* box = Mesh(bdg::MakeBox(1, 1, 1));
    const auto* ball = Mesh(bdg::MakeSphere(1, 48, 24));
    items[Add(box, {0, -0.25f, 0}, {1, 1, 1, 1}, {14, 0.5f, 14})].material.baseMap = checker;
    items[Add(box, {0, 2, -6}, {1, 1, 1, 1}, {14, 4, 0.3f})].material.baseMap = checker;
    for (int i = -12; i <= 12; ++i) Add(box, {i * 0.35f, 0.75f, -1.5f}, {0.06f, 0.06f, 0.07f, 1}, {0.025f, 1.5f, 0.025f});
    for (float y : {0.6f, 1.1f, 1.5f}) Add(box, {0, y, -1.5f}, {0.75f, 0.7f, 0.6f, 1}, {8.6f, 0.02f, 0.02f});
    Add(ball, {-2.2f, 0.6f, 1.2f}, {0.8f, 0.15f, 0.1f, 1}, {0.6f, 0.6f, 0.6f});
    Add(box, {2.3f, 0.5f, 1.0f}, {0.1f, 0.35f, 0.6f, 1});
  }
  ~Stage() {
    for (auto& m : meshes) r.DestroyMesh(*m);
    rhi.DestroyTexture(checker);
    rhi.DestroyRenderTarget(rt);
    r.Shutdown();
  }
  const bdg::Mesh3D* Mesh(const bdg::MeshData& d) {
    meshes.push_back(std::make_unique<bdg::Mesh3D>(r.CreateMesh(d)));
    return meshes.back().get();
  }
  size_t Add(const bdg::Mesh3D* m, glm::vec3 at, bdg::Color color, glm::vec3 scale = {1, 1, 1}) {
    bdg::DrawItem3D it;
    it.mesh = m;
    it.model = glm::scale(glm::translate(glm::mat4(1), at), scale);
    it.material.baseColor = color;
    it.material.roughness = 0.6f;
    items.push_back(it);
    return items.size() - 1;
  }
  void Frame() { r.Render(rt, kW, kH, cam, light, items, {0.35f, 0.45f, 0.6f, 1}, nullptr, &q); }
  std::vector<uint8_t> Read() {
    int32_t w = 0, h = 0;
    std::vector<uint8_t> px;
    rhi.ReadRenderTarget(rt, w, h, px);
    return px;
  }
  std::vector<uint8_t> Settled(int frames = 40) {
    for (int i = 0; i < frames; ++i) Frame();
    return Read();
  }
};

void Save(const std::vector<uint8_t>& px, int w, int h, const char* name) {
  const char* dir = std::getenv("BDG_TAAU_PNG");
  if (!dir) return;
  std::vector<uint8_t> png;
  bdg::EncodePNG(w, h, px.data(), true, png);
  std::ofstream(std::string(dir) + "/" + name + ".png", std::ios::binary).write((const char*)png.data(), (std::streamsize)png.size());
}
double Mean(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
  double sum = 0;
  for (size_t i = 0; i < a.size(); i += 4) sum += std::abs(a[i] - b[i]) + std::abs(a[i + 1] - b[i + 1]) + std::abs(a[i + 2] - b[i + 2]);
  return sum / (double)(a.size() / 4 * 3);
}
// The picture drawn small (anti-aliased, no history at the large size) and stretched: what upscaling has to beat.
std::vector<uint8_t> Stretched(Stage& s, float scale) {
  const int w = (int)std::lround(kW * scale), h = (int)std::lround(kH * scale);
  const bdg::RenderTargetHandle small = s.rhi.CreateRenderTarget(w, h, 1);
  for (int i = 0; i < 8; ++i) s.r.Render(small, w, h, s.cam, s.light, s.items, {0.35f, 0.45f, 0.6f, 1}, nullptr, &s.q);
  int32_t rw = 0, rh = 0;
  std::vector<uint8_t> px, big((size_t)kW * kH * 4, 255);
  s.rhi.ReadRenderTarget(small, rw, rh, px);
  s.rhi.DestroyRenderTarget(small);
  for (int y = 0; y < kH; ++y)
    for (int x = 0; x < kW; ++x) {
      const float fx = std::clamp((x + 0.5f) * w / kW - 0.5f, 0.f, (float)w - 1), fy = std::clamp((y + 0.5f) * h / kH - 0.5f, 0.f, (float)h - 1);
      const int x0 = (int)fx, y0 = (int)fy, x1 = std::min(x0 + 1, w - 1), y1 = std::min(y0 + 1, h - 1);
      const float tx = fx - x0, ty = fy - y0;
      for (int c = 0; c < 3; ++c) {
        auto at = [&](int i, int j) { return (float)px[((size_t)j * w + i) * 4 + c]; };
        big[((size_t)y * kW + x) * 4 + c] = (uint8_t)std::lround(glm::mix(glm::mix(at(x0, y0), at(x1, y0), tx), glm::mix(at(x0, y1), at(x1, y1), tx), ty));
      }
    }
  return big;
}
// Mean change between consecutive settled frames over the band of rails and posts.
double Flicker(Stage& s) {
  std::vector<uint8_t> before = s.Settled();
  double sum = 0;
  for (int i = 0; i < 8; ++i) {
    s.Frame();
    std::vector<uint8_t> now = s.Read();
    double band = 0;
    size_t n = 0;
    for (int y = kH * 40 / 100; y < kH * 65 / 100; ++y)
      for (int x = kW / 8; x < kW * 7 / 8; ++x, ++n) {
        const size_t at = ((size_t)y * kW + x) * 4 + 1;
        band += std::abs(now[at] - before[at]);
      }
    sum += band / (double)n;
    before.swap(now);
  }
  return sum / 8;
}

// Pixels in the box's colour (yellow) where the reference has none, or the other way round, in a screen rectangle around a
// world point. Only the colour is counted: the thin rails behind are rebuilt for a few frames after being uncovered.
int Wrong(Stage& s, const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, glm::vec3 at, int hw, int hh) {
  const glm::vec4 c = s.cam.Projection((float)kW / kH) * s.cam.View() * glm::vec4(at, 1);
  const int cx = (int)((c.x / c.w * 0.5f + 0.5f) * kW), cy = (int)((c.y / c.w * 0.5f + 0.5f) * kH); // rows: bottom first
  auto yellow = [](const std::vector<uint8_t>& p, size_t i) { return p[i + 1] - p[i + 2] > 70 && p[i] - p[i + 2] > 70; };
  int n = 0;
  for (int y = std::max(cy - hh, 0); y < std::min(cy + hh, kH); ++y)
    for (int x = std::max(cx - hw, 0); x < std::min(cx + hw, kW); ++x) {
      const size_t i = ((size_t)y * kW + x) * 4;
      n += yellow(a, i) != yellow(b, i);
    }
  return n;
}
// A still box starts to move (nothing of it may stay where it was) and stops again (nothing may trail into where it
// came from): still things have no velocity drawn, so both rest on telling the two apart.
void Ghost(bdg::RHI& rhi, float scale, int& left, int& stopped) {
  Stage s(rhi);
  s.q.taa = true;
  s.q.renderScale = scale;
  const glm::vec3 from(-2.4f, 1.2f, 0.5f), to(2.4f, 1.2f, 0.5f);
  const auto empty = s.Settled();
  const size_t box = s.Add(s.meshes[0].get(), from, {0.95f, 0.8f, 0.05f, 1}, {0.7f, 0.7f, 0.7f});
  auto place = [&](glm::vec3 p) { s.items[box].model = glm::scale(glm::translate(glm::mat4(1), p), glm::vec3(0.7f)); };
  s.Settled();
  for (int i = 1; i <= 16; ++i) {
    place(glm::mix(from, to, i / 16.f));
    s.Frame();
  }
  const auto gone = s.Read();
  left = Wrong(s, gone, empty, from, 90, 90);
  Save(gone, kW, kH, scale < 1 ? "ghost-gone-67" : "ghost-gone");
  Save(empty, kW, kH, scale < 1 ? "ghost-empty-67" : "ghost-empty");
  for (int i = 0; i < 3; ++i) s.Frame();
  const auto soon = s.Read();
  const auto settled = s.Settled();
  Save(soon, kW, kH, scale < 1 ? "ghost-soon-67" : "ghost-soon");
  Save(settled, kW, kH, scale < 1 ? "ghost-settled-67" : "ghost-settled");
  stopped = Wrong(s, soon, settled, glm::mix(from, to, 0.85f), 220, 110);
}

void Checks(bdg::RHI& rhi) {
  Stage s(rhi);
  s.q.taa = true; // compare like with like: the native reference is temporally anti-aliased too
  const auto native = s.Settled();
  Save(native, kW, kH, "native");
  out.flickerNative = Flicker(s);
  auto measure = [&](float scale, double& up, double& plain, const char* name) {
    s.q.renderScale = 1;
    const auto stretched = Stretched(s, scale);
    s.q.renderScale = scale;
    const auto px = s.Settled();
    up = Mean(px, native);
    plain = Mean(stretched, native);
    Save(px, kW, kH, name);
    if (scale > 0.6f) Save(stretched, kW, kH, "stretched-67");
  };
  measure(0.67f, out.up67, out.plain67, "upscaled-67");
  out.close = s.r.Stats().renderScale < 0.7f && out.up67 < out.plain67 * 0.85 && out.up67 < 4.0;
  s.q.renderScale = 0.67f;
  out.flicker = Flicker(s);
  out.steady = out.flicker < std::max(out.flickerNative * 2.0, 1.0);
  measure(0.5f, out.up50, out.plain50, "upscaled-50");
  out.half = out.up50 < out.plain50 * 0.9 && out.up50 < 6.0;
  { // a pane of glass crossing the wall: what it has left must look like the wall again
    s.q.renderScale = 0.67f;
    const auto clean = s.Settled();
    const size_t pane = s.Add(s.meshes[0].get(), {-3, 2, -3}, {0.9f, 0.2f, 0.2f, 0.55f}, {1.2f, 1.2f, 0.02f});
    s.items[pane].material.alpha = bdg::Material3D::Alpha::Blend;
    for (int i = 0; i < 30; ++i) {
      s.items[pane].model = glm::scale(glm::translate(glm::mat4(1), glm::vec3(-3 + 0.2f * i, 2, -3)), glm::vec3(1.2f, 1.2f, 0.02f));
      s.Frame();
    }
    s.items.pop_back();
    for (int i = 0; i < 4; ++i) s.Frame();
    out.trail = Mean(s.Read(), clean);
    out.glass = out.trail < 0.8;
  }
  { // dynamic resolution: only the scale counts here, so a small picture (460 frames at 1080p took ten minutes on CI's software GL)
    const bdg::RenderTargetHandle tiny = rhi.CreateRenderTarget(320, 180, 1);
    auto frames = [&](float targetMs, int n) {
      s.q.autoResolutionMs = targetMs;
      for (int i = 0; i < n; ++i) {
        s.r.Render(tiny, 320, 180, s.cam, s.light, s.items, {0.35f, 0.45f, 0.6f, 1}, nullptr, &s.q);
        int32_t w = 0, h = 0;
        std::vector<uint8_t> px;
        rhi.ReadRenderTarget(tiny, w, h, px); // waits for the GPU, so that its timers come back
      }
    };
    s.q.renderScale = 1;
    frames(0.01f, 200);
    const float low = s.r.Stats().renderScale;
    frames(1000, 260);
    rhi.DestroyRenderTarget(tiny);
    const float high = s.r.Stats().renderScale;
    out.dynamic = low < 0.51f && high > 0.99f;
    if (!out.dynamic) bdg::LogInfo("upscale test: dynamic low {} high {}", low, high);
    s.q.autoResolutionMs = 0;
  }
  {
    Stage a(rhi), b(rhi);
    const auto own = a.Settled(4);
    b.q.renderScale = 1;
    b.q.autoResolutionMs = 0;
    out.off = Mean(own, b.Settled(4)) < 0.02;
  }
}

// GPU ms of whole frames on High (FXAA, native) and upscaled, with enough lights for pixels to matter.
void Cost(bdg::RHI& rhi) {
  Stage s(rhi);
  s.light.shadows = true;
  for (int i = 0; i < 64; ++i) {
    bdg::LocalLight3D l;
    l.position = {-6.f + (i % 8) * 1.7f, 1.2f, -5.f + (i / 8) * 1.3f};
    l.color = {1, 0.8f, 0.6f, 1};
    l.intensity = 1;
    l.range = 5;
    s.light.locals.push_back(l);
  }
  auto time = [&](float scale, double* resolve) {
    s.q.renderScale = scale;
    std::vector<double> all, taa;
    for (int i = 0; i < 48; ++i) {
      s.Frame();
      s.Read(); // lets the GPU finish, so the pass times are this run's
      if (i < 16) continue;
      double sum = 0;
      for (const auto& p : s.r.Stats().passes) {
        sum += p.ms;
        if (std::string_view(p.name) == "taa") taa.push_back(p.ms);
      }
      all.push_back(sum);
    }
    auto median = [](std::vector<double>& v) { std::sort(v.begin(), v.end()); return v.empty() ? -1.0 : v[v.size() / 2]; };
    if (resolve) *resolve = median(taa);
    return median(all);
  };
  out.msNative = time(1.f, nullptr);
  out.ms67 = time(0.67f, &out.msResolve);
  out.ms50 = time(0.5f, nullptr);
}

void Run(bdg::RHI& rhi) {
  Checks(rhi);
  Ghost(rhi, 1.f, out.left[0], out.stopped[0]);
  Ghost(rhi, 0.67f, out.left[1], out.stopped[1]);
  out.ghost = std::max({out.left[0], out.left[1], out.stopped[0], out.stopped[1]}) < 400; // the box is over 10000 pixels; its edges still settle
  if (RendererFamily(rhi.gpuName) != "software") Cost(rhi); // times of a software renderer say nothing, and take minutes
  out.ran = 1;
}
} // namespace edtest_upscale

void InjectTaauTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_upscale::Run(e->rhi);
}
void ReportTaauTest(bdg_engine*) {
  const auto& o = edtest_upscale::out;
  bdg::LogInfo("upscale test: close={} half={} steady={} glass={} dynamic={} off={} ghost={} ran={}", o.close, o.half, o.steady, o.glass, o.dynamic, o.off, o.ghost, o.ran);
  bdg::LogInfo("upscale test: ghost pixels, native / 67%: left behind {} / {}, after stopping {} / {}", o.left[0], o.left[1], o.stopped[0], o.stopped[1]);
  bdg::LogInfo("upscale test: mean difference from native: 67% {:.2f} (stretched {:.2f}), 50% {:.2f} (stretched {:.2f}); flicker {:.3f} (native {:.3f}), trail {:.2f}",
               o.up67, o.plain67, o.up50, o.plain50, o.flicker, o.flickerNative, o.trail);
  bdg::LogInfo("upscale test: GPU ms at 1920x1080 High: native {:.2f}, 67% {:.2f} (resolve {:.2f}), 50% {:.2f}", o.msNative, o.ms67, o.msResolve, o.ms50);
}
BDG_EDITOR_TEST("BDG_TAAU_TEST", InjectTaauTest, ReportTaauTest)

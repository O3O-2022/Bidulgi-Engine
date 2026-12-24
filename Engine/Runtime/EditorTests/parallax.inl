// GFX-6 parallax surfaces (BDG_PARALLAX_TEST=1, --frames 12). Its own renderer and 1920x1080 target:
//   relief  a floor with a height map differs from the flat one and follows the camera (parallax)
//   layers  at a grazing angle, the picture with the tier's steps is close to one with four times as many
//   shadow  a low sun darkens more of the floor than the same relief unshadowed
//   far     from far away, the recess is smaller than a pixel: the same picture as flat
//   off     the setting at 0 is the flat picture
// BDG_PARALLAX_PNG=<dir> saves the courtyard picture with and without.
namespace edtest_parallax {
struct Out { int relief = 0, layers = 0, shadow = 0, distant = 0, off = 0, ran = 0; double layerMean = -1, onMs = -1, offMs = -1; };
Out out;
constexpr int kW = 1920, kH = 1080, kN = 512;

float Hash(int x, int y) {
  uint32_t h = (uint32_t)x * 374761393u + (uint32_t)y * 668265263u;
  h = (h ^ (h >> 13)) * 1274126177u;
  return (float)((h ^ (h >> 16)) & 0xffffff) / 16777216.f;
}
float Noise(float x, float y, int period) {
  const int ix = (int)std::floor(x), iy = (int)std::floor(y);
  const float fx = x - ix, fy = y - iy, sx = fx * fx * (3 - 2 * fx), sy = fy * fy * (3 - 2 * fy);
  auto at = [&](int i, int j) { return Hash(((i % period) + period) % period, ((j % period) + period) % period); };
  return glm::mix(glm::mix(at(ix, iy), at(ix + 1, iy), sx), glm::mix(at(ix, iy + 1), at(ix + 1, iy + 1), sx), sy);
}

// Cobbles (domed stones in mortar) or bricks, as a height field and a matching colour, made by code.
void Pattern(bool bricks, std::vector<uint8_t>& height, std::vector<uint8_t>& color) {
  height.assign((size_t)kN * kN * 4, 255);
  color.assign((size_t)kN * kN * 4, 255);
  const int cells = bricks ? 4 : 6;
  for (int y = 0; y < kN; ++y)
    for (int x = 0; x < kN; ++x) {
      const float u = (float)x / kN, v = (float)y / kN, grain = Noise(u * 64, v * 64, 64) * 0.6f + Noise(u * 160, v * 160, 160) * 0.4f;
      float h = 0, tone = 0;
      if (bricks) {
        const float row = v * cells * 2, col = u * cells + (((int)row) & 1) * 0.5f;
        const float ex = std::min(col - std::floor(col), std::ceil(col) - col) / cells, ey = std::min(row - std::floor(row), std::ceil(row) - row) / (cells * 2);
        h = glm::smoothstep(0.004f, 0.016f, std::min(ex, ey) + (grain - 0.5f) * 0.006f);
        tone = Hash((int)std::floor(col) % cells, (int)row);
      } else { // nearest of jittered centres: the distance to the next cell's edge makes a domed stone
        const float px = u * cells, py = v * cells;
        float d1 = 9, d2 = 9;
        for (int j = -1; j <= 1; ++j)
          for (int i = -1; i <= 1; ++i) {
            const int cx = (int)std::floor(px) + i, cy = (int)std::floor(py) + j, wx = (cx + cells) % cells, wy = (cy + cells) % cells;
            const float dx = cx + 0.2f + 0.6f * Hash(wx, wy + 31) - px, dy = cy + 0.2f + 0.6f * Hash(wx + 57, wy) - py, d = std::sqrt(dx * dx + dy * dy);
            if (d < d1) d2 = d1, d1 = d, tone = Hash(wx + 11, wy + 7);
            else d2 = std::min(d2, d);
          }
        h = std::sqrt(glm::clamp((d2 - d1) * 2.2f, 0.f, 1.f));
      }
      const float surface = glm::clamp(h * (0.86f + 0.14f * grain), 0.f, 1.f);
      const glm::vec3 stone = bricks ? glm::mix(glm::vec3(0.55f, 0.24f, 0.16f), glm::vec3(0.68f, 0.38f, 0.24f), tone)
                                     : glm::mix(glm::vec3(0.36f, 0.35f, 0.34f), glm::vec3(0.6f, 0.55f, 0.47f), tone);
      const glm::vec3 mortar = bricks ? glm::vec3(0.62f, 0.59f, 0.53f) : glm::vec3(0.17f, 0.14f, 0.11f);
      const glm::vec3 c = glm::mix(mortar, stone, glm::smoothstep(0.15f, 0.5f, h)) * (0.82f + 0.36f * grain);
      const size_t o = ((size_t)y * kN + x) * 4;
      height[o] = height[o + 1] = height[o + 2] = (uint8_t)(surface * 255.f + 0.5f);
      for (int k = 0; k < 3; ++k) color[o + k] = (uint8_t)(glm::clamp(c[k], 0.f, 1.f) * 255.f + 0.5f);
    }
}

struct Stage {
  bdg::RHI& rhi;
  bdg::Renderer3D r;
  bdg::RenderTargetHandle rt;
  std::vector<std::unique_ptr<bdg::Mesh3D>> meshes;
  std::vector<bdg::TextureHandle> textures;
  std::vector<bdg::DrawItem3D> items;
  bdg::Camera3D cam;
  bdg::Light3D light;
  bdg::QualitySettings q = bdg::QualityPreset(bdg::QualityTier::High);
  struct Maps { bdg::TextureHandle color, height; } cobbles, bricks;
  explicit Stage(bdg::RHI& h) : rhi(h) {
    r.Init(rhi);
    rt = rhi.CreateRenderTarget(kW, kH, 1);
    for (Maps* m : {&cobbles, &bricks}) {
      std::vector<uint8_t> height, color;
      Pattern(m == &bricks, height, color);
      textures.push_back(m->color = rhi.CreateTexture({kN, kN, bdg::TextureFormat::SRGBA8, true, true}, color.data()));
      textures.push_back(m->height = rhi.CreateTexture({kN, kN, bdg::TextureFormat::RGBA8, true, true}, height.data()));
    }
  }
  ~Stage() {
    for (auto& m : meshes) r.DestroyMesh(*m);
    for (bdg::TextureHandle t : textures) rhi.DestroyTexture(t);
    rhi.DestroyRenderTarget(rt);
    r.Shutdown();
  }
  // A box whose faces repeat the textures every `tile` metres.
  bdg::Material3D& Box(glm::vec3 at, glm::vec3 size, const Maps* maps, float tile, float depth, bdg::Color tint = {1, 1, 1, 1}) {
    bdg::MeshData d = bdg::MakeBox(size.x, size.y, size.z);
    for (auto& v : d.vertices) {
      const glm::vec3 n = glm::abs(glm::vec3(v.nx, v.ny, v.nz));
      const float su = n.x > 0.5f ? size.z : size.x, sv = n.y > 0.5f ? size.z : size.y;
      v.u *= su / tile;
      v.v *= sv / tile;
    }
    meshes.push_back(std::make_unique<bdg::Mesh3D>(r.CreateMesh(d)));
    bdg::DrawItem3D it;
    it.mesh = meshes.back().get();
    it.model = glm::translate(glm::mat4(1), at);
    it.material.baseColor = tint;
    it.material.roughness = 0.85f;
    if (maps) {
      it.material.baseMap = maps->color;
      it.material.heightMap = maps->height;
      it.material.heightScale = depth;
    }
    items.push_back(it);
    return items.back().material;
  }
  std::vector<uint8_t> Shot(int frames = 3) {
    for (int i = 0; i < frames; ++i) r.Render(rt, kW, kH, cam, light, items, {0, 0, 0, 1}, nullptr, &q);
    int32_t w = 0, h = 0;
    std::vector<uint8_t> px;
    rhi.ReadRenderTarget(rt, w, h, px);
    return px;
  }
  void Save(const std::vector<uint8_t>& px, const char* name) {
    const char* dir = std::getenv("BDG_PARALLAX_PNG");
    if (!dir) return;
    std::vector<uint8_t> png;
    bdg::EncodePNG(kW, kH, px.data(), true, png);
    std::ofstream(std::string(dir) + "/" + name + ".png", std::ios::binary).write((const char*)png.data(), (std::streamsize)png.size());
  }
  double SceneMs() {
    std::vector<double> t;
    for (int i = 0; i < 40; ++i) {
      Shot(1);
      for (const auto& p : r.Stats().passes)
        if (i >= 12 && std::string_view(p.name) == "scene") t.push_back(p.ms);
    }
    std::sort(t.begin(), t.end());
    return t.empty() ? -1 : t[t.size() / 2];
  }
};

size_t Differ(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int by, double* mean = nullptr) {
  size_t n = 0;
  double sum = 0;
  for (size_t i = 0; i + 3 < a.size(); i += 4) {
    const int d = std::abs(a[i] - b[i]) + std::abs(a[i + 1] - b[i + 1]) + std::abs(a[i + 2] - b[i + 2]);
    n += d > by * 3;
    sum += d / 3.0;
  }
  if (mean) *mean = sum / (a.size() / 4.0);
  return n;
}

void Checks(bdg::RHI& rhi) {
  Stage s(rhi);
  s.q.ssao = s.q.ssr = s.q.bloom = s.q.dynamicGI = false;
  s.Box({0, -0.25f, 0}, {60, 0.5f, 60}, &s.cobbles, 2.f, 0.12f);
  s.light.toLight = glm::normalize(glm::vec3(0.8f, 0.45f, 0.3f));
  s.light.intensity = 3;
  s.cam.position = {0, 1.6f, 3};
  s.cam.target = {0, 0, 0};
  const std::vector<uint8_t> on = s.Shot();
  s.q.parallaxSteps = 0;
  const std::vector<uint8_t> flat = s.Shot();
  out.relief = Differ(on, flat, 12) > (size_t)kW * kH / 10;
  s.items[0].material.heightScale = 0;
  s.q.parallaxSteps = 48;
  const size_t offDiff = Differ(s.Shot(), flat, 1);
  out.off = offDiff < (size_t)kW * kH / 1000; // two renders of one picture differ by a few hundred pixels themselves
  s.items[0].material.heightScale = 0.12f;
  // grazing: the tier's steps against many more
  s.cam.position = {0, 0.5f, 3};
  s.cam.target = {0, 0.1f, -1};
  const std::vector<uint8_t> tier = s.Shot();
  s.q.parallaxSteps = 128;
  Differ(tier, s.Shot(), 0, &out.layerMean);
  out.layers = out.layerMean < 2.0;
  // self shadow: a low sun across the view; the same view lit from above has far fewer dark pixels
  s.q.parallaxSteps = 48;
  s.cam.position = {0, 2.2f, 1.6f};
  s.cam.target = {0, 0, 0};
  auto darkening = [&](glm::vec3 sun) {
    s.light.toLight = glm::normalize(sun);
    const std::vector<uint8_t> a = s.Shot();
    s.items[0].material.heightScale = 0.0005f; // too shallow to shadow anything
    const std::vector<uint8_t> b = s.Shot();
    s.items[0].material.heightScale = 0.12f;
    size_t n = 0;
    for (size_t i = 0; i + 3 < a.size(); i += 4) n += b[i + 1] > 40 && a[i + 1] < b[i + 1] * 0.55f;
    return n;
  };
  const size_t low = darkening({1, 0.22f, 0}), high = darkening({0.05f, 1, 0.05f});
  out.shadow = low > high + (size_t)kW * kH / 50;
  // far away
  s.light.toLight = glm::normalize(glm::vec3(0.8f, 0.45f, 0.3f));
  s.cam.position = {0, 300, 180};
  s.cam.target = {0, 0, 0};
  s.cam.fovY = 20;
  const std::vector<uint8_t> farOn = s.Shot();
  s.q.parallaxSteps = 0;
  const size_t farDiff = Differ(farOn, s.Shot(), 2);
  out.distant = farDiff < (size_t)kW * kH / 1000;
  if (!(out.relief && out.layers && out.shadow && out.distant && out.off))
    bdg::LogInfo("parallax test: relief {} px, layers mean {:.2f}, shadow low {} high {}, far {} px, off {} px", Differ(on, flat, 12), out.layerMean, low, high, farDiff, offDiff);
}

// A courtyard in a low sun: cobbled ground, brick walls, a few blocks.
void Courtyard(Stage& s) {
  s.Box({0, -0.25f, -4}, {24, 0.5f, 24}, &s.cobbles, 1.8f, 0.09f);
  s.Box({0, 1.6f, -6.2f}, {14, 3.2f, 0.5f}, &s.bricks, 1.6f, 0.05f);
  s.Box({-6.2f, 1.6f, -2}, {0.5f, 3.2f, 9}, &s.bricks, 1.6f, 0.05f);
  s.Box({3.2f, 0.5f, -3.4f}, {1, 1, 1}, &s.bricks, 1.6f, 0.04f);
  s.Box({-2.6f, 0.3f, -2.6f}, {1.8f, 0.6f, 0.8f}, nullptr, 1, 0, {0.35f, 0.2f, 0.09f, 1});
  s.light.toLight = glm::normalize(glm::vec3(0.85f, 0.36f, 0.4f));
  s.light.color = {1, 0.85f, 0.64f, 1};
  s.light.intensity = 4.2f;
  s.light.shadows = true;
  s.light.sky = {0.2f, 0.27f, 0.4f, 1};
  s.light.ground = {0.1f, 0.08f, 0.06f, 1};
  s.cam.position = {0.6f, 1.25f, 2.6f};
  s.cam.target = {-0.5f, 0.45f, -3};
  s.cam.fovY = 52;
}

void Run(bdg::RHI& rhi) {
  Checks(rhi);
  {
    Stage s(rhi);
    Courtyard(s);
    s.Save(s.Shot(), "courtyard-on");
    out.onMs = s.SceneMs();
    s.q.parallaxSteps = 0;
    s.Save(s.Shot(), "courtyard-off");
    out.offMs = s.SceneMs();
  }
  out.ran = 1;
}
} // namespace edtest_parallax

void InjectParallaxTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_parallax::Run(e->rhi);
}
void ReportParallaxTest(bdg_engine*) {
  const auto& o = edtest_parallax::out;
  bdg::LogInfo("parallax test: relief={} layers={} shadow={} far={} off={} ran={} (grazing mean difference {:.2f})", o.relief, o.layers, o.shadow, o.distant,
               o.off, o.ran, o.layerMean);
  bdg::LogInfo("parallax test: scene pass GPU ms at 1920x1080 High: {:.2f} with parallax, {:.2f} without", o.onMs, o.offMs);
}
BDG_EDITOR_TEST("BDG_PARALLAX_TEST", InjectParallaxTest, ReportParallaxTest)

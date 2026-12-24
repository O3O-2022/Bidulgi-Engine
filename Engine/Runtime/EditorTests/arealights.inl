// GFX-4 area lights and contact shadows (BDG_AREALIGHT_TEST=1, --frames 12). Its own renderer and 1920x1080 target:
//   rect, tube  the formulas against the same emitter integrated with many samples (mean and worst-1% difference of
//               the 8-bit pictures, tone mapping off), for a floor and spheres of three roughnesses
//   contact     the sun's and a lamp's contact shadows darken where things touch and nowhere else
//   off         a scene that asks for no contact shadows is the same picture with the setting on or off
// BDG_AREALIGHT_PNG=<dir> saves the studio picture with area lights and contact shadows, and with point lights instead.
namespace edtest_arealight {
struct Out { int rect = 0, tube = 0, wall = 0, contact = 0, off = 0, ran = 0; double rectMean = -1, tubeMean = -1, wallMean = -1, onMs = -1, offMs = -1, areaMs = -1; int rectFar = 0, tubeFar = 0, wallFar = 0, midLum = 0, endLum = 0; };
Out out;
constexpr int kW = 1920, kH = 1080;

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
  bdg::Material3D& Add(const bdg::Mesh3D* m, glm::vec3 at, bdg::Color color, float rough, float metal = 0, glm::vec3 scale = {1, 1, 1}) {
    bdg::DrawItem3D it;
    it.mesh = m;
    it.model = glm::scale(glm::translate(glm::mat4(1), at), scale);
    it.material.baseColor = color;
    it.material.roughness = rough;
    it.material.metallic = metal;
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
    const char* dir = std::getenv("BDG_AREALIGHT_PNG");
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

bdg::LocalLight3D Rect(glm::vec3 at, glm::vec3 aim, float w, float h, bdg::Color c, float intensity, float roll = 0) {
  bdg::LocalLight3D l;
  l.area = 1;
  l.position = at;
  l.direction = glm::normalize(aim - at);
  const glm::vec3 side = glm::normalize(glm::cross(l.direction, std::fabs(l.direction.y) < 0.99f ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1)));
  l.right = side * std::cos(glm::radians(roll)) + glm::cross(l.direction, side) * std::sin(glm::radians(roll));
  l.width = w;
  l.height = h;
  l.color = c;
  l.intensity = intensity;
  l.range = 30;
  l.spot = true;
  l.outerAngle = 170;
  l.innerAngle = 90;
  return l;
}
bdg::LocalLight3D Tube(glm::vec3 at, glm::vec3 axis, float length, bdg::Color c, float intensity) {
  bdg::LocalLight3D l;
  l.area = 2;
  l.position = at;
  l.right = glm::normalize(axis);
  l.length = length;
  l.radius = 0.04f;
  l.color = c;
  l.intensity = intensity;
  l.range = 30;
  return l;
}

// Mean difference over lit pixels and the difference 99 % of them stay within.
void Compare(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, double& mean, int& p99) {
  std::array<size_t, 256> hist{};
  double sum = 0;
  size_t n = 0;
  for (size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4) {
    if (std::max({a[i], a[i + 1], a[i + 2], b[i], b[i + 1], b[i + 2]}) < 8) continue;
    const int d = std::max({std::abs(a[i] - b[i]), std::abs(a[i + 1] - b[i + 1]), std::abs(a[i + 2] - b[i + 2])});
    ++hist[(size_t)d];
    sum += d;
    ++n;
  }
  mean = n > 10000 ? sum / n : 1000;
  size_t seen = 0;
  for (p99 = 0; p99 < 255 && (seen += hist[(size_t)p99]) < n * 99 / 100; ++p99) {}
}

void Accuracy(bdg::RHI& rhi) {
  Stage s(rhi);
  s.q.dynamicGI = false;
  s.q.toneMap = false;
  s.q.bloom = false;
  s.q.ssr = false;
  s.q.ssao = false;
  s.light.intensity = 0;
  s.light.sky = s.light.ground = {0, 0, 0, 1};
  const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
  const auto* ball = s.Mesh(bdg::MakeSphere(1, 64, 40));
  s.Add(box, {0, -0.25f, 0}, {0.5f, 0.5f, 0.5f, 1}, 0.55f, 0, {14, 0.5f, 10});
  s.Add(ball, {-1.7f, 0.7f, 0}, {0.6f, 0.2f, 0.1f, 1}, 0.3f, 0, glm::vec3(0.7f));
  s.Add(ball, {0, 0.7f, 0}, {0.8f, 0.8f, 0.8f, 1}, 0.45f, 1, glm::vec3(0.7f));
  s.Add(ball, {1.7f, 0.7f, 0}, {0.2f, 0.3f, 0.6f, 1}, 0.8f, 0, glm::vec3(0.7f));
  s.cam.position = {0, 3.2f, 5.4f};
  s.cam.target = {0, 0.3f, 0};
  s.cam.fovY = 46;
  auto compare = [&](bdg::LocalLight3D l, double& mean, int& p99, const char* name) {
    s.light.locals = {l};
    const std::vector<uint8_t> fast = s.Shot(1);
    l.reference = true;
    s.light.locals = {l};
    const std::vector<uint8_t> many = s.Shot(1);
    s.Save(fast, (std::string(name) + "-formula").c_str());
    s.Save(many, (std::string(name) + "-samples").c_str());
    Compare(fast, many, mean, p99);
  };
  compare(Rect({-1.2f, 2.6f, -0.6f}, {0, 0.4f, 0}, 2.2f, 1.2f, {1, 0.9f, 0.75f, 1}, 9, 25), out.rectMean, out.rectFar, "rect");
  compare(Tube({0.3f, 2.0f, -0.9f}, {1, 0.15f, 0.2f}, 3.0f, {0.55f, 0.75f, 1, 1}, 7), out.tubeMean, out.tubeFar, "tube");
  out.rect = out.rectMean < 2.0 && out.rectFar <= 12;
  out.tube = out.tubeMean < 2.0 && out.tubeFar <= 12;
  // a wall close behind an upright tube: brightest beside its middle, and like the many-sample reference
  s.items.clear();
  s.Add(box, {0, 2, -0.2f}, {0.5f, 0.5f, 0.5f, 1}, 0.65f, 0, {10, 6, 0.4f});
  s.cam.position = {0, 2, 5};
  s.cam.target = {0, 2, 0};
  compare(Tube({0, 2, 0.15f}, {0, 1, 0}, 2.6f, {1, 1, 1, 1}, 9), out.wallMean, out.wallFar, "wall");
  s.light.locals = {Tube({0, 2, 0.15f}, {0, 1, 0}, 2.6f, {1, 1, 1, 1}, 9)};
  const std::vector<uint8_t> wall = s.Shot(1);
  auto lum = [&](float y) { // the wall just beside the tube
    const glm::vec4 c = s.cam.Projection((float)kW / kH) * s.cam.View() * glm::vec4(0.12f, y, 0, 1);
    const int px = (int)((c.x / c.w * 0.5f + 0.5f) * kW), py = (int)((0.5f - c.y / c.w * 0.5f) * kH);
    return (int)wall[((size_t)py * kW + px) * 4 + 1];
  };
  out.midLum = lum(2.f);
  out.endLum = std::max(lum(2.95f), lum(1.05f));
  out.wall = out.wallMean < 2.0 && out.wallFar <= 12 && out.midLum >= out.endLum;
}

void Contact(bdg::RHI& rhi) {
  Stage s(rhi);
  s.q.dynamicGI = false;
  const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
  const auto* ball = s.Mesh(bdg::MakeSphere(1, 64, 40));
  s.Add(box, {0, -0.25f, 0}, {0.6f, 0.6f, 0.6f, 1}, 0.8f, 0, {20, 0.5f, 20});
  s.Add(ball, {0, 0.3f, 0}, {0.6f, 0.2f, 0.1f, 1}, 0.6f, 0, glm::vec3(0.3f));
  s.light.toLight = {0.5f, 0.7f, -0.5f};
  s.light.intensity = 3;
  s.light.shadows = false; // the contact shadow alone
  s.light.contactLength = 0.4f;
  s.cam.position = {0, 1.6f, 2.2f};
  s.cam.target = {0, 0.2f, 0};
  auto darker = [&](const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, size_t& up) {
    size_t down = 0;
    up = 0;
    for (size_t i = 0; i + 3 < a.size(); i += 4) {
      down += a[i + 1] - b[i + 1] > 12;
      up += b[i + 1] - a[i + 1] > 12;
    }
    return down;
  };
  const std::vector<uint8_t> plain = s.Shot();
  s.q.contactSteps = 0;
  out.off = darker(plain, s.Shot(), *std::make_unique<size_t>()) == 0;
  s.q.contactSteps = 16;
  s.light.contactShadows = true;
  size_t up = 0;
  const size_t sun = darker(plain, s.Shot(), up);
  const bool sunOk = sun > 1500 && sun < (size_t)kW * kH / 10 && up < 100;
  s.light.contactShadows = false;
  s.light.intensity = 0.2f;
  bdg::LocalLight3D lamp;
  lamp.position = {0.8f, 1.0f, -0.8f};
  lamp.intensity = 4;
  lamp.range = 10;
  s.light.locals = {lamp};
  const std::vector<uint8_t> lit = s.Shot();
  s.light.locals[0].contactShadows = true;
  const size_t local = darker(lit, s.Shot(), up);
  out.contact = sunOk && local > 800 && up < 100;
  if (!out.contact) bdg::LogInfo("arealight test: contact sun {} px, lamp {} px, brighter {}", sun, local, up);
}

// A night studio: a softbox over a lacquered car, two neon tubes on the wall, a few things on the floor. `area` off:
// point lights of the same colour and strength in their places, and no contact shadows.
void Studio(Stage& s, bool area) {
  const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
  const auto* ball = s.Mesh(bdg::MakeSphere(1, 64, 40));
  const auto* tube = s.Mesh(bdg::MakeCylinder(1, 1, 48));
  s.light.intensity = 0;
  s.light.sky = {0.03f, 0.035f, 0.05f, 1};
  s.light.ground = {0.006f, 0.005f, 0.005f, 1};
  s.Add(box, {0, -0.25f, 0}, {0.09f, 0.088f, 0.085f, 1}, 0.22f, 0, {30, 0.5f, 30});
  s.Add(box, {0, 2.5f, -3.6f}, {0.16f, 0.155f, 0.15f, 1}, 0.65f, 0, {20, 6, 0.4f});
  const bdg::Color paint{0.45f, 0.012f, 0.014f, 1};
  for (bdg::Material3D* m : {&s.Add(ball, {0, 0.66f, -0.5f}, paint, 0.45f, 0.7f, {2.1f, 0.44f, 0.98f})}) m->clearCoat = 1;
  for (bdg::Material3D* m : {&s.Add(ball, {-0.25f, 1.0f, -0.5f}, paint, 0.45f, 0.7f, {1.1f, 0.48f, 0.76f})}) m->clearCoat = 1;
  s.Add(ball, {-0.22f, 1.09f, -0.5f}, {0.015f, 0.02f, 0.028f, 1}, 0.06f, 0.6f, {0.9f, 0.37f, 0.8f});
  for (float x : {-1.32f, 1.36f})
    for (float z : {0.36f, -1.36f}) {
      s.Add(tube, {x, 0.39f, z - 0.15f}, {0.012f, 0.012f, 0.013f, 1}, 0.7f, 0, {0.39f, 0.3f, 0.39f});
      glm::mat4& m = s.items.back().model;
      m = glm::translate(glm::mat4(1), glm::vec3(x, 0.39f, z - 0.15f)) * glm::rotate(glm::mat4(1), 1.5707963f, glm::vec3(1, 0, 0)) *
          glm::scale(glm::mat4(1), glm::vec3(0.39f, 0.3f, 0.39f));
    }
  s.Add(ball, {-2.9f, 0.34f, 1.1f}, {0.85f, 0.84f, 0.8f, 1}, 0.28f, 1, glm::vec3(0.34f));
  s.Add(ball, {-2.25f, 0.2f, 1.75f}, {0.05f, 0.25f, 0.5f, 1}, 0.4f, 0, glm::vec3(0.2f));
  s.Add(box, {2.9f, 0.35f, 0.9f}, {0.55f, 0.5f, 0.4f, 1}, 0.55f, 0, {0.7f, 0.7f, 0.7f});
  s.Add(box, {2.75f, 0.9f, 0.95f}, {0.12f, 0.35f, 0.18f, 1}, 0.55f, 0, {0.4f, 0.4f, 0.4f});
  // the emitters themselves
  auto glow = [&](glm::vec3 at, glm::vec3 size, bdg::Color c, float strength) {
    s.Add(box, at, {0, 0, 0, 1}, 1, 0, size).emissive = {c.r * strength, c.g * strength, c.b * strength, 1};
  };
  const bdg::Color warm{1, 0.88f, 0.72f, 1}, cyan{0.08f, 0.75f, 1, 1}, pink{1, 0.08f, 0.45f, 1};
  glow({-2.6f, 2.0f, -3.36f}, {0.07f, 2.6f, 0.07f}, cyan, 4);
  glow({2.6f, 2.0f, -3.36f}, {0.07f, 2.6f, 0.07f}, pink, 4);
  std::vector<bdg::LocalLight3D> lights{Rect({0.2f, 3.1f, 1.2f}, {0, 0.5f, -0.5f}, 3.0f, 1.0f, warm, 30),
                                        Tube({-2.6f, 2.0f, -3.25f}, {0, 1, 0}, 2.6f, cyan, 9), Tube({2.6f, 2.0f, -3.25f}, {0, 1, 0}, 2.6f, pink, 9)};
  for (bdg::LocalLight3D& l : lights) {
    l.contactShadows = area && l.area == 1;
    l.castShadows = l.area == 1; // the key light has shadows in both pictures
    if (!area) l.area = 0, l.spot = false;
  }
  s.light.locals = lights;
  s.cam.position = {0.4f, 2.5f, 6.4f};
  s.cam.target = {0, 0.8f, -0.4f};
  s.cam.fovY = 50;
}

void Run(bdg::RHI& rhi) {
  Accuracy(rhi);
  Contact(rhi);
  {
    Stage on(rhi), off(rhi);
    Studio(on, true);
    Studio(off, false);
    on.Save(on.Shot(), "studio-on");
    off.Save(off.Shot(), "studio-off");
    out.onMs = on.SceneMs();
    out.offMs = off.SceneMs();
    on.q.contactSteps = 0; // the area lights alone
    out.areaMs = on.SceneMs();
  }
  out.ran = 1;
}
} // namespace edtest_arealight

void InjectAreaLightTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_arealight::Run(e->rhi);
}
void ReportAreaLightTest(bdg_engine*) {
  const auto& o = edtest_arealight::out;
  bdg::LogInfo("arealight test: rect={} tube={} wall={} contact={} off={} ran={} (rect mean {:.2f} p99 {}, tube mean {:.2f} p99 {}, wall mean {:.2f} p99 {} middle {} end {})",
               o.rect, o.tube, o.wall, o.contact, o.off, o.ran, o.rectMean, o.rectFar, o.tubeMean, o.tubeFar, o.wallMean, o.wallFar, o.midLum, o.endLum);
  bdg::LogInfo("arealight test: scene pass GPU ms at 1920x1080 High: {:.2f} with area lights and contact shadows, {:.2f} area lights alone, {:.2f} point lights",
               o.onMs, o.areaMs, o.offMs);
}
BDG_EDITOR_TEST("BDG_AREALIGHT_TEST", InjectAreaLightTest, ReportAreaLightTest)

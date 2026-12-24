// GFX-3 material kinds (BDG_MATKIND_TEST=1, --frames 12). Its own renderer and 1920x1080 target, High quality:
//   each     clear coat, skin, sheen and anisotropy each change their object
//   furnace  under a white sky alone (tone mapping off) no kind returns more light than comes in
//   graph    a graph that sets every kind compiles on the GPU, and a sphere drawn with it matches the same values on a
//            standard material
// BDG_MATKIND_PNG=<dir> saves the scene with the kinds and without them. The report gives the scene pass GPU ms.
namespace edtest_matkinds {
struct Out { int each = 0, furnace = 0, graph = 0, ran = 0; double onMs = -1, offMs = -1; int worst = 0; };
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
    q.dynamicGI = false; // sweeps are sized by measured time: two renders of one scene would differ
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
  size_t Add(const bdg::Mesh3D* m, glm::vec3 at, bdg::Color color, float rough, float metal = 0, glm::vec3 scale = {1, 1, 1}, glm::vec3 turn = {0, 0, 0}) {
    bdg::DrawItem3D it;
    it.mesh = m;
    it.model = glm::translate(glm::mat4(1), at) * glm::mat4_cast(glm::quat(glm::radians(turn))) * glm::scale(glm::mat4(1), scale);
    it.material.baseColor = color;
    it.material.roughness = rough;
    it.material.metallic = metal;
    items.push_back(it);
    return items.size() - 1;
  }
  std::vector<uint8_t> Shot(int frames = 3) {
    for (int i = 0; i < frames; ++i) r.Render(rt, kW, kH, cam, light, items, {0, 0, 0, 1}, nullptr, &q);
    int32_t w = 0, h = 0;
    std::vector<uint8_t> px;
    rhi.ReadRenderTarget(rt, w, h, px);
    return px;
  }
  void Save(const std::vector<uint8_t>& px, const char* name) {
    const char* dir = std::getenv("BDG_MATKIND_PNG");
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

size_t Different(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int by) {
  size_t n = 0;
  for (size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4)
    n += std::abs(a[i] - b[i]) > by || std::abs(a[i + 1] - b[i + 1]) > by || std::abs(a[i + 2] - b[i + 2]) > by;
  return n;
}

// A showroom: a car in lacquered paint, a head for skin, velvet, and brushed metal. `kinds` off: the same colours and
// roughness without the four effects.
void Showroom(Stage& s, bool kinds) {
  const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
  const auto* ball = s.Mesh(bdg::MakeSphere(1, 64, 40));
  const auto* tube = s.Mesh(bdg::MakeCylinder(1, 1, 48));
  s.light.toLight = {-0.85f, 0.48f, 0.22f}; // from the side: shows where light wraps round the head
  s.light.color = {1, 0.94f, 0.86f, 1};
  s.light.intensity = 3;
  s.light.shadows = true;
  s.light.shadowDistance = 30;
  s.light.background.draw = true;
  s.light.background.zenith = {0.12f, 0.22f, 0.5f, 1};
  s.light.background.horizon = {0.75f, 0.74f, 0.72f, 1};
  s.light.background.ground = {0.10f, 0.09f, 0.08f, 1};
  s.Add(box, {0, -0.25f, 0}, {0.13f, 0.12f, 0.115f, 1}, 0.35f, 0, {40, 0.5f, 40});
  s.Add(box, {0, 2.2f, -5.5f}, {0.32f, 0.30f, 0.27f, 1}, 0.9f, 0, {22, 5, 0.4f});

  // the car: metallic paint with a rough base under a sharp coat
  const bdg::Color paint{0.42f, 0.008f, 0.012f, 1};
  auto coat = [&](size_t i) {
    if (kinds) s.items[i].material.clearCoat = 1, s.items[i].material.clearCoatRoughness = 0.05f;
  };
  coat(s.Add(ball, {0, 0.72f, -0.6f}, paint, 0.5f, 0.75f, {2.3f, 0.48f, 1.05f}));  // body
  coat(s.Add(ball, {-0.25f, 1.08f, -0.6f}, paint, 0.5f, 0.75f, {1.2f, 0.52f, 0.82f})); // cabin
  coat(s.Add(ball, {1.55f, 0.7f, -0.6f}, paint, 0.5f, 0.75f, {0.95f, 0.36f, 0.98f}));  // nose
  s.Add(ball, {-0.22f, 1.17f, -0.6f}, {0.015f, 0.02f, 0.028f, 1}, 0.04f, 0.6f, {0.98f, 0.40f, 0.86f}); // windows
  for (float x : {-1.45f, 1.5f})
    for (float z : {0.32f, -1.52f}) {
      s.Add(tube, {x, 0.42f, z - 0.16f}, {0.012f, 0.012f, 0.013f, 1}, 0.75f, 0, {0.42f, 0.32f, 0.42f}, {90, 0, 0});
      const size_t hub = s.Add(tube, {x, 0.42f, z > 0 ? z + 0.01f : z - 0.20f}, {0.72f, 0.72f, 0.74f, 1}, 0.32f, 1, {0.22f, 0.19f, 0.22f}, {90, 0, 0});
      if (kinds) s.items[hub].material.anisotropy = 0.85f;
    }

  // skin: a head and neck
  const bdg::Color skin{0.55f, 0.27f, 0.17f, 1};
  for (size_t i : {s.Add(ball, {-3.55f, 1.62f, 0.9f}, skin, 0.48f, 0, {0.5f, 0.64f, 0.54f}),
                   s.Add(tube, {-3.55f, 0.75f, 0.9f}, skin, 0.52f, 0, {0.22f, 0.45f, 0.22f}),
                   s.Add(ball, {-3.55f, 1.55f, 1.42f}, skin, 0.45f, 0, {0.09f, 0.14f, 0.12f}),
                   s.Add(ball, {-4.02f, 1.62f, 0.88f}, skin, 0.5f, 0, {0.07f, 0.17f, 0.11f})})
    if (kinds) s.items[i].material.subsurface = 0.9f;
  s.Add(box, {-3.55f, 0.38f, 0.9f}, {0.05f, 0.05f, 0.055f, 1}, 0.6f, 0, {1.0f, 0.76f, 0.8f});

  // cloth: a velvet cushion and pouf
  const bdg::Color velvet{0.015f, 0.035f, 0.16f, 1};
  for (size_t i : {s.Add(ball, {3.55f, 0.55f, 0.9f}, velvet, 0.95f, 0, {0.82f, 0.55f, 0.82f}),
                   s.Add(ball, {3.5f, 1.35f, 0.8f}, velvet, 0.95f, 0, {0.62f, 0.32f, 0.5f}, {0, 20, 18})})
    if (kinds) {
      s.items[i].material.sheen = 1;
      s.items[i].material.sheenColor = {0.35f, 0.45f, 0.95f, 1};
      s.items[i].material.sheenRoughness = 0.45f;
    }

  // brushed steel: two pots and a ball
  const bdg::Color steel{0.6f, 0.58f, 0.55f, 1};
  const size_t a = s.Add(tube, {-1.25f, 0, 2.35f}, steel, 0.36f, 1, {0.48f, 0.8f, 0.48f}),
               b = s.Add(ball, {0.2f, 0.52f, 2.55f}, steel, 0.36f, 1, {0.52f, 0.52f, 0.52f}),
               c = s.Add(tube, {1.6f, 0, 2.3f}, {0.72f, 0.45f, 0.2f, 1}, 0.34f, 1, {0.4f, 1.05f, 0.4f});
  if (kinds)
    {
    for (size_t i : {a, b, c}) s.items[i].material.anisotropy = 0.82f;
    for (size_t i : {a, c}) s.items[i].material.anisotropyAngle = 90; // the pots are brushed round, the ball along
  }

  s.cam.position = {0.3f, 3.3f, 8.2f};
  s.cam.target = {0, 0.75f, 0};
  s.cam.fovY = 46;
}

// Brightest channel a sphere of `m` returns under a white sky of radiance 0.5, and the mean of its pixels.
void SetFurnace(Stage& s) {
  s.q.toneMap = false;
  s.q.bloom = false;
  s.q.ssr = false;
  s.q.ssao = false;
  s.light.intensity = 0;
  s.light.background.draw = true;
  s.light.background.zenith = s.light.background.horizon = s.light.background.ground = {0.5f, 0.5f, 0.5f, 1};
  s.light.background.sunSize = 0;
  s.Add(s.Mesh(bdg::MakeSphere(1, 64, 40)), {0, 0, 0}, {1, 1, 1, 1}, 0.5f);
  s.cam.position = {0, 0, 3};
  s.cam.target = {0, 0, 0};
}
std::pair<int, double> Furnace(Stage& s, const bdg::Material3D& m) {
  s.items[0].material = m;
  const std::vector<uint8_t> px = s.Shot(1);
  int worst = 0;
  double sum = 0;
  size_t n = 0;
  float cx = 0, cy = 0;
  bdg::ProjectToPixel(s.cam, kW, kH, {0, 0, 0}, cx, cy);
  for (int y = (int)cy - 300; y <= (int)cy + 300; ++y)
    for (int x = (int)cx - 300; x <= (int)cx + 300; ++x) {
      if ((x - cx) * (x - cx) + (y - cy) * (y - cy) > 300.f * 300.f) continue;
      const size_t k = ((size_t)y * kW + x) * 4;
      worst = std::max({worst, (int)px[k], (int)px[k + 1], (int)px[k + 2]});
      sum += (px[k] + px[k + 1] + px[k + 2]) / 3.0;
      ++n;
    }
  return {worst, n ? sum / n : 0};
}

void Run(bdg::RHI& rhi) {
  { // the pictures and their cost
    Stage off(rhi), on(rhi);
    Showroom(off, false);
    Showroom(on, true);
    const std::vector<uint8_t> a = off.Shot(), b = on.Shot();
    off.Save(a, "materials-off");
    on.Save(b, "materials-on");
    out.onMs = on.SceneMs();
    out.offMs = off.SceneMs();
  }
  { // each kind alone changes the sphere it is on
    int changed = 0;
    for (int k = 0; k < 4; ++k) {
      Stage s(rhi);
      s.light.background.draw = true;
      s.light.toLight = {0.6f, 0.5f, 0.6f};
      const size_t i = s.Add(s.Mesh(bdg::MakeSphere(1, 64, 40)), {0, 0, 0}, {0.3f, 0.1f, 0.05f, 1}, 0.45f);
      s.cam.position = {0, 0, 3};
      s.cam.target = {0, 0, 0};
      const std::vector<uint8_t> before = s.Shot();
      bdg::Material3D& m = s.items[i].material;
      if (k == 0) m.clearCoat = 1;
      if (k == 1) m.subsurface = 1;
      if (k == 2) m.sheen = 1;
      if (k == 3) m.anisotropy = 0.9f;
      changed += Different(before, s.Shot(), 4) > 3000;
    }
    out.each = changed == 4;
  }
  { // white furnace
    bool kept = true;
    Stage furnace(rhi);
    SetFurnace(furnace);
    for (float rough : {0.1f, 0.5f, 1.f})
      for (float metal : {0.f, 1.f}) {
        bdg::Material3D plain;
        plain.baseColor = {1, 1, 1, 1};
        plain.roughness = rough;
        plain.metallic = metal;
        const auto base = Furnace(furnace, plain);
        for (int k = 0; k < 5; ++k) {
          bdg::Material3D m = plain;
          if (k == 0 || k == 4) m.clearCoat = 1;
          if (k == 1 || k == 4) m.subsurface = 1;
          if (k == 2 || k == 4) m.sheen = 1, m.sheenRoughness = k == 2 ? 0.4f : 1.f;
          if (k == 3 || k == 4) m.anisotropy = 0.9f;
          const auto got = Furnace(furnace, m);
          // 0.5 linear is 188 on screen; 192 leaves room for rounding and the standard surface's own 4 % specular
          const bool ok = got.first <= std::max(base.first + 2, 192) && got.second <= std::max(base.second + 1.5, 190.0);
          if (!ok) bdg::LogInfo("matkind test: rough {} metal {} kind {}: max {} mean {:.1f} (plain {} {:.1f})", rough, metal, k, got.first, got.second, base.first, base.second);
          kept = kept && ok;
          out.worst = std::max(out.worst, got.first);
        }
      }
    out.furnace = kept;
  }
  { // a graph that sets every kind
    const char* text =
        "{\"material\":\"M_K\",\"domain\":\"surface\",\"shading\":\"lit\"}\n"
        "{\"out\":\"BaseColor\",\"from\":[0.3,0.1,0.05]}\n{\"out\":\"Roughness\",\"from\":\"0.45\"}\n"
        "{\"out\":\"ClearCoat\",\"from\":\"0.8\"}\n{\"out\":\"ClearCoatRoughness\",\"from\":\"0.1\"}\n{\"out\":\"Subsurface\",\"from\":\"0.5\"}\n"
        "{\"out\":\"SubsurfaceColor\",\"from\":[1,0.4,0.2]}\n{\"out\":\"Sheen\",\"from\":\"0.6\"}\n{\"out\":\"SheenColor\",\"from\":[0.4,0.5,1]}\n"
        "{\"out\":\"SheenRoughness\",\"from\":\"0.5\"}\n{\"out\":\"Anisotropy\",\"from\":\"0.7\"}\n{\"out\":\"AnisotropyAngle\",\"from\":\"40\"}\n";
    bdg::MatGraph g;
    std::string err, log;
    bdg::ParseMatGraph(text, g, &err);
    const auto compiled = std::make_shared<bdg::MatCompiled>(bdg::CompileMatGraph(g));
    for (const bdg::MatCompileError& er : compiled->errors) bdg::LogInfo("matkind test: graph: {} {}", er.node, er.message);
    Stage s(rhi);
    const bool built = compiled->ok && s.r.CompileSurface(compiled->surfaceFn, &log);
    s.light.background.draw = true;
    s.light.toLight = {0.6f, 0.5f, 0.6f};
    const size_t i = s.Add(s.Mesh(bdg::MakeSphere(1, 64, 40)), {0, 0, 0}, {0.3f, 0.1f, 0.05f, 1}, 0.45f);
    s.cam.position = {0, 0, 3};
    s.cam.target = {0, 0, 0};
    bdg::Material3D& m = s.items[i].material;
    m.clearCoat = 0.8f, m.clearCoatRoughness = 0.1f, m.subsurface = 0.5f, m.subsurfaceColor = {1, 0.4f, 0.2f, 1};
    m.sheen = 0.6f, m.sheenColor = {0.4f, 0.5f, 1, 1}, m.sheenRoughness = 0.5f, m.anisotropy = 0.7f, m.anisotropyAngle = 40;
    const std::vector<uint8_t> standard = s.Shot();
    m = bdg::Material3D{};
    m.graph = compiled;
    const std::vector<uint8_t> graphed = s.Shot(8); // its pipeline is built a frame later
    s.Save(standard, "graph-standard");
    s.Save(graphed, "graph-graphed");
    out.graph = built && s.r.Stats().graphMaterials == 1 && Different(standard, graphed, 8) < 2000;
    if (!out.graph) bdg::LogInfo("matkind test: graph built={} materials={} differs={} {}", built, s.r.Stats().graphMaterials, Different(standard, graphed, 8), log);
  }
  out.ran = 1;
}
} // namespace edtest_matkinds

void InjectMatKindTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_matkinds::Run(e->rhi);
}
void ReportMatKindTest(bdg_engine*) {
  const auto& o = edtest_matkinds::out;
  bdg::LogInfo("matkind test: each={} furnace={} graph={} ran={} (brightest {})", o.each, o.furnace, o.graph, o.ran, o.worst);
  bdg::LogInfo("matkind test: scene pass GPU ms at 1920x1080 High: {:.2f} with the kinds, {:.2f} without", o.onMs, o.offMs);
}
BDG_EDITOR_TEST("BDG_MATKIND_TEST", InjectMatKindTest, ReportMatKindTest)

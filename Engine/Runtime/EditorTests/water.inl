// GFX-2 water (BDG_WATER_TEST=1, --frames 400). Its own renderer and 1920x1080 target, High quality:
//   off      a scene without water is the same picture with the water setting on or off
//   waves    the surface moves with time and repeats for the same time
//   refract  a red slab just under the surface shows through, a deep one does not
//   reflect  a magenta post standing in the water shows in it
//   foam     the shore foam changes the picture along the beach
//   under    a camera below the surface sees blue water
//   tiers    the Low tier's flat sheet draws too and differs from the full look
//   float    in play mode a box in the water settles at the surface, one beside it falls past
// BDG_WATER_PNG=<dir> saves the lake and sea pictures (full, Low tier's sheet, no water). The report gives GPU ms.
namespace edtest_water {
struct Out { int off = 0, waves = 0, refract = 0, reflect = 0, foam = 0, under = 0, tiers = 0, floats = 0, ran = 0; double lakeMs = -1, seaMs = -1, lakeAll = 0, seaAll = 0, boxY = 0, dryY = 0; };
Out out;
constexpr int kW = 1920, kH = 1080;

float Smooth(float a, float b, float x) {
  const float t = std::clamp((x - a) / (b - a), 0.f, 1.f);
  return t * t * (3 - 2 * t);
}
float Wobble(float x, float z) { return std::sin(x * 0.31f + z * 0.17f) * 0.6f + std::sin(z * 0.53f - x * 0.23f) * 0.4f + std::sin((x + z) * 1.3f) * 0.08f; }
float LakeGround(float x, float z) { // a bowl with a small island
  const float r = std::sqrt(x * x * 0.7f + z * z) + Wobble(x, z) * 1.6f;
  float h = -3.2f + 4.4f * Smooth(7, 17, r) + 3.5f * Smooth(24, 45, r) * (1 + 0.35f * Wobble(x * 0.4f, z * 0.4f));
  const float ix = x - 4, iz = z + 3;
  return std::max(h, 1.0f - 0.55f * std::sqrt(ix * ix + iz * iz) + Wobble(x * 3, z * 3) * 0.12f);
}
float SeaGround(float x, float z) { // a beach that runs down into the sea (toward -z)
  return std::clamp((z - 3.f + Wobble(x * 0.7f, z * 0.7f) * 2.2f) * 0.17f, -8.f, 4.f) + Wobble(x * 2.1f, z * 2.1f) * 0.06f;
}
// The ground's triangles whose middle height lies in [lo, hi).
bdg::MeshData Ground(float (*h)(float, float), float size, int n, float lo, float hi) {
  bdg::MeshData m;
  const float step = size / n;
  auto vertex = [&](int i, int j) {
    const float x = -size / 2 + i * step, z = -size / 2 + j * step;
    const glm::vec3 nr = glm::normalize(glm::vec3(h(x - 0.1f, z) - h(x + 0.1f, z), 0.2f, h(x, z - 0.1f) - h(x, z + 0.1f)));
    return bdg::Vertex3D{x, h(x, z), z, nr.x, nr.y, nr.z, x * 0.25f, z * 0.25f};
  };
  for (int j = 0; j < n; ++j)
    for (int i = 0; i < n; ++i) {
      const bdg::Vertex3D q[4] = {vertex(i, j), vertex(i, j + 1), vertex(i + 1, j + 1), vertex(i + 1, j)};
      for (const auto& t : {std::array<int, 3>{0, 1, 2}, std::array<int, 3>{0, 2, 3}}) {
        const float mid = (q[t[0]].py + q[t[1]].py + q[t[2]].py) / 3;
        if (mid < lo || mid >= hi) continue;
        for (int k : t) {
          m.indices.push_back((uint32_t)m.vertices.size());
          m.vertices.push_back(q[k]);
        }
      }
    }
  return m;
}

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
    light.toLight = {0.45f, 0.62f, -0.64f};
    light.color = {1, 0.93f, 0.82f, 1};
    light.intensity = 2.8f;
    light.shadows = true;
    light.shadowDistance = 70;
    light.background.draw = true;
    light.background.zenith = {0.10f, 0.24f, 0.62f, 1};
    light.background.horizon = {0.62f, 0.72f, 0.86f, 1};
    light.background.ground = {0.18f, 0.16f, 0.12f, 1};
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
  bdg::DrawItem3D& Add(const bdg::Mesh3D* m, glm::vec3 at, bdg::Color color, glm::vec3 scale = {1, 1, 1}, float rough = 0.85f) {
    bdg::DrawItem3D it;
    it.mesh = m;
    it.model = glm::scale(glm::translate(glm::mat4(1), at), scale);
    it.material.baseColor = color;
    it.material.roughness = rough;
    items.push_back(it);
    return items.back();
  }
  std::vector<uint8_t> Shot(int frames = 3) { // reflections march against the frame before
    for (int i = 0; i < frames; ++i) r.Render(rt, kW, kH, cam, light, items, {0, 0, 0, 1}, nullptr, &q);
    int32_t w = 0, h = 0;
    std::vector<uint8_t> px;
    rhi.ReadRenderTarget(rt, w, h, px);
    return px;
  }
  void Save(const std::vector<uint8_t>& px, const char* name) {
    const char* dir = std::getenv("BDG_WATER_PNG");
    if (!dir) return;
    std::vector<uint8_t> png;
    bdg::EncodePNG(kW, kH, px.data(), true, png);
    std::ofstream(std::string(dir) + "/" + name + ".png", std::ios::binary).write((const char*)png.data(), (std::streamsize)png.size());
  }
  // GPU time of the water pass and of the whole frame, in ms (medians over finished frames).
  void Time(double& water, double& all) {
    std::vector<double> w, t;
    for (int i = 0; i < 16; ++i) {
      Shot(1);
      double sw = 0, st = 0;
      for (const auto& p : r.Stats().passes) {
        st += p.ms;
        if (std::string_view(p.name) == "water") sw += p.ms;
      }
      if (i >= 6 && st > 0) w.push_back(sw), t.push_back(st);
    }
    std::sort(w.begin(), w.end());
    std::sort(t.begin(), t.end());
    if (!w.empty()) water = w[w.size() / 2], all = t[t.size() / 2];
  }
};

void Trees(Stage& s, const bdg::Mesh3D* trunk, const bdg::Mesh3D* cone, const bdg::Mesh3D* ball, float (*h)(float, float), float inner, float outer, int count) {
  uint32_t seed = 7;
  auto rnd = [&] { return (float)((seed = seed * 1664525u + 1013904223u) >> 8) / 16777216.f; };
  for (int i = 0; i < count; ++i) {
    const float a = rnd() * 6.2831853f, d = inner + (outer - inner) * rnd(), x = std::cos(a) * d, z = std::sin(a) * d, y = h(x, z), k = 0.6f + rnd() * 0.9f;
    if (y < 0.35f) continue;
    if (i % 5 == 0) {
      s.Add(ball, {x, y + 0.1f, z}, {0.14f, 0.13f, 0.12f, 1}, glm::vec3(k, k * 0.65f, k * 0.9f));
      continue;
    }
    s.Add(trunk, {x, y - 0.1f, z}, {0.09f, 0.045f, 0.02f, 1}, glm::vec3(k));
    s.Add(cone, {x, y + 0.7f * k, z}, {0.015f + 0.02f * rnd(), 0.09f + 0.05f * rnd(), 0.025f, 1}, glm::vec3(k));
    s.Add(cone, {x, y + 1.5f * k, z}, {0.02f, 0.11f + 0.05f * rnd(), 0.03f, 1}, glm::vec3(k * 0.75f));
  }
}

bdg::WaterSurface3D Lake() {
  bdg::WaterSurface3D w;
  w.size = {60, 60};
  w.depth = 4;
  w.waveHeight = 0.07f;
  w.waveLength = 3.5f;
  w.shallow = {0.08f, 0.30f, 0.26f, 1};
  w.deep = {0.006f, 0.035f, 0.040f, 1};
  w.clarity = 3.2f;
  w.foam = 0.18f;
  w.roughness = 0.05f;
  w.time = 2.3f;
  return w;
}
bdg::WaterSurface3D Sea() {
  bdg::WaterSurface3D w;
  w.center = {0, 0, -190};
  w.size = {440, 400};
  w.depth = 12;
  w.waveHeight = 0.75f;
  w.waveLength = 17;
  w.direction = 100;
  w.shallow = {0.07f, 0.42f, 0.42f, 1};
  w.deep = {0.003f, 0.035f, 0.085f, 1};
  w.clarity = 3.5f;
  w.foam = 0.6f;
  w.roughness = 0.09f;
  w.time = 4.1f;
  return w;
}

void BuildLake(Stage& s) {
  s.Add(s.Mesh(Ground(LakeGround, 110, 260, -99, 0.45f)), {0, 0, 0}, {0.36f, 0.27f, 0.15f, 1});
  s.Add(s.Mesh(Ground(LakeGround, 110, 260, 0.45f, 99)), {0, 0, 0}, {0.07f, 0.16f, 0.035f, 1});
  const auto* trunk = s.Mesh(bdg::MakeCylinder(0.14f, 1.1f));
  const auto* cone = s.Mesh(bdg::MakeCone(0.75f, 1.7f));
  const auto* ball = s.Mesh(bdg::MakeSphere(0.8f, 24, 12));
  const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
  Trees(s, trunk, cone, ball, LakeGround, 14, 48, 420);
  Trees(s, trunk, cone, ball, +[](float x, float z) { return LakeGround(x + 4, z - 3); }, 0.2f, 1.5f, 7);
  for (auto& it : s.items) // the island's trees were placed around the origin: move them onto the island
    if (&it >= s.items.data() + s.items.size() - 21 && std::abs(it.model[3].x) < 1.6f && std::abs(it.model[3].z) < 1.6f)
      it.model = glm::translate(glm::mat4(1), glm::vec3(4, 0, -3)) * it.model;
  for (int i = 0; i < 9; ++i) // jetty planks and posts
    s.Add(box, {-6.5f + i * 0.04f, 0.32f, 11.5f - i * 0.75f}, {0.22f, 0.12f, 0.055f, 1}, {1.6f, 0.1f, 0.68f}, 0.7f);
  for (int i = 0; i < 5; ++i)
    for (float side : {-0.75f, 0.75f}) s.Add(box, {-6.45f + side + i * 0.08f, -0.6f, 11.4f - i * 1.5f}, {0.10f, 0.055f, 0.025f, 1}, {0.14f, 2.0f, 0.14f});
  s.Add(ball, {-1.5f, 0.05f, 6.5f}, {0.75f, 0.03f, 0.02f, 1}, glm::vec3(0.45f), 0.35f); // a floating ball
  s.Add(ball, {1.8f, -0.75f, 8.2f}, {0.85f, 0.45f, 0.03f, 1}, glm::vec3(0.4f), 0.4f);   // one on the bottom
  s.cam.position = {-2.5f, 3.6f, 17.5f};
  s.cam.target = {0.5f, -0.2f, 1.5f};
  s.cam.fovY = 52;
}
void BuildSea(Stage& s) {
  s.Add(s.Mesh(Ground(SeaGround, 160, 320, -99, 1.6f)), {0, 0, 0}, {0.55f, 0.43f, 0.24f, 1});
  s.Add(s.Mesh(Ground(SeaGround, 160, 320, 1.6f, 99)), {0, 0, 0}, {0.10f, 0.17f, 0.04f, 1});
  const auto* ball = s.Mesh(bdg::MakeSphere(1, 32, 16));
  const auto* tower = s.Mesh(bdg::MakeCylinder(1, 1, 32));
  const auto* cap = s.Mesh(bdg::MakeCone(1, 1, 32));
  const glm::vec3 rock(-11, -0.4f, -26);
  s.Add(ball, rock, {0.07f, 0.065f, 0.06f, 1}, {5.5f, 2.2f, 4.2f});
  s.Add(ball, rock + glm::vec3(4.5f, -0.5f, 2), {0.08f, 0.07f, 0.065f, 1}, {2.4f, 1.4f, 2.1f});
  s.Add(ball, {6, -0.5f, -3}, {0.09f, 0.08f, 0.07f, 1}, {1.4f, 1.0f, 1.2f});
  s.Add(ball, {8, -0.35f, -1.5f}, {0.09f, 0.08f, 0.07f, 1}, {0.8f, 0.7f, 0.9f});
  float y = 1.4f;
  for (int i = 0; i < 5; ++i, y += 1.5f) // lighthouse: red and white bands
    s.Add(tower, rock + glm::vec3(-0.5f, y, 0), i % 2 ? bdg::Color{0.55f, 0.02f, 0.015f, 1} : bdg::Color{0.78f, 0.76f, 0.72f, 1}, {1.25f - i * 0.1f, 1.5f, 1.25f - i * 0.1f}, 0.55f);
  s.Add(tower, rock + glm::vec3(-0.5f, y, 0), {0.9f, 0.75f, 0.35f, 1}, {0.6f, 0.8f, 0.6f}).material.emissive = {2.5f, 1.8f, 0.7f, 1};
  s.Add(cap, rock + glm::vec3(-0.5f, y + 0.8f, 0), {0.5f, 0.02f, 0.015f, 1}, {0.95f, 0.9f, 0.95f}, 0.5f);
  s.Add(ball, {3.5f, 0.1f, -11}, {0.75f, 0.03f, 0.02f, 1}, glm::vec3(0.5f), 0.35f); // buoy
  s.cam.position = {3, 4.6f, 14};
  s.cam.target = {-4.5f, 0.2f, -14};
  s.cam.fovY = 55;
}

size_t Different(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int by = 6) {
  size_t n = 0;
  for (size_t i = 0; i + 3 < a.size() && i + 3 < b.size(); i += 4)
    n += std::abs(a[i] - b[i]) > by || std::abs(a[i + 1] - b[i + 1]) > by || std::abs(a[i + 2] - b[i + 2]) > by;
  return n;
}
// Mean colour of a 9x9 patch where world point `p` shows (black when it is off screen).
glm::vec3 At(const std::vector<uint8_t>& px, const bdg::Camera3D& cam, glm::vec3 p) {
  float x = 0, y = 0;
  if (!bdg::ProjectToPixel(cam, kW, kH, p, x, y)) return glm::vec3(0);
  const int cx = std::clamp((int)x, 4, kW - 5), cy = std::clamp((int)y, 4, kH - 5);
  glm::vec3 sum(0);
  for (int j = -4; j <= 4; ++j)
    for (int i = -4; i <= 4; ++i) {
      const size_t k = ((size_t)(cy + j) * kW + (cx + i)) * 4;
      sum += glm::vec3(px[k], px[k + 1], px[k + 2]);
    }
  return sum / 81.f;
}

void Pictures(bdg::RHI& rhi) {
  { // a scene without water: two fresh renderers, with the setting on and off
    std::vector<uint8_t> px[2];
    for (int i = 0; i < 2; ++i) {
      Stage s(rhi);
      BuildLake(s);
      s.q.water = i == 0;
      s.q.dynamicGI = false; // its sweeps are sized by measured time, so two runs never trace the same rays
      px[i] = s.Shot();
    }
    // Two renderers with the same settings already differ in some hundred pixels of this scene (coinciding surfaces
    // among the trees), so this allows 0.1%; the code reads the setting only when a scene has water.
    const size_t changed = Different(px[0], px[1], 0);
    out.off = changed < (size_t)kW * kH / 1000;
    bdg::LogInfo("water test: without water the setting changes {} pixels", changed);
  }
  { // the two example pictures and their cost
    Stage s(rhi);
    BuildLake(s);
    const std::vector<uint8_t> bare = s.Shot();
    s.light.waters = {Lake()};
    const std::vector<uint8_t> full = s.Shot();
    s.Save(full, "lake-on");
    s.Save(bare, "lake-off");
    s.q.water = false;
    const std::vector<uint8_t> sheet = s.Shot();
    s.Save(sheet, "lake-low");
    out.tiers = Different(sheet, bare) > 100000 && Different(sheet, full) > 100000;
    s.q.water = true;
    s.Time(out.lakeMs, out.lakeAll);
    s.q.dynamicGI = false; // it refines by measured time, so the same water would not give the same picture on a busy PC
    s.light.waters[0].time = 2.3f;
    const std::vector<uint8_t> first = s.Shot();
    s.light.waters[0].time = 2.9f;
    const std::vector<uint8_t> later = s.Shot();
    s.light.waters[0].time = 2.3f;
    const std::vector<uint8_t> again = s.Shot();
    s.q.dynamicGI = true;
    const size_t moved = Different(later, first), same = Different(again, first);
    out.waves = moved > 20000 && same < 2000;
    if (!out.waves) bdg::LogInfo("water test: waves moved {} pixels, the same time again differs in {}", moved, same);
  }
  {
    Stage s(rhi);
    BuildSea(s);
    const std::vector<uint8_t> bare = s.Shot();
    s.light.waters = {Sea()};
    const std::vector<uint8_t> full = s.Shot();
    s.Save(full, "sea-on");
    s.Save(bare, "sea-off");
    s.Time(out.seaMs, out.seaAll);
    s.light.waters[0].foam = 0;
    const std::vector<uint8_t> noFoam = s.Shot();
    out.foam = Different(noFoam, full, 12) > 3000;
  }
  { // a plain basin: slabs under the surface, a post standing in it, and the view from below
    Stage s(rhi);
    const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
    s.Add(box, {0, -8, 0}, {0.25f, 0.2f, 0.12f, 1}, {60, 0.2f, 60});
    s.Add(box, {-3, -0.6f, 0}, {0.8f, 0.01f, 0.01f, 1}, {3, 0.2f, 3});
    s.Add(box, {3, -7.6f, 0}, {0.8f, 0.01f, 0.01f, 1}, {3, 0.2f, 3});
    bdg::DrawItem3D& post = s.Add(box, {0, 1.5f, -6}, {0.8f, 0.02f, 0.7f, 1}, {1.6f, 4, 1.6f});
    post.material.emissive = {1.5f, 0.02f, 1.3f, 1};
    bdg::WaterSurface3D w = Lake();
    w.waveHeight = 0;
    w.depth = 8;
    s.light.waters = {w};
    s.cam.position = {0, 5, 8};
    s.cam.target = {0, -0.5f, -2};
    const std::vector<uint8_t> px = s.Shot();
    const glm::vec3 shallow = At(px, s.cam, {-3, -0.5f, 0}), sunk = At(px, s.cam, {3, -7.5f, 0}), mirrored = At(px, s.cam, {0, -1.6f, -6});
    out.refract = shallow.r > shallow.g * 1.4f && shallow.r > sunk.r + 15;
    s.items.pop_back(); // without the post
    const glm::vec3 plain = At(s.Shot(), s.cam, {0, -1.6f, -6});
    out.reflect = mirrored.r - plain.r > 25 && mirrored.b - plain.b > 15;
    s.cam.position = {0, -2, 8};
    s.cam.target = {0, -2.5f, 0};
    const std::vector<uint8_t> deep = s.Shot();
    const glm::vec3 mid = At(deep, s.cam, {0, -3, -4});
    out.under = mid.b > mid.r * 1.3f && mid.g > mid.r;
  }
}
} // namespace edtest_water

void InjectWaterTest(bdg_engine* e, int frame, float) {
  using namespace edtest_water;
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  auto run = [&](const char* name, const std::string& target, const std::string& args) {
    bdg::Command c;
    c.name = name;
    c.target = target;
    c.args = args;
    std::string err;
    if (!m->bus.Execute(c, &err)) bdg::LogError("water test: {} {}: {}", name, target, err);
  };
  static int playFrame = -1;
  if (frame == 3) {
    Pictures(e->rhi);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) run("del", id, "{}");
    run("add", "", R"({"id":"pool","name":"Pool"})");
    run("addcomp", "pool", R"({"type":"Water","value":{"width":20,"length":20,"depth":6,"waveHeight":0.1}})");
    for (auto [id, pos] : {std::pair{"wet", "0,1.5,0"}, std::pair{"dry", "30,1.5,0"}}) {
      run("add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
      run("set", id, std::format(R"({{"path":"Transform.position","value":[{}]}})", pos));
      run("addcomp", id, R"({"type":"MeshRenderer","value":{"mesh":"Cube"}})");
      run("addcomp", id, R"({"type":"Collider","value":{"shape":"Box"}})");
      run("addcomp", id, R"({"type":"Rigidbody","value":{}})");
    }
  }
  if (frame == 5) {
    TogglePlay(e);
    e->play.SetPaused(true);
    playFrame = frame;
  }
  if (playFrame < 0 || frame <= playFrame || !e->play.Playing()) return;
  if (frame - playFrame < 360) { e->play.Step(); return; } // 6 s
  out.boxY = m->scene.WorldMatrix("wet")[3].y;
  out.dryY = m->scene.WorldMatrix("dry")[3].y;
  out.floats = std::abs(out.boxY) < 0.35 && out.dryY < -20;
  out.ran = 1;
  TogglePlay(e);
  playFrame = -1;
}
void ReportWaterTest(bdg_engine*) {
  const auto& o = edtest_water::out;
  bdg::LogInfo("water test: off={} waves={} refract={} reflect={} foam={} under={} tiers={} float={} (box {:.2f}, dry {:.1f}) ran={}", o.off, o.waves,
               o.refract, o.reflect, o.foam, o.under, o.tiers, o.floats, o.boxY, o.dryY, o.ran);
  bdg::LogInfo("water test: GPU ms at 1920x1080 High: lake water {:.2f} of {:.2f}, sea water {:.2f} of {:.2f}", o.lakeMs, o.lakeAll, o.seaMs, o.seaAll);
}
BDG_EDITOR_TEST("BDG_WATER_TEST", InjectWaterTest, ReportWaterTest)

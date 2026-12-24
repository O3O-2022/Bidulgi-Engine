// GFX-5 motion blur (BDG_MOTIONBLUR_TEST=1, --frames 12). Its own renderer and 1920x1080 target; "A then B" is one
// frame of motion:
//   still    nothing moves: the same picture with the blur on and off
//   camera   a turning camera smears the scene, and what turns with it (a held object) stays sharp
//   object   a moving box smears over what stands still, away from it the picture is untouched
//   skinned  a mesh moved by its joint only smears
//   sharp    a moving object marked sharp is not smeared
//   off      no shutter angle: the same picture as with the tier's samples at 0
// BDG_MOTIONBLUR_PNG=<dir> saves a moving scene with and without.
namespace edtest_motionblur {
struct Out { int still = 0, camera = 0, object = 0, skinned = 0, sharp = 0, off = 0, ran = 0; double blurMs = -1, velocityMs = -1, onMs = -1, offMs = -1; };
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
    q.dynamicGI = false; // its sweeps are sized by measured time: two renders of one scene would differ
    light.post.motionBlur = 180;
    light.toLight = {0.5f, 0.75f, 0.45f};
    light.intensity = 3;
    cam.position = {0, 2.2f, 7};
    cam.target = {0, 1, 0};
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
  std::vector<uint8_t> Settled() {
    for (int i = 0; i < 3; ++i) Frame();
    return Read();
  }
  void Save(const std::vector<uint8_t>& px, const char* name) {
    const char* dir = std::getenv("BDG_MOTIONBLUR_PNG");
    if (!dir) return;
    std::vector<uint8_t> png;
    bdg::EncodePNG(kW, kH, px.data(), true, png);
    std::ofstream(std::string(dir) + "/" + name + ".png", std::ios::binary).write((const char*)png.data(), (std::streamsize)png.size());
  }
  // A floor, a row of posts and a few coloured boxes.
  void Room() {
    const auto* box = Mesh(bdg::MakeBox(1, 1, 1));
    Add(box, {0, -0.25f, 0}, {0.3f, 0.3f, 0.3f, 1}, {30, 0.5f, 30});
    for (int i = -8; i <= 8; ++i) Add(box, {i * 0.9f, 1.2f, -5}, i % 2 ? bdg::Color{0.8f, 0.75f, 0.6f, 1} : bdg::Color{0.1f, 0.2f, 0.45f, 1}, {0.3f, 2.4f, 0.3f});
  }
};

size_t Differ(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, int by, int x0 = 0, int y0 = 0, int x1 = kW, int y1 = kH) {
  size_t n = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = x0; x < x1; ++x) {
      const size_t i = ((size_t)y * kW + x) * 4;
      n += std::abs(a[i] - b[i]) > by || std::abs(a[i + 1] - b[i + 1]) > by || std::abs(a[i + 2] - b[i + 2]) > by;
    }
  return n;
}
glm::ivec2 OnScreen(const bdg::Camera3D& cam, glm::vec3 p) { // read back pixels: the bottom row comes first
  const glm::vec4 c = cam.Projection((float)kW / kH) * cam.View() * glm::vec4(p, 1);
  return {(int)((c.x / c.w * 0.5f + 0.5f) * kW), (int)((c.y / c.w * 0.5f + 0.5f) * kH)};
}

// One frame of motion from pose 0 to pose 1 (move(t)), with the tier's samples or none.
std::vector<uint8_t> Moved(Stage& s, const std::function<void(float)>& move, bool blur) {
  const int samples = s.q.motionBlurSamples;
  if (!blur) s.q.motionBlurSamples = 0;
  move(0);
  for (int i = 0; i < 3; ++i) s.Frame();
  move(1);
  s.Frame();
  std::vector<uint8_t> px = s.Read();
  s.q.motionBlurSamples = samples;
  return px;
}

void Checks(bdg::RHI& rhi) {
  {
    Stage s(rhi);
    s.Room();
    const auto on = s.Settled();
    s.q.motionBlurSamples = 0;
    out.still = Differ(on, s.Settled(), 1) < 200; // two renders of one picture differ by some pixels themselves
    s.q.motionBlurSamples = 12;
    s.light.post.motionBlur = 0;
    const auto none = s.Settled();
    s.q.motionBlurSamples = 0;
    out.off = Differ(none, s.Settled(), 1) < 200;
  }
  { // a turning camera; a box it holds turns with it
    Stage s(rhi);
    s.Room();
    const size_t held = s.Add(s.Mesh(bdg::MakeBox(0.5f, 0.3f, 0.5f)), {0, 0, 0}, {0.9f, 0.2f, 0.05f, 1});
    auto turn = [&](float t) {
      const float yaw = t * glm::radians(3.f);
      const glm::mat4 r = glm::rotate(glm::mat4(1), yaw, glm::vec3(0, 1, 0));
      s.cam.position = {0, 2.2f, 7};
      s.cam.target = s.cam.position + glm::vec3(r * glm::vec4(0, -1.2f, -7, 0));
      s.items[held].model = glm::translate(glm::mat4(1), s.cam.position) * r * glm::translate(glm::mat4(1), glm::vec3(0.55f, -0.75f, -2.2f));
    };
    const auto on = Moved(s, turn, true), off = Moved(s, turn, false);
    const glm::ivec2 c = OnScreen(s.cam, glm::vec3(s.items[held].model[3]) + glm::vec3(0, 0, 0.25f));
    const size_t all = Differ(on, off, 6), inside = Differ(on, off, 6, c.x - 25, c.y - 15, c.x + 25, c.y + 15);
    out.camera = all > 20000 && inside < 20;
    if (!out.camera) bdg::LogInfo("motionblur test: camera {} px changed, {} inside the held box", all, inside);
  }
  { // a box crossing in front of the posts
    Stage s(rhi);
    s.Room();
    const size_t box = s.Add(s.Mesh(bdg::MakeBox(1, 1, 1)), {0, 1, 0}, {0.9f, 0.7f, 0.05f, 1});
    auto move = [&](float t) { s.items[box].model = glm::translate(glm::mat4(1), glm::vec3(-0.25f + 0.5f * t, 1, 0)); };
    const auto on = Moved(s, move, true), off = Moved(s, move, false);
    const size_t all = Differ(on, off, 6), corner = Differ(on, off, 1, 0, 0, 400, kH);
    out.object = all > 3000 && corner < 50;
    // the same move, marked sharp
    s.items[box].sharp = true;
    const size_t sharp = Differ(Moved(s, move, true), Moved(s, move, false), 6);
    out.sharp = sharp < 200;
    if (!out.object || !out.sharp) bdg::LogInfo("motionblur test: object {} px, far corner {}, sharp {}", all, corner, sharp);
  }
  { // a cylinder moved by its one joint
    Stage s(rhi);
    s.Room();
    const bdg::MeshData d = bdg::MakeCylinder(0.45f, 1.8f, 32);
    std::vector<bdg::SkinVertex> weights(d.vertices.size());
    for (auto& w : weights) w = {{0, 0, 0, 0}, {1, 0, 0, 0}};
    auto source = s.r.CreateSkinSource(d, weights);
    s.meshes.push_back(std::make_unique<bdg::Mesh3D>(s.r.CreateSkinTarget(d)));
    bdg::Mesh3D* target = s.meshes.back().get();
    s.Add(target, {0, 0, 0}, {0.8f, 0.1f, 0.1f, 1});
    const bdg::BufferHandle joints = rhi.CreateBuffer(bdg::BufferUsage::Storage, nullptr, sizeof(glm::mat4), true);
    auto pose = [&](float t) {
      const glm::mat4 m = glm::translate(glm::mat4(1), glm::vec3(-0.25f + 0.5f * t, 1, 0));
      rhi.UpdateBuffer(joints, &m, sizeof(m));
      s.r.Skin(source, joints, *target);
      s.r.SkinBarrier();
    };
    const auto on = Moved(s, pose, true), off = Moved(s, pose, false);
    const size_t all = Differ(on, off, 6);
    // the pose held: still again
    const size_t held = Differ(s.Settled(), off, 6);
    out.skinned = all > 2000 && held < 200;
    if (!out.skinned) bdg::LogInfo("motionblur test: skinned {} px, held pose {}", all, held);
    rhi.DestroyBuffer(joints);
    s.r.DestroySkinSource(source);
  }
}

// A yard with a turning fan and a passing cart, seen by a camera that strafes and turns: one picture with and without.
void Picture(bdg::RHI& rhi) {
  Stage s(rhi);
  s.q.fxaa = true;
  const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
  const auto* ball = s.Mesh(bdg::MakeSphere(1, 48, 24));
  s.Room();
  const size_t blades = s.items.size();
  for (int i = 0; i < 5; ++i) s.Add(box, {0, 0, 0}, {0.75f, 0.76f, 0.8f, 1});
  const size_t cart = s.Add(box, {0, 0, 0}, {0.75f, 0.05f, 0.03f, 1});
  const size_t wheel0 = s.Add(ball, {0, 0, 0}, {0.03f, 0.03f, 0.035f, 1}), wheel1 = s.Add(ball, {0, 0, 0}, {0.03f, 0.03f, 0.035f, 1});
  s.Add(box, {-2.6f, 0.5f, 1.2f}, {0.05f, 0.35f, 0.15f, 1});
  s.Add(ball, {-1.4f, 0.4f, 1.8f}, {0.9f, 0.65f, 0.1f, 1}, glm::vec3(0.4f));
  const size_t held = s.Add(box, {0, 0, 0}, {0.06f, 0.07f, 0.09f, 1});
  s.items[held].sharp = true;
  s.light.shadows = true;
  auto move = [&](float t) {
    for (int i = 0; i < 5; ++i) {
      const float a = glm::radians(72.f * i + 34.f * t);
      s.items[blades + i].model = glm::translate(glm::mat4(1), glm::vec3(-1.9f, 2.4f, -1)) * glm::rotate(glm::mat4(1), a, glm::vec3(0, 0, 1)) *
                                  glm::translate(glm::mat4(1), glm::vec3(0, 0.62f, 0)) * glm::scale(glm::mat4(1), glm::vec3(0.28f, 1.05f, 0.05f));
    }
    const float x = 1.1f + 1.0f * t;
    s.items[cart].model = glm::translate(glm::mat4(1), glm::vec3(x, 0.72f, 0.3f)) * glm::scale(glm::mat4(1), glm::vec3(1.8f, 0.55f, 0.9f));
    s.items[wheel0].model = glm::translate(glm::mat4(1), glm::vec3(x - 0.55f, 0.32f, 0.75f)) * glm::scale(glm::mat4(1), glm::vec3(0.32f));
    s.items[wheel1].model = glm::translate(glm::mat4(1), glm::vec3(x + 0.55f, 0.32f, 0.75f)) * glm::scale(glm::mat4(1), glm::vec3(0.32f));
    const float yaw = t * glm::radians(1.4f);
    const glm::mat4 r = glm::rotate(glm::mat4(1), yaw, glm::vec3(0, 1, 0));
    s.cam.position = {0, 2.2f, 7};
    s.cam.target = s.cam.position + glm::vec3(r * glm::vec4(0, -0.9f, -7, 0));
    s.items[held].model = glm::translate(glm::mat4(1), s.cam.position) * r * glm::translate(glm::mat4(1), glm::vec3(0.62f, -0.55f, -1.6f)) *
                          glm::rotate(glm::mat4(1), 0.12f, glm::vec3(1, 0, 0)) * glm::scale(glm::mat4(1), glm::vec3(0.13f, 0.17f, 0.8f));
  };
  s.Save(Moved(s, move, true), "yard-on");
  s.Save(Moved(s, move, false), "yard-off");
  // cost: everything keeps moving
  auto time = [&](int samples, double& frame, bool passes) {
    s.q.motionBlurSamples = samples;
    std::vector<double> all, blur, velocity;
    for (int i = 0; i < 48; ++i) {
      move((float)(i % 2));
      s.Frame();
      s.Read(); // lets the GPU finish, so the pass times are this run's
      if (i < 16) continue;
      double sum = 0;
      for (const auto& p : s.r.Stats().passes) {
        sum += p.ms;
        if (std::string_view(p.name) == "motionblur") blur.push_back(p.ms);
        if (std::string_view(p.name) == "velocity") velocity.push_back(p.ms);
      }
      all.push_back(sum);
    }
    auto median = [](std::vector<double>& v) { std::sort(v.begin(), v.end()); return v.empty() ? -1.0 : v[v.size() / 2]; };
    frame = median(all);
    if (passes) out.blurMs = median(blur), out.velocityMs = median(velocity);
  };
  time(12, out.onMs, true);
  time(0, out.offMs, false);
}

void Run(bdg::RHI& rhi) {
  Checks(rhi);
  Picture(rhi);
  out.ran = 1;
}
} // namespace edtest_motionblur

void InjectMotionBlurTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_motionblur::Run(e->rhi);
}
void ReportMotionBlurTest(bdg_engine*) {
  const auto& o = edtest_motionblur::out;
  bdg::LogInfo("motionblur test: still={} camera={} object={} skinned={} sharp={} off={} ran={}", o.still, o.camera, o.object, o.skinned, o.sharp, o.off, o.ran);
  bdg::LogInfo("motionblur test: GPU ms at 1920x1080 High: blur {:.2f}, velocity {:.2f}, frame {:.2f} with and {:.2f} without", o.blurMs, o.velocityMs,
               o.onMs, o.offMs);
}
BDG_EDITOR_TEST("BDG_MOTIONBLUR_TEST", InjectMotionBlurTest, ReportMotionBlurTest)

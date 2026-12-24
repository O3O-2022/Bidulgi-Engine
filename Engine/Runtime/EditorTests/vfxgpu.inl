// 6-VFX P-3: GPU particles (BDG_VFX_GPU_TEST=1, --frames 12). Its own simulation, renderer and 1280x720 target:
//   same    the same effect on the CPU and on the GPU gives the same picture (8x8 block brightness) and the same count
//   depth   particles falling on a box stay visible on top of it with "depth":true (they vanish inside it without)
//   soft    a soft sprite that reaches into the floor is dimmer than a hard one
//   many    100,000 particles: ms per frame (one simulation step + one render), reported; 16.7 is 60 fps
// With BDG_VFX_GPU=0 (or without compute) the GPU emitters run on the CPU: the report says compute=0 and same=1.
namespace edtest_vfxgpu {
struct Out { int compute = -1, same = 0, depth = 0, soft = 0, count = 0; double diff = -1, lit = 0, ms = -1; size_t many = 0, onGpu = 0; };
Out out;

struct Stage {
  bdg::RHI& rhi;
  bdg::Renderer3D r;
  bdg::RenderTargetHandle rt;
  bdg::Mesh3D floor, box;
  bool boxOn = false;
  static constexpr int kW = 1280, kH = 720;
  explicit Stage(bdg::RHI& h) : rhi(h) {
    r.Init(rhi);
    rt = rhi.CreateRenderTarget(kW, kH, 1);
    floor = r.CreateMesh(bdg::MakePlaneXZ(40, 40));
    box = r.CreateMesh(bdg::MakeBox(2.4f, 0.8f, 2.4f));
  }
  ~Stage() {
    r.DestroyMesh(floor);
    r.DestroyMesh(box);
    rhi.DestroyRenderTarget(rt);
    r.Shutdown();
  }
  void Render(bdg::VfxWorld& w) {
    bdg::Camera3D cam;
    cam.position = {0, 3.2f, 5.5f};
    cam.target = {0, 0.9f, 0};
    bdg::Light3D light;
    light.intensity = 0.6f;
    std::vector<bdg::DrawItem3D> items(boxOn ? 2 : 1);
    items[0].mesh = &floor;
    items[0].material.baseColor = {0.03f, 0.03f, 0.035f, 1};
    if (boxOn) {
      items[1] = items[0];
      items[1].mesh = &box;
      items[1].model = glm::translate(glm::mat4(1), glm::vec3(0, 0.4f, 0));
    }
    bdg::RenderExtras extras;
    extras.needDepth = w.NeedsDepth();
    extras.transparent = [&](const glm::mat4& v, const glm::mat4& p) { bdg::DrawParticles(rhi, w, v, p, r.SceneGeometry()); };
    r.Render(rt, kW, kH, cam, light, items, {0.02f, 0.02f, 0.03f, 1}, &extras);
  }
  std::vector<uint8_t> Pixels() {
    int32_t w = 0, h = 0;
    std::vector<uint8_t> px;
    rhi.ReadRenderTarget(rt, w, h, px);
    return px;
  }
};

double Luma(const std::vector<uint8_t>& px) {
  double sum = 0;
  for (size_t i = 0; i + 3 < px.size(); i += 4) sum += 0.2126 * px[i] + 0.7152 * px[i + 1] + 0.0722 * px[i + 2];
  return px.empty() ? 0 : sum / (px.size() / 4);
}
// Mean difference of the 8x8 block brightness of two pictures (0..255), over the blocks either of them lights.
double BlockDiff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, const std::vector<uint8_t>& empty, double& lit) {
  double sum = 0;
  int n = 0;
  lit = 0;
  for (int by = 0; by + 8 <= Stage::kH; by += 8)
    for (int bx = 0; bx + 8 <= Stage::kW; bx += 8) {
      double la = 0, lb = 0, le = 0;
      for (int y = by; y < by + 8; ++y)
        for (int x = bx; x < bx + 8; ++x) {
          const size_t i = ((size_t)y * Stage::kW + x) * 4 + 1;
          la += a[i], lb += b[i], le += empty[i];
        }
      if (std::max(la, lb) > le + 64 * 3) sum += std::abs(la - lb) / 64, ++n;
    }
  lit = n;
  return n ? sum / n : 0;
}

std::shared_ptr<const bdg::vfx::EffectDef> Make(const std::string& text) {
  auto d = std::make_shared<bdg::vfx::EffectDef>();
  std::string err;
  if (!bdg::vfx::ParseEffect(text, *d, nullptr, &err)) bdg::LogWarn("vfx gpu test: {}", err);
  return d;
}
std::string Fountain(bool gpu, int max, int rate, float size, bool depth = false, float soft = 0) {
  return std::format(R"({{"vfx":"F"}}
{{"emitter":"E","max":{},"sim":"{}"}}
{{"stage":"emitter-update","module":"SpawnRate","rate":{}}}
{{"stage":"particle-spawn","module":"Lifetime","value":[1.3,1.7]}}
{{"stage":"particle-spawn","module":"PositionSphere","radius":0.3}}
{{"stage":"particle-spawn","module":"VelocityCone","angle":35,"speed":[1.5,4]}}
{{"stage":"particle-spawn","module":"Size","value":{}}}
{{"stage":"particle-spawn","module":"Color","value":[1,0.55,0.2,0.8]}}
{{"stage":"particle-update","module":"Gravity","value":[0,-5,0]}}
{{"stage":"particle-update","module":"Drag","value":0.3}}
{{"stage":"particle-update","module":"Collision","plane":0,"bounce":0.4{}}}
{{"stage":"particle-update","module":"ColorOverLife","gradient":[[0,[1,1,1,1]],[0.7,[1,0.6,0.5,0.7]],[1,[1,0.2,0.1,0]]]}}
{{"stage":"particle-update","module":"SizeOverLife","curve":[[0,1],[1,0.4]]}}
{{"stage":"render","module":"Sprite","blend":"additive","intensity":1,"soft":{}}}
)", max, gpu ? "gpu" : "cpu", rate, size, depth ? ",\"depth\":true" : "", soft);
}
// Drops falling from above the box, coming to rest where they land.
std::string Rain(bool depth) {
  return std::format(R"({{"vfx":"R"}}
{{"emitter":"E","max":4000,"sim":"gpu"}}
{{"stage":"emitter-update","module":"SpawnRate","rate":1200}}
{{"stage":"particle-spawn","module":"Lifetime","value":2}}
{{"stage":"particle-spawn","module":"PositionSphere","radius":0.8}}
{{"stage":"particle-spawn","module":"Velocity","value":[0,-1,0]}}
{{"stage":"particle-spawn","module":"Size","value":0.12}}
{{"stage":"particle-spawn","module":"Color","value":[0.3,0.6,1,0.6]}}
{{"stage":"particle-update","module":"Gravity","value":[0,-3,0]}}
{{"stage":"particle-update","module":"Collision","plane":0,"bounce":0,"friction":1{}}}
{{"stage":"render","module":"Sprite","blend":"additive","intensity":1}}
)", depth ? ",\"depth\":true" : "");
}
// `steps` fixed steps with a render after each (what a frame does: the GPU runs the step's work).
void Run(Stage& s, bdg::VfxWorld& w, int steps) {
  for (int i = 0; i < steps; ++i) {
    w.Step(bdg::VfxWorld::kStep);
    s.Render(w);
  }
}
} // namespace edtest_vfxgpu

void InjectVfxGpuTest(bdg_engine* e, int frame, float) {
  if (frame != 5) return;
  using namespace edtest_vfxgpu;
  Stage s(e->rhi);
  out.compute = bdg::ParticleComputeAvailable(e->rhi) ? 1 : 0;
  float height = 1;
  auto world = [&](std::shared_ptr<const bdg::vfx::EffectDef> d) {
    auto w = std::make_unique<bdg::VfxWorld>();
    w->Reset();
    w->SetTier(bdg::QualityTier::High);
    w->SetGpu(out.compute == 1);
    w->Play(std::move(d), {0, height, 0}, {1, 0, 0, 0}, 99);
    return w;
  };
  auto nothing = world(Make(Fountain(false, 10, 0, 0.1f)));
  s.Render(*nothing);
  const std::vector<uint8_t> empty = s.Pixels();
  { // CPU against GPU
    auto cpu = world(Make(Fountain(false, 4000, 1500, 0.09f))), gpu = world(Make(Fountain(true, 4000, 1500, 0.09f)));
    Run(s, *cpu, 100);
    const std::vector<uint8_t> a = s.Pixels();
    Run(s, *gpu, 100);
    const std::vector<uint8_t> b = s.Pixels();
    out.diff = BlockDiff(a, b, empty, out.lit);
    out.count = cpu->Alive() == gpu->Alive();
    out.onGpu = gpu->AliveOnGpu();
    out.same = out.count && out.lit > 200 && out.diff < 3.0 && (out.compute ? out.onGpu == gpu->Alive() : out.onGpu == 0);
  }
  if (out.compute) {
    s.boxOn = true;
    height = 2.4f;
    auto with = world(Make(Rain(true))), without = world(Make(Rain(false)));
    Run(s, *with, 150);
    const double on = Luma(s.Pixels());
    Run(s, *without, 150);
    const double off = Luma(s.Pixels());
    out.depth = on > off + 1.0;
    bdg::LogInfo("vfx gpu test: depth collision brightness {:.2f} with, {:.2f} without", on, off);
    s.boxOn = false;
    height = 1;
  }
  {
    auto hard = world(Make(Fountain(true, 500, 300, 0.9f))), soft = world(Make(Fountain(true, 500, 300, 0.9f, false, 1.0f)));
    Run(s, *hard, 100);
    const double a = Luma(s.Pixels());
    Run(s, *soft, 100);
    const double b = Luma(s.Pixels());
    out.soft = b < a - 0.3;
    if (!out.soft) bdg::LogWarn("vfx gpu test: soft {:.2f} against hard {:.2f}", b, a);
  }
  if (out.compute) {
    auto many = world(Make(Fountain(true, 100000, 70000, 0.02f)));
    Run(s, *many, 110); // fill up
    s.Pixels();         // wait for the GPU
    const auto t0 = std::chrono::steady_clock::now();
    Run(s, *many, 60);
    s.Pixels();
    out.ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 60;
    out.many = many->AliveOnGpu();
  }
}
void ReportVfxGpuTest(bdg_engine*) {
  const auto& o = edtest_vfxgpu::out;
  bdg::LogInfo("vfx gpu test: compute={} same={} depth={} soft={} (diff {:.2f} over {:.0f} blocks, on gpu {}; {} particles {:.2f} ms/frame)",
               o.compute, o.same, o.depth, o.soft, o.diff, o.lit, o.onGpu, o.many, o.ms);
}
BDG_EDITOR_TEST("BDG_VFX_GPU_TEST", InjectVfxGpuTest, ReportVfxGpuTest)

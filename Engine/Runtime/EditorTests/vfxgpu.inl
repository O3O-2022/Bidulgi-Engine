// 6-VFX P-3: GPU particles (BDG_VFX_GPU_TEST=1, --frames 12). Its own simulation, renderer and 1280x720 target:
//   same    the same effect on the CPU and on the GPU gives the same picture (8x8 block brightness) and the same count
//   depth   particles falling on a box stay visible on top of it with "depth":true (they vanish inside it without)
//   custom  a "Custom" graph module (P-5) changes the picture, the same way on both paths
//   soft    a soft sprite that reaches into the floor is dimmer than a hard one
//   many    100,000 particles: ms per frame (one simulation step + one render), reported; 16.7 is 60 fps
// With BDG_VFX_GPU=0 (or without compute) the GPU emitters run on the CPU: the report says compute=0 and same=1.
namespace edtest_vfxgpu {
struct Out { int compute = -1, same = 0, depth = 0, soft = 0, custom = 0, count = 0; double diff = -1, lit = 0, ms = -1; size_t many = 0, onGpu = 0; };
Out out;

struct Stage {
  bdg::RHI& rhi;
  bdg::Renderer3D r;
  bdg::RenderTargetHandle rt;
  bdg::Mesh3D floor, box;
  bool boxOn = false, scene = true, sprites = true; // scene: mesh and light particles
  bdg::VfxMeshes meshes;
  static constexpr int kW = 1280, kH = 720;
  explicit Stage(bdg::RHI& h) : rhi(h) {
    r.Init(rhi);
    rt = rhi.CreateRenderTarget(kW, kH, 1);
    floor = r.CreateMesh(bdg::MakePlaneXZ(40, 40));
    box = r.CreateMesh(bdg::MakeBox(2.4f, 0.8f, 2.4f));
  }
  ~Stage() {
    bdg::DestroyVfxMeshes(r, meshes);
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
    if (scene) bdg::AppendParticleScene(w, r, meshes, items, light.locals);
    bdg::RenderExtras extras;
    extras.needDepth = w.NeedsDepth();
    extras.transparent = [&](const glm::mat4& v, const glm::mat4& p) {
      if (sprites) bdg::DrawParticles(rhi, w, v, p, r.SceneGeometry());
    };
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
  std::vector<std::string> problems;
  if (!bdg::vfx::ParseEffect(text, *d, &problems, &err)) bdg::LogWarn("vfx gpu test: {}", err);
  for (const std::string& p : problems) bdg::LogWarn("vfx gpu test: {}", p);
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
// The fountain with a user module: a swirl about the vertical axis, colour and size from the age.
std::string Swirl(bool gpu) {
  std::string text = Fountain(gpu, 4000, 1500, 0.09f);
  const std::string custom =
      R"({"stage":"particle-update","module":"Custom","nodes":[{"id":"side","node":"Multiply","in":{"a":"position.zyx","b":[-1,0,1]}},)"
      R"({"id":"pull","node":"Multiply","in":{"a":"side","b":"dt"}},{"id":"fast","node":"Multiply","in":{"a":"pull","b":8}},)"
      R"({"id":"v","node":"Add","in":{"a":"velocity","b":"fast"}},{"id":"wave","node":"Sin","in":{"x":"seed"}},)"
      R"({"id":"tint","node":"Lerp","in":{"a":[0.2,0.7,1,0.9],"b":[1,0.2,0.6,0.9],"t":"age01"}},)"
      R"({"id":"big","node":"Smoothstep","in":{"x":"age","lo":0,"hi":1}},{"id":"size","node":"Lerp","in":{"a":0.05,"b":0.14,"t":"big"}}],)"
      R"("out":{"Velocity":"v","Color":"tint","Size":"size"}})";
  text.insert(text.find(R"({"stage":"render")"), custom + "\n");
  return text;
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
  {
    auto plain = world(Make(Fountain(false, 4000, 1500, 0.09f)));
    Run(s, *plain, 100);
    const std::vector<uint8_t> none = s.Pixels();
    auto cpu = world(Make(Swirl(false))), gpu = world(Make(Swirl(true)));
    Run(s, *cpu, 100);
    const std::vector<uint8_t> a = s.Pixels();
    Run(s, *gpu, 100);
    const std::vector<uint8_t> b = s.Pixels();
    double lit = 0, changedLit = 0;
    const double diff = BlockDiff(a, b, empty, lit), changed = BlockDiff(a, none, empty, changedLit);
    out.custom = lit > 200 && diff < 3.0 && changed > diff * 3 + 3 && cpu->Alive() == gpu->Alive() && (gpu->AliveOnGpu() > 0) == (out.compute == 1);
    bdg::LogInfo("vfx gpu test: custom module CPU/GPU diff {:.2f} over {:.0f} blocks, {:.2f} against no module", diff, lit, changed);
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
  bdg::LogInfo("vfx gpu test: compute={} same={} depth={} soft={} custom={} (diff {:.2f} over {:.0f} blocks, on gpu {}; {} particles {:.2f} ms/frame)",
               o.compute, o.same, o.depth, o.soft, o.custom, o.diff, o.lit, o.onGpu, o.many, o.ms);
}
BDG_EDITOR_TEST("BDG_VFX_GPU_TEST", InjectVfxGpuTest, ReportVfxGpuTest)

// 6-VFX P-4: the three example effects in Templates/fps (BDG_VFX_P4_TEST=1, --frames 12, run from the repo root):
//   bullet     the ribbon trail lights pixels behind the round
//   debris     the chunks are drawn as meshes, and their hits on the ground raise dust (collision events)
//   explosion  the flash lights the floor, sparks and smoke follow
// BDG_VFX_P4_PNG=<dir> also saves a picture of each.
namespace edtest_vfxgpu {
struct Out4 { int bullet = 0, debris = 0, explosion = 0; size_t meshes = 0, dust = 0, lights = 0; double trail = 0, flash = 0; };
Out4 out4;

std::shared_ptr<const bdg::vfx::EffectDef> Example(const char* name) {
  std::ifstream f(std::string("Templates/fps/Assets/Effects/") + name + ".vfx", std::ios::binary);
  std::stringstream text;
  text << f.rdbuf();
  return Make(text.str());
}
void Save(Stage& s, const char* name) {
  const char* dir = std::getenv("BDG_VFX_P4_PNG");
  if (!dir) return;
  const std::vector<uint8_t> px = s.Pixels();
  std::vector<uint8_t> png;
  bdg::EncodePNG(Stage::kW, Stage::kH, px.data(), true, png);
  std::ofstream(std::string(dir) + "/" + name + ".png", std::ios::binary).write((const char*)png.data(), (std::streamsize)png.size());
}
// 8x8 blocks that differ from the empty picture
double Changed(Stage& s, const std::vector<uint8_t>& empty) {
  double lit = 0;
  BlockDiff(s.Pixels(), empty, empty, lit);
  return lit;
}
} // namespace edtest_vfxgpu

#pragma warning(push)
#pragma warning(disable : 4996) // getenv
void InjectVfxP4Test(bdg_engine* e, int frame, float) {
  if (frame != 5) return;
  using namespace edtest_vfxgpu;
  Stage s(e->rhi);
  auto play = [&](const char* name, glm::vec3 at) {
    auto w = std::make_unique<bdg::VfxWorld>();
    w->Reset();
    w->SetTier(bdg::QualityTier::High);
    w->Play(Example(name), at, {1, 0, 0, 0}, 5);
    return w;
  };
  bdg::VfxWorld none;
  none.Reset();
  s.Render(none);
  const std::vector<uint8_t> empty = s.Pixels();
  auto parts = [&](const bdg::VfxWorld& w, size_t& meshes, size_t& lights) {
    std::vector<bdg::DrawItem3D> items;
    std::vector<bdg::LocalLight3D> locals;
    bdg::AppendParticleScene(w, s.r, s.meshes, items, locals);
    meshes = items.size(), lights = locals.size();
  };
  size_t meshes = 0, lights = 0;
  { // bullet: fired from the left
    auto w = play("BulletTrail", {-2.4f, 1.4f, 0});
    for (int i = 0; i < 16; ++i) w->Step(bdg::VfxWorld::kStep);
    s.Render(*w);
    Save(s, "BulletTrail");
    out4.trail = Changed(s, empty);
    const auto& es = w->All().empty() ? std::vector<bdg::VfxWorld::EmitterState>{} : w->All()[0].emitters;
    out4.bullet = es.size() == 2 && !es[0].trails.empty() && es[0].trails[0].count >= 8 && out4.trail > 20;
  }
  {
    auto w = play("Debris", {0, 0.4f, 0});
    for (int i = 0; i < 30; ++i) w->Step(bdg::VfxWorld::kStep);
    parts(*w, meshes, lights);
    out4.meshes = meshes;
    s.sprites = false; // meshes alone
    s.Render(*w);
    const double solid = Changed(s, empty);
    s.sprites = true;
    for (int i = 0; i < 40; ++i) w->Step(bdg::VfxWorld::kStep);
    out4.dust = !w->All().empty() ? w->All()[0].emitters[1].particles.size() : 0;
    s.Render(*w);
    Save(s, "Debris");
    out4.debris = meshes >= 20 && solid > 20 && out4.dust > 0;
  }
  {
    auto w = play("Explosion", {0, 0.8f, 0});
    for (int i = 0; i < 5; ++i) w->Step(bdg::VfxWorld::kStep);
    parts(*w, meshes, lights);
    out4.lights = lights;
    s.sprites = false; // the flash's light on the floor alone
    s.Render(*w);
    out4.flash = Luma(s.Pixels()) - Luma(empty);
    s.sprites = true;
    s.Render(*w);
    Save(s, "Explosion-flash");
    for (int i = 0; i < 35; ++i) w->Step(bdg::VfxWorld::kStep);
    s.Render(*w);
    Save(s, "Explosion-smoke");
    out4.explosion = lights >= 1 && out4.flash > 2 && Changed(s, empty) > 100;
  }
}
#pragma warning(pop)
void ReportVfxP4Test(bdg_engine*) {
  const auto& o = edtest_vfxgpu::out4;
  bdg::LogInfo("vfx p4 test: bullet={} debris={} explosion={} (trail {:.0f} blocks, {} meshes, {} dust, {} lights, floor +{:.1f})", o.bullet,
               o.debris, o.explosion, o.trail, o.meshes, o.dust, o.lights, o.flash);
}
BDG_EDITOR_TEST("BDG_VFX_P4_TEST", InjectVfxP4Test, ReportVfxP4Test)

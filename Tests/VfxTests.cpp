// Particles (queue 6-VFX P-1): .vfx parsing, the CPU module stack (bursts, rate, lifetime, gravity, collision,
// colour / size over life), seeded determinism, the quality tier's particle budget, ParticleSystem components.
#include <format>
#include "Core/Command.h"
#include "Scripting/ScriptApi.h"
#include "bdg_test.h"
#include "Scene/SceneFile.h"
#include "VFX/VfxAsset.h"
#include "VFX/VfxComponents.h"
#include "VFX/VfxGraph.h"
#include "VFX/VfxGraphDoc.h"
#include "VFX/VfxWorld.h"
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>

using namespace bdg;

namespace {
const char* kSpark = R"({"vfx":"Spark"}
{"emitter":"Sparks","max":40,"duration":0.2,"loop":false}
{"stage":"emitter-update","module":"SpawnBurst","count":24}
{"stage":"particle-spawn","module":"Lifetime","value":[0.3,0.5]}
{"stage":"particle-spawn","module":"VelocityCone","angle":60,"speed":[2,5]}
{"stage":"particle-spawn","module":"Size","value":0.05}
{"stage":"particle-update","module":"Gravity","value":[0,-9.8,0]}
{"stage":"particle-update","module":"Collision","plane":0,"bounce":0.4}
{"stage":"particle-update","module":"ColorOverLife","gradient":[[0,[1,0.8,0.3,1]],[1,[1,0.2,0,0]]]}
{"stage":"render","module":"Sprite","blend":"additive","intensity":4}
)";
const char* kSmoke = R"({"vfx":"Smoke"}
{"emitter":"Puffs","max":500,"duration":1,"loop":true}
{"stage":"emitter-update","module":"SpawnRate","rate":30}
{"stage":"particle-spawn","module":"Lifetime","value":1}
{"stage":"particle-spawn","module":"PositionSphere","radius":0.2}
{"stage":"particle-spawn","module":"Velocity","value":[0,1,0],"random":[0.2,0,0.2]}
{"stage":"particle-update","module":"Drag","value":0.5}
{"stage":"particle-update","module":"SizeOverLife","curve":[[0,0.5],[1,2]]}
{"stage":"particle-update","module":"Warp","value":1}
{"stage":"render","module":"Sprite","blend":"alpha"}
)";

std::shared_ptr<vfx::EffectDef> Parse(const char* text, std::vector<std::string>* problems = nullptr) {
  auto d = std::make_shared<vfx::EffectDef>();
  std::string err;
  CHECK(vfx::ParseEffect(text, *d, problems, &err));
  return d;
}

uint64_t StateHash(const VfxWorld& w) {
  uint64_t h = 1469598103934665603ull;
  for (const VfxWorld::Effect& in : w.All())
    for (const VfxWorld::EmitterState& e : in.emitters)
      for (const VfxWorld::Particle& p : e.particles)
        for (float f : {p.pos.x, p.pos.y, p.pos.z, p.vel.y, p.life}) {
          uint32_t bits;
          std::memcpy(&bits, &f, 4);
          h = (h ^ bits) * 1099511628211ull;
        }
  return h;
}
} // namespace

TEST_CASE("vfx: .vfx text becomes an effect; unknown modules are reported, the rest loads (queue 6-VFX P-1)") {
  auto spark = Parse(kSpark);
  CHECK(spark->name == "Spark" && spark->emitters.size() == 1);
  const vfx::EmitterDef& e = spark->emitters[0];
  CHECK(e.max == 40 && !e.loop && std::abs(e.duration - 0.2f) < 1e-6f && e.modules.size() == 8);
  CHECK(e.blend == vfx::Blend::Additive && e.intensity == 4);
  CHECK(e.modules[1].kind == vfx::Kind::Lifetime && e.modules[1].value.lo == 0.3f && e.modules[1].value.hi == 0.5f);
  CHECK(std::abs(spark->LongestLife() - 0.5f) < 1e-6f);
  std::vector<std::string> problems;
  auto smoke = Parse(kSmoke, &problems);
  CHECK(smoke->emitters[0].modules.size() == 7 && problems.size() == 1 && problems[0].find("Warp") != std::string::npos);
  vfx::EffectDef none;
  std::string err;
  CHECK(!vfx::ParseEffect(R"({"vfx":"Empty"})", none, nullptr, &err) && !err.empty());
  CHECK(std::abs(vfx::SampleCurve({{0.f, 0.5f}, {1.f, 2.f}}, 0.5f) - 1.25f) < 1e-5f);
  CHECK(std::abs(vfx::SampleGradient({{0.f, glm::vec4(1)}, {1.f, glm::vec4(0)}}, 0.25f).a - 0.75f) < 1e-5f);
}

TEST_CASE("vfx: bursts and rates spawn by count, particles age and die, gravity and the ground act (queue 6-VFX P-1)") {
  VfxWorld w;
  w.Reset();
  const uint32_t spark = w.Play(Parse(kSpark), {0, 1, 0});
  w.Step(VfxWorld::kStep);
  CHECK(w.Alive() == 24 && w.Totals().spawned == 24); // the burst at time 0
  float lowest = 1e9f;
  for (int i = 0; i < 12; ++i) w.Step(VfxWorld::kStep); // 0.2 s: none dead yet (life >= 0.3 s)
  CHECK(w.Alive() == 24);
  for (const VfxWorld::Particle& p : w.All()[0].emitters[0].particles) lowest = std::min(lowest, p.pos.y);
  CHECK(lowest >= 0.f); // above the ground plane
  for (int i = 0; i < 30; ++i) w.Step(VfxWorld::kStep); // 0.7 s in all: every spark has died, the one-shot is gone
  CHECK(w.Alive() == 0 && w.Totals().died == 24 && !w.Playing(spark) && w.Instances() == 0);

  // one drop: gravity pulls it down, the ground plane bounces it (0.5 of the speed back), never below the plane
  const uint32_t drop = w.Play(Parse(R"({"vfx":"Drop"}
{"emitter":"D","max":1,"duration":0.1,"loop":false}
{"stage":"emitter-update","module":"SpawnBurst","count":1}
{"stage":"particle-spawn","module":"Lifetime","value":3}
{"stage":"particle-update","module":"Gravity","value":[0,-10,0]}
{"stage":"particle-update","module":"Collision","plane":0,"bounce":0.5}
)"), {0, 1, 0});
  float minY = 1e9f, yAt30 = 0, bounceUp = 0;
  for (int i = 1; i <= 90; ++i) {
    w.Step(VfxWorld::kStep);
    const VfxWorld::Particle& p = w.All()[0].emitters[0].particles[0];
    minY = std::min(minY, p.pos.y);
    if (i == 18) yAt30 = p.pos.y; // 0.3 s: 1 - 0.5 g t^2 = 0.55 (explicit Euler: a little lower)
    if (p.vel.y > 0) bounceUp = std::max(bounceUp, p.vel.y);
  }
  CHECK(yAt30 < 0.6f && yAt30 > 0.4f && minY >= 0.f && bounceUp > 1.5f && bounceUp < 2.6f); // hit at ~4.5 m/s, half back
  w.Stop(drop, true);
  w.Step(VfxWorld::kStep);
  CHECK(w.Alive() == 0 && !w.Playing(drop));

  const uint32_t smoke = w.Play(Parse(kSmoke), {0, 0, 0});
  for (int i = 0; i < 30; ++i) w.Step(VfxWorld::kStep); // 0.5 s at 30/s: 15
  CHECK(w.Alive(smoke) == 15);
  for (int i = 0; i < 90; ++i) w.Step(VfxWorld::kStep); // 2 s: steady state = rate x lifetime = 30
  CHECK(w.Alive(smoke) >= 29 && w.Alive(smoke) <= 31);
  w.Stop(smoke); // no new ones; the live ones finish
  for (int i = 0; i < 61; ++i) w.Step(VfxWorld::kStep);
  CHECK(w.Alive() == 0 && !w.Playing(smoke));
}

TEST_CASE("vfx: the same seed gives the same particles; the quality tier caps the scene's particles (queue 6-VFX P-1)") {
  auto def = Parse(kSpark);
  uint64_t hashes[2];
  for (uint64_t& h : hashes) {
    VfxWorld w;
    w.Reset();
    w.Play(def, {0, 2, 0}, {1, 0, 0, 0}, 42);
    for (int i = 0; i < 10; ++i) w.Step(VfxWorld::kStep);
    h = StateHash(w);
  }
  CHECK(hashes[0] == hashes[1]);
  VfxWorld other;
  other.Reset();
  other.Play(def, {0, 2, 0}, {1, 0, 0, 0}, 43);
  for (int i = 0; i < 10; ++i) other.Step(VfxWorld::kStep);
  CHECK(StateHash(other) != hashes[0]);

  CHECK(VfxWorld::TierLimit(QualityTier::Potato) == 500 && VfxWorld::TierLimit(QualityTier::Low) == 2000 &&
        VfxWorld::TierLimit(QualityTier::Medium) == 10000 && VfxWorld::TierLimit(QualityTier::High) == 100000 &&
        VfxWorld::TierLimit(QualityTier::Ultra) == 500000);
  const char* rain = R"({"vfx":"Rain"}
{"emitter":"Drops","max":100000,"duration":1}
{"stage":"emitter-update","module":"SpawnBurst","count":3000}
{"stage":"particle-spawn","module":"Lifetime","value":5}
)";
  for (QualityTier t : {QualityTier::Potato, QualityTier::Low, QualityTier::Medium}) {
    VfxWorld w;
    w.Reset();
    w.SetTier(t);
    w.Play(Parse(rain), {0, 0, 0});
    w.Play(Parse(rain), {5, 0, 0}); // two effects share the budget
    w.Step(VfxWorld::kStep);
    const size_t want = std::min<size_t>(6000, VfxWorld::TierLimit(t));
    CHECK(w.Alive() == want && w.Totals().dropped == 6000 - want);
  }
  VfxWorld w; // an emitter's own max holds too
  w.Reset();
  w.Play(Parse(kSpark), {0, 1, 0});
  w.Play(Parse(R"({"vfx":"Big"}
{"emitter":"E","max":10,"duration":1,"loop":false}
{"stage":"emitter-update","module":"SpawnBurst","count":50}
)"), {0, 1, 0});
  w.Step(VfxWorld::kStep);
  CHECK(w.Alive() == 34 && w.Totals().dropped == 40);
}

TEST_CASE("vfx: ParticleSystem components play on start, follow their object, Play / Stop, removed objects stop (queue 6-VFX P-1)") {
  Scene s;
  std::string err;
  CHECK(ReadSceneText(s, R"({"v":1,"scene":"P"}
{"id":"fire","name":"Fire","Transform":{"position":[3,0,0]},"ParticleSystem":{"effect":"Smoke","loop":"Loop"}}
{"id":"idle","name":"Idle","ParticleSystem":{"effect":"Smoke","playOnStart":false}}
)",
                      nullptr, nullptr, &err));
  // the effects come from a folder: write one
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "bdg-vfx-test" / "Effects";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  { std::ofstream(dir / "Smoke.vfx", std::ios::binary) << kSmoke; }
  const std::u8string root = dir.parent_path().generic_u8string();
  VfxWorld w;
  w.Begin({std::string(root.begin(), root.end())});
  w.Sync(s);
  CHECK(w.Instances() == 1 && w.All()[0].object == "fire" && std::abs(w.All()[0].position.x - 3) < 1e-5f);
  for (int i = 0; i < 30; ++i) w.Step(VfxWorld::kStep);
  w.Sync(s);
  auto* fire = static_cast<ParticleSystem*>(s.Find("fire")->Find("ParticleSystem")->data);
  auto* idle = static_cast<ParticleSystem*>(s.Find("idle")->Find("ParticleSystem")->data);
  CHECK(fire->particles == 15 && idle->particles == 0);
  bool near = true;
  for (const VfxWorld::Particle& p : w.All()[0].emitters[0].particles) near = near && std::abs(p.pos.x - 3) < 1.f; // spawned at the object
  CHECK(near);
  idle->Play();
  w.Sync(s);
  CHECK(w.Instances() == 2);
  fire->Stop();
  w.Sync(s);
  for (int i = 0; i < 70; ++i) w.Step(VfxWorld::kStep);
  w.Sync(s);
  CHECK(fire->particles == 0 && idle->particles > 0 && w.Instances() == 1);
  s.Destroy("idle"); // its object went away: the effect stops emitting and ends
  w.Sync(s);
  for (int i = 0; i < 70; ++i) w.Step(VfxWorld::kStep);
  CHECK(w.Instances() == 0 && w.Alive() == 0);
  std::string why;
  CHECK(!w.Find("Nope", &why) && why.find("Nope") != std::string::npos);
  w.End();
  std::filesystem::remove_all(dir.parent_path(), ec);
}

TEST_CASE("vfx: saving keeps unedited lines, unknown modules and switched-off ones; an edit rewrites only its line (6-VFX P-2)") {
  const std::string text = std::string(kSmoke) + "{\"stage\":\"particle-update\",\"module\":\"Gravity\",\"value\":[0,-1,0],\"enabled\":false}\n";
  vfx::EffectDef d;
  std::string err;
  CHECK(vfx::ParseEffect(text, d, nullptr, &err));
  CHECK(vfx::SaveEffect(d).find("\"Warp\"") != std::string::npos);
  CHECK(!d.emitters[0].modules.back().enabled);
  vfx::Module& rate = d.emitters[0].modules[0];
  rate.value = {45, 45};
  rate.raw.clear();
  const std::string out = vfx::SaveEffect(d);
  CHECK(out.find("\"rate\":45") != std::string::npos && out.find("\"radius\":0.2}") != std::string::npos);
  vfx::EffectDef back;
  CHECK(vfx::ParseEffect(out, back, nullptr, &err));
  CHECK(back.emitters.size() == 1 && back.emitters[0].modules.size() == d.emitters[0].modules.size() && back.emitters[0].modules[0].value.lo == 45);
  CHECK(vfx::SaveEffect(back) == out);
  // every kind the editor can add writes a line the parser reads back the same
  vfx::EffectDef all;
  all.name = "All";
  vfx::EmitterDef e;
  for (vfx::Kind k : vfx::AllKinds()) e.modules.push_back(vfx::DefaultModule(k));
  all.emitters.push_back(e);
  vfx::EffectDef again;
  std::vector<std::string> problems;
  CHECK(vfx::ParseEffect(vfx::SaveEffect(all), again, &problems, &err));
  CHECK(problems.empty() && again.emitters[0].modules.size() == vfx::AllKinds().size());
  for (size_t i = 0; i < again.emitters[0].modules.size(); ++i)
    CHECK(vfx::ModuleLine(again.emitters[0].modules[i]) == vfx::ModuleLine(all.emitters[0].modules[i]));
}

TEST_CASE("vfx: a GPU emitter counts like the CPU one, falls back below Medium or without compute (6-VFX P-3)") {
  std::string gpuText = kSmoke;
  gpuText.replace(gpuText.find("\"loop\":true}"), 11, "\"loop\":true,\"sim\":\"gpu\"");
  auto cpu = Parse(kSmoke), gpu = Parse(gpuText.c_str());
  CHECK(gpu->emitters[0].gpu && !cpu->emitters[0].gpu);
  CHECK(vfx::SaveEffect(*gpu).find("\"sim\":\"gpu\"") != std::string::npos);
  VfxWorld a, b, low, none;
  for (VfxWorld* w : {&a, &b, &low, &none}) w->Reset();
  low.SetTier(QualityTier::Low);
  none.SetGpu(false);
  a.Play(cpu, {0, 1, 0}, {1, 0, 0, 0}, 7);
  for (VfxWorld* w : {&b, &low, &none}) w->Play(gpu, {0, 1, 0}, {1, 0, 0, 0}, 7);
  for (int i = 0; i < 180; ++i)
    for (VfxWorld* w : {&a, &b, &low, &none}) w->Step(VfxWorld::kStep);
  CHECK(a.Alive() > 20 && b.Alive() == a.Alive() && b.AliveOnGpu() == b.Alive());
  CHECK(b.Totals().spawned == a.Totals().spawned && b.Totals().died == a.Totals().died);
  CHECK(low.AliveOnGpu() == 0 && low.Alive() == a.Alive() && none.AliveOnGpu() == 0 && none.Alive() == a.Alive());
  CHECK(b.All()[0].emitters[0].gpu->pending.size() <= 8); // never drawn: does not grow
  b.Stop(b.All()[0].id, true);
  CHECK(b.Alive() == 0);
}

TEST_CASE("vfx: sub-emitters fire on death and collision, curl noise stirs, ribbons keep a trail (6-VFX P-4)") {
  const char* text = R"({"vfx":"E"}
{"emitter":"A","max":16,"loop":false}
{"stage":"emitter-update","module":"SpawnBurst","count":4}
{"stage":"particle-spawn","module":"Lifetime","value":1.5}
{"stage":"particle-update","module":"Gravity","value":[0,-9.8,0]}
{"stage":"particle-update","module":"Collision","plane":0,"bounce":0.4}
{"stage":"render","module":"Ribbon","length":0.3}
{"emitter":"Dust","max":200,"from":"A","on":"collision","inherit":0.25,"sim":"gpu"}
{"stage":"emitter-update","module":"SpawnBurst","count":3}
{"stage":"particle-spawn","module":"Lifetime","value":5}
{"stage":"particle-update","module":"CurlNoise","value":4,"frequency":1.5,"scroll":0.2}
{"emitter":"Puff","max":100,"from":"A","on":"death"}
{"stage":"emitter-update","module":"SpawnBurst","count":5}
{"stage":"particle-spawn","module":"Lifetime","value":0.2}
{"stage":"render","module":"Light","radius":4,"intensity":2}
)";
  auto d = Parse(text);
  CHECK(d->emitters.size() == 3);
  CHECK(d->emitters[0].feeds);
  CHECK(d->emitters[1].source == 0 && d->emitters[1].onCollision && d->emitters[1].NeedsCpu());
  CHECK(d->emitters[2].source == 0 && !d->emitters[2].onCollision && !d->emitters[2].sprite);
  const std::string saved = vfx::SaveEffect(*d);
  CHECK(saved.find("\"from\":\"A\",\"on\":\"collision\"") != std::string::npos);
  CHECK(Parse(saved.c_str())->emitters[1].source == 0);
  VfxWorld w;
  w.Reset();
  w.Play(d, {0, 1, 0}, {1, 0, 0, 0}, 3);
  for (int i = 0; i < 80; ++i) w.Step(VfxWorld::kStep); // 1.33 s: fallen 1 m and bounced, still alive
  CHECK(w.All().size() == 1);
  const auto& es = w.All()[0].emitters;
  CHECK(es[1].particles.size() >= 12); // 3 per hit, 4 drops
  CHECK(es[2].particles.empty());
  CHECK(es[0].trails.size() == es[0].particles.size());
  CHECK(es[0].trails[0].count > 4);
  float side = 0; // nothing but the noise moves the dust sideways
  for (const auto& p : es[1].particles) side += std::abs(p.pos.x) + std::abs(p.pos.z);
  CHECK(side / (float)es[1].particles.size() > 0.02f);
  for (int i = 0; i < 12; ++i) w.Step(VfxWorld::kStep); // past 1.5 s: the drops die
  CHECK(w.All().size() == 1);
  CHECK(w.All()[0].emitters[0].particles.empty());
  CHECK(w.All()[0].emitters[2].particles.size() == 20); // 5 per death
}


TEST_CASE("vfx custom module: a node graph moves particles; a broken one is reported on its node and skipped (P-5)") {
  const char* text = R"({"vfx":"C"}
{"emitter":"E","max":8,"loop":false}
{"stage":"emitter-update","module":"SpawnBurst","count":4}
{"stage":"particle-spawn","module":"Lifetime","value":1}
{"stage":"particle-spawn","module":"Size","value":0.5}
{"stage":"particle-update","module":"Custom","nodes":[{"id":"up","node":"Multiply","in":{"a":[0,60,0],"b":"dt"}},{"id":"v","node":"Add","in":{"a":"velocity","b":"up"}},{"id":"half","node":"Multiply","in":{"a":"size","b":0.5}}],"out":{"Velocity":"v","Size":"half"}}
{"stage":"particle-update","module":"Custom","nodes":[{"id":"bad","node":"TextureSample"}],"out":{"Color":"bad"}}
{"stage":"render","module":"Sprite"}
)";
  auto def = std::make_shared<vfx::EffectDef>();
  std::vector<std::string> problems;
  std::string error;
  CHECK(vfx::ParseEffect(text, *def, &problems, &error));
  bool onNode = false;
  for (const std::string& p : problems) onNode = onNode || p.find("Custom node bad") != std::string::npos;
  CHECK(onNode);
  const std::vector<vfx::Module>& modules = def->emitters[0].modules;
  CHECK(modules[3].program != nullptr);
  CHECK(modules[4].program == nullptr && !modules[4].graphErrors.empty() && modules[4].graphErrors[0].first == "bad");

  VfxWorld w;
  w.Reset();
  w.Play(def, {0, 0, 0}, {1, 0, 0, 0}, 3);
  w.Step(VfxWorld::kStep);
  const auto& particles = w.All()[0].emitters[0].particles;
  CHECK(particles.size() == 4);
  CHECK(std::abs(particles[0].vel.y - 1.0f) < 1e-4f); // 60 m/s² for one step
  CHECK(std::abs(particles[0].size - 0.25f) < 1e-6f);
  CHECK(particles[0].color == glm::vec4(1)); // the broken module did nothing

  vfx::Module copy = modules[3];
  copy.raw.clear();
  const std::string line = vfx::ModuleLine(copy);
  CHECK(line.find("\"nodes\":[") != std::string::npos);
  vfx::EffectDef again;
  CHECK(vfx::ParseEffect("{\"vfx\":\"C\"}\n{\"emitter\":\"E\"}\n" + line + "\n", again, nullptr, &error));
  CHECK(again.emitters[0].modules[0].program != nullptr);
  CHECK(vfx::DefaultModule(vfx::Kind::Custom).program != nullptr); // what "모듈 추가" puts in
}

TEST_CASE("vfx system parameters: \"@name\" in modules and Custom inputs, set per instance from a script or Graph (P-5)") {
  const char* text = R"({"vfx":"P","params":{"rate":60,"tint":[1,0,0],"lift":2,"age":1}}
{"emitter":"E","max":200}
{"stage":"emitter-update","module":"SpawnRate","rate":"@rate"}
{"stage":"particle-spawn","module":"Lifetime","value":5}
{"stage":"particle-spawn","module":"Color","value":"@tint"}
{"stage":"particle-spawn","module":"Size","value":"@missing"}
{"stage":"particle-update","module":"Custom","nodes":[{"id":"v","node":"Multiply","in":{"a":[0,1,0],"b":"lift"}}],"out":{"Velocity":"v"}}
{"stage":"render","module":"Sprite"}
)";
  auto def = std::make_shared<vfx::EffectDef>();
  std::vector<std::string> problems;
  std::string error;
  CHECK(vfx::ParseEffect(text, *def, &problems, &error));
  CHECK(def->params.size() == 3); // "age" is a built-in input, so it is refused
  CHECK(problems.size() == 2);    // age, @missing
  const std::vector<vfx::Module>& modules = def->emitters[0].modules;
  CHECK(modules[0].param == 0 && modules[2].param == 1 && modules[3].param == -1 && modules[4].program != nullptr);
  vfx::Module copy = modules[2];
  copy.raw.clear();
  CHECK(vfx::ModuleLine(copy).find("\"value\":\"@tint\"") != std::string::npos);

  VfxWorld w;
  w.Reset();
  const uint32_t a = w.Play(def, {0, 0, 0}, {1, 0, 0, 0}, 3);
  const uint32_t b = w.Play(def, {0, 0, 0}, {1, 0, 0, 0}, 3);
  CHECK(w.SetParam(b, "rate", glm::vec4(120)));
  CHECK(w.SetParam(b, "tint", glm::vec4(0, 1, 0, 1)));
  CHECK(w.SetParam(b, "lift", glm::vec4(-3)));
  CHECK(!w.SetParam(b, "nothing", glm::vec4(1)));
  for (int i = 0; i < 60; ++i) w.Step(VfxWorld::kStep);
  const auto &first = w.All()[0].emitters[0].particles, &second = w.All()[1].emitters[0].particles;
  CHECK(w.All()[0].id == a);
  CHECK(first.size() >= 59 && first.size() <= 60);
  CHECK(second.size() >= 119 && second.size() <= 120);
  CHECK(first[0].color == glm::vec4(1, 0, 0, 1));
  CHECK(second[0].color == glm::vec4(0, 1, 0, 1));
  CHECK(std::abs(first[0].vel.y - 2.f) < 1e-5f);
  CHECK(std::abs(second[0].vel.y + 3.f) < 1e-5f);

  Scene scene; // the script / Graph request
  CommandBus bus{scene};
  VfxWorld& live = VfxWorld::Instance();
  live.Reset();
  const uint32_t id = live.Play(def, {0, 0, 0}, {1, 0, 0, 0}, 3);
  const std::string ok = HandleScriptRequest(scene, bus, std::format(R"({{"op":"vfx.set","effect":{},"name":"tint","value":[0,0,1]}})", id));
  CHECK(ok.find("\"ok\":true") != std::string::npos);
  CHECK(VfxWorld::ParamValue(live.All()[0], 1) == glm::vec4(0, 0, 1, 1));
  CHECK(HandleScriptRequest(scene, bus, std::format(R"({{"op":"vfx.set","effect":{},"name":"nope","value":1}})", id)).find("\"ok\":false") != std::string::npos);
  live.Reset();
}

TEST_CASE("vfx graph document: a Custom module as graph nodes and back, errors on nodes (P-5)") {
  const std::string graph = R"("nodes":[{"id":"push","node":"Multiply","in":{"a":[0,6,0],"b":"dt"}},{"id":"v","node":"Add","in":{"a":"velocity","b":"push"}}],"out":{"Velocity":"v","Size":0.5})";
  auto g = bdg::VfxGraphToNodes(graph);
  CHECK(g->Find("out") && g->Find("out")->op == "Mat.Particle");
  CHECK(g->Find("v") && g->Find("v")->error.empty() && g->Find("v")->x > g->Find("push")->x);
  const std::string back = bdg::NodesToVfxGraph(*g);
  CHECK(back.find("\"Velocity\":\"v\"") != std::string::npos && back.find("\"Size\":0.5") != std::string::npos);
  CHECK(back.find("\"outPos\":[") != std::string::npos);
  std::vector<MatCompileError> errors;
  auto lines = bdg::VfxGraphToNodes(back);
  CHECK(lines->Find("v")->x == g->Find("v")->x);
  auto bad = bdg::VfxGraphToNodes(R"("nodes":[{"id":"t","node":"TextureSample"}],"out":{"Color":"t"})");
  CHECK(!bad->Find("t")->error.empty());
}

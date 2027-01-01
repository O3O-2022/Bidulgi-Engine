// GI Tier 1, first part (round 6): the traced probe grid — light leaks through thin walls, reaction to a light switched
// on, probes inside geometry, multi-bounce, scene rebuilds.
#include "bdg_test.h"
#include "Render3D/DynamicGI.h"
#include "Render3D/PathReference.h"
#include <cmath>
#include <cstring>
#include <glm/gtc/matrix_transform.hpp>
#include <memory>

using namespace bdg;

namespace {
struct World {
  std::vector<std::unique_ptr<Mesh3D>> meshes;
  std::vector<DrawItem3D> items;
  void Box(const glm::vec3& centre, const glm::vec3& size, Color albedo = {0.7f, 0.7f, 0.7f, 1}) {
    auto m = std::make_unique<Mesh3D>();
    m->source = std::make_shared<MeshData>(MakeBox(1, 1, 1));
    m->indexCount = (uint32_t)m->source->indices.size();
    m->contentHash = 0x1234;
    DrawItem3D it;
    it.mesh = m.get();
    it.model = glm::scale(glm::translate(glm::mat4(1.f), centre), size);
    it.material.baseColor = albedo;
    items.push_back(it);
    meshes.push_back(std::move(m));
  }
};
// A closed room (x 0..4, y 0..3, z -2..2) with 5 cm walls on a big sunlit ground; the probe grid (1 m cells) spans
// inside and outside, so outside probes sit half a metre from the inner wall faces.
void Room(World& w) {
  w.Box({0, -0.5f, 0}, {40, 1, 40});
  const float t = 0.05f;
  w.Box({0, 1.5f, 0}, {t, 3, 4 + t});  // west wall (x = 0), overlapping the corners
  w.Box({4, 1.5f, 0}, {t, 3, 4 + t});  // east wall
  w.Box({2, 1.5f, -2}, {4, 3, t});     // north
  w.Box({2, 1.5f, 2}, {4, 3, t});      // south
  w.Box({2, 3, 0}, {4 + t, t, 4 + t}); // roof
}
Light3D Sun() {
  Light3D l;
  l.toLight = glm::normalize(glm::vec3(-0.6f, 1, 0.3f));
  l.color = {1, 0.95f, 0.9f, 1};
  l.intensity = 3;
  l.shadows = true;
  l.background.draw = true;
  return l;
}
ProbeVolume3D Grid() {
  ProbeVolume3D v;
  v.boxMin = {-4, 0, -4};
  v.boxMax = {4, 4, 4};
  v.count = {8, 4, 8};
  return v;
}
}

TEST_CASE("GI Tier 1: traced probe grid, no light through thin walls, quick reaction to a light (round 6)") {
  World w;
  Room(w);
  DynamicGI gi;
  gi.Configure(Grid());
  CHECK(gi.SetScene(w.items));
  CHECK(!gi.SetScene(w.items)); // unchanged: not rebuilt
  CHECK(gi.Triangles() == 6 * 12);
  const Light3D sun = Sun();
  DynamicGI::Settings s;
  s.probesPerUpdate = (int)gi.Probes(); // every probe each update (the renderer spreads them over frames)
  for (int i = 0; i < 6; ++i) gi.Update(sun, s);
  CHECK(gi.RaysTraced() == 6 * gi.Probes() * 64);
  // outside on the sunlit ground: bright; inside the closed room: dark, though probes outside are half a metre away
  const glm::vec3 out = gi.Irradiance({-1.5f, 0.05f, 0}, {0, 1, 0});
  const glm::vec3 inVis = gi.Irradiance({0.3f, 0.05f, 0}, {0, 1, 0}, true), inLeak = gi.Irradiance({0.3f, 0.05f, 0}, {0, 1, 0}, false);
  const float o = out.r + out.g + out.b, iv = inVis.r + inVis.g + inVis.b, il = inLeak.r + inLeak.g + inLeak.b;
  std::printf("       outside %.3f  inside with visibility %.4f  without %.4f\n", o, iv, il);
  CHECK(o > 0.2f);
  CHECK(il > o * 0.15f); // without visibility the outside probes light the inside
  CHECK(iv < il * 0.1f && iv < o * 0.02f);
  // a light switched on inside the room: most of its light shows within a few updates
  Light3D lit = sun;
  LocalLight3D lamp;
  lamp.position = {2, 2.2f, 0};
  lamp.range = 6;
  lamp.intensity = 20;
  lamp.color = {1, 0.4f, 0.2f, 1};
  lit.locals.push_back(lamp);
  const glm::vec3 floorP{1.5f, 0.05f, 0.5f}, up{0, 1, 0};
  std::vector<float> trace;
  for (int i = 0; i < 12; ++i) {
    gi.Update(lit, s);
    const glm::vec3 e = gi.Irradiance(floorP, up);
    trace.push_back(e.r);
  }
  const float final = trace.back();
  int reach = 0;
  while (reach < (int)trace.size() && trace[reach] < 0.9f * final) ++reach;
  std::printf("       light on: 90%% after %d update(s) of every probe (final %.3f)\n", reach + 1, final);
  CHECK(final > iv * 5 && reach + 1 <= 5);
  // the west wall taken away (the visibility masks are traced again): the sun comes in
  std::vector<DrawItem3D> open = w.items;
  open.erase(open.begin() + 1);
  CHECK(gi.SetScene(open));
  for (int i = 0; i < 6; ++i) gi.Update(sun, s);
  const glm::vec3 opened = gi.Irradiance({0.3f, 0.05f, 0}, {0, 1, 0});
  CHECK(opened.r + opened.g + opened.b > iv * 20);
  // probes inside a solid block are switched off
  World solid;
  Room(solid);
  solid.Box({-2.5f, 1, -2.5f}, {2.2f, 2.2f, 2.2f}); // holds the probes at (-2.5, 0.5 / 1.5, -2.5)
  DynamicGI g2;
  g2.Configure(Grid());
  CHECK(g2.SetScene(solid.items));
  g2.Update(sun, s);
  CHECK(g2.InsideProbes() >= 2);
  // another grid starts over
  ProbeVolume3D other = Grid();
  other.count = {4, 2, 4};
  gi.Configure(other);
  CHECK(gi.Probes() == 32 && gi.SH()[3] == 0.f);
}

TEST_CASE("GI lookups stay in main(): a generated surface function gets the same probe, volume and lightmap light (round 8)") {
  const std::string standard = Renderer3D::FragmentSource();
  const std::string generated = Renderer3D::FragmentSource("Surface EvalSurface() { Surface s; s.baseColor = vec3(1.0); return s; }");
  for (const std::string* fs : {&standard, &generated}) {
    const size_t mainAt = fs->find("void main()");
    CHECK(mainAt != std::string::npos);
    CHECK(fs->find("VolumeIrradiance(vWorld", mainAt) != std::string::npos); // the probe volume, read in main(), after the surface
    CHECK(fs->find("EvalSurface()", mainAt) != std::string::npos);
  }
  CHECK(generated.find("s.baseColor = vec3(1.0)") != std::string::npos);
}

// ---- Brightness against a brute-force path trace (round 8) --------------------------------------------------------------
// The same room with light walls (one red, one green), a hole in the roof for the sun, a doorway to a sunlit ground: the
// traced probe grid's ambient light (irradiance / pi, what the shader adds to the surface colour) at points on the walls,
// ceiling and floor against many cosine-distributed paths through the same triangles, bounced up to 12 times.
TEST_CASE("GI Tier 1: brightness within 20 % of a brute-force path trace of the same room (round 8)") {
  World w;
  const Color white{0.8f, 0.8f, 0.8f, 1}, red{0.8f, 0.1f, 0.1f, 1}, green{0.1f, 0.7f, 0.1f, 1};
  w.Box({0, -0.5f, 0}, {40, 1, 40}, {0.35f, 0.35f, 0.35f, 1});                        // ground, outside too
  w.Box({2, -0.025f, 0}, {4, 0.05f, 4}, white);                                         // the room's floor (x 0..4, z -2..2)
  const float t = 0.1f;
  w.Box({0, 1.5f, 0}, {t, 3, 4 + t}, red);                                              // west wall
  w.Box({4, 1.5f, 0}, {t, 3, 4 + t}, green);                                            // east wall
  w.Box({2, 1.5f, -2}, {4, 3, t}, white);                                               // north wall
  w.Box({0.7f, 1.5f, 2}, {1.4f, 3, t}, white);                                          // south wall, left of the doorway (x 1.4..2.6)
  w.Box({3.3f, 1.5f, 2}, {1.4f, 3, t}, white);                                          // right of it
  w.Box({2, 2.5f, 2}, {1.2f, 1, t}, white);                                             // above it (the doorway is 2 m high)
  w.Box({2, 3, -1.25f}, {4 + t, t, 1.5f}, white);                                       // roof around a 1.5 x 1.5 hole (z -0.5..1)
  w.Box({2, 3, 1.5f}, {4 + t, t, 1.0f}, white);
  w.Box({0.625f, 3, 0.25f}, {1.25f, t, 1.5f}, white);
  w.Box({3.375f, 3, 0.25f}, {1.25f, t, 1.5f}, white);
  Light3D sun = Sun();
  sun.background.draw = false;
  sun.sky = {0.4f, 0.5f, 0.7f, 1};
  sun.ground = {0.15f, 0.15f, 0.15f, 1};
  sun.intensity = 4;
  sun.toLight = glm::normalize(glm::vec3(-0.25f, 1, 0.2f));
  DynamicGI gi;
  ProbeVolume3D v;
  v.boxMin = {-0.5f, -0.5f, -2.5f};
  v.boxMax = {4.5f, 3.5f, 2.5f};
  v.count = {10, 8, 10}; // 0.5 m cells
  gi.Configure(v);
  gi.SetScene(w.items);
  DynamicGI::Settings s;
  s.probesPerUpdate = (int)gi.Probes();
  s.raysPerProbe = 256;
  for (int i = 0; i < 14; ++i) gi.Update(sun, s);
  PathReference ref;
  ref.light = sun;
  ref.L = glm::normalize(sun.toLight);
  ref.sky = [&](const glm::vec3& d) { return gi.Sky(sun, d); };
  ref.Build(w.items);
  struct P { glm::vec3 at, n; const char* name; };
  const P pts[] = {{{0.15f, 1.2f, -0.8f}, {1, 0, 0}, "red wall"},     {{0.15f, 1.2f, 0.8f}, {1, 0, 0}, "red wall 2"},
                   {{3.85f, 1.2f, -0.8f}, {-1, 0, 0}, "green wall"},  {{3.85f, 1.2f, 0.8f}, {-1, 0, 0}, "green wall 2"},
                   {{2.0f, 1.2f, -1.85f}, {0, 0, 1}, "north wall"},   {{1.0f, 1.0f, -1.85f}, {0, 0, 1}, "north wall 2"},
                   {{3.0f, 1.0f, -1.85f}, {0, 0, 1}, "north wall 3"}, {{1.0f, 0.05f, -1.0f}, {0, 1, 0}, "floor"},
                   {{3.0f, 0.05f, -1.0f}, {0, 1, 0}, "floor 2"},      {{2.0f, 0.05f, -1.5f}, {0, 1, 0}, "floor 3"},
                   {{1.0f, 2.95f, -1.0f}, {0, -1, 0}, "ceiling"},     {{3.0f, 2.95f, -1.5f}, {0, -1, 0}, "ceiling 2"}};
  double err = 0;
  int n = 0;
  for (const P& p : pts) {
    const glm::vec3 r = ref.Ambient(p.at, p.n, 4000), g = gi.Irradiance(p.at, p.n);
    const float rs = r.x + r.y + r.z, gs = g.x + g.y + g.z;
    const double e = std::fabs(gs - rs) / std::max(rs, 0.02f);
    std::printf("       %-13s reference %.3f %.3f %.3f  traced %.3f %.3f %.3f  (%+.0f %%)\n", p.name, r.x, r.y, r.z, g.x, g.y, g.z, 100.0 * (gs - rs) / std::max(rs, 0.02f));
    err += e;
    ++n;
  }
  std::printf("       mean error %.1f %%\n", 100.0 * err / n);
  CHECK(err / n < 0.2);
}

TEST_CASE("GI Tier 1: a metallic factor of 1 with a metal map that is 0 leaves the surface's colour (imported materials, round 9)") {
  World w;
  w.Box({0, 0, 0}, {1, 1, 1}, {0.6f, 0.6f, 0.6f, 1});
  w.items[0].material.metallic = 1.f; // the glTF factor
  w.items[0].material.metalRoughMap.id = 77;
  DynamicGI gi;
  ProbeVolume3D v;
  v.boxMin = {-2, -2, -2};
  v.boxMax = {2, 2, 2};
  v.count = {2, 2, 2};
  gi.Configure(v);
  gi.SetScene(w.items, [](TextureHandle) { return glm::vec3(0.f); }); // every map reads 0: the stone and wood of an imported scene
  CHECK(gi.Albedos().size() == 12);
  CHECK(std::fabs(gi.Albedos()[0].x - 0.6f) < 1e-4f);
}

TEST_CASE("GI Tier 1: rays traced on a worker give the same grid as the same update on this thread (GI trace off the render thread)") {
  World w;
  Room(w);
  const Light3D sun = Sun();
  DynamicGI::Settings s;
  s.probesPerUpdate = 5; // a few probes: the renderer's settled state is one or two
  s.raysPerProbe = 256;
  s.hysteresis = 0.9f;
  DynamicGI a, b;
  for (DynamicGI* g : {&a, &b}) {
    g->Configure(Grid());
    CHECK(g->SetScene(w.items));
    DynamicGI::Settings all = s;
    all.probesPerUpdate = (int)g->Probes();
    g->Update(sun, all); // seeded alike
  }
  for (int i = 0; i < 4; ++i) {
    a.Update(sun, s);
    b.StartUpdate(sun, s);
    CHECK(b.Pending());
    b.Sync(); // a reader that cannot know waits
    double us = 0;
    CHECK(b.Finish(&us) == 5);
    CHECK(!b.Pending());
    CHECK(us > 0);
  }
  CHECK(a.SH() == b.SH());
  CHECK(a.Visibility().size() == b.Visibility().size() &&
        std::memcmp(a.Visibility().data(), b.Visibility().data(), a.Visibility().size() * sizeof(float)) == 0); // (the mask words are bits, some are NaN as floats)
  CHECK(a.RaysTraced() == b.RaysTraced());
  b.StartUpdate(sun, s); // a job still running when the object goes away is waited for
}

TEST_CASE("GI Tier 1: light and scene changed between worker updates, a renderer-like loop, and an object destroyed with a job running (ASan)") {
  World w;
  Room(w);
  Light3D sun = Sun();
  DynamicGI::Settings s;
  s.probesPerUpdate = 3;
  s.raysPerProbe = 64;
  s.hysteresis = 0.8f;
  for (int round = 0; round < 3; ++round) { // the grid is destroyed while a job runs, three times
    auto gi = std::make_unique<DynamicGI>();
    gi->Configure(Grid());
    gi->SetScene(w.items);
    DynamicGI::Settings all = s;
    all.probesPerUpdate = (int)gi->Probes();
    gi->Update(sun, all);
    for (int i = 0; i < 8; ++i) {
      gi->StartUpdate(sun, s);
      sun.intensity = 1.f + (float)(i % 3); // the caller's light changes while the worker runs: the worker has its own copy
      sun.locals.push_back({});
      sun.locals.back().position = {2, 1, 0};
      sun.locals.back().range = 4;
      sun.locals.back().intensity = 2;
      gi->Finish();
      if (i == 4) { // the scene changes between jobs (nothing runs now)
        w.items[1].model = glm::translate(w.items[1].model, glm::vec3(0.f, 0.f, 0.1f));
        gi->SetScene(w.items);
        gi->Scale(0.5f);
      }
      (void)gi->Irradiance({1, 1, 0}, {0, 1, 0}); // a reader after Finish
    }
    gi->StartUpdate(sun, s);
    gi.reset(); // waits for the job
  }
  CHECK(true);
}

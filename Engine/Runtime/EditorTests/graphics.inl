// Scripted editor checks: graphics, round 6 (lane A): TAA, SSR, volumetric fog, realtime GI (Tier 1), DDS textures, view modes, the Scene view toolbar.
// Included by Engine.cpp after the other EditorTests files. New checks: register with BDG_EDITOR_TEST.
#include "Core/DDS.h"
#include "Render3D/DynamicGI.h"
#include "Render3D/PathReference.h"
#include "Render3D/RtReflect.h"
#include <map>
#include <execution>
#include <numeric>

namespace gfxtest {
// Bottom-up RGBA8 rows of the Scene view's last picture.
struct Shot { int32_t w = 0, h = 0; std::vector<uint8_t> px; };
Shot Grab(bdg_engine* e) {
  Shot s;
  e->sceneView->ReadPixels(s.w, s.h, s.px);
  return s;
}
// Mean absolute difference (0..255 per channel) between two pictures over the pixels near edges of the reference
// (where its luminance changes by more than 24 between neighbours): what aliasing does.
double EdgeError(const Shot& a, const Shot& ref) {
  if (a.w != ref.w || a.h != ref.h || a.px.size() != ref.px.size() || ref.w < 3 || ref.h < 3) return -1;
  auto lum = [&](const Shot& s, int x, int y) {
    const uint8_t* p = &s.px[((size_t)y * s.w + x) * 4];
    return 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
  };
  double sum = 0;
  size_t n = 0;
  for (int y = 1; y < ref.h - 1; ++y)
    for (int x = 1; x < ref.w - 1; ++x) {
      const double c = lum(ref, x, y);
      const double g = std::max({std::fabs(c - lum(ref, x + 1, y)), std::fabs(c - lum(ref, x - 1, y)), std::fabs(c - lum(ref, x, y + 1)),
                                 std::fabs(c - lum(ref, x, y - 1))});
      if (g < 24) continue;
      for (int k = 0; k < 3; ++k) sum += std::fabs((double)a.px[((size_t)y * a.w + x) * 4 + k] - ref.px[((size_t)y * ref.w + x) * 4 + k]);
      n += 3;
    }
  return n ? sum / (double)n : -1;
}
// The same view rendered at `factor` x the size and box-filtered down: a supersampled reference picture.
Shot Supersampled(bdg_engine* e, float scale, int factor) {
  Shot s;
  bdg::Widget* view = e->editor->Find("scene");
  if (!view) return s;
  const Shot small = Grab(e);
  e->sceneView->Render(*e->model, e->assetsOpen ? &e->assets : nullptr, *view, scale * (float)factor);
  const Shot big = Grab(e);
  if (small.w <= 0 || big.w <= 0) return s;
  s.w = small.w;
  s.h = small.h;
  s.px.assign((size_t)s.w * s.h * 4, 0);
  for (int y = 0; y < s.h; ++y)
    for (int x = 0; x < s.w; ++x) {
      const int x0 = x * big.w / s.w, x1 = std::max((x + 1) * big.w / s.w, x0 + 1), y0 = y * big.h / s.h, y1 = std::max((y + 1) * big.h / s.h, y0 + 1);
      for (int k = 0; k < 4; ++k) {
        int sum = 0, n = 0;
        for (int yy = y0; yy < y1; ++yy)
          for (int xx = x0; xx < x1; ++xx, ++n) sum += big.px[((size_t)yy * big.w + xx) * 4 + k];
        s.px[((size_t)y * s.w + x) * 4 + k] = (uint8_t)((sum + n / 2) / std::max(n, 1));
      }
    }
  return s;
}
// Sum of absolute luminance Laplacians: how much fine detail / edge contrast a picture has.
double Detail(const Shot& s) {
  double sum = 0;
  auto lum = [&](int x, int y) {
    const uint8_t* p = &s.px[((size_t)y * s.w + x) * 4];
    return 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
  };
  for (int y = 1; y < s.h - 1; ++y)
    for (int x = 1; x < s.w - 1; ++x) sum += std::fabs(4 * lum(x, y) - lum(x + 1, y) - lum(x - 1, y) - lum(x, y + 1) - lum(x, y - 1));
  return sum;
}
void Run(bdg::EditorModel* m, const char* name, const std::string& target, const std::string& args) {
  bdg::Command c;
  c.name = name;
  c.target = target;
  c.args = args;
  std::string err;
  if (!m->bus.Execute(c, &err)) bdg::LogError("graphics test: {} {}: {}", name, target, err);
}
// A fresh scene: sun, sky, a dark ground, thin rotated bars against the sky (hard edges at every angle).
void BarScene(bdg_engine* e) {
  bdg::EditorModel* m = e->model.get();
  m->NewScene(bdg::SceneTemplate::Empty);
  for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
  Run(m, "add", "", R"({"id":"gsun","name":"Sun"})");
  Run(m, "set", "gsun", R"({"path":"Transform.rotation","value":[-50,30,0]})");
  Run(m, "addcomp", "gsun", R"({"type":"Light","value":{"type":"Directional","intensity":3}})");
  for (int i = 0; i < 6; ++i) {
    const std::string id = std::format("bar{}", i);
    Run(m, "add", "", std::format(R"({{"id":"{}","name":"Bar"}})", id));
    Run(m, "set", id, std::format(R"({{"path":"Transform.position","value":[{},{},0]}})", -2.5f + i * 1.0f, 1.2f + 0.15f * (i % 3)));
    Run(m, "set", id, std::format(R"({{"path":"Transform.rotation","value":[0,{},{}]}})", 10 * i, 8 + i * 13));
    Run(m, "set", id, R"({"path":"Transform.scale","value":[2.4,0.06,0.06]})");
    Run(m, "addcomp", id, R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_Ground"}})");
  }
  bdg::SceneView* sv = e->sceneView.get();
  sv->showGrid = false;
  sv->iconSize = 0;
  sv->camera.pivot = {0, 1.3f, 0};
  sv->camera.yaw = 0;
  sv->camera.pitch = 0;
  sv->camera.distance = 6;
  m->SetSelection({});
}
}

// BDG_TAA_TEST=1: thin bars against the sky drawn without anti-aliasing, 4x supersampled (the reference: the same
// view at 4 x 4 the pixels, box filtered), with FXAA and with TAA (after 24 still frames); the error near edges against
// the reference must fall with TAA to well under the no-AA error. Also: TAA reports its history and jitter, a camera cut starts over, a small camera move keeps it.
namespace taatest {
double none = -1, fxaa = -1, taa = -1;
std::string history = "-", sharpen = "-", cut = "-", move = "-";
gfxtest::Shot ref, noAA, soft;
}
void InjectTaaTest(bdg_engine* e, int frame, float scale) {
  using namespace taatest;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv) return;
  auto base = [] {
    bdg::QualitySettings q = bdg::QualityPreset(bdg::QualityTier::Medium);
    q.fxaa = false;
    q.taa = false;
    q.msaa = 1;
    q.bloom = false;
    return q;
  };
  if (frame == 2) {
    gfxtest::BarScene(e);
    sv->quality = base();
  }
  if (frame == 6) {
    noAA = gfxtest::Grab(e);
    ref = gfxtest::Supersampled(e, scale, 4); // 16 samples per pixel, box filtered
    none = gfxtest::EdgeError(noAA, ref);
    sv->quality = base();
    sv->quality.fxaa = true;
  }
  if (frame == 9) {
    fxaa = gfxtest::EdgeError(gfxtest::Grab(e), ref);
    sv->quality = base();
    sv->quality.taa = true;
    sv->quality.taaSharpen = 0; // the resolve itself against the box-filtered reference
  }
  if (frame == 36) {
    const gfxtest::Shot t = gfxtest::Grab(e);
    soft = t;
    if (const char* dump = std::getenv("BDG_TAA_DUMP")) { // pictures for a look (no AA, reference, TAA)
      bdg::WritePNG((std::string(dump) + "_none.png").c_str(), noAA.w, noAA.h, noAA.px.data(), true);
      bdg::WritePNG((std::string(dump) + "_ref.png").c_str(), ref.w, ref.h, ref.px.data(), true);
      bdg::WritePNG((std::string(dump) + "_taa.png").c_str(), t.w, t.h, t.px.data(), true);
    }
    taa = gfxtest::EdgeError(t, ref);
    const bdg::RenderStats& st = sv->LastStats();
    history = st.taa && st.taaHistory && (st.jitterX != 0 || st.jitterY != 0) ? "1" : "0";
    sv->quality.taaSharpen = 0.5f;
  }
  if (frame == 40) { // the sharpen pass raises local contrast
    sharpen = gfxtest::Detail(gfxtest::Grab(e)) > gfxtest::Detail(soft) * 1.05 ? "1" : "0";
    sv->camera.yaw += 90; // a cut: no history on the next frame
  }
  if (frame == 41 || frame == 42) { // the frame after the cut has no history
    if (sv->LastStats().taa && !sv->LastStats().taaHistory) cut = "1";
    else if (frame == 42 && cut != "1") cut = "0";
    if (frame == 42) sv->camera.yaw -= 90;
  }
  if (frame == 46) sv->camera.yaw += 0.5f; // a small move keeps the history
  if (frame == 48) move = sv->LastStats().taaHistory ? "1" : "0";
}
void ReportTaaTest(bdg_engine*) {
  using namespace taatest;
  const bool better = none > 0 && taa >= 0 && taa < none * 0.6;
  bdg::LogInfo("taa test: edges none={:.2f} fxaa={:.2f} taa={:.2f} better={} history={} sharpen={} cut={} move={}", none, fxaa, taa, better ? 1 : 0,
               history, sharpen, cut, move);
}
BDG_EDITOR_TEST("BDG_TAA_TEST", InjectTaaTest, ReportTaaTest)

// BDG_SSR_TEST=1 with BDG_ASSETS = Tests/RenderReference/Assets and BDG_SCENE_FILE = its RenderReference.scene: at
// bookmark 1 (the material matrix) a mirror floor (MI_Matrix_r0_m6: metal, roughness 0) and a red box on it are
// added; high tier with SSR off, then on. Checks: where the box's mirror image falls the floor turns red with SSR (the
// probe there shows the sky), a mirror point whose reflection leaves the picture keeps the probe / sky reflection
// (fallback), a rough floor (MI_Matrix_r6_m6) gets no SSR (roughness fade), the stats say SSR ran.
namespace ssrtest {
std::string mirror = "-", fallback = "-", rough = "-", ran = "-";
gfxtest::Shot off;
}
void InjectSsrTest(bdg_engine* e, int frame, float) {
  using namespace ssrtest;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv) return;
  auto pixel = [&](const gfxtest::Shot& s, const glm::vec3& p, int c) { // channel c at the pixel showing world point p
    float px = 0, py = 0;
    if (!bdg::ProjectToPixel(sv->camera.ToCamera(), s.w, s.h, p, px, py)) return -1;
    const int x = std::clamp((int)px, 0, s.w - 1), y = std::clamp((int)py, 0, s.h - 1);
    return (int)s.px[((size_t)y * s.w + x) * 4 + c];
  };
  const glm::vec3 image{0, 0.005f - 0.45f, 2.65f}; // mirror image of the box's front face centre (box 0.9 m at z 2.2)
  const glm::vec3 open{3.2f, 0.005f, 3.4f};        // a floor point beside the matrix: it mirrors the sky
  if (frame == 2) {
    sv->JumpToBookmark(*m, 1);
    gfxtest::Run(m, "add", "", R"({"id":"ssrfloor","name":"Mirror"})");
    gfxtest::Run(m, "set", "ssrfloor", R"({"path":"Transform.position","value":[0,0.005,2.4]})");
    gfxtest::Run(m, "set", "ssrfloor", R"({"path":"Transform.scale","value":[7,1,2.8]})");
    gfxtest::Run(m, "addcomp", "ssrfloor", R"({"type":"MeshRenderer","value":{"mesh":"Plane","material":"MI_Matrix_r0_m6"}})");
    gfxtest::Run(m, "add", "", R"({"id":"ssrbox","name":"Red box"})");
    gfxtest::Run(m, "set", "ssrbox", R"({"path":"Transform.position","value":[0,0.455,2.2]})");
    gfxtest::Run(m, "set", "ssrbox", R"({"path":"Transform.scale","value":[0.9,0.9,0.9]})");
    gfxtest::Run(m, "addcomp", "ssrbox", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_AxisX"}})");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.ssr = false;
  }
  if (frame == 8) {
    off = gfxtest::Grab(e);
    sv->quality.ssr = true;
  }
  if (frame == 12) {
    const gfxtest::Shot on = gfxtest::Grab(e);
    if (const char* dump = std::getenv("BDG_SSR_DUMP")) {
      bdg::WritePNG((std::string(dump) + "_off.png").c_str(), off.w, off.h, off.px.data(), true);
      bdg::WritePNG((std::string(dump) + "_on.png").c_str(), on.w, on.h, on.px.data(), true);
    }
    ran = sv->LastStats().ssr ? "1" : "0";
    const int rOn = pixel(on, image, 0), gOn = pixel(on, image, 1), rOff = pixel(off, image, 0), gOff = pixel(off, image, 1);
    mirror = rOn > gOn * 1.6 && rOn > 60 && !(rOff > gOff * 1.6) ? "1" : std::format("0(on {},{} off {},{})", rOn, gOn, rOff, gOff);
    int diff = 0;
    for (int c = 0; c < 3; ++c) diff = std::max(diff, std::abs(pixel(on, open, c) - pixel(off, open, c)));
    fallback = pixel(on, open, 0) >= 0 && diff <= 6 ? "1" : std::format("0({})", diff);
    gfxtest::Run(m, "set", "ssrfloor", R"({"path":"MeshRenderer.material","value":"MI_Matrix_r6_m6"})");
    sv->quality.ssr = false;
  }
  if (frame == 16) {
    off = gfxtest::Grab(e);
    sv->quality.ssr = true;
  }
  if (frame == 20) {
    const gfxtest::Shot on = gfxtest::Grab(e);
    int diff = 0;
    for (int c = 0; c < 3; ++c) diff = std::max(diff, std::abs(pixel(on, image, c) - pixel(off, image, c)));
    rough = diff <= 4 ? "1" : std::format("0({})", diff);
  }
}
void ReportSsrTest(bdg_engine*) {
  using namespace ssrtest;
  bdg::LogInfo("ssr test: ran={} mirror={} fallback={} rough={}", ran, mirror, fallback, rough);
}
BDG_EDITOR_TEST("BDG_SSR_TEST", InjectSsrTest, ReportSsrTest)

// BDG_FOG_TEST=1: a dark back wall 25 m away, a roof over the left half (the sun straight above: the left air is in
// shadow), a red point light in the shaded half, a post volume with volumetric fog; high tier, fog off then on.
// What the fog adds (on - off) is compared: the lit air glows more than the shaded air (the sun's shadow cuts the
// fog), the air around the red light glows red, and with a height falloff the fog in front of the wall's top is
// thinner than at its foot. The stats say the froxel fog ran; medium tier does not run it.
namespace fogtest {
std::string ran = "-", shafts = "-", glow = "-", height = "-", tiers = "-";
gfxtest::Shot off, uniform;
}
void InjectFogTest(bdg_engine* e, int frame, float) {
  using namespace fogtest;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv) return;
  using gfxtest::Run;
  auto at = [&](const gfxtest::Shot& s, const glm::vec3& p, int c) { // channel c (3 = luminance) at a world point
    float px = 0, py = 0;
    if (!bdg::ProjectToPixel(sv->camera.ToCamera(), s.w, s.h, p, px, py)) return -1.0;
    const int x = std::clamp((int)px, 0, s.w - 1), y = std::clamp((int)py, 0, s.h - 1);
    const uint8_t* q = &s.px[((size_t)y * s.w + x) * 4];
    return c < 3 ? (double)q[c] : 0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2];
  };
  const glm::vec3 litP{7, 3, -25}, shadeP{-14, 3, -25}, glowP{-6, 3, -12}, footP{7, 0.6f, -25}, topP{7, 10, -25};
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"fsun","name":"Sun"})");
    Run(m, "set", "fsun", R"({"path":"Transform.rotation","value":[-85,0,0]})");
    Run(m, "addcomp", "fsun", R"({"type":"Light","value":{"type":"Directional","intensity":4}})");
    auto box = [&](const char* id, const char* pos, const char* scale, const char* mat) {
      Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
      Run(m, "set", id, std::format(R"({{"path":"Transform.position","value":[{}]}})", pos));
      Run(m, "set", id, std::format(R"({{"path":"Transform.scale","value":[{}]}})", scale));
      Run(m, "addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"Cube","material":"{}"}}}})", mat));
    };
    box("fground", "0,-0.5,-10", "60,1,60", "M_Ground");
    box("fwall", "0,6,-26", "60,12,1", "M_Ground");
    box("froof", "-15,8.5,-10", "30,0.5,40", "M_Ground");
    Run(m, "add", "", R"({"id":"flamp","name":"Lamp"})");
    Run(m, "set", "flamp", R"({"path":"Transform.position","value":[-6,3,-12]})");
    Run(m, "addcomp", "flamp", R"({"type":"Light","value":{"type":"Point","color":[1,0.1,0.05,1],"intensity":40,"range":6,"castShadows":false}})");
    Run(m, "add", "", R"({"id":"fvol","name":"Fog"})");
    Run(m, "addcomp", "fvol", R"({"type":"PostProcessVolume","value":{"fogDensity":0,"fogHeightFalloff":0,"fogDistance":80,"fogAnisotropy":0.3}})");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pivot = {0, 3, -10};
    sv->camera.yaw = 0;
    sv->camera.pitch = 0;
    sv->camera.distance = 14;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.ssr = false;
  }
  if (frame == 6) {
    off = gfxtest::Grab(e);
    Run(m, "set", "fvol", R"({"path":"PostProcessVolume.fogDensity","value":0.04})");
  }
  if (frame == 10) {
    uniform = gfxtest::Grab(e);
    ran = sv->LastStats().volumetricFog ? "1" : "0";
    if (const char* dump = std::getenv("BDG_FOG_DUMP")) {
      bdg::WritePNG((std::string(dump) + "_off.png").c_str(), off.w, off.h, off.px.data(), true);
      bdg::WritePNG((std::string(dump) + "_on.png").c_str(), uniform.w, uniform.h, uniform.px.data(), true);
    }
    const double lit = at(uniform, litP, 3) - at(off, litP, 3), shade = at(uniform, shadeP, 3) - at(off, shadeP, 3);
    shafts = lit > 8 && lit > shade * 1.5 ? "1" : std::format("0(lit {:.1f} shade {:.1f})", lit, shade);
    const double r = at(uniform, glowP, 0) - at(off, glowP, 0), g = at(uniform, glowP, 1) - at(off, glowP, 1);
    glow = r > 10 && r > g * 2 && r > shade ? "1" : std::format("0(r {:.1f} g {:.1f})", r, g);
    Run(m, "set", "fvol", R"({"path":"PostProcessVolume.fogHeightFalloff","value":0.5})");
  }
  if (frame == 14) {
    const gfxtest::Shot hf = gfxtest::Grab(e);
    const double foot = at(hf, footP, 3) - at(off, footP, 3), top = at(hf, topP, 3) - at(off, topP, 3);
    height = foot > 4 && top < foot * 0.5 ? "1" : std::format("0(foot {:.1f} top {:.1f})", foot, top);
    sv->quality = bdg::QualityPreset(bdg::QualityTier::Medium);
  }
  if (frame == 17) tiers = !sv->LastStats().volumetricFog ? "1" : "0";
}
void ReportFogTest(bdg_engine*) {
  using namespace fogtest;
  bdg::LogInfo("fog test: ran={} shafts={} glow={} height={} tiers={}", ran, shafts, glow, height, tiers);
}
BDG_EDITOR_TEST("BDG_FOG_TEST", InjectFogTest, ReportFogTest)

// BDG_GI1_TEST=1: realtime GI (Halo Tier 1, round 6). A closed room of 10 cm walls on a sunlit ground, a light probe
// volume (1 m cells) across inside and outside, the camera inside; high tier traces the volume while running. With
// visibility (depth maps and masks) the room stays dark; with it off the sunlit probes outside light the inside
// (leak). A lamp switched on in the room: the traced probes take most of its bounce light within a few sweeps.
// Low tier does not trace (medium and up do, see BDG_GI2_TEST).
namespace gi1test {
std::string ran = "-", leak = "-", react = "-", tiers = "-";
double dark = 0;
std::vector<float> trace;
}
void InjectGI1Test(bdg_engine* e, int frame, float) {
  using namespace gi1test;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv || !e->r3d) return;
  using gfxtest::Run;
  auto mean = [](const gfxtest::Shot& s) { // mean luminance of the middle half of the picture
    double sum = 0;
    size_t n = 0;
    for (int y = s.h / 4; y < s.h * 3 / 4; ++y)
      for (int x = s.w / 4; x < s.w * 3 / 4; ++x, ++n) {
        const uint8_t* q = &s.px[((size_t)y * s.w + x) * 4];
        sum += 0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2];
      }
    return n ? sum / (double)n : 0.0;
  };
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"gsun","name":"Sun"})");
    Run(m, "set", "gsun", R"({"path":"Transform.rotation","value":[-50,30,0]})");
    Run(m, "addcomp", "gsun", R"({"type":"Light","value":{"type":"Directional","intensity":4}})");
    auto box = [&](const char* id, const char* pos, const char* scale) {
      Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
      Run(m, "set", id, std::format(R"({{"path":"Transform.position","value":[{}]}})", pos));
      Run(m, "set", id, std::format(R"({{"path":"Transform.scale","value":[{}]}})", scale));
      Run(m, "addcomp", id, R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_Ground"}})");
    };
    box("gground", "0,-0.5,0", "40,1,40");
    box("gwest", "-2,1.5,0", "0.1,3,4.1");
    box("geast", "2,1.5,0", "0.1,3,4.1");
    box("gnorth", "0,1.5,-2", "4.1,3,0.1");
    box("gsouth", "0,1.5,2", "4.1,3,0.1");
    box("groof", "0,3,0", "4.2,0.1,4.2");
    Run(m, "add", "", R"({"id":"gvol","name":"Probes"})");
    Run(m, "set", "gvol", R"({"path":"Transform.position","value":[0,2,0]})");
    Run(m, "addcomp", "gvol", R"({"type":"LightProbeVolume","value":{"size":[12,4,12],"countX":12,"countY":4,"countZ":12}})");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pivot = {0, 1.0f, 0};
    sv->camera.yaw = 30;
    sv->camera.pitch = -20;
    sv->camera.distance = 1.5f;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.ssr = false;
    sv->quality.volumetricFog = false;
    sv->quality.giProbesPerFrame = 600; // every probe each frame: settled quickly
  }
  if (frame == 14) {
    const bdg::DynamicGI* gi = e->r3d->TracedGI();
    ran = sv->LastStats().dynamicGI && gi && gi->RaysTraced() > 0 && gi->Triangles() == 6 * 12 ? "1" : "0";
    const gfxtest::Shot closed = gfxtest::Grab(e);
    if (const char* dump = std::getenv("BDG_GI1_DUMP")) bdg::WritePNG((std::string(dump) + "_dark.png").c_str(), closed.w, closed.h, closed.px.data(), true);
    dark = mean(closed);
    sv->quality.giVisibility = false;
  }
  if (frame == 17) {
    const gfxtest::Shot open = gfxtest::Grab(e);
    if (const char* dump = std::getenv("BDG_GI1_DUMP")) bdg::WritePNG((std::string(dump) + "_leak.png").c_str(), open.w, open.h, open.px.data(), true);
    const double lit = mean(open);
    leak = lit > dark * 1.5 + 6 ? "1" : std::format("0(vis {:.1f} novis {:.1f})", dark, lit);
    sv->quality.giVisibility = true;
    sv->quality.giProbesPerFrame = 144; // a quarter of the probes per frame: a sweep takes 4 frames
    Run(m, "add", "", R"({"id":"glamp","name":"Lamp"})");
    Run(m, "set", "glamp", R"({"path":"Transform.position","value":[0,2.2,0]})");
    Run(m, "addcomp", "glamp", R"({"type":"Light","value":{"type":"Point","color":[1,0.5,0.25,1],"intensity":20,"range":6,"castShadows":false}})");
  }
  if (frame >= 18 && frame <= 60)
    if (const bdg::DynamicGI* gi = e->r3d->TracedGI()) trace.push_back(gi->Irradiance({1.0f, 0.0f, 0.5f}, {0, 1, 0}).r);
  if (frame == 60) {
    if (const char* dump = std::getenv("BDG_GI1_DUMP")) {
      const gfxtest::Shot s = gfxtest::Grab(e);
      bdg::WritePNG((std::string(dump) + "_lamp.png").c_str(), s.w, s.h, s.px.data(), true);
    }
    const float final = trace.empty() ? 0.f : trace.back();
    size_t reach = 0;
    while (reach < trace.size() && trace[reach] < 0.9f * final) ++reach;
    react = final > 0.05f && reach + 1 <= 24 ? "1" : std::format("0(90% after {} frames, final {:.3f})", reach + 1, final);
    bdg::LogInfo("gi1: lamp bounce light 90% after {} frames (a sweep every 4), final {:.3f}", reach + 1, final);
    sv->quality = bdg::QualityPreset(bdg::QualityTier::Low);
  }
  if (frame == 63) tiers = !sv->LastStats().dynamicGI ? "1" : "0";
}
void ReportGI1Test(bdg_engine*) {
  using namespace gi1test;
  bdg::LogInfo("gi1 test: ran={} leak={} react={} tiers={}", ran, leak, react, tiers);
}
BDG_EDITOR_TEST("BDG_GI1_TEST", InjectGI1Test, ReportGI1Test)

// BDG_GI2_TEST=1: the rest of Tier 1 on the scene sets of the showcase (round 8). At ultra a scene without a light probe
// volume gets one fitted to its geometry (2 m cells), the closed room of 10 cm walls stays dark inside (visibility) while
// the sunlit ground outside is bright; a scene's own volume is traced twice as dense (ultra); a scene bigger than 32 m
// gets a grid that follows the camera in whole cells and every probe of it has a value a few frames after a long move;
// medium traces a volume the scene has with fewer rays, and no volume means no tracing there.
namespace gi2test {
std::string ran = "-", autov = "-", dark = "-", dense = "-", follow = "-", scroll = "-", medium = "-";
float firstX = 0;
}
void InjectGI2Test(bdg_engine* e, int frame, float) {
  using namespace gi2test;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv || !e->r3d) return;
  using gfxtest::Run;
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"gsun","name":"Sun"})");
    Run(m, "set", "gsun", R"({"path":"Transform.rotation","value":[-50,30,0]})");
    Run(m, "addcomp", "gsun", R"({"type":"Light","value":{"type":"Directional","intensity":4}})");
    auto box = [&](const char* id, const char* pos, const char* scale) {
      Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
      Run(m, "set", id, std::format(R"({{"path":"Transform.position","value":[{}]}})", pos));
      Run(m, "set", id, std::format(R"({{"path":"Transform.scale","value":[{}]}})", scale));
      Run(m, "addcomp", id, R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_Ground"}})");
    };
    box("gground", "0,-0.5,0", "20,1,20");
    box("gwest", "-2,1.5,0", "0.1,3,4.1");
    box("geast", "2,1.5,0", "0.1,3,4.1");
    box("gnorth", "0,1.5,-2", "4.1,3,0.1");
    box("gsouth", "0,1.5,2", "4.1,3,0.1");
    box("groof", "0,3,0", "4.2,0.1,4.2");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pivot = {0, 1.0f, 0};
    sv->camera.yaw = 30;
    sv->camera.pitch = -20;
    sv->camera.distance = 1.5f;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::Ultra);
    sv->quality.ssr = false;
    sv->quality.volumetricFog = false;
    sv->quality.giProbesPerFrame = 2000; // every probe each frame: settled quickly
  }
  if (frame == 14) {
    const bdg::DynamicGI* gi = e->r3d->TracedGI();
    ran = sv->LastStats().dynamicGI && gi && gi->RaysTraced() > 0 ? "1" : "0";
    // bounds (-10,-1,-10)..(10,3.05,10): box (-10,-1,-10)..(11,5,11), 2 m cells -> 11 x 3 x 11
    autov = gi && gi->Probes() == 11 * 3 * 11 ? "1" : std::format("0({} probes)", gi ? gi->Probes() : 0);
    if (gi) {
      const float inside = gi->Irradiance({0, 0.3f, 0}, {0, 1, 0}).g, outside = gi->Irradiance({6, 0.3f, 6}, {0, 1, 0}).g;
      dark = outside > 0.05f && inside < outside * 0.5f ? "1" : std::format("0(inside {:.3f} outside {:.3f})", inside, outside);
    }
    Run(m, "add", "", R"({"id":"gvol","name":"Probes"})");
    Run(m, "set", "gvol", R"({"path":"Transform.position","value":[0,2,0]})");
    Run(m, "addcomp", "gvol", R"({"type":"LightProbeVolume","value":{"size":[12,4,12],"countX":6,"countY":2,"countZ":6}})");
  }
  if (frame == 20) { // the scene's own volume: 6 x 2 x 6 probes, ultra traces 12 x 4 x 12
    const bdg::DynamicGI* gi = e->r3d->TracedGI();
    dense = gi && gi->Probes() == 12 * 4 * 12 ? "1" : std::format("0({} probes)", gi ? gi->Probes() : 0);
    Run(m, "del", "gvol", "{}");
    Run(m, "set", "gground", R"({"path":"Transform.scale","value":[300,1,300]})");
  }
  if (frame == 26) { // bigger than 32 m: a grid of 16 x 8 x 16 that follows the camera
    const bdg::DynamicGI* gi = e->r3d->TracedGI();
    follow = gi && gi->Probes() == 16 * 8 * 16 ? "1" : std::format("0({} probes)", gi ? gi->Probes() : 0);
    if (gi) firstX = gi->ProbePosition(0, 0, 0).x;
    sv->camera.pivot = {60, 1.0f, 0};
  }
  if (frame == 36) {
    const bdg::DynamicGI* gi = e->r3d->TracedGI();
    scroll = gi && gi->ProbePosition(0, 0, 0).x > firstX + 40 && gi->Seeded() ? "1"
             : std::format("0(first {:.1f} now {:.1f} seeded {})", firstX, gi ? gi->ProbePosition(0, 0, 0).x : 0.f, gi && gi->Seeded());
    sv->quality = bdg::QualityPreset(bdg::QualityTier::Medium);
  }
  if (frame == 40) { // medium: no volume in the scene, nothing to trace
    const bool none = !sv->LastStats().dynamicGI;
    Run(m, "add", "", R"({"id":"gvol2","name":"Probes"})");
    Run(m, "set", "gvol2", R"({"path":"Transform.position","value":[60,2,0]})");
    Run(m, "addcomp", "gvol2", R"({"type":"LightProbeVolume","value":{"size":[12,4,12],"countX":6,"countY":2,"countZ":6}})");
    medium = none ? "0" : "x"; // finished below
  }
  if (frame == 46) { // with a volume of its own medium traces it, 6 x 2 x 6 probes as they are, 32 rays
    const bdg::DynamicGI* gi = e->r3d->TracedGI();
    medium = medium == "0" && sv->LastStats().dynamicGI && gi && gi->Probes() == 6 * 2 * 6 && sv->quality.giRays == 32 ? "1" : "0";
  }
}
void ReportGI2Test(bdg_engine*) {
  using namespace gi2test;
  bdg::LogInfo("gi2 test: ran={} auto={} dark={} dense={} follow={} scroll={} medium={}", ran, autov, dark, dense, follow, scroll, medium);
}
BDG_EDITOR_TEST("BDG_GI2_TEST", InjectGI2Test, ReportGI2Test)

// BDG_DDS_TEST=1: DDS textures on the GPU (Core/DDS.h, Renderer3D::UploadDDS). BC1, BC3, BC5 and BC7 files made
// here (8 x 8, 4 mips, one block repeated) are uploaded and their smallest mip read back: each must match the CPU
// decode of that level. The log says how many went up as blocks and how many were decoded first;
// BDG_NO_BLOCK_TEXTURES=1 forces decoding (the path for drivers without the format).
void InjectDDSTest(bdg_engine* e, int frame, float) {
  if (frame != 2 || !e->r3d) return;
  auto block = [](int fmt) -> std::vector<uint8_t> { // one 4 x 4 block per format
    switch (fmt) {
      case 1: return {0x00, 0xF8, 0x00, 0x00, 0, 0, 0, 0};                             // BC1: red
      case 3: return {200, 200, 0, 0, 0, 0, 0, 0, 0xE0, 0x07, 0x00, 0x00, 0, 0, 0, 0}; // BC3: green, alpha 200
      case 5: return {64, 64, 0, 0, 0, 0, 0, 0, 192, 192, 0, 0, 0, 0, 0, 0};           // BC5: X 64, Y 192
      default: return {0x40, 0xC0, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0, 0, 0, 0, 0, 0, 0, 0, 0}; // BC7 (mode 6)
    }
  };
  auto make = [&](int fmt) {
    uint32_t hd[31] = {};
    hd[0] = 124;
    hd[1] = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000;
    hd[2] = hd[3] = 8;
    hd[6] = 4;
    hd[18] = 32;
    hd[19] = 0x4;
    hd[20] = fmt == 7 ? 0x30315844u : fmt == 1 ? 0x31545844u : fmt == 3 ? 0x35545844u : 0x32495441u; // DX10 DXT1 DXT5 ATI2
    std::vector<uint8_t> f = {'D', 'D', 'S', ' '};
    f.insert(f.end(), (const uint8_t*)hd, (const uint8_t*)hd + sizeof(hd));
    if (fmt == 7) {
      const uint32_t dx10[5] = {98, 3, 0, 1, 0};
      f.insert(f.end(), (const uint8_t*)dx10, (const uint8_t*)dx10 + sizeof(dx10));
    }
    const std::vector<uint8_t> b = block(fmt);
    for (int n : {4, 1, 1, 1}) // 8x8 = 4 blocks, then 4x4, 2x2, 1x1
      for (int i = 0; i < n; ++i) f.insert(f.end(), b.begin(), b.end());
    return f;
  };
  std::string results;
  bool all = true;
  for (int fmt : {1, 3, 5, 7}) {
    const std::vector<uint8_t> file = make(fmt);
    bdg::DdsImage img;
    std::vector<uint8_t> want;
    int32_t w = 0, h = 0;
    bool ok = bdg::ParseDDS(file.data(), file.size(), img) && bdg::DecodeDDS(img, 3, want, w, h);
    const bdg::TextureHandle t = ok ? e->r3d->UploadDDS(img, false) : bdg::TextureHandle{};
    float mean[4] = {};
    ok = ok && t.Valid() && e->rhi.ReadTextureMean(t, mean);
    const int channels = fmt == 5 ? 2 : fmt == 3 ? 4 : 3;
    for (int c = 0; ok && c < channels; ++c) ok = std::fabs(mean[c] * 255.f - (float)want[(size_t)c]) < 2.f;
    if (t.Valid()) e->rhi.DestroyTexture(t);
    all = all && ok;
    results += std::format(" bc{}={}", fmt, ok ? 1 : 0);
  }
  bdg::LogInfo("dds test: uploaded={} decoded={}{} all={}", e->r3d->DdsUploaded(), e->r3d->DdsDecoded(), results, all ? 1 : 0);
}
void ReportDDSTest(bdg_engine*) {}
BDG_EDITOR_TEST("BDG_DDS_TEST", InjectDDSTest, ReportDDSTest)

// BDG_VIEWMODE_TEST=1 (with the RenderReference scene, like BDG_SSR_TEST): every view mode of the Scene view renders
// the reference scene's bookmark 1, and each picture is compared with Lit: it must differ and show what the mode is
// for (grey surfaces for the lighting views, mostly black for emissive and wireframe, heat colours for the
// complexity views, colours where things move for motion vectors). Alt + 3 / 4 / 8 (Unreal's keys) and the grouped
// view menu (a real click) switch modes; heat maps show a legend.
namespace viewmodetest {
std::vector<std::string> results;
gfxtest::Shot lit;
bool keys = false, menu = false, legend = false, groups = false;
struct Stats { double diff = 0, sat = 0, lum = 0, dark = 0, colourful = 0; };
Stats Measure(const gfxtest::Shot& s, const gfxtest::Shot& ref) {
  Stats r;
  const size_t n = (size_t)s.w * s.h;
  if (!n || s.px.size() != ref.px.size()) return r;
  for (size_t i = 0; i < n; ++i) {
    const uint8_t* p = &s.px[i * 4];
    const uint8_t* q = &ref.px[i * 4];
    const int mx = std::max({p[0], p[1], p[2]}), mn = std::min({p[0], p[1], p[2]});
    const double l = 0.299 * p[0] + 0.587 * p[1] + 0.114 * p[2];
    r.diff += (std::abs(p[0] - q[0]) + std::abs(p[1] - q[1]) + std::abs(p[2] - q[2])) / 3.0;
    r.sat += mx - mn;
    r.lum += l;
    r.dark += l < 12 ? 1 : 0;
    r.colourful += mx - mn > 60 ? 1 : 0;
  }
  r.diff /= (double)n;
  r.sat /= (double)n;
  r.lum /= (double)n;
  r.dark /= (double)n;
  r.colourful /= (double)n;
  return r;
}
}
void InjectViewModeTest(bdg_engine* e, int frame, float scale) {
  using namespace viewmodetest;
  using T = bdg::InputEvent::Type;
  using DV = bdg::DebugView;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  bdg::Widget* sw = e->editor ? e->editor->Find("scene") : nullptr;
  if (!m || !sv || !sw) return;
  const float cx = sw->x + sw->w * 0.5f, cy = sw->y + sw->h * 0.5f;
  auto altKey = [&](bdg::Key k) {
    e->window.InjectEvent({T::MouseMove, cx * scale, cy * scale});
    bdg::InputEvent i{T::KeyDown};
    i.key = k;
    i.alt = true;
    e->window.InjectEvent(i);
  };
  auto click = [&](float x, float y) {
    e->window.InjectEvent({T::MouseMove, x * scale, y * scale});
    e->window.InjectEvent({T::MouseDown, x * scale, y * scale, 1});
    e->window.InjectEvent({T::MouseUp, x * scale, y * scale, 1});
  };
  // modes after Lit, two frames each; the check for each picture against Lit
  struct Mode { DV view; const char* name; };
  static const Mode modes[] = {{DV::Unlit, "unlit"}, {DV::LightingOnly, "lighting"}, {DV::DetailLighting, "detail"}, {DV::Reflections, "reflections"},
                               {DV::Emissive, "emissive"}, {DV::Wireframe, "wire"}, {DV::Overdraw, "overdraw"}, {DV::LightCount, "lights"},
                               {DV::TexelDensity, "texel"}, {DV::LodColor, "lod"}, {DV::Motion, "motion"}, {DV::Albedo, "albedo"},
                               {DV::Normal, "normal"}, {DV::Roughness, "rough"}, {DV::Metallic, "metal"}, {DV::AO, "ao"}, {DV::Depth, "depth"},
                               {DV::Shadow, "shadow"}, {DV::Cascades, "cascades"}, {DV::Indirect, "indirect"}};
  constexpr int kFirst = 8, kStep = 3, kModes = (int)(sizeof(modes) / sizeof(modes[0]));
  if (frame == 2) {
    sv->JumpToBookmark(*m, 1);
    // a textured box (texel density colours) and a point light (light complexity) in view
    gfxtest::Run(m, "add", "", R"({"id":"vmbox","name":"Grid box"})");
    gfxtest::Run(m, "set", "vmbox", R"({"path":"Transform.position","value":[-2.4,0.8,1.0]})");
    gfxtest::Run(m, "set", "vmbox", R"({"path":"Transform.scale","value":[1.6,1.6,1.6]})");
    gfxtest::Run(m, "addcomp", "vmbox", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"bdg:Grid"}})");
    gfxtest::Run(m, "add", "", R"({"id":"vmlamp","name":"Lamp"})");
    gfxtest::Run(m, "set", "vmlamp", R"({"path":"Transform.position","value":[0,1,1.5]})");
    gfxtest::Run(m, "addcomp", "vmlamp", R"({"type":"Light","value":{"type":"Point","intensity":4,"range":5,"castShadows":false}})");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->debugView = DV::Lit;
  }
  if (frame == kFirst - 2) lit = gfxtest::Grab(e);
  for (int i = 0; i < kModes; ++i) {
    const int set = kFirst + i * kStep;
    if (frame == set) {
      sv->debugView = modes[i].view;
      if (modes[i].view == DV::Motion) sv->camera.yaw += 1.5f; // something to move
    }
    if (modes[i].view == DV::Motion && frame == set + 1) sv->camera.yaw += 1.5f;
    if (frame == set + 2) {
      const gfxtest::Shot s = gfxtest::Grab(e);
      if (const char* dump = std::getenv("BDG_VIEWMODE_DUMP")) {
        if (i == 0) bdg::WritePNG((std::string(dump) + "_lit.png").c_str(), lit.w, lit.h, lit.px.data(), true);
        bdg::WritePNG((std::string(dump) + "_" + modes[i].name + ".png").c_str(), s.w, s.h, s.px.data(), true);
      }
      const Stats a = Measure(s, lit), l = Measure(lit, lit);
      bool ok = a.diff > 3;
      switch (modes[i].view) {
        case DV::LightingOnly: case DV::DetailLighting: ok = ok && l.colourful > 0.005 && a.colourful < l.colourful * 0.3; break; // grey surfaces
        case DV::Emissive: ok = ok && a.lum < l.lum * 0.5; break;                             // nothing glows much
        case DV::Wireframe: ok = ok && a.dark > 0.3 && a.dark < 0.98; break;                  // black with edges
        case DV::Overdraw: ok = ok && a.colourful > 0.05; break;                              // heat colours
        case DV::LightCount: case DV::TexelDensity: ok = ok && a.colourful > 0.01; break;     // around the lamp, on the box
        case DV::Motion: ok = ok && a.colourful > 0.05; break;                                // the camera turned
        default: break;
      }
      if (modes[i].view == DV::Overdraw) legend = sv->LegendArea().w > 0;
      results.push_back(std::format("{}={}", modes[i].name, ok ? "1" : std::format("0(d{:.1f} s{:.1f}/{:.1f} l{:.1f}/{:.1f} k{:.2f} c{:.3f}/{:.3f})", a.diff, a.sat, l.sat, a.lum, l.lum, a.dark, a.colourful, l.colourful)));
      if (sv->camera.yaw != 0 && modes[i].view == DV::Motion) sv->camera.yaw -= 3.f;
    }
  }
  const int after = kFirst + kModes * kStep + 1;
  if (frame == after) { // Unreal's keys: Alt + 3 unlit
    legend = legend && (sv->debugView = DV::Lit, true);
    altKey(bdg::Key::Num3);
  }
  if (frame == after + 1) {
    keys = sv->debugView == DV::Unlit;
    altKey(bdg::Key::Num8);
  }
  if (frame == after + 2) {
    keys = keys && sv->debugView == DV::Overdraw;
    altKey(bdg::Key::Num4);
  }
  if (frame == after + 3) {
    keys = keys && sv->debugView == DV::Lit;
    legend = legend && sv->LegendArea().w == 0;
    bdg::SceneView::LegendRect chip{};
    if (sv->ChipArea("view", chip)) click(chip.x + chip.w * 0.5f, chip.y + chip.h * 0.5f); // the view menu opens
  }
  if (frame == after + 5) { // grouped: titles are disabled rows; pick "Reflections"
    const auto& items = e->editor->Menu();
    int titles = 0, pick = -1;
    for (size_t k = 0; k < items.size(); ++k) {
      if (!items[k].enabled) ++titles;
      if (items[k].label.find("Reflections") != std::string::npos) pick = (int)k;
    }
    groups = titles == 3 && items.size() == (size_t)bdg::DebugView::Count + 3;
    float x, y, w, h;
    if (pick >= 0 && e->editor->MenuItemRect((size_t)pick, x, y, w, h)) click(x + w * 0.5f, y + h * 0.5f);
  }
  if (frame == after + 7) menu = sv->debugView == DV::Reflections;
}
void ReportViewModeTest(bdg_engine*) {
  using namespace viewmodetest;
  std::string all;
  bool ok = true;
  for (const std::string& r : results) {
    all += " " + r;
    ok = ok && r.ends_with("=1");
  }
  bdg::LogInfo("viewmode test:{} keys={} menu={} groups={} legend={} all={}", all, keys ? 1 : 0, menu ? 1 : 0, groups ? 1 : 0, legend ? 1 : 0,
               ok && keys && menu && groups && legend && results.size() == 20 ? 1 : 0);
}
BDG_EDITOR_TEST("BDG_VIEWMODE_TEST", InjectViewModeTest, ReportViewModeTest)

// BDG_TOOLBAR_TEST=1 (BDG_TOOLBAR = a scratch file for the kept values): the Scene view toolbar driven with real
// clicks. Move / Rotate / Scale icons switch the tool; the grid value list sets the gizmo's step (a move lands on
// 0.25 m) and Ctrl turns it off for a drag; the rotation snap toggle and 30° turn a rotation onto 30° steps; the
// mouse wheel while flying steps the camera speed and the speed popup sets it; the values come back from the file
// (reopening); every control has a tooltip; the toolbar is one row inside the view at UI zoom 1, 1.5 and 2.
namespace toolbartest {
std::string modes = "-", grid = "-", ctrl = "-", rotate = "-", wheel = "-", popup = "-", persist = "-", tips = "-", rows = "-";
float startX = 0;
}
void InjectToolbarTest(bdg_engine* e, int frame, float scale) {
  using namespace toolbartest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  bdg::Widget* sw = e->editor ? e->editor->Find("scene") : nullptr;
  if (!m || !sv || !sw) return;
  auto ev = [&](T type, float x, float y, int button = 0, bool ctrlKey = false) {
    bdg::InputEvent i{type, x * scale, y * scale, button};
    i.ctrl = ctrlKey;
    e->window.InjectEvent(i);
  };
  auto click = [&](const std::string& name) {
    float x, y;
    if (!sv->ChipCenter(name, x, y)) { bdg::LogError("toolbar test: no control {}", name); return false; }
    ev(T::MouseMove, x, y);
    ev(T::MouseDown, x, y, 1);
    ev(T::MouseUp, x, y, 1);
    return true;
  };
  auto pick = [&](const std::string& label) { // an item of the open menu, by its text
    const auto& items = e->editor->Menu();
    float x, y, w, h;
    for (size_t k = 0; k < items.size(); ++k)
      if (items[k].label == label && e->editor->MenuItemRect(k, x, y, w, h)) {
        ev(T::MouseMove, x + w * 0.5f, y + h * 0.5f);
        ev(T::MouseDown, x + w * 0.5f, y + h * 0.5f, 1);
        ev(T::MouseUp, x + w * 0.5f, y + h * 0.5f, 1);
        return true;
      }
    bdg::LogError("toolbar test: no menu item {}", label);
    return false;
  };
  auto transform = [&]() -> const bdg::Transform* {
    bdg::SceneObject* o = m->scene.Find("tbbox");
    const bdg::Component* c = o ? o->Find("Transform") : nullptr;
    return c ? static_cast<const bdg::Transform*>(c->data) : nullptr;
  };
  auto drag = [&](bdg::GizmoHandle h, float dx, float dy, bool ctrlKey) {
    float x, y;
    if (!sv->GizmoPoint(*m, h, x, y)) { bdg::LogError("toolbar test: no gizmo handle"); return; }
    ev(T::MouseMove, x, y);
    ev(T::MouseDown, x, y, 1);
    for (int k = 1; k <= 4; ++k) ev(T::MouseMove, x + dx * k / 4, y + dy * k / 4, 0, ctrlKey);
    ev(T::MouseUp, x + dx, y + dy, 1, ctrlKey);
  };
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) gfxtest::Run(m, "del", id, "{}");
    gfxtest::Run(m, "add", "", R"({"id":"tbsun","name":"Sun"})");
    gfxtest::Run(m, "addcomp", "tbsun", R"({"type":"Light","value":{"type":"Directional"}})");
    gfxtest::Run(m, "add", "", R"({"id":"tbbox","name":"Box"})");
    gfxtest::Run(m, "set", "tbbox", R"({"path":"Transform.position","value":[0,0.5,0]})");
    gfxtest::Run(m, "addcomp", "tbbox", R"({"type":"MeshRenderer","value":{"mesh":"Cube"}})");
    m->Select("tbbox");
    m->tool = "select";
    sv->camera.pivot = {0, 0.5f, 0};
    sv->camera.yaw = 0;
    sv->camera.pitch = -25;
    sv->camera.distance = 7;
    sv->snap = bdg::SnapSettings{};
    sv->flyEasing = false;
    sv->SetSpeedScalar(1);
    sv->SetSpeedLevel(4);
  }
  if (frame == 4) click("gz.rotate");
  if (frame == 6) {
    modes = m->tool == "rotate" ? "1" : "0(" + m->tool + ")";
    click("gz.move");
  }
  if (frame == 8) {
    if (m->tool != "move") modes = "0(move)";
    click("snapv"); // the grid value list
  }
  if (frame == 9) pick("0.25 m");
  if (frame == 11) { // the gizmo's step is the chosen grid now: a drag along X lands on 0.25 m
    grid = sv->snap.always && sv->snap.move == 0.25f ? "" : "0(not set)";
    startX = transform() ? transform()->position.x : 0;
    drag(bdg::GizmoHandle::X, 70, 0, false);
  }
  if (frame == 13) {
    const float x = transform() ? transform()->position.x : 0, r = x / 0.25f;
    if (grid.empty()) grid = x > startX + 0.1f && std::abs(r - std::round(r)) < 1e-4f ? "1" : std::format("0({:.4f})", x);
    drag(bdg::GizmoHandle::X, 37, 0, true); // Ctrl: free this time
  }
  if (frame == 15) {
    const float x = transform() ? transform()->position.x : 0, r = x / 0.25f;
    ctrl = std::abs(r - std::round(r)) > 1e-3f ? "1" : std::format("0({:.4f})", x);
    click("rsnap"); // rotation snap on
  }
  if (frame == 17) click("rsnapv");
  if (frame == 18) pick("30°");
  if (frame == 20) click("gz.rotate");
  if (frame == 22) drag(bdg::GizmoHandle::Y, 110, 40, false); // around Y
  if (frame == 24) {
    const float ry = transform() ? transform()->rotation.y : 0, r = ry / 30.f;
    rotate = sv->snap.rotateOn && sv->snap.rotate == 30.f && std::abs(ry) > 1.f && std::abs(r - std::round(r)) < 1e-2f
                 ? "1" : std::format("0(on {} step {} y {:.3f})", sv->snap.rotateOn, sv->snap.rotate, ry);
    // fly (right mouse held) and turn the wheel once: one speed level up
    const float cx = sw->x + sw->w * 0.5f, cy = sw->y + sw->h * 0.6f;
    ev(T::MouseMove, cx, cy);
    ev(T::MouseDown, cx, cy, 3);
    bdg::InputEvent wh{T::Wheel, cx * scale, cy * scale};
    wh.wheel = 1;
    e->window.InjectEvent(wh);
  }
  if (frame == 26) {
    wheel = sv->speedLevel == 5 && std::abs(sv->FlySpeed() - bdg::SceneView::SpeedOfLevel(5)) < 1e-3f ? "1" : std::format("0({} {:.2f})", sv->speedLevel, sv->FlySpeed());
    const float cx = sw->x + sw->w * 0.5f, cy = sw->y + sw->h * 0.6f;
    ev(T::MouseUp, cx, cy, 3);
  }
  if (frame == 28) click("speed");
  if (frame == 30) {
    popup = sv->SpeedPopupOpen() ? "" : "0(closed)";
    click("sp.l2");
  }
  if (frame == 32) {
    if (popup.empty()) popup = sv->speedLevel == 2 ? "1" : std::format("0({})", sv->speedLevel);
    sv->SaveToolbarStateIfChanged(); // (Draw saves too) then lose the values and read them back: a reopened editor
    const bdg::SnapSettings kept = sv->snap;
    sv->snap = bdg::SnapSettings{};
    sv->SetSpeedLevel(4);
    const bool loaded = sv->LoadToolbarState();
    persist = loaded && sv->snap.move == kept.move && sv->snap.always == kept.always && sv->snap.rotate == 30.f && sv->snap.rotateOn &&
                      sv->speedLevel == 2 ? "1" : std::format("0(loaded {} file {})", loaded, sv->toolbarStatePath);
    bool all = true;
    for (const char* n : {"persp", "tier", "view", "show", "tool", "gz.move", "gz.rotate", "gz.scale", "space", "surf", "snap", "snapv",
                          "rsnap", "rsnapv", "ssnap", "ssnapv", "speed", "more"})
      all = all && !sv->ToolbarTooltip(n).empty();
    tips = all && sv->ToolbarTooltip("gz.move").find("(W)") != std::string::npos && sv->ToolbarTooltip("snap").find("Ctrl") != std::string::npos ? "1" : "0";
    rows.clear();
  }
  // one row, inside the view, at UI zoom 1, 1.5 and 2 (on top of the display's scale)
  static const float zooms[] = {1.f, 1.5f, 2.f};
  for (int k = 0; k < 3; ++k) {
    if (frame == 34 + k * 3) e->uiZoom = zooms[k];
    if (frame == 36 + k * 3) {
      const bdg::SceneView::ToolbarLayout tl = sv->ToolbarInfo();
      const bool ok = tl.oneRow && tl.controls > 0 && tl.left >= sw->x - 0.5f && tl.right <= sw->x + sw->w + 0.5f;
      rows += std::format("{}{}", rows.empty() ? "" : ",", ok ? "1" : std::format("0(rows {} {:.0f}..{:.0f} of {:.0f}..{:.0f})", tl.oneRow, tl.left, tl.right, sw->x, sw->x + sw->w));
    }
  }
  if (frame == 43) e->uiZoom = 1.f;
}
void ReportToolbarTest(bdg_engine*) {
  using namespace toolbartest;
  bdg::LogInfo("toolbar test: modes={} grid={} ctrl={} rotate={} wheel={} popup={} persist={} tips={} rows={}", modes, grid, ctrl, rotate, wheel, popup,
               persist, tips, rows);
}
BDG_EDITOR_TEST("BDG_TOOLBAR_TEST", InjectToolbarTest, ReportToolbarTest)

// BDG_GITIER_TEST=1: the viewport's GI tier chip, real clicks, wide (the chip in the bar) or narrow (behind the "»" menu, one
// more click). Starts at Tier 0 (nothing traced); picking "실행 중 추적" starts the tracing in the picture, "구운 값만" stops
// it, "GI 없음" leaves the baked and traced light out ("GI 없음" label, flag set). Each result comes from its click only.
namespace gitiertest {
std::string chip = "-", baked = "-", traced = "-", label = "-", none = "-", start = "-";
bool viaMore = false;
}
void InjectGITierTest(bdg_engine* e, int frame, float scale) {
  using namespace gitiertest;
  using T = bdg::InputEvent::Type;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv || !e->r3d || !e->editor) return;
  using gfxtest::Run;
  auto click = [&](float x, float y) {
    e->window.InjectEvent({T::MouseMove, x * scale, y * scale});
    e->window.InjectEvent({T::MouseDown, x * scale, y * scale, 1});
    e->window.InjectEvent({T::MouseUp, x * scale, y * scale, 1});
  };
  auto pick = [&](const char* text) { // click the menu row whose label contains text
    const auto& items = e->editor->Menu();
    for (size_t k = 0; k < items.size(); ++k) {
      float x, y, w, h;
      if (items[k].label.find(text) != std::string::npos && e->editor->MenuItemRect(k, x, y, w, h)) {
        click(x + w * 0.5f, y + h * 0.5f);
        return true;
      }
    }
    return false;
  };
  // Choosing a row takes up to three steps (2 frames apart): the chip (or "»"), the "GI" row of the overflow menu, the row.
  auto choose = [&](int base, int f, const char* row) {
    if (f == base) {
      bdg::SceneView::LegendRect r{};
      viaMore = !sv->ChipArea("gimode", r);
      if (viaMore && !sv->ChipArea("more", r)) return false;
      click(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    }
    if (f == base + 2 && viaMore && !pick("GI ")) return false;
    if (f == base + (viaMore ? 4 : 2) && !pick(row)) return false;
    return true;
  };
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"gsun","name":"Sun"})");
    Run(m, "set", "gsun", R"({"path":"Transform.rotation","value":[-50,30,0]})");
    Run(m, "addcomp", "gsun", R"({"type":"Light","value":{"type":"Directional","intensity":4}})");
    Run(m, "add", "", R"({"id":"gground","name":"gground"})");
    Run(m, "set", "gground", R"({"path":"Transform.scale","value":[10,1,10]})");
    Run(m, "addcomp", "gground", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_Ground"}})");
    Run(m, "add", "", R"({"id":"gvol","name":"Probes"})");
    Run(m, "set", "gvol", R"({"path":"Transform.position","value":[0,2,0]})");
    Run(m, "addcomp", "gvol", R"({"type":"LightProbeVolume","value":{"size":[8,4,8],"countX":4,"countY":2,"countZ":4}})");
    m->SetSelection({});
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.ssr = false;
    sv->quality.volumetricFog = false;
    sv->quality.dynamicGI = false; // Tier 0 to begin with: whatever turns tracing on is the click
  }
  if (frame == 8) start = !sv->LastStats().dynamicGI && sv->ToolbarLabelFor("gimode") == "GI 구움" ? "1" : "0";
  // 1. traced
  if (frame >= 10 && frame <= 14 && !choose(10, frame, "실행 중 추적")) traced = "0(no row)";
  if (frame == 18) {
    traced = traced == "-" && sv->quality.dynamicGI && !sv->quality.giOff && sv->LastStats().dynamicGI ? "1" : "0";
    chip = sv->ToolbarLabelFor("gimode") == "GI 추적" ? "1" : "0";
  }
  // 2. baked
  if (frame >= 20 && frame <= 24 && !choose(20, frame, "구운 값만")) baked = "0(no row)";
  if (frame == 28) {
    baked = baked == "-" && !sv->quality.dynamicGI && !sv->LastStats().dynamicGI ? "1" : "0";
    label = sv->ToolbarLabelFor("gimode") == "GI 구움" ? "1" : "0";
  }
  // 3. none
  if (frame >= 30 && frame <= 34 && !choose(30, frame, "GI 없음")) none = "0(no row)";
  if (frame == 38) {
    none = none == "-" && sv->quality.giOff && !sv->LastStats().dynamicGI && sv->ToolbarLabelFor("gimode") == "GI 없음" ? "1" : "0";
  }
}
void ReportGITierTest(bdg_engine*) {
  using namespace gitiertest;
  bdg::LogInfo("gitier test: start={} chip={} baked={} traced={} label={} none={} via={}", start, chip, baked, traced, label, none, viaMore ? "more" : "chip");
}
BDG_EDITOR_TEST("BDG_GITIER_TEST", InjectGITierTest, ReportGITierTest)

// BDG_GIROOM_TEST=1: the indoor test scene (round 8). A 4 x 4 x 3 m room of light walls (west red, east green) with a doorway
// in the south wall to a sunlit ground and a 1.5 x 1.5 m hole in the roof; a lightmapped floor, a probe volume (0.5 m
// cells), a free cube. Three tiers on one view: "GI 없음" (sky light only), baked (Tier 0, one bake), traced (Tier 1, as
// shipped on high). The ambient light the baked and the traced probes give at points on the walls, floor and ceiling is
// held against a brute-force path trace of the same room (Render3D/PathReference.h): 20 % on average. The tiers differ
// in the picture the way they should: none lights the room evenly from the sky, baked and traced light the walls near the
// sun's patch more than the far corner. The cube moved from the shade into the patch gets what the reference says; a wall
// taken away and baked again changes the baked light beside it. GPU and frame times per tier are logged;
// BDG_GIROOM_DUMP=<prefix> writes the pictures.
namespace giroomtest {
std::string ran = "-", blotch = "-", lightmap = "-", tiers = "-", baked = "-", traced = "-", moving = "-", rebake = "-", fine = "-";
double lum[3] = {0, 0, 0}, corner[3] = {0, 0, 0}, ms[3] = {0, 0, 0};
int msN[3] = {0, 0, 0};
double steadyMs = 0, burstMs = 0;
double wall[3] = {0, 0, 0}; // wall clock per frame (the whole loop, the CPU tracing included)
std::chrono::steady_clock::time_point lastFrame;
float wallBefore = 0;
struct Pt { glm::vec3 at, n; };
const Pt kPoints[] = {{{0.15f, 1.2f, -0.8f}, {1, 0, 0}},  {{0.15f, 1.2f, 0.8f}, {1, 0, 0}},  {{3.85f, 1.2f, -0.8f}, {-1, 0, 0}},
                      {{3.85f, 1.2f, 0.8f}, {-1, 0, 0}},  {{2.0f, 1.2f, -1.85f}, {0, 0, 1}}, {{1.0f, 1.0f, -1.85f}, {0, 0, 1}},
                      {{3.0f, 1.0f, -1.85f}, {0, 0, 1}},  {{1.0f, 0.05f, -1.0f}, {0, 1, 0}}, {{3.0f, 0.05f, -1.0f}, {0, 1, 0}},
                      {{2.0f, 0.05f, -1.5f}, {0, 1, 0}},  {{1.0f, 2.95f, -1.0f}, {0, -1, 0}}, {{3.0f, 2.95f, -1.5f}, {0, -1, 0}}};
struct Box { const char* id; glm::vec3 pos, size; const char* material; bool bake; };
const Box kRoom[] = {
    {"gground", {0, -0.5f, 0}, {40, 1, 40}, "M_White", false},    {"gfloor", {2, -0.025f, 0}, {4, 0.05f, 4}, "M_White", true},
    {"gwest", {0, 1.5f, 0}, {0.1f, 3, 4.1f}, "M_Red", false},      {"geast", {4, 1.5f, 0}, {0.1f, 3, 4.1f}, "M_Green", false},
    {"gnorth", {2, 1.5f, -2}, {4, 3, 0.1f}, "M_White", false},     {"gsl", {0.7f, 1.5f, 2}, {1.4f, 3, 0.1f}, "M_White", false},
    {"gsr", {3.3f, 1.5f, 2}, {1.4f, 3, 0.1f}, "M_White", false},   {"gsh", {2, 2.5f, 2}, {1.2f, 1, 0.1f}, "M_White", false},
    {"groofn", {2, 3, -1.25f}, {4.1f, 0.1f, 1.5f}, "M_White", false}, {"groofs", {2, 3, 1.5f}, {4.1f, 0.1f, 1.0f}, "M_White", false},
    {"groofw", {0.625f, 3, 0.25f}, {1.25f, 0.1f, 1.5f}, "M_White", false}, {"groofe", {3.375f, 3, 0.25f}, {1.25f, 0.1f, 1.5f}, "M_White", false}};
// the room's items for the reference (the unit boxes of the scene, the colours the scene's materials have)
void ReferenceItems(std::vector<std::unique_ptr<bdg::Mesh3D>>& meshes, std::vector<bdg::DrawItem3D>& items, bool eastWall, bool cube = false) {
  std::vector<Box> boxes(std::begin(kRoom), std::end(kRoom));
  if (cube) boxes.push_back({"gcube", {0.7f, 0.3f, -1.4f}, {0.5f, 0.5f, 0.5f}, "M_White", false});
  for (const Box& b : boxes) {
    if (!eastWall && std::string(b.id) == "geast") continue;
    auto m = std::make_unique<bdg::Mesh3D>();
    m->source = std::make_shared<bdg::MeshData>(bdg::MakeBox(1, 1, 1));
    m->indexCount = (uint32_t)m->source->indices.size();
    bdg::DrawItem3D it;
    it.mesh = m.get();
    it.model = glm::scale(glm::translate(glm::mat4(1.f), b.pos), b.size);
    const std::string mat = b.material;
    it.material.baseColor = mat == "M_Red" ? bdg::Color{0.8f, 0.1f, 0.1f, 1} : mat == "M_Green" ? bdg::Color{0.1f, 0.7f, 0.1f, 1} : bdg::Color{0.8f, 0.8f, 0.8f, 1};
    items.push_back(it);
    meshes.push_back(std::move(m));
  }
}
std::vector<std::unique_ptr<bdg::Mesh3D>> refMeshes;
std::vector<bdg::DrawItem3D> refItems;
glm::vec3 refAt[2] = {}, refN{0, 1, 0};
}
void InjectGIRoomTest(bdg_engine* e, int frame, float) {
  // 40 more frames of refining before the blotch check, after the cube was moved (a slow PC starts with 30 frames of quick
  // sweeps); BDG_GIROOM_BUDGET=<frames> measures the shipped time budget after that many frames instead
  const char* budget = std::getenv("BDG_GIROOM_BUDGET");
  const int hold = budget ? std::atoi(budget) : 40;
  if (frame > 125) frame = std::max(125, frame - hold);
  using namespace giroomtest;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv || !e->r3d) return;
  using gfxtest::Run;
  auto region = [](const gfxtest::Shot& s, double fx0, double fy0, double fx1, double fy1) { // mean luminance, fractions from the top left
    double sum = 0;
    size_t n = 0;
    for (int y = (int)(s.h * (1 - fy1)); y < (int)(s.h * (1 - fy0)); ++y)
      for (int x = (int)(s.w * fx0); x < (int)(s.w * fx1); ++x, ++n) {
        const uint8_t* q = &s.px[((size_t)y * s.w + x) * 4];
        sum += 0.299 * q[0] + 0.587 * q[1] + 0.114 * q[2];
      }
    return n ? sum / (double)n : 0.0;
  };
  // mean error of an irradiance lookup against the path trace, over the points on the walls, floor and ceiling
  auto errorAgainst = [&](const std::function<glm::vec3(const glm::vec3&, const glm::vec3&)>& lookup, bool eastWall, double& worst, bool cube = false) {
    refMeshes.clear();
    refItems.clear();
    ReferenceItems(refMeshes, refItems, eastWall, cube);
    bdg::PathReference ref;
    const bdg::Light3D& light = sv->LastLight();
    ref.light = light;
    ref.L = glm::normalize(light.toLight);
    const bdg::DynamicGI* any = e->r3d->TracedGI();
    bdg::DynamicGI skyOnly;
    ref.sky = [&](const glm::vec3& d) { return (any ? any : &skyOnly)->Sky(light, d); };
    ref.Build(refItems);
    double sum = 0;
    worst = 0;
    for (const Pt& p : kPoints) {
      const glm::vec3 r = ref.Ambient(p.at, p.n, 3000), g = lookup(p.at, p.n);
      const double rs = r.x + r.y + r.z, gs = g.x + g.y + g.z, err = std::fabs(gs - rs) / std::max(rs, 0.02);
      if (std::getenv("BDG_GIROOM_VERBOSE")) bdg::LogInfo("giroom point {:.2f} {:.2f} {:.2f}: reference {:.3f} {:.3f} {:.3f} lookup {:.3f} {:.3f} {:.3f}", p.at.x, p.at.y, p.at.z, r.x, r.y, r.z, g.x, g.y, g.z);
      sum += err;
      worst = std::max(worst, err);
    }
    return sum / (double)(sizeof(kPoints) / sizeof(kPoints[0]));
  };
  const auto now = std::chrono::steady_clock::now();
  const double dtMs = std::chrono::duration<double, std::milli>(now - lastFrame).count();
  lastFrame = now;
  const int tierAt[3] = {14, 30, 46}; // none, baked, traced start here; the picture and times come 10 frames later
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"gsun","name":"Sun"})");
    Run(m, "set", "gsun", R"({"path":"Transform.rotation","value":[-55,20,0]})");
    Run(m, "addcomp", "gsun", R"({"type":"Light","value":{"type":"Directional","intensity":4}})");
    for (const Box& b : kRoom) {
      Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}"}})", b.id, b.id));
      Run(m, "set", b.id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", b.pos.x, b.pos.y, b.pos.z));
      Run(m, "set", b.id, std::format(R"({{"path":"Transform.scale","value":[{},{},{}]}})", b.size.x, b.size.y, b.size.z));
      Run(m, "addcomp", b.id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"Cube","material":"{}"}}}})", b.material));
      if (b.bake) Run(m, "set", b.id, R"({"path":"MeshRenderer.bakeLightmap","value":true})");
    }
    Run(m, "add", "", R"({"id":"gcube","name":"gcube"})");
    Run(m, "set", "gcube", R"({"path":"Transform.position","value":[0.7,0.3,-1.4]})");
    Run(m, "set", "gcube", R"({"path":"Transform.scale","value":[0.5,0.5,0.5]})");
    Run(m, "addcomp", "gcube", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_White"}})");
    Run(m, "add", "", R"({"id":"gvol","name":"Probes"})");
    Run(m, "set", "gvol", R"({"path":"Transform.position","value":[2,1.5,0]})");
    Run(m, "addcomp", "gvol", R"({"type":"LightProbeVolume","value":{"size":[5,4,5],"countX":10,"countY":8,"countZ":10}})");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pivot = {2.0f, 1.3f, -1.0f};
    sv->camera.yaw = 0;
    sv->camera.pitch = -8;
    sv->camera.distance = 2.6f;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.ssr = false;
    sv->quality.volumetricFog = false;
    sv->quality.dynamicGI = false;
    sv->quality.giOff = true;
  }
  if (frame == 8) sv->RequestGIBake(); // lightmap and volume baked (the "none" tier leaves them out of the picture)
  if (frame == 42) { // the baked volume against the path trace
    double worst = 0;
    const double err = errorAgainst([&](const glm::vec3& p, const glm::vec3& n) { return e->r3d->VolumeIrradiance(p, n); }, true, worst);
    { // the floor's lightmap against the same reference
      refMeshes.clear();
      refItems.clear();
      ReferenceItems(refMeshes, refItems, true);
      bdg::PathReference ref;
      const bdg::Light3D& light = sv->LastLight();
      ref.light = light;
      ref.L = glm::normalize(light.toLight);
      bdg::DynamicGI skyOnly;
      ref.sky = [&](const glm::vec3& d) { return skyOnly.Sky(light, d); };
      ref.Build(refItems);
      double sum = 0;
      int cnt = 0;
      for (int i = 0; i < 6; ++i) {
        const glm::vec3 at(0.6f + 0.55f * i, 0.0f, -1.2f + 0.45f * (i % 3)), n(0, 1, 0);
        glm::vec3 lm(0.f);
        if (!e->r3d->LightmapAt(at, n, lm)) continue;
        const glm::vec3 r = ref.Ambient(at + glm::vec3(0, 0.05f, 0), n, 3000);
        const double rs = r.x + r.y + r.z, gs = lm.x + lm.y + lm.z;
        if (std::getenv("BDG_GIROOM_VERBOSE")) bdg::LogInfo("giroom lightmap {:.2f} {:.2f}: reference {:.3f} lightmap {:.3f}", at.x, at.z, rs, gs);
        sum += std::fabs(gs - rs) / std::max(rs, 0.02);
        ++cnt;
      }
      lightmap = cnt >= 4 && sum / cnt < 0.2 ? "1" : std::format("0(mean {:.0f} % of {} points)", cnt ? 100 * sum / cnt : -1.0, cnt);
      bdg::LogInfo("giroom: lightmap vs path trace: mean error {:.1f} % ({} points)", cnt ? 100 * sum / cnt : -1.0, cnt);
    }
    baked = err < 0.2 ? "1" : std::format("0(mean {:.0f} % worst {:.0f} %)", 100 * err, 100 * worst);
    bdg::LogInfo("giroom: baked volume vs path trace: mean error {:.1f} %, worst {:.1f} %", 100 * err, 100 * worst);
  }
  for (int t = 0; t < 3; ++t) {
    if (frame == tierAt[t]) {
      sv->quality.giOff = t == 0;
      sv->quality.dynamicGI = t == 2;
      sv->quality.giProbesPerFrame = bdg::QualityPreset(bdg::QualityTier::High).giProbesPerFrame; // the tier as shipped,
      sv->quality.giTimeBudget = std::getenv("BDG_GIROOM_BUDGET") != nullptr; // but the same work on a slow PC as on a fast one
    }
    if (frame >= tierAt[t] + 4 && frame < tierAt[t] + 10)
      if (!sv->LastStats().passes.empty()) {
        double total = 0;
        for (const auto& p : sv->LastStats().passes) total += p.ms;
        ms[t] += total;
        wall[t] += dtMs;
        ++msN[t];
      }
    if (frame == tierAt[t] + (t == 2 ? 30 : 10)) { // the traced tier refines for a while: its picture is taken 30 frames in
      const gfxtest::Shot shot = gfxtest::Grab(e);
      lum[t] = region(shot, 0.40, 0.25, 0.60, 0.45);    // the north wall in front of the camera, above the patch
      corner[t] = region(shot, 0.04, 0.45, 0.16, 0.60); // the red wall, far from the sun's patch
      if (const char* dump = std::getenv("BDG_GIROOM_DUMP")) {
        static const char* names[3] = {"none", "baked", "traced"};
        bdg::WritePNG((std::string(dump) + "_" + names[t] + ".png").c_str(), shot.w, shot.h, shot.px.data(), true);
        if (t == 2) { // the reference: the same view path-traced on the CPU, run through the same exposure and display curve
          refMeshes.clear();
          refItems.clear();
          ReferenceItems(refMeshes, refItems, true, true);
          bdg::PathReference ref;
          const bdg::Light3D& light = sv->LastLight();
          ref.light = light;
          ref.L = glm::normalize(light.toLight);
          bdg::DynamicGI skyOnly;
          ref.sky = [&](const glm::vec3& d) { return skyOnly.Sky(light, d); };
          ref.Build(refItems);
          const bdg::Camera3D cam = sv->camera.ToCamera();
          const glm::mat4 inv = glm::inverse(cam.Projection((float)shot.w / (float)shot.h) * cam.View());
          std::vector<uint8_t> out((size_t)shot.w * shot.h * 4, 255);
          std::vector<int> rows((size_t)shot.h);
          std::iota(rows.begin(), rows.end(), 0);
          const float exposure = sv->quality.exposure;
          const int spp = 96;
          std::for_each(std::execution::par, rows.begin(), rows.end(), [&](int y) {
            for (int x = 0; x < shot.w; ++x) {
              glm::vec3 sum(0.f);
              for (int k = 0; k < spp; ++k) {
                const float u = ((x + ref.U()) / shot.w) * 2 - 1, v = 1 - ((y + ref.U()) / shot.h) * 2;
                glm::vec4 a = inv * glm::vec4(u, v, 0, 1), b = inv * glm::vec4(u, v, 1, 1);
                const glm::vec3 pa = glm::vec3(a) / a.w, pb = glm::vec3(b) / b.w;
                sum += ref.Radiance(cam.position, glm::normalize(pb - pa), 6);
              }
              glm::vec3 c = sum / (float)spp * exposure;
              c = glm::clamp((c * (2.51f * c + 0.03f)) / (c * (2.43f * c + 0.59f) + 0.14f), 0.f, 1.f); // ACES, as the post pass
              c = glm::mix(c * 12.92f, 1.055f * glm::pow(c, glm::vec3(1 / 2.4f)) - 0.055f, glm::step(glm::vec3(0.0031308f), c));
              uint8_t* q = &out[((size_t)(shot.h - 1 - y) * shot.w + x) * 4]; // rows bottom-up like the capture
              for (int ch = 0; ch < 3; ++ch) q[ch] = (uint8_t)std::lround(std::clamp(c[ch], 0.f, 1.f) * 255.f);
            }
          });
          bdg::WritePNG((std::string(dump) + "_reference.png").c_str(), shot.w, shot.h, out.data(), true);
        }
      }
    }
  }
  if (frame == 80) { // the traced probes (settled: every probe a few times) against the path trace
    const bdg::DynamicGI* gi = e->r3d->TracedGI();
    ran = gi && gi->RaysTraced() > 0 && sv->LastStats().lightmapped > 0 ? "1" : std::format("0(rays {} lightmapped {})", gi ? gi->RaysTraced() : 0, sv->LastStats().lightmapped);
    tiers = lum[0] > 5 && lum[1] > 5 && lum[2] > 5 && std::fabs(lum[1] - lum[2]) < 0.35 * std::max(lum[1], lum[2]) ? "1"
            : std::format("0(wall none {:.0f} baked {:.0f} traced {:.0f})", lum[0], lum[1], lum[2]);
    bdg::LogInfo("giroom: GPU ms none {:.2f} baked {:.2f} traced {:.2f}; frame ms none {:.2f} baked {:.2f} traced {:.2f} ({}x{})", msN[0] ? ms[0] / msN[0] : 0,
                 msN[1] ? ms[1] / msN[1] : 0, msN[2] ? ms[2] / msN[2] : 0, msN[0] ? wall[0] / msN[0] : 0, msN[1] ? wall[1] / msN[1] : 0, msN[2] ? wall[2] / msN[2] : 0,
                 sv->LastStats().w, sv->LastStats().h);
    double worst = 0;
    const double err = errorAgainst([&](const glm::vec3& p, const glm::vec3& n) { return gi ? gi->Irradiance(p, n) : glm::vec3(0); }, true, worst);
    traced = err < 0.2 ? "1" : std::format("0(mean {:.0f} % worst {:.0f} %)", 100 * err, 100 * worst);
    bdg::LogInfo("giroom: traced probes vs path trace: mean error {:.1f} %, worst {:.1f} %", 100 * err, 100 * worst);
    { // GFX-11: a pixel of the fine indirect light is one ray a frame; the accumulation (about two dozen frames) and the filter (a few pixels) average many of them.
      // 256 samples of the same ray stand for that, 16 for no averaging at all, 4096 for what it converges to (the check: the estimate itself, not its noise)
      const bdg::Light3D& light = sv->LastLight();
      auto fineWith = [&](uint32_t samples, double& fineWorst) {
        return gi ? errorAgainst([&](const glm::vec3& p, const glm::vec3& n) {
          glm::vec3 sum(0.f);
          for (uint32_t k = 0; k < samples; ++k) sum += bdg::RtReflect::GiSample(*gi, light, p, n, k * 2654435761u + 17u, bdg::RtReflect::kGiRange);
          return sum / (float)samples;
        }, true, fineWorst, true) : 1.0;
      };
      double w16 = 0, w256 = 0, w4k = 0, wP = 0;
      const double e16 = fineWith(16, w16), e256 = fineWith(256, w256), e4k = fineWith(4096, w4k);
      // (the scene has the free cube, so the reference gets it too; the probes are held against that same reference)
      const double eProbe = gi ? errorAgainst([&](const glm::vec3& p, const glm::vec3& n) { return gi->Irradiance(p, n); }, true, wP, true) : 1.0;
      fine = e4k < eProbe ? "1" : std::format("0(fine {:.1f} % vs probes {:.1f} %)", 100 * e4k, 100 * eProbe);
      bdg::LogInfo("giroom: fine rays vs path trace: mean error {:.1f} %, worst {:.1f} % converged (4096 samples); {:.1f} % with 256, {:.1f} % with 16; probes alone {:.1f} % (with the cube in the reference too: {:.1f} %)", 100 * e4k, 100 * w4k, 100 * e256, 100 * e16, 100 * err, 100 * eProbe);
    }
    // the cube moved from a corner into the doorway's light: it gets different light, and what the reference says
    refAt[0] = {0.7f, 0.95f, -1.4f}; // above the cube
    refAt[1] = {2.0f, 0.3f, 1.0f};
    const glm::vec3 a = gi ? gi->Irradiance(refAt[0], refN) : glm::vec3(0), b = gi ? gi->Irradiance(refAt[1], refN) : glm::vec3(0);
    refMeshes.clear();
    refItems.clear();
    ReferenceItems(refMeshes, refItems, true);
    bdg::PathReference ref;
    ref.light = sv->LastLight();
    ref.L = glm::normalize(ref.light.toLight);
    ref.sky = [&](const glm::vec3& d) { return gi->Sky(ref.light, d); };
    ref.Build(refItems);
    const glm::vec3 ra = ref.Ambient(refAt[0], refN, 3000), rb = ref.Ambient(refAt[1], refN, 3000);
    auto sum3 = [](const glm::vec3& v) { return (double)(v.x + v.y + v.z); };
    const bool differ = std::fabs(sum3(b) - sum3(a)) > 0.15 * std::max(sum3(a), sum3(b));
    const bool right = std::fabs(sum3(a) - sum3(ra)) < 0.25 * sum3(ra) && std::fabs(sum3(b) - sum3(rb)) < 0.25 * sum3(rb);
    moving = differ && right ? "1" : std::format("0(corner {:.3f} ref {:.3f}, doorway {:.3f} ref {:.3f})", sum3(a), sum3(ra), sum3(b), sum3(rb));
    Run(m, "set", "gcube", R"({"path":"Transform.position","value":[2.0,0.3,1.0]})");
  }
  if (frame >= 46 && frame < 52) burstMs = std::max(burstMs, dtMs); // the frame that seeds the grid
  if (frame >= 62 && frame < 76) steadyMs = std::max(steadyMs, dtMs); // the slowest frame of the settled traced tier
  if (frame == 126) { // blotches (the traced tier has run 80 frames)
    const bdg::DynamicGI* gi = e->r3d->TracedGI();
    { // blotches: the back wall on a grid of points; what the traced light does from point to point against the reference
      refMeshes.clear();
      refItems.clear();
      ReferenceItems(refMeshes, refItems, true);
      bdg::PathReference ref;
      const bdg::Light3D& light = sv->LastLight();
      ref.light = light;
      ref.L = glm::normalize(light.toLight);
      ref.sky = [&](const glm::vec3& d) { return gi->Sky(light, d); };
      ref.Build(refItems);
      const int NX = 9, NY = 6;
      std::vector<double> rv(NX * NY), tv(NX * NY);
      for (int j = 0; j < NY; ++j)
        for (int i = 0; i < NX; ++i) {
          const glm::vec3 at(0.5f + 3.0f * i / (NX - 1), 0.5f + 2.0f * j / (NY - 1), -1.85f), n(0, 0, 1);
          const glm::vec3 r = ref.Ambient(at, n, 6000), g = gi ? gi->Irradiance(at, n) : glm::vec3(0);
          rv[j * NX + i] = (r.x + r.y + r.z) / 3.0;
          tv[j * NX + i] = (g.x + g.y + g.z) / 3.0;
        }
      if (std::getenv("BDG_GIROOM_VERBOSE"))
        for (int j = NY - 1; j >= 0; --j) {
          std::string line;
          for (int i = 0; i < NX; ++i) line += std::format(" {:.2f}/{:.2f}", rv[j * NX + i], tv[j * NX + i]);
          bdg::LogInfo("giroom wall y={:.1f}:{}", 0.5f + 2.0f * j / (NY - 1), line);
        }
      bdg::LogInfo("giroom: slowest frame seeding the traced grid {:.1f} ms, slowest after (frames 62-76, settling) {:.1f} ms", burstMs, steadyMs);
    double mean = 0, worstPoint = 0, worstStep = 0;
      for (double v : rv) mean += v / (NX * NY);
      for (int j = 2; j < NY; ++j) // y 0.9 and up: the row at 0.5 lies in the sunlit floor's glow, a gradient a 0.5 m probe cell cannot follow (a smooth bias, not a blotch)
        for (int i = 0; i < NX; ++i) {
          worstPoint = std::max(worstPoint, std::fabs(tv[j * NX + i] - rv[j * NX + i]) / mean);
          if (i + 1 < NX) worstStep = std::max(worstStep, std::fabs((tv[j * NX + i + 1] - tv[j * NX + i]) - (rv[j * NX + i + 1] - rv[j * NX + i])) / mean);
          if (j + 1 < NY) worstStep = std::max(worstStep, std::fabs((tv[(j + 1) * NX + i] - tv[j * NX + i]) - (rv[(j + 1) * NX + i] - rv[j * NX + i])) / mean);
        }
      blotch = worstStep < 0.15 && worstPoint < 0.15 ? "1" : std::format("0(step {:.1f} %, point {:.1f} %)", 100 * worstStep, 100 * worstPoint);
      bdg::LogInfo("giroom: back wall, traced vs path trace: worst neighbour step error {:.1f} %, worst point {:.1f} % of the mean", 100 * worstStep, 100 * worstPoint);
    }
  }
  if (frame == 130) { // baked tier: the east wall away and baked again: the baked light beside it changes
    sv->quality.dynamicGI = false;
    wallBefore = e->r3d->VolumeIrradiance({3.7f, 1.2f, 0.0f}, {-1, 0, 0}).g;
    Run(m, "del", "geast", "{}");
    sv->RequestGIBake();
  }
  if (frame == 142) {
    const float after = e->r3d->VolumeIrradiance({3.7f, 1.2f, 0.0f}, {-1, 0, 0}).g;
    rebake = std::fabs(after - wallBefore) > 0.1f * std::max(wallBefore, 0.05f) ? "1" : std::format("0(before {:.3f} after {:.3f})", wallBefore, after);
  }
}
void ReportGIRoomTest(bdg_engine*) {
  using namespace giroomtest;
  bdg::LogInfo("giroom test: ran={} tiers={} baked={} lightmap={} traced={} blotch={} moving={} rebake={} fine={}", ran, tiers, baked, lightmap, traced, blotch, moving, rebake, fine);
}
BDG_EDITOR_TEST("BDG_GIROOM_TEST", InjectGIRoomTest, ReportGIRoomTest)

// BDG_GIREACT_TEST=1: how fast the traced light follows a sudden change (round 8). The indoor room on high; at frame 30 the
// sun drops to a sixteenth, at frame 130 it jumps back. The ambient light at three points in the room must settle to within
// 5 % of its final value within 40 frames (about two thirds of a second at 60 fps) after each jump, and stay there.
namespace gireacttest {
std::string ran = "-", down = "-", up = "-";
std::vector<glm::vec3> trace; // per frame, from frame 28
}
void InjectGIReactTest(bdg_engine* e, int frame, float) {
  using namespace gireacttest;
  bdg::EditorModel* m = e->model.get();
  bdg::SceneView* sv = e->sceneView.get();
  if (!m || !sv || !e->r3d) return;
  using gfxtest::Run;
  const glm::vec3 pts[3] = {{0.15f, 1.2f, -0.8f}, {2.0f, 1.2f, -1.85f}, {3.0f, 0.05f, -1.0f}};
  const glm::vec3 ns[3] = {{1, 0, 0}, {0, 0, 1}, {0, 1, 0}};
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"gsun","name":"Sun"})");
    Run(m, "set", "gsun", R"({"path":"Transform.rotation","value":[-55,20,0]})");
    Run(m, "addcomp", "gsun", R"({"type":"Light","value":{"type":"Directional","intensity":4}})");
    for (const giroomtest::Box& b : giroomtest::kRoom) {
      Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}"}})", b.id, b.id));
      Run(m, "set", b.id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", b.pos.x, b.pos.y, b.pos.z));
      Run(m, "set", b.id, std::format(R"({{"path":"Transform.scale","value":[{},{},{}]}})", b.size.x, b.size.y, b.size.z));
      Run(m, "addcomp", b.id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"Cube","material":"{}"}}}})", b.material));
    }
    Run(m, "add", "", R"({"id":"gvol","name":"Probes"})");
    Run(m, "set", "gvol", R"({"path":"Transform.position","value":[2,1.5,0]})");
    Run(m, "addcomp", "gvol", R"({"type":"LightProbeVolume","value":{"size":[5,4,5],"countX":10,"countY":8,"countZ":10}})");
    m->SetSelection({});
    sv->camera.pivot = {2.0f, 1.3f, -1.0f};
    sv->camera.distance = 2.6f;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High); // as shipped: 24 probes a frame
    sv->quality.giTimeBudget = false; // the limit is in frames: the same work per frame on a slow PC
    sv->quality.ssr = false;
    sv->quality.volumetricFog = false;
  }
  if (frame == 30) Run(m, "set", "gsun", R"({"path":"Light.intensity","value":0.25})");
  if (frame == 130) Run(m, "set", "gsun", R"({"path":"Light.intensity","value":4})");
  if (frame >= 28 && frame <= 230) {
    const bdg::DynamicGI* gi = e->r3d->TracedGI();
    glm::vec3 v(0.f);
    if (gi)
      for (int k = 0; k < 3; ++k) {
        const glm::vec3 a = gi->Irradiance(pts[k], ns[k]);
        v[k] = a.x + a.y + a.z;
      }
    trace.push_back(v);
  }
  // frames after `from` until the light (smoothed over 8 frames, the probes' own noise taken out) stays within `tol` of
  // its final value (the mean of the last 30 frames before `to`)
  auto settle = [&](size_t from, size_t to, float tol) {
    glm::vec3 fin(0.f);
    for (size_t i = to - 29; i <= to; ++i) fin += trace[i] / 30.f;
    size_t last = from;
    for (size_t i = from; i + 4 <= to; ++i) {
      glm::vec3 sm(0.f);
      for (size_t j = i - 3; j <= i + 4; ++j) sm += trace[j] / 8.f;
      for (int k = 0; k < 3; ++k)
        if (std::fabs(sm[k] - fin[k]) > tol * std::max(fin[k], 0.01f)) last = i + 1;
    }
    return (int)(last - from);
  };
  if (frame == 230 && trace.size() >= 203) {
    ran = e->r3d->TracedGI() && sv->LastStats().dynamicGI ? "1" : "0";
    if (std::getenv("BDG_GIREACT_VERBOSE")) for (size_t i = 0; i < 100; i += 3) bdg::LogInfo("gireact trace {}: {:.3f} {:.3f} {:.3f}", i + 28, trace[i].x, trace[i].y, trace[i].z);
    const int d5 = settle(5, 100, 0.05f), d10 = settle(5, 100, 0.10f), u5 = settle(105, 202, 0.05f), u10 = settle(105, 202, 0.10f);
    bdg::LogInfo("gireact: within 25 %: down {} frames, up {} frames", settle(5, 100, 0.25f), settle(105, 202, 0.25f));
    bdg::LogInfo("gireact: sun dropped: within 10 % after {} frames, within 5 % after {}; sun back: within 10 % after {}, within 5 % after {} (at 60 fps)", d10, d5, u10, u5);
    down = d10 <= 60 ? "1" : std::format("0({} frames)", d10);
    up = u10 <= 60 ? "1" : std::format("0({} frames)", u10);
  }
}
void ReportGIReactTest(bdg_engine*) {
  using namespace gireacttest;
  bdg::LogInfo("gireact test: ran={} down={} up={}", ran, down, up);
}
BDG_EDITOR_TEST("BDG_GIREACT_TEST", InjectGIReactTest, ReportGIReactTest)

// BDG_GISCENE_TEST=1 (with BDG_ASSETS / BDG_SCENE_FILE / BDG_BOOKMARK of a real scene): the traced light at ground points in the
// shade near the camera against the path trace of the same triangles (diagnosis for scenes outdoors, not a CI check).
void InjectGISceneTest(bdg_engine* e, int frame, float) {
  bdg::SceneView* sv = e->sceneView.get();
  if (!sv || !e->r3d || frame != 150) return;
  const bdg::DynamicGI* gi = e->r3d->TracedGI();
  if (!gi) { bdg::LogInfo("giscene: no traced GI"); return; }
  bdg::PathReference ref;
  const bdg::Light3D& light = sv->LastLight();
  ref.light = light;
  ref.L = glm::normalize(light.toLight);
  ref.sky = [&](const glm::vec3& d) { return gi->Sky(light, d); };
  ref.BuildFrom(*gi);
  {
    double mean = 0;
    size_t dark = 0;
    for (const glm::vec3& a : ref.albedo) { mean += (a.x + a.y + a.z) / 3.0; dark += (a.x + a.y + a.z) < 0.06f; }
    bdg::LogInfo("giscene: tracer albedo mean {:.3f}, {:.1f} % of the triangles darker than 0.02", mean / std::max<size_t>(1, ref.albedo.size()), 100.0 * dark / std::max<size_t>(1, ref.albedo.size()));
  }
  const glm::vec3 cam = sv->camera.Position();
  bdg::LogInfo("giscene: camera {:.1f} {:.1f} {:.1f}, sun intensity {:.2f}, sky {:.2f} {:.2f} {:.2f}, {} triangles", cam.x, cam.y, cam.z, light.intensity,
               light.sky.r, light.sky.g, light.sky.b, ref.albedo.size());
  { // which materials the big items have
    int k = 0;
    for (const bdg::DrawItem3D& it : sv->Items()) {
      if (k++ % 400) continue;
      bdg::LogInfo("giscene: item base {:.2f} {:.2f} {:.2f} map={} metallic {:.2f} emissive {:.2f}", it.material.baseColor.r, it.material.baseColor.g, it.material.baseColor.b, it.material.baseMap.Valid(), it.material.metallic, it.material.emissive.r);
    }
  }
  int shown = 0;
  for (int i = 0; i < 400 && shown < 14; ++i) {
    const float a = i * 2.39996f, r = 0.8f + 0.12f * i;
    const glm::vec3 from(cam.x + r * std::cos(a), cam.y + 6.f, cam.z + r * std::sin(a));
    bdg::RayHit hit;
    if (!ref.scene.Intersect(from, {0, -1, 0}, 30.f, hit) || hit.backface) continue;
    const glm::vec3 p = from + glm::vec3(0, -1, 0) * hit.t, n = ref.normal[hit.tri];
    if (n.y < 0.9f || ref.scene.Occluded(p + n * 0.02f, ref.L, 1e30f) == false) continue; // shaded ground only
    const glm::vec3 g = gi->Irradiance(p, n), rr = ref.Ambient(p + n * 0.02f, n, 4000);
    bdg::LogInfo("giscene: shade at {:.1f} {:.1f} {:.1f}: reference {:.3f} {:.3f} {:.3f} traced {:.3f} {:.3f} {:.3f} ({:+.0f} %)", p.x, p.y, p.z, rr.x, rr.y, rr.z, g.x, g.y,
                 g.z, 100.0 * ((g.x + g.y + g.z) / std::max(rr.x + rr.y + rr.z, 1e-3f) - 1.0));
    bdg::LogInfo("giscene:   ground albedo the tracer uses {:.3f} {:.3f} {:.3f}", ref.albedo[hit.tri].x, ref.albedo[hit.tri].y, ref.albedo[hit.tri].z);
    const glm::vec3 nv = gi->Irradiance(p, n, false);
    bdg::LogInfo("giscene:   without visibility {:.3f} {:.3f} {:.3f}; probes {} inside {} seeded {}", nv.x, nv.y, nv.z, gi->Probes(), gi->InsideProbes(), gi->SeededProbes());
    ++shown;
  }
  shown = 0; // walls: horizontal rays from the camera, shaded points (facing away from the sun or in its shadow)
  for (int i = 0; i < 720 && shown < 6; ++i) {
    const float a = i * 2.39996f;
    const glm::vec3 dir(std::cos(a), 0.f, std::sin(a));
    bdg::RayHit hit;
    if (!ref.scene.Intersect(cam, dir, 25.f, hit) || hit.backface) continue;
    const glm::vec3 p = cam + dir * hit.t, n = ref.normal[hit.tri];
    if (std::abs(n.y) > 0.3f || glm::dot(n, dir) > 0.f) continue;
    if (glm::dot(n, ref.L) > 0.f && !ref.scene.Occluded(p + n * 0.02f, ref.L, 1e30f)) continue; // lit by the sun: not a shade point
    const glm::vec3 g = gi->Irradiance(p, n), rr = ref.Ambient(p + n * 0.02f, n, 4000);
    bdg::LogInfo("giscene: wall at {:.1f} {:.1f} {:.1f}: reference {:.3f} {:.3f} {:.3f} traced {:.3f} {:.3f} {:.3f} ({:+.0f} %), albedo {:.2f}", p.x, p.y, p.z, rr.x, rr.y, rr.z,
                 g.x, g.y, g.z, 100.0 * ((g.x + g.y + g.z) / std::max(rr.x + rr.y + rr.z, 1e-3f) - 1.0), (ref.albedo[hit.tri].x + ref.albedo[hit.tri].y + ref.albedo[hit.tri].z) / 3.f);
    ++shown;
  }
}
void ReportGISceneTest(bdg_engine*) {}
BDG_EDITOR_TEST("BDG_GISCENE_TEST", InjectGISceneTest, ReportGISceneTest)

// BDG_PERFSCENE_TEST=1 (with BDG_ASSETS / BDG_SCENE_FILE / BDG_BOOKMARK / BDG_QUALITY): where the milliseconds of a real scene go: GPU
// time per pass, draw calls, objects, and the CPU time of the frame (diagnosis for the speed work, not a CI check).
namespace perfscene {
double cpuSum = 0, cpuWorst = 0, gpuWorst = 0, gpuSumAll = 0;
int cpuN = 0;
const bool path = std::getenv("BDG_PERFPATH") != nullptr; // fly the camera 0.15 m and 0.5 degrees per frame (frames 100..219), no cached shadow map
const int last_ = path ? 220 : 140;
std::map<std::string, std::pair<double, int>> passSum; // GPU ms per pass summed over the frames 100..139
std::vector<std::pair<std::string, std::pair<double, int>>> phaseSum; // BDG_CPU_PROFILE: CPU ms of the phases of a Render call, in order, summed over the same frames
std::chrono::steady_clock::time_point last;
}
void InjectPerfSceneTest(bdg_engine* e, int frame, float) {
  using namespace perfscene;
  bdg::SceneView* sv = e->sceneView.get();
  if (!sv) return;
  if (frame == 3) { sv->showGrid = false; sv->iconSize = 0; } // no editor overlays: an upscaled picture needs none (BDG_QUALITY_SET="scale=0.67" works)
  if (const char* view = std::getenv("BDG_PERFSCENE_VIEW"); view && frame == 3) sv->debugView = (bdg::DebugView)std::atoi(view); // 6: the sun's visibility
  if (std::getenv("BDG_PERFMOVER") && e->model) { // a cube that moves every frame (GI scene rebuilds, GFX-7 follow-up)
    if (frame == 4) {
      gfxtest::Run(e->model.get(), "add", "", R"({"id":"pmover","name":"Mover"})");
      gfxtest::Run(e->model.get(), "addcomp", "pmover", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_Red"}})");
    }
    if (frame >= 5) gfxtest::Run(e->model.get(), "set", "pmover", std::format(R"({{"path":"Transform.position","value":[{},1.0,{}]}})", 0.02f * (float)(frame % 200), 2.f));
  }
  const auto now = std::chrono::steady_clock::now();
  const double dt = std::chrono::duration<double, std::milli>(now - last).count();
  last = now;
  // a slow turn, to look for flicker, ghosts and blotches: BDG_PERFSCENE_SPIN degrees a frame from frame 61 on (at frame 140 the
  // camera has turned 80 times that; BDG_PERFSCENE_YAW turns a still camera there to compare), BDG_PERFSCENE_SEQ saves the last frames
  if (const char* mood = std::getenv("BDG_PERFSCENE_MOOD"); mood && frame == 2) SetLighting(e, mood); // day, sunset, night
  if (std::getenv("BDG_PERFSCENE_SEQ")) sv->quality.giTimeBudget = false; // pictures to compare: the probes do not follow the clock
  if (const char* yaw = std::getenv("BDG_PERFSCENE_YAW"); yaw && frame == 3) sv->camera.yaw += (float)std::atof(yaw);
  if (const char* spin = std::getenv("BDG_PERFSCENE_SPIN"); spin && frame > 60 && frame <= 140) sv->camera.yaw += (float)std::atof(spin);
  if (const char* seq = std::getenv("BDG_PERFSCENE_SEQ"); seq && frame > 128 && frame <= 140) {
    const gfxtest::Shot shot = gfxtest::Grab(e);
    bdg::WritePNG(std::format("{}-{}.png", seq, frame).c_str(), shot.w, shot.h, shot.px.data(), true);
  }
  if (path && frame >= 100 && frame < 220) {
    sv->camera.pivot += sv->camera.Forward() * 0.15f;
    sv->camera.yaw += 0.5f;
  }
  if (frame >= 100 && frame < last_) {
    cpuSum += dt;
    cpuWorst = std::max(cpuWorst, dt);
    if (dt > 60.0) bdg::LogInfo("perfscene: slow frame {} took {:.0f} ms", frame, dt);
    double g = 0;
    for (const auto& p : sv->LastStats().passes) g += p.ms;
    gpuSumAll += g;
    gpuWorst = std::max(gpuWorst, g);
    ++cpuN;
    for (const auto& p : sv->LastStats().passes) { auto& a = passSum[p.name]; a.first += p.ms; ++a.second; }
    { // " name value; name value; ...": the CPU phases of the last Render call (needs BDG_CPU_PROFILE=1)
      const std::string ph = bdg::RenderCpuPhases();
      size_t at = 0;
      while (at < ph.size()) {
        size_t semi = ph.find(';', at);
        if (semi == std::string::npos) semi = ph.size();
        const std::string item = ph.substr(at, semi - at);
        const size_t sp = item.rfind(' ');
        if (sp != std::string::npos && sp > 1) {
          const std::string name = item.substr(item.find_first_not_of(' '), sp - item.find_first_not_of(' '));
          auto it = std::find_if(phaseSum.begin(), phaseSum.end(), [&](const auto& x) { return x.first == name; });
          if (it == phaseSum.end()) { phaseSum.push_back({name, {0.0, 0}}); it = phaseSum.end() - 1; }
          it->second.first += std::atof(item.c_str() + sp + 1);
          ++it->second.second;
        }
        at = semi + 1;
      }
    }
  }
  if (frame == last_) {
    if (const char* png = std::getenv("BDG_PERFSCENE_PNG")) { const gfxtest::Shot shot = gfxtest::Grab(e); bdg::WritePNG(png, shot.w, shot.h, shot.px.data(), true); }
    bdg::LogInfo("perfscene: {} frames: CPU frame mean {:.1f} ms worst {:.1f} ms, GPU mean {:.1f} ms worst {:.1f} ms", cpuN, cpuN ? cpuSum / cpuN : 0.0, cpuWorst, cpuN ? gpuSumAll / cpuN : 0.0, gpuWorst);
    const bdg::RenderStats& s = sv->LastStats();
    double gpu = 0;
    for (const auto& p : s.passes) gpu += p.ms;
    bdg::LogInfo("perfscene: {}x{} draws {} scene draws {} objects {} culled {} shadow culled {} tris {} cascades {} frame {:.1f} ms, GPU {:.1f} ms", s.w, s.h, s.draws, s.sceneDraws,
                 s.objects, s.culled, s.shadowCulled, (unsigned long long)s.triangles, s.cascades, cpuN ? cpuSum / cpuN : 0.0, gpu);
    double avg = 0;
    for (const auto& [name, a] : passSum) {
      bdg::LogInfo("perfscene:   {:<22} {:.2f} ms (mean of {} frames)", name, a.first / std::max(a.second, 1), a.second);
      avg += a.first / std::max(a.second, 1);
    }
    bdg::LogInfo("perfscene: mean GPU {:.1f} ms", avg);
    for (const auto& [name, a] : phaseSum) bdg::LogInfo("perfscene: CPU phase {:<34} {:.2f} ms (mean of {} frames)", name, a.first / std::max(a.second, 1), a.second);
    if (s.rtReflect)
      bdg::LogInfo("perfscene: reflections from rays: {}, CPU {:.2f} ms, ray dispatch {:.3f} ms, {} meshes still to build", s.rtReflectGpu ? "ray tracing GPU" : "CPU rays",
                   s.rtReflectCpuMs, s.rtReflectMs, s.rtPending);
  }
}
void ReportPerfSceneTest(bdg_engine*) {}
BDG_EDITOR_TEST("BDG_PERFSCENE_TEST", InjectPerfSceneTest, ReportPerfSceneTest)

// BDG_SHADOWCACHE_TEST=1 (--frames 40): the shadow map is not drawn again while the cascades and the casters stay as they were
// (GFX-7), so what changes a shadow must refresh it in the same frame. A cube over a floor is moved, then the sun turned, then the
// cube scaled; each time the picture with the cache on must equal the picture with it off. Fails too when a change leaves the picture as it was.
namespace shadowcache {
struct State { int ran = 0, cube = 0, sun = 0, scale = 0, changed = 0; };
State st;
gfxtest::Shot prev;
double Diff(const gfxtest::Shot& a, const gfxtest::Shot& b) {
  if (a.w != b.w || a.h != b.h || a.px.empty()) return 1e9;
  double sum = 0;
  for (size_t i = 0; i < a.px.size(); ++i) sum += std::abs((int)a.px[i] - (int)b.px[i]);
  return sum / (double)a.px.size();
}
}
void InjectShadowCacheTest(bdg_engine* e, int frame, float) {
  using namespace shadowcache;
  bdg::SceneView* sv = e->sceneView.get();
  bdg::EditorModel* m = e->model.get();
  if (!sv || !m) return;
  static gfxtest::Shot on;
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) gfxtest::Run(m, "del", id, "{}");
    gfxtest::Run(m, "add", "", R"({"id":"ssun","name":"Sun"})");
    gfxtest::Run(m, "set", "ssun", R"({"path":"Transform.rotation","value":[-50,20,0]})");
    gfxtest::Run(m, "addcomp", "ssun", R"({"type":"Light","value":{"type":"Directional","intensity":4}})");
    gfxtest::Run(m, "add", "", R"({"id":"sfloor","name":"floor"})");
    gfxtest::Run(m, "set", "sfloor", R"({"path":"Transform.position","value":[0,-0.1,0]})");
    gfxtest::Run(m, "set", "sfloor", R"({"path":"Transform.scale","value":[12,0.2,12]})");
    gfxtest::Run(m, "addcomp", "sfloor", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_White"}})");
    gfxtest::Run(m, "add", "", R"({"id":"scube","name":"cube"})");
    gfxtest::Run(m, "set", "scube", R"({"path":"Transform.position","value":[0,0.5,0]})");
    gfxtest::Run(m, "addcomp", "scube", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_White"}})");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pivot = {0, 0.3f, 0};
    sv->camera.yaw = 0;
    sv->camera.pitch = -45;
    sv->camera.distance = 7.f;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.ssr = sv->quality.volumetricFog = sv->quality.dynamicGI = false;
    sv->quality.giOff = true;
    sv->quality.shadowCache = true;
  }
  // phases at 40, 50, 60: mutate; +3 cache on picture; +4 cache off; +7 cache off picture; +8 cache on again
  const int phase = frame >= 40 ? (frame - 40) / 10 : -1;
  const int at = frame >= 40 ? (frame - 40) % 10 : -1;
  if (phase < 0 || phase > 2) return;
  if (at == 0) {
    if (phase == 0) gfxtest::Run(m, "set", "scube", R"({"path":"Transform.position","value":[1.5,0.5,0.5]})");
    if (phase == 1) gfxtest::Run(m, "set", "ssun", R"({"path":"Transform.rotation","value":[-35,110,0]})");
    if (phase == 2) gfxtest::Run(m, "set", "scube", R"({"path":"Transform.scale","value":[2.2,2.2,2.2]})");
  }
  if (at == 3) on = gfxtest::Grab(e);
  if (at == 4) sv->quality.shadowCache = false;
  if (at == 7) {
    const gfxtest::Shot off = gfxtest::Grab(e);
    const double d = Diff(on, off), moved = prev.px.empty() ? 99.0 : Diff(on, prev);
    if (d >= 0.05) { // where the two pictures differ
      int x0 = 1 << 30, y0 = 1 << 30, x1 = -1, y1 = -1;
      for (int y = 0; y < on.h; ++y)
        for (int x = 0; x < on.w; ++x)
          for (int c = 0; c < 3; ++c)
            if (std::abs((int)on.px[((size_t)y * on.w + x) * 4 + c] - (int)off.px[((size_t)y * on.w + x) * 4 + c]) > 12) { x0 = std::min(x0, x); x1 = std::max(x1, x); y0 = std::min(y0, y); y1 = std::max(y1, y); }
      bdg::LogInfo("shadowcache: pictures differ in x {}..{} y {}..{} of {}x{}", x0, x1, y0, y1, on.w, on.h);
    }
    bdg::LogInfo("shadowcache: phase {}: cache on vs off {:.3f}, change from the last phase {:.2f}", phase, d, moved);
    (phase == 0 ? st.cube : phase == 1 ? st.sun : st.scale) = d < 0.05 ? 1 : 0;
    if (moved > 0.2) ++st.changed;
    prev = on;
    st.ran = 1;
  }
  if (at == 8) sv->quality.shadowCache = true;
}
void ReportShadowCacheTest(bdg_engine*) {
  using namespace shadowcache;
  bdg::LogInfo("shadowcache test: ran={} cube={} sun={} scale={} changed={}", st.ran, st.cube, st.sun, st.scale, st.changed == 3 ? 1 : 0);
}
BDG_EDITOR_TEST("BDG_SHADOWCACHE_TEST", InjectShadowCacheTest, ReportShadowCacheTest)

// BDG_SKYDAY_TEST=1 (--frames 260; BDG_SKYDAY_PNG=<dir> saves a picture per hour): GFX-1, the sky from the hour.
//   order   noon is brighter than the evening, the evening than the night (mean light of the picture)
//   cloud   clouds change the sky and shade the ground; with coverage 0 the picture is the cloudless one
//   smooth  sunrise and sunset stepped by 0.01 h per frame (a day in about 15 minutes): no frame differs from the next by more than a little (no flicker)
// The log also gives the scene pass GPU ms with and without clouds.
namespace skyday {
struct State { int ran = 0, order = 0, cloud = 0, smooth = 0; double msOn = -1, msOff = -1, worstStep = 0, frameMs = 0; int frameN = 0; };
State st;
std::vector<double> lum;
gfxtest::Shot last;
double Mean(const gfxtest::Shot& s, bool lower) {
  double sum = 0;
  size_t n = 0;
  for (int y = lower ? 0 : s.h * 2 / 3; y < (lower ? s.h / 4 : s.h); ++y)
    for (int x = 0; x < s.w; ++x)
      for (int c = 0; c < 3; ++c) { sum += s.px[((size_t)y * s.w + x) * 4 + c]; ++n; }
  return n ? sum / (double)n : 0;
}
double SceneMs(bdg::SceneView* sv) {
  double ms = 0; // the sky is drawn in the scene pass, the clouds in one of their own
  for (const auto& p : sv->LastStats().passes)
    if (std::string(p.name) == "scene" || std::string(p.name) == "clouds") ms += p.ms;
  return ms;
}
}
void InjectSkyDayTest(bdg_engine* e, int frame, float) {
  using namespace skyday;
  bdg::SceneView* sv = e->sceneView.get();
  bdg::EditorModel* m = e->model.get();
  if (!sv || !m) return;
  const char* dump = std::getenv("BDG_SKYDAY_PNG");
  static gfxtest::Shot noCloud, cloudy;
  static double floorNo = 0, floorYes = 0, skyNo = 0, skyYes = 0;
  auto sky = [&](float hour, float coverage) {
    gfxtest::Run(m, "set", "skysky", std::format(R"({{"path":"Sky.timeOfDay","value":{}}})", hour));
    gfxtest::Run(m, "set", "skysky", std::format(R"({{"path":"Sky.cloudCoverage","value":{}}})", coverage));
  };
  sv->holdTime = true; // the wind would carry the clouds to another place at every hour the check runs
  sv->waterTime = 100.0 + frame / 60.0;
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) gfxtest::Run(m, "del", id, "{}");
    gfxtest::Run(m, "add", "", R"({"id":"skysun","name":"Sun"})");
    gfxtest::Run(m, "addcomp", "skysun", R"({"type":"Light","value":{"type":"Directional","intensity":2.5,"castShadows":true}})");
    gfxtest::Run(m, "add", "", R"({"id":"skysky","name":"Sky"})");
    gfxtest::Run(m, "addcomp", "skysky", R"({"type":"Sky","value":{"atmosphere":true,"timeOfDay":12,"cloudCoverage":0}})");
    gfxtest::Run(m, "add", "", R"({"id":"skyfloor","name":"floor"})");
    gfxtest::Run(m, "set", "skyfloor", R"({"path":"Transform.position","value":[0,-0.1,0]})");
    gfxtest::Run(m, "set", "skyfloor", R"({"path":"Transform.scale","value":[400,0.2,400]})");
    gfxtest::Run(m, "addcomp", "skyfloor", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_White"}})");
    for (int i = 0; i < 3; ++i) {
      const std::string id = std::format("skybox{}", i);
      gfxtest::Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
      gfxtest::Run(m, "set", id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", 8 + 6 * i, 1.5, -4 + 4 * i));
      gfxtest::Run(m, "set", id, R"({"path":"Transform.scale","value":[3,3,3]})");
      gfxtest::Run(m, "addcomp", id, R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_White"}})");
    }
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pivot = {0, 1.6f, 0};
    sv->camera.yaw = -90;   // looks along +X, towards the sunrise
    sv->camera.pitch = 12;
    sv->camera.distance = 0.5f;
    sv->camera.fovY = 70;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.ssr = sv->quality.volumetricFog = sv->quality.dynamicGI = false;
    sv->quality.giOff = true;
    sv->waterTime = 0;
  }
  if (frame >= 2 && frame < 300) sv->waterTime = frame * 0.5; // clouds drift 3 m per frame at 6 m/s
  // clouds off / on at noon
  if (frame == 6) sky(12.f, 0.f);
  if (frame == 22) { noCloud = gfxtest::Grab(e); floorNo = Mean(noCloud, true); skyNo = Mean(noCloud, false); st.msOff = SceneMs(sv); }
  if (frame == 23) sky(12.f, 1.f); // overcast: the ground shade is the same everywhere, so it can be measured
  if (frame == 40) {
    cloudy = gfxtest::Grab(e);
    floorYes = Mean(cloudy, true);
    skyYes = Mean(cloudy, false);
    st.msOn = SceneMs(sv);
    st.cloud = std::fabs(skyYes - skyNo) > 1.0 && std::fabs(floorYes - floorNo) > 0.2 ? 1 : 0;
    bdg::LogInfo("skyday: clouds change the sky mean {:.1f} -> {:.1f}, the floor mean {:.1f} -> {:.1f}", skyNo, skyYes, floorNo, floorYes);
    if (dump) bdg::WritePNG((std::string(dump) + "_noon_cloudless.png").c_str(), noCloud.w, noCloud.h, noCloud.px.data(), true);
    sky(6.3f, 0.45f);
  }
  // the hours: 6.3 sunrise, 9, 12, 17.7, 18.6 sunset, 21, 0
  static const float hours[] = {6.3f, 9.f, 12.f, 17.7f, 18.6f, 21.f, 0.f};
  if (frame >= 41 && frame < 41 + 7 * 14) {
    const int i = (frame - 41) / 14, at = (frame - 41) % 14;
    if (at == 0) sky(hours[i], 0.45f);
    if (at == 12) {
      const gfxtest::Shot s = gfxtest::Grab(e);
      lum.push_back(Mean(s, false) + Mean(s, true));
      if (dump) bdg::WritePNG((std::string(dump) + std::format("_{:02d}h.png", (int)hours[i] * 10 + (int)((hours[i] - (int)hours[i]) * 10))).c_str(), s.w, s.h, s.px.data(), true);
    }
  }
  if (frame == 41 + 7 * 14) {
    bdg::LogInfo("skyday: picture light at 6.3 9 12 17.7 18.6 21 0 h: {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f} {:.1f}", lum[0], lum[1], lum[2], lum[3], lum[4], lum[5], lum[6]);
    st.order = lum.size() == 7 && lum[2] > lum[3] && lum[3] > lum[5] && lum[1] > lum[5] && lum[2] > lum[6] * 2.5 ? 1 : 0;
    st.ran = 1;
    sky(5.9f, 0.45f);
  }
  // sunrise 5.9 -> 6.5 and sunset 18.4 -> 19.0 at 0.01 h a frame (the quickest part of the day)
  const int s0 = 41 + 7 * 14 + 4;
  if (frame >= s0 && frame < s0 + 122) {
    const int k = frame - s0;
    const float hour = k < 61 ? 5.9f + 0.01f * k : 18.4f + 0.01f * (k - 61); // 36 s per hour at 60 frames a second: a day in about 15 minutes
    { // frame time over the window (a bake of the sky probe every frame is part of it)
      static auto t = std::chrono::steady_clock::now();
      const auto nowT = std::chrono::steady_clock::now();
      if (k > 3) { st.frameMs += std::chrono::duration<double, std::milli>(nowT - t).count(); ++st.frameN; }
      t = nowT;
    }
    if (k == 61) sky(18.4f, 0.45f), last = gfxtest::Shot();
    else sky(hour, 0.45f);
    if (k == 0) last = gfxtest::Shot();
    if (k > 1 && k != 61 && k != 62) {
      const gfxtest::Shot now = gfxtest::Grab(e);
      if (!last.px.empty() && now.px.size() == last.px.size()) {
        double sum = 0;
        for (size_t i = 0; i < now.px.size(); i += 4 * 7) sum += std::abs((int)now.px[i] - (int)last.px[i]) + std::abs((int)now.px[i + 1] - (int)last.px[i + 1]) + std::abs((int)now.px[i + 2] - (int)last.px[i + 2]);
        const double step = sum / (double)(now.px.size() / 28 * 3);
        if (step > 1.0 || std::getenv("BDG_SKYDAY_VERBOSE")) bdg::LogInfo("skyday: hour {:.2f}: change since the last frame {:.2f}", hour, step);
        st.worstStep = std::max(st.worstStep, step);
      }
      last = now;
    }
    if (k == 121) {
      bdg::LogInfo("skyday: worst change between two frames while the hour runs {:.2f} (of 255)", st.worstStep);
      st.smooth = st.worstStep < 3.5 ? 1 : 0;
      bdg::LogInfo("skyday: mean frame time over the run {:.1f} ms", st.frameMs / std::max(st.frameN, 1));
    }
  }
}
void ReportSkyDayTest(bdg_engine*) {
  using namespace skyday;
  bdg::LogInfo("skyday test: ran={} order={} cloud={} smooth={}", st.ran, st.order, st.cloud, st.smooth);
  bdg::LogInfo("skyday test: scene and cloud pass GPU ms {:.2f} with an overcast sky, {:.2f} without clouds", st.msOn, st.msOff);
}
BDG_EDITOR_TEST("BDG_SKYDAY_TEST", InjectSkyDayTest, ReportSkyDayTest)

// BDG_UPSCALE_TEST=1 (--frames 120): GFX-8, the scene drawn smaller and enlarged. Thin bars against the sky, the reference
// is the same view supersampled 4 x 4.
//   size     the renderer reports the scale and the full output size
//   quality  at 67 % and at 50 % the error near edges stays well under the no-anti-aliasing error
//   steady   still camera: the 67 % picture does not shimmer (frame to frame change at the edges)
//   off      scale 1 is the native picture
// The log gives the error and the difference from native at 67 % and 50 %.
namespace upscaletest {
struct State { int ran = 0, size = 0, quality = 0, steady = 0, off = 0; };
State st;
gfxtest::Shot ref, native, p67, prev;
double none = -1, e100 = -1, e67 = -1, e50 = -1, d67 = -1, d50 = -1, shimmer = 0;
double Diff(const gfxtest::Shot& a, const gfxtest::Shot& b) {
  if (a.w != b.w || a.h != b.h || a.px.empty()) return 1e9;
  double sum = 0;
  for (size_t i = 0; i < a.px.size(); ++i) sum += std::abs((int)a.px[i] - (int)b.px[i]);
  return sum / (double)a.px.size();
}
}
void InjectUpscaleTest(bdg_engine* e, int frame, float scale) {
  using namespace upscaletest;
  bdg::SceneView* sv = e->sceneView.get();
  if (!sv || !e->model) return;
  auto base = [] {
    bdg::QualitySettings q = bdg::QualityPreset(bdg::QualityTier::Medium);
    q.fxaa = false;
    q.taa = false;
    q.msaa = 1;
    q.bloom = false;
    return q;
  };
  if (frame == 2) {
    gfxtest::BarScene(e);
    sv->quality = base();
  }
  if (frame == 6) {
    const gfxtest::Shot noAA = gfxtest::Grab(e);
    ref = gfxtest::Supersampled(e, scale, 4);
    none = gfxtest::EdgeError(noAA, ref);
    sv->quality = base();
    sv->quality.taa = true;
  }
  if (frame == 36) {
    native = gfxtest::Grab(e);
    e100 = gfxtest::EdgeError(native, ref);
    sv->quality.renderScale = 0.67f;
  }
  if (frame >= 66 && frame < 72) { // still camera: consecutive frames
    const gfxtest::Shot s = gfxtest::Grab(e);
    if (frame == 66) {
      p67 = s;
      e67 = gfxtest::EdgeError(s, ref);
      d67 = Diff(s, native);
      const bdg::RenderStats& r = sv->LastStats();
      st.size = std::fabs(r.renderScale - 0.67f) < 0.03f && r.outW == s.w && r.outH == s.h && r.w < s.w ? 1 : 0;
      if (const char* dump = std::getenv("BDG_UPSCALE_DUMP")) {
        bdg::WritePNG((std::string(dump) + "_native.png").c_str(), native.w, native.h, native.px.data(), true);
        bdg::WritePNG((std::string(dump) + "_67.png").c_str(), s.w, s.h, s.px.data(), true);
      }
    } else shimmer = std::max(shimmer, Diff(s, prev));
    prev = s;
  }
  if (frame == 72) sv->quality.renderScale = 0.5f;
  if (frame == 102) {
    const gfxtest::Shot s = gfxtest::Grab(e);
    e50 = gfxtest::EdgeError(s, ref);
    d50 = Diff(s, native);
    if (const char* dump = std::getenv("BDG_UPSCALE_DUMP")) bdg::WritePNG((std::string(dump) + "_50.png").c_str(), s.w, s.h, s.px.data(), true);
    sv->quality.renderScale = 1.f;
  }
  if (frame == 130) {
    const gfxtest::Shot s = gfxtest::Grab(e);
    st.off = Diff(s, native) < 0.5 ? 1 : 0;
    st.quality = e67 >= 0 && e67 < none && d67 < 1.0 && d50 < 2.0 ? 1 : 0;
    st.steady = shimmer < 1.5 ? 1 : 0;
    st.ran = 1;
    bdg::LogInfo("upscale: edge error: none {:.2f}, native TAA {:.2f}, 67 % {:.2f}, 50 % {:.2f}; difference from native: 67 % {:.2f}, 50 % {:.2f}; shimmer at 67 % {:.2f}", none, e100, e67, e50, d67, d50, shimmer);
  }
}
void ReportUpscaleTest(bdg_engine*) {
  using namespace upscaletest;
  bdg::LogInfo("upscale test: ran={} size={} quality={} steady={} off={}", st.ran, st.size, st.quality, st.steady, st.off);
}
BDG_EDITOR_TEST("BDG_UPSCALE_TEST", InjectUpscaleTest, ReportUpscaleTest)

// BDG_SKYLAND_TEST=1 (--frames 100; BDG_SKYLAND_PNG=<dir>): pictures of the sky over a landscape (hills, trees, a lake) at five hours, for a look.
void InjectSkyLandTest(bdg_engine* e, int frame, float) {
  bdg::SceneView* sv = e->sceneView.get();
  bdg::EditorModel* m = e->model.get();
  if (!sv || !m) return;
  using gfxtest::Run;
  auto add = [&](const std::string& id, const char* mesh, const char* mat, glm::vec3 pos, glm::vec3 scale) {
    Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
    Run(m, "set", id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", pos.x, pos.y, pos.z));
    Run(m, "set", id, std::format(R"({{"path":"Transform.scale","value":[{},{},{}]}})", scale.x, scale.y, scale.z));
    Run(m, "addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"{}","material":"{}"}}}})", mesh, mat));
  };
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"lsun","name":"Sun"})");
    Run(m, "addcomp", "lsun", R"({"type":"Light","value":{"type":"Directional","intensity":3.5,"castShadows":true}})");
    Run(m, "add", "", R"({"id":"lsky","name":"Sky"})");
    Run(m, "addcomp", "lsky", R"({"type":"Sky","value":{"atmosphere":true,"timeOfDay":12,"cloudCoverage":0.5}})");
    add("lground", "Cube", "M_Green", {0, -1.5f, 0}, {1200, 2, 1200});
    for (int i = 0; i < 7; ++i) add(std::format("lhill{}", i), "Sphere", "M_Green", {-260.f + 90.f * i, -20.f, -300.f - 60.f * (i % 3)}, {260, 90.f + 25.f * (i % 4), 200});
    for (int i = 0; i < 40; ++i) {
      const float x = -60.f + std::fmod(i * 37.1f, 120.f), z = -20.f - std::fmod(i * 53.7f, 110.f);
      add(std::format("ltrunk{}", i), "Cylinder", "M_Ground", {x, 1.5f, z}, {0.5f, 3.f, 0.5f});
      add(std::format("lcrown{}", i), "Cone", "M_Green", {x, 5.5f, z}, {3.2f, 6.f, 3.2f});
    }
    Run(m, "add", "", R"({"id":"llake","name":"Lake"})");
    Run(m, "set", "llake", R"({"path":"Transform.position","value":[40,0,-45]})");
    Run(m, "addcomp", "llake", R"({"type":"Water","value":{"width":90,"length":70}})");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pivot = {0, 2.f, 8.f};
    sv->camera.yaw = 20;
    sv->camera.pitch = 24;
    sv->camera.distance = 0.5f;
    sv->camera.fovY = 75;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.ssr = sv->quality.volumetricFog = sv->quality.dynamicGI = false;
    sv->quality.giOff = true;
  }
  static const float hours[] = {7.f, 12.f, 17.5f, 18.7f, 22.f};
  if (frame == 84) bdg::LogInfo("skyland: clouds and scene pass GPU ms {:.2f} at {}x{}", skyday::SceneMs(sv), sv->LastStats().w, sv->LastStats().h);
  if (frame >= 6 && frame < 6 + 5 * 16) {
    sv->holdTime = true;
    sv->waterTime = frame * 0.5;
    const int i = (frame - 6) / 16, at = (frame - 6) % 16;
    if (at == 0) Run(m, "set", "lsky", std::format(R"({{"path":"Sky.timeOfDay","value":{}}})", hours[i]));
    if (at == 14)
      if (const char* dump = std::getenv("BDG_SKYLAND_PNG")) {
        const gfxtest::Shot s = gfxtest::Grab(e);
        bdg::WritePNG((std::string(dump) + std::format("_{:02d}.png", i)).c_str(), s.w, s.h, s.px.data(), true);
      }
  }
}
void ReportSkyLandTest(bdg_engine*) {}
BDG_EDITOR_TEST("BDG_SKYLAND_TEST", InjectSkyLandTest, ReportSkyLandTest)

// BDG_OCCLUSION_TEST=1 (--frames 250): occlusion culling (GFX-7). A wall hides a row of pillars while the camera slides past its end;
// the same path is drawn with culling on and off. Pass: objects were left out, and no frame differs from the unculled one (no pop-in).
namespace occtest {
struct Small { int w = 0, h = 0; std::vector<uint8_t> px; };
std::vector<Small> on, off;
size_t maxOccluded = 0;
Small Shrink(const gfxtest::Shot& s) {
  Small o;
  o.w = s.w / 8;
  o.h = s.h / 8;
  o.px.resize((size_t)o.w * o.h * 4);
  for (int y = 0; y < o.h; ++y)
    for (int x = 0; x < o.w; ++x)
      for (int c = 0; c < 4; ++c) o.px[((size_t)y * o.w + x) * 4 + c] = s.px[((size_t)(y * 8) * s.w + x * 8) * 4 + c];
  return o;
}
double worst = 0;
int badFrames = 0, ran = 0;
}
void InjectOcclusionTest(bdg_engine* e, int frame, float) {
  using namespace occtest;
  bdg::SceneView* sv = e->sceneView.get();
  bdg::EditorModel* m = e->model.get();
  if (!sv || !m) return;
  using gfxtest::Run;
  auto add = [&](const std::string& id, const char* mesh, const char* mat, glm::vec3 pos, glm::vec3 scale) {
    Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
    Run(m, "set", id, std::format(R"({{"path":"Transform.position","value":[{},{},{}]}})", pos.x, pos.y, pos.z));
    Run(m, "set", id, std::format(R"({{"path":"Transform.scale","value":[{},{},{}]}})", scale.x, scale.y, scale.z));
    Run(m, "addcomp", id, std::format(R"({{"type":"MeshRenderer","value":{{"mesh":"{}","material":"{}"}}}})", mesh, mat));
  };
  constexpr int kStart = 20, kLen = 100, kGap = 20;
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"osun","name":"Sun"})");
    Run(m, "addcomp", "osun", R"({"type":"Light","value":{"type":"Directional","intensity":3,"castShadows":true}})");
    add("oground", "Cube", "M_Ground", {0, -0.5f, 0}, {200, 1, 200});
    add("owall", "Cube", "M_White", {0, 4.f, -10.f}, {30, 8, 1});
    static const char* mats[] = {"M_Red", "M_Green", "M_Gold", "M_Steel", "M_Copper"};
    for (int i = 0; i < 14; ++i) add(std::format("opillar{}", i), "Cylinder", mats[i % 5], {-12.f + 2.4f * i, 2.f, -20.f - 2.f * (i % 3)}, {1.2f, 4, 1.2f});
    for (int i = 0; i < 40; ++i) add(std::format("ofar{}", i), "Cube", mats[i % 5], {-40.f + 2.2f * i, 1.f, -34.f}, {1.f, 2, 1.f});
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pitch = 3;
    sv->camera.yaw = 0;
    sv->camera.distance = 0.5f;
    sv->camera.fovY = 70;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.taa = false;
    sv->quality.msaa = 1;
    sv->quality.ssr = sv->quality.volumetricFog = sv->quality.dynamicGI = false;
    sv->quality.giOff = true;
    sv->quality.occlusionCull = true;
  }
  const bool phaseOn = frame >= kStart && frame < kStart + kLen;
  const bool phaseOff = frame >= kStart + kLen + kGap && frame < kStart + 2 * kLen + kGap;
  if (frame == kStart + kLen) sv->quality.occlusionCull = false;
  if (phaseOn || phaseOff) {
    const int k = phaseOn ? frame - kStart : frame - (kStart + kLen + kGap);
    sv->camera.pivot = {-10.f + 0.3f * k, 2.f, 0.f};
    (phaseOn ? on : off).push_back(Shrink(gfxtest::Grab(e)));
    if (phaseOn) maxOccluded = std::max(maxOccluded, sv->LastStats().occluded);
  }
  if (frame == kStart + 2 * kLen + kGap) {
    for (size_t i = 1; i < std::min(on.size(), off.size()); ++i) { // frame 0 shows the camera of the frame before
      double sum = 0;
      for (size_t j = 0; j < on[i].px.size(); ++j) sum += std::abs((int)on[i].px[j] - (int)off[i].px[j]);
      const double d = sum / (double)on[i].px.size();
      worst = std::max(worst, d);
      if (d > 0.6) { ++badFrames; bdg::LogInfo("occlusion: frame {} of the path differs by {:.2f}", i, d); }
    }
    ran = 1;
    bdg::LogInfo("occlusion: {} frames compared, worst frame differs by {:.2f}, frames over 0.6: {}, most objects left out {}", std::min(on.size(), off.size()), worst, badFrames, maxOccluded);
  }
}
void ReportOcclusionTest(bdg_engine*) {
  using namespace occtest;
  bdg::LogInfo("occlusion test: ran={} culled={} nopop={}", ran, maxOccluded > 5 ? 1 : 0, badFrames == 0 && ran ? 1 : 0);
}
BDG_EDITOR_TEST("BDG_OCCLUSION_TEST", InjectOcclusionTest, ReportOcclusionTest)

// BDG_LOD_TEST=1 (--frames 330): levels of detail (GFX-7). Spheres are watched while the camera backs away and comes back. Pass: coarser
// levels were used far away, the picture with levels differs from the one without by almost nothing on every frame (no visible pop), and
// the level of each sphere changes only a few times (the hysteresis holds it).
namespace lodtest {
struct Small { int w = 0, h = 0; std::vector<uint8_t> px; };
std::vector<Small> on, off;
std::vector<int> levelSeq;
uint64_t savedMax = 0;
double worst = 0;
int ran = 0, switches = 0;
Small Shrink(const gfxtest::Shot& s) {
  Small o;
  o.w = s.w / 4;
  o.h = s.h / 4;
  o.px.resize((size_t)o.w * o.h * 4);
  for (int y = 0; y < o.h; ++y)
    for (int x = 0; x < o.w; ++x)
      for (int c = 0; c < 4; ++c) o.px[((size_t)y * o.w + x) * 4 + c] = s.px[((size_t)(y * 4) * s.w + x * 4) * 4 + c];
  return o;
}
}
void InjectLodTest(bdg_engine* e, int frame, float) {
  using namespace lodtest;
  bdg::SceneView* sv = e->sceneView.get();
  bdg::EditorModel* m = e->model.get();
  if (!sv || !m) return;
  using gfxtest::Run;
  constexpr int kStart = 20, kLen = 140, kGap = 10;
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"lsun","name":"Sun"})");
    Run(m, "addcomp", "lsun", R"({"type":"Light","value":{"type":"Directional","intensity":3,"castShadows":false}})");
    Run(m, "add", "", R"({"id":"lball","name":"Ball"})");
    Run(m, "set", "lball", R"({"path":"Transform.position","value":[0,1.5,0]})");
    Run(m, "set", "lball", R"({"path":"Transform.scale","value":[3,3,3]})");
    Run(m, "addcomp", "lball", R"({"type":"MeshRenderer","value":{"mesh":"Sphere","material":"M_Copper"}})");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pitch = 0;
    sv->camera.yaw = 0;
    sv->camera.distance = 0.5f;
    sv->camera.fovY = 50;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.taa = false;
    sv->quality.msaa = 1;
    sv->quality.ssr = sv->quality.volumetricFog = sv->quality.dynamicGI = false;
    sv->quality.giOff = true;
    sv->quality.lodPixelError = 1.f;
  }
  const bool phaseOn = frame >= kStart && frame < kStart + kLen;
  const bool phaseOff = frame >= kStart + kLen + kGap && frame < kStart + 2 * kLen + kGap;
  if (frame == kStart + kLen) sv->quality.lodPixelError = 0.f;
  if (phaseOn || phaseOff) {
    const int k = phaseOn ? frame - kStart : frame - (kStart + kLen + kGap);
    const float t = k < kLen / 2 ? (float)k / (kLen / 2) : 2.f - (float)k / (kLen / 2); // out and back
    sv->camera.pivot = {0.f, 1.5f, 8.f + 150.f * t * t};
    (phaseOn ? on : off).push_back(Shrink(gfxtest::Grab(e)));
    if (phaseOn) {
      const bdg::RenderStats& r = sv->LastStats();
      int level = 0;
      for (int i = 1; i < 4; ++i) if (r.lodCounts[i]) level = i;
      levelSeq.push_back(level);
      savedMax = std::max(savedMax, r.trianglesSaved);
    }
  }
  if (frame == kStart + 2 * kLen + kGap) {
    for (size_t i = 1; i < std::min(on.size(), off.size()); ++i) { // frame 0 shows the camera of the frame before
      double sum = 0;
      for (size_t j = 0; j < on[i].px.size(); ++j) sum += std::abs((int)on[i].px[j] - (int)off[i].px[j]);
      worst = std::max(worst, sum / (double)on[i].px.size());
    }
    for (size_t i = 1; i < levelSeq.size(); ++i) switches += levelSeq[i] != levelSeq[i - 1];
    ran = 1;
    bdg::LogInfo("lod: worst frame differs by {:.2f}, level changes {}, most triangles left out {}", worst, switches, savedMax);
  }
}
void ReportLodTest(bdg_engine*) {
  using namespace lodtest;
  bdg::LogInfo("lod test: ran={} used={} nopop={} steady={}", ran, savedMax > 0 ? 1 : 0, worst < 0.5 ? 1 : 0, switches <= 8 ? 1 : 0);
}
BDG_EDITOR_TEST("BDG_LOD_TEST", InjectLodTest, ReportLodTest)

// BDG_GIMOVE_TEST=1 (--frames 150): a big scene (about 190 000 triangles) with a cube that moves every frame. The GI scene is rebuilt on a
// worker while the old one keeps lighting: no frame may be many times longer than a usual one (a synchronous rebuild took a second).
namespace gimove {
std::vector<double> times;
std::chrono::steady_clock::time_point last{};
int ran = 0, ok = 0, rebuilds = 0;
double worst = 0, median = 0;
}
void InjectGiMoveTest(bdg_engine* e, int frame, float) {
  using namespace gimove;
  bdg::SceneView* sv = e->sceneView.get();
  bdg::EditorModel* m = e->model.get();
  if (!sv || !m) return;
  using gfxtest::Run;
  if (frame == 2) {
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) Run(m, "del", id, "{}");
    Run(m, "add", "", R"({"id":"gsun","name":"Sun"})");
    Run(m, "addcomp", "gsun", R"({"type":"Light","value":{"type":"Directional","intensity":3,"castShadows":true}})");
    for (int i = 0; i < 90; ++i) {
      const std::string id = std::format("gball{}", i);
      Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}"}})", id, id));
      Run(m, "set", id, std::format(R"({{"path":"Transform.position","value":[{},1,{}]}})", -20.f + 4.5f * (float)(i % 10), -4.f * (float)(i / 10)));
      Run(m, "addcomp", id, R"({"type":"MeshRenderer","value":{"mesh":"Sphere","material":"M_White"}})");
    }
    Run(m, "add", "", R"({"id":"gfloor","name":"Floor"})");
    Run(m, "set", "gfloor", R"({"path":"Transform.scale","value":[100,1,100]})");
    Run(m, "set", "gfloor", R"({"path":"Transform.position","value":[0,-0.5,-20]})");
    Run(m, "addcomp", "gfloor", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_Ground"}})");
    Run(m, "add", "", R"({"id":"gmover","name":"Mover"})");
    Run(m, "addcomp", "gmover", R"({"type":"MeshRenderer","value":{"mesh":"Cube","material":"M_Red"}})");
    m->SetSelection({});
    sv->showGrid = false;
    sv->iconSize = 0;
    sv->camera.pivot = {0, 3, 6};
    sv->camera.distance = 0.5f;
    sv->camera.pitch = 15;
    sv->quality = bdg::QualityPreset(bdg::QualityTier::High);
    sv->quality.dynamicGI = true;
    sv->quality.giOff = false;
  }
  const auto now = std::chrono::steady_clock::now();
  const double dt = std::chrono::duration<double, std::milli>(now - last).count();
  last = now;
  if (frame >= 3) Run(m, "set", "gmover", std::format(R"({{"path":"Transform.position","value":[{},1.0,{}]}})", 0.05f * (float)frame, -2.f));
  if (frame >= 50) times.push_back(dt);
  if (frame == 149) {
    std::vector<double> sorted = times;
    std::sort(sorted.begin(), sorted.end());
    median = sorted.empty() ? 0 : sorted[sorted.size() / 2];
    worst = sorted.empty() ? 0 : sorted.back();
    ran = 1;
    ok = worst <= std::max(33.0, median * 5.0) ? 1 : 0;
    bdg::LogInfo("gimove: median frame {:.1f} ms, worst {:.1f} ms", median, worst);
  }
}
void ReportGiMoveTest(bdg_engine*) {
  using namespace gimove;
  bdg::LogInfo("gimove test: ran={} smooth={}", ran, ok);
}
BDG_EDITOR_TEST("BDG_GIMOVE_TEST", InjectGiMoveTest, ReportGiMoveTest)

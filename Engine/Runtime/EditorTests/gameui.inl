// Scripted editor checks: the game UI's looks, motion and widgets (Docs/planning/game-ui-2026-12.md, lane E). Included
// by Engine.cpp after uidesigner.inl. The UI is drawn into a render target of its own, so a pixel is a reference pixel.
#include "GameUI/GameUI.h"
#include "GameUI/GameUIComponents.h"
#include "GameUI/UIStyle.h"
#include "GameUI/UIParts.h"
#include "GameUI/HostInput.h"
#include <yyjson.h>
#include "GameUI/UIRuntime.h"
#include "Runtime/UIViews.h"
#include "Input/InputActions.h"
#include "Scripting/GameSettings.h"
#include <fstream>
#include <thread>
#include "Core/Image.h"
#include "Core/Utf8Path.h"

namespace gameuitest {
// A canvas of w x h with one object per element (name, UIElement JSON, UILook JSON or ""), drawn over `back`.
struct El { std::string id, element, look, parent, motion = {}; };
struct Picture {
  int32_t w = 0, h = 0;
  std::vector<uint8_t> px; // RGBA, top row first
  std::array<int, 3> At(int x, int y) const {
    const uint8_t* p = &px[((size_t)y * (size_t)w + (size_t)x) * 4];
    return {p[0], p[1], p[2]};
  }
  int Count(int x0, int y0, int x1, int y1, std::array<int, 3> c, int tol = 40) const { // pixels close to a colour
    int n = 0;
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x) {
        const auto p = At(x, y);
        n += std::abs(p[0] - c[0]) <= tol && std::abs(p[1] - c[1]) <= tol && std::abs(p[2] - c[2]) <= tol;
      }
    return n;
  }
  void Save(const std::string& path) const { bdg::WritePNG(path.c_str(), w, h, px.data(), false); }
};

struct Stage { // one render target, batch and GameUI reused for every picture of a check
  bdg_engine* e = nullptr;
  bdg::Batch2D batch;
  bdg::GameUI ui;
  bdg::RenderTargetHandle rt;
  int32_t w = 0, h = 0;
  std::string assets;
  void Open(bdg_engine* engine, int32_t width, int32_t height, std::string assetsDir) {
    e = engine;
    w = width;
    h = height;
    assets = std::move(assetsDir);
    batch.Init(e->rhi);
    rt = e->rhi.CreateRenderTarget(w, h);
  }
  void Close() {
    ui.Shutdown(e->rhi);
    e->rhi.DestroyRenderTarget(rt);
    batch.Shutdown();
  }
  // Puts the elements into the editor's (emptied) scene.
  void Build(const std::vector<El>& els) {
    bdg::EditorModel* m = e->model.get();
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) gfxtest::Run(m, "del", id, "{}");
    gfxtest::Run(m, "add", "", R"({"id":"gcan","name":"Canvas"})");
    gfxtest::Run(m, "addcomp", "gcan", std::format(R"({{"type":"UICanvas","value":{{"referenceSize":[{},{}]}}}})", w, h));
    for (const El& el : els) {
      gfxtest::Run(m, "add", "", std::format(R"({{"id":"{}","name":"{}","parent":"{}"}})", el.id, el.id, el.parent.empty() ? "gcan" : el.parent));
      gfxtest::Run(m, "addcomp", el.id, std::format(R"({{"type":"UIElement","value":{}}})", el.element));
      if (!el.look.empty()) gfxtest::Run(m, "addcomp", el.id, std::format(R"({{"type":"UILook","value":{}}})", el.look));
      if (!el.motion.empty()) gfxtest::Run(m, "addcomp", el.id, std::format(R"({{"type":"UIMotion","value":{}}})", el.motion));
    }
  }
  Picture Draw(bdg::Color back = {0, 0, 0, 1}) {
    Picture p;
    e->rhi.BeginRenderTarget(rt, back);
    batch.Begin(w, h);
    bdg::Font* font = e->hasFont ? &e->font : nullptr;
    if (font) batch.SetTextAtlas(font->Atlas());
    ui.Draw(e->model->scene, batch, font, e->rhi, {0, 0, (float)w, (float)h}, assets);
    batch.End();
    e->rhi.EndRenderTarget();
    std::vector<uint8_t> up;
    e->rhi.ReadRenderTarget(rt, p.w, p.h, up);
    p.px.resize(up.size());
    for (int y = 0; y < p.h; ++y) std::memcpy(&p.px[(size_t)y * p.w * 4], &up[(size_t)(p.h - 1 - y) * p.w * 4], (size_t)p.w * 4);
    for (size_t k = 3; k < p.px.size(); k += 4) p.px[k] = 255; // blending leaves alpha below 1: not part of the picture
    return p;
  }
};
} // namespace gameuitest

// BDG_UILOOK_TEST=1 (GUI-1): every UILook property is drawn off and on and the pixels compared; an element with a UILook
// of defaults is the same picture as one without. BDG_UILOOK_DUMP=<folder>: before.png / after.png of a small HUD.
namespace uilooktest {
std::string line = "(not run)";
}
void InjectUILookTest(bdg_engine* e, int frame, float) {
  using namespace gameuitest;
  using uilooktest::line;
  if (frame != 3 || !e->model) return;
  e->model->NewScene(bdg::SceneTemplate::Empty);
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "bdg-uilook-test";
  std::filesystem::create_directories(dir);
  { // a test image: left half red, right half blue
    std::vector<uint8_t> img(64 * 64 * 4, 255);
    for (int y = 0; y < 64; ++y)
      for (int x = 0; x < 64; ++x) {
        uint8_t* p = &img[(size_t)(y * 64 + x) * 4];
        p[0] = x < 32 ? 255 : 0;
        p[1] = 0;
        p[2] = x < 32 ? 0 : 255;
      }
    bdg::WritePNG(bdg::PathToU8(dir / "half.png").c_str(), 64, 64, img.data(), false);
  }
  Stage st;
  st.Open(e, 400, 200, bdg::PathToU8(dir));
  // one element at (40, 40) sized 200 x 100 unless a case says otherwise
  auto draw = [&](const std::string& element, const std::string& look) {
    st.Build({{"g1", element, look, ""}});
    return st.Draw();
  };
  const std::string panel = R"({"kind":"Panel","position":[40,40],"size":[200,100],"color":[1,0,0,1],"cornerRadius":0,"text":""})";
  std::string out;
  auto check = [&](const char* name, bool ok) { out += std::format(" {}={}", name, ok ? 1 : 0); };
  const std::array<int, 3> red{255, 0, 0}, green{0, 255, 0}, black{0, 0, 0}, white{255, 255, 255}, blue{0, 0, 255};

  const Picture off = draw(panel, "");
  check("plain", off.At(45, 90) == red && off.At(234, 90) == red && draw(panel, "{}").px == off.px);
  Picture p = draw(panel, R"({"gradient":true,"gradientColor":[0,1,0,1],"gradientAngle":0})");
  check("gradient", p.At(42, 90)[0] > 240 && p.At(237, 90)[1] > 240 && std::abs(p.At(140, 90)[0] - 127) < 12);
  p = draw(panel, R"({"gradient":true,"gradientColor":[0,1,0,1],"gradientAngle":90})");
  check("angle", p.At(140, 42)[0] > 240 && p.At(140, 137)[1] > 240 && std::abs(p.At(45, 90)[0] - p.At(234, 90)[0]) < 4);
  p = draw(panel, R"({"outlineWidth":6,"outlineColor":[1,1,1,1]})");
  check("outline", p.At(43, 90) == white && p.At(140, 43) == white && p.At(140, 90) == red && off.At(43, 90) == red);
  { // shadow below the box, on a grey ground
    st.Build({{"g1", panel, "", ""}});
    const Picture a = st.Draw({0.5f, 0.5f, 0.5f, 1});
    st.Build({{"g1", panel, R"({"shadowColor":[0,0,0,1],"shadowOffset":[0,20],"shadowBlur":8})", ""}});
    const Picture b = st.Draw({0.5f, 0.5f, 0.5f, 1});
    check("shadow", a.At(140, 150)[0] > 120 && b.At(140, 150)[0] < 30 && b.At(140, 90) == red);
    // a see-through box keeps its own shadow out of its inside
    const std::string glass = R"({"kind":"Panel","position":[40,40],"size":[200,100],"color":[1,0,0,0.3],"cornerRadius":20,"text":""})";
    st.Build({{"g1", glass, "", ""}});
    const Picture c = st.Draw({0.5f, 0.5f, 0.5f, 1});
    st.Build({{"g1", glass, R"({"shadowColor":[0,0,0,1],"shadowOffset":[0,20],"shadowBlur":8})", ""}});
    const Picture d = st.Draw({0.5f, 0.5f, 0.5f, 1});
    check("shadowCut", d.At(140, 90) == c.At(140, 90) && d.At(140, 130) == c.At(140, 130) && d.At(140, 150)[0] < 30);
  }
  p = draw(panel, R"({"corners":[40,0,0,0]})");
  check("corners", p.At(43, 43) == black && p.At(236, 43) == red && p.At(43, 136) == red && off.At(43, 43) == red);

  // text: white letters on black
  const std::string label = R"({"kind":"Text","position":[40,40],"size":[300,100],"text":"HELLO 123","fontSize":60})";
  const Picture textOff = draw(label, "");
  p = draw(label, R"({"font":"C:/Windows/Fonts/consola.ttf"})");
  check("font", p.px != textOff.px && p.Count(40, 40, 340, 140, white) > 200);
  p = draw(label, R"({"textOutlineWidth":5,"textOutlineColor":[1,0,0,1]})");
  check("textOutline", p.Count(40, 40, 340, 140, red) > 500 && textOff.Count(40, 40, 340, 140, red) == 0 && p.Count(40, 40, 340, 140, white) > 200);
  p = draw(label, R"({"textShadowColor":[0,0,1,1],"textShadowOffset":[8,8]})");
  check("textShadow", p.Count(40, 40, 360, 160, blue) > 300 && textOff.Count(40, 40, 360, 160, blue) == 0);
  p = draw(label, R"({"textGradient":true,"textGradientColor":[0,1,0,1],"textGradientAngle":0})");
  check("textGradient", p.Count(40, 40, 130, 140, white, 90) > 50 && p.Count(260, 40, 340, 140, green, 90) > 50 && p.Count(260, 40, 340, 140, white, 60) == 0);

  // progress bars: 200 x 40 at (40, 40), half full, no padding
  const std::string bar = R"({"kind":"ProgressBar","position":[40,40],"size":[200,40],"color":[0,0,1,1],"fillColor":[0,1,0,1],"value":0.5,"cornerRadius":0})";
  p = draw(bar, R"({"fillPadding":0})");
  check("fill", p.At(60, 60) == green && p.At(220, 60) == blue);
  p = draw(bar, R"({"fillPadding":0,"fillShape":"Left"})");
  check("fillLeft", p.At(60, 60) == blue && p.At(220, 60) == green);
  p = draw(R"({"kind":"ProgressBar","position":[40,40],"size":[40,120],"color":[0,0,1,1],"fillColor":[0,1,0,1],"value":0.5,"cornerRadius":0})",
           R"({"fillPadding":0,"fillShape":"Up"})");
  check("fillUp", p.At(60, 50) == blue && p.At(60, 150) == green);
  p = draw(bar, R"({"fillPadding":0,"fillGradient":true,"fillGradientColor":[1,0,0,1]})");
  check("fillGradient", p.At(42, 60)[1] > 240 && std::abs(p.At(138, 60)[0] - 125) < 15 && p.At(220, 60) == blue);
  p = draw(bar, R"({"fillPadding":0,"fillImage":"half.png"})"); // cut, not squeezed: red up to the half
  check("fillImage", p.At(60, 60) == red && p.At(136, 60) == red && p.At(220, 60) == blue && p.At(142, 60) == blue);

  // round gauge: 120 x 120 at (40, 40), centre (100, 100), ring 16
  const std::string gauge = R"({"kind":"ProgressBar","position":[40,40],"size":[120,120],"color":[0,0,1,1],"fillColor":[0,1,0,1],"value":0.5})";
  p = draw(gauge, R"({"fillShape":"Radial","thickness":16,"fillPadding":0})");
  check("radial", p.At(152, 100) == green && p.At(48, 100) == blue && p.At(100, 100) == black);
  p = draw(gauge, R"({"fillShape":"Radial","thickness":16,"fillPadding":0,"arcSweep":-360})");
  check("radialBack", p.At(152, 100) == blue && p.At(48, 100) == green);
  p = draw(gauge, R"({"fillShape":"Radial","thickness":0,"fillPadding":0})");
  check("pie", p.At(120, 100) == green && p.At(80, 100) == blue);
  p = draw(gauge, R"({"fillShape":"Radial","thickness":16,"fillPadding":0,"arcStart":180})");
  check("arcStart", p.At(48, 100) == green && p.At(152, 100) == blue);
  p = draw(gauge, R"({"fillShape":"Radial","thickness":16,"fillPadding":0,"fillImage":"half.png"})");
  check("radialImage", p.At(152, 100) == blue && p.At(48, 100) == blue && p.Count(100, 40, 160, 160, blue) > 500);
  st.Close();
  line = out.substr(1);

  if (const char* dumpDir = std::getenv("BDG_UILOOK_DUMP")) { // a small HUD without and with looks
    Stage hud;
    hud.Open(e, 1280, 720, bdg::PathToU8(dir));
    struct H { const char* id; const char* element; const char* look; };
    const H items[] = {
        {"name", R"({"kind":"Text","position":[48,32],"size":[420,50],"text":"비둘기 검객","fontSize":38,"align":"Left"})",
         R"({"textOutlineWidth":4,"textOutlineColor":[0.05,0.05,0.1,1],"textShadowColor":[0,0,0,0.6],"textShadowOffset":[0,4],"textShadowBlur":3})"},
        {"hp", R"({"kind":"ProgressBar","position":[48,90],"size":[460,36],"color":[0.08,0.08,0.11,0.9],"fillColor":[0.95,0.25,0.3,1],"value":0.68,"cornerRadius":18})",
         R"({"outlineWidth":3,"outlineColor":[1,1,1,0.85],"shadowColor":[0,0,0,0.55],"shadowOffset":[0,6],"fillGradient":true,"fillGradientColor":[1,0.72,0.2,1],"fillPadding":5})"},
        {"mp", R"({"kind":"ProgressBar","position":[48,136],"size":[340,22],"color":[0.08,0.08,0.11,0.9],"fillColor":[0.2,0.5,1,1],"value":0.45,"cornerRadius":11})",
         R"({"outlineWidth":2,"outlineColor":[1,1,1,0.5],"fillGradient":true,"fillGradientColor":[0.35,0.9,1,1]})"},
        {"combo", R"({"kind":"Text","anchor":"TopRight","position":[-60,60],"size":[380,150],"text":"32 HIT","fontSize":104,"align":"Right"})",
         R"({"textGradient":true,"textGradientColor":[1,0.42,0.05,1],"textOutlineWidth":7,"textOutlineColor":[0.25,0.04,0.02,1],"textShadowColor":[0,0,0,0.6],"textShadowOffset":[0,8],"textShadowBlur":6})"},
        {"gauge", R"({"kind":"ProgressBar","anchor":"BottomLeft","position":[60,-50],"size":[150,150],"color":[0.08,0.08,0.11,0.85],"fillColor":[0.3,0.95,0.75,1],"value":0.72,"text":"72","fontSize":44})",
         R"({"fillShape":"Radial","thickness":18,"roundCaps":true,"fillPadding":3,"fillGradient":true,"fillGradientColor":[0.25,0.55,1,1],"fillGradientAngle":90,"shadowColor":[0,0,0,0.5],"textOutlineWidth":3})"},
        {"play", R"({"kind":"Button","anchor":"Bottom","position":[0,-150],"size":[360,84],"text":"이어 하기","fontSize":36,"color":[0.98,0.62,0.18,1],"cornerRadius":20})",
         R"({"gradient":true,"gradientColor":[0.86,0.24,0.2,1],"outlineWidth":3,"outlineColor":[1,0.92,0.7,1],"shadowColor":[0,0,0,0.6],"shadowOffset":[0,10],"shadowBlur":16,"textOutlineWidth":3,"textOutlineColor":[0.35,0.08,0.05,1]})"},
        {"quit", R"({"kind":"Button","anchor":"Bottom","position":[0,-48],"size":[360,84],"text":"나가기","fontSize":36,"color":[0.22,0.26,0.36,0.96],"cornerRadius":20})",
         R"({"gradient":true,"gradientColor":[0.1,0.11,0.17,0.96],"outlineWidth":2,"outlineColor":[0.6,0.68,0.85,0.8],"shadowColor":[0,0,0,0.5],"shadowOffset":[0,8]})"},
        {"card", R"({"kind":"Panel","anchor":"BottomRight","position":[-48,-48],"size":[320,170],"color":[0.1,0.12,0.18,0.94],"text":"회복 물약 x3\n스킬 준비 완료","fontSize":30,"cornerRadius":8})",
         R"({"corners":[36,6,36,6],"outlineWidth":2,"outlineColor":[0.45,0.85,1,0.9],"shadowColor":[0,0.3,0.6,0.5],"shadowOffset":[0,0],"shadowBlur":30,"gradient":true,"gradientColor":[0.04,0.05,0.09,0.94]})"},
    };
    for (int pass = 0; pass < 2; ++pass) {
      std::vector<El> els;
      for (const H& h : items) els.push_back({h.id, h.element, pass ? h.look : "", ""});
      hud.Build(els);
      hud.Draw({0.24f, 0.36f, 0.42f, 1}).Save(std::string(dumpDir) + (pass ? "/after.png" : "/before.png"));
    }
    hud.Close();
  }
}
void ReportUILookTest(bdg_engine*) { bdg::LogInfo("uilook test: {}", uilooktest::line); }
BDG_EDITOR_TEST("BDG_UILOOK_TEST", InjectUILookTest, ReportUILookTest)

// BDG_UIMOTION_TEST=1 (GUI-2): state colours and sizes, appearing and going, smooth values and the ghost bar, the same
// picture at the same time whatever the frame rate, and menus that move while the game is stopped.
namespace uimotiontest {
std::string line = "(not run)";
}
void InjectUIMotionTest(bdg_engine* e, int frame, float) {
  using namespace gameuitest;
  if (frame != 3 || !e->model) return;
  e->model->NewScene(bdg::SceneTemplate::Empty);
  Stage st;
  st.Open(e, 400, 200, {});
  auto element = [&](const char* id) -> bdg::UIElement* {
    bdg::SceneObject* o = e->model->scene.Find(id);
    bdg::Component* c = o ? o->Find("UIElement") : nullptr;
    return c ? static_cast<bdg::UIElement*>(c->data) : nullptr;
  };
  auto build = [&](const std::string& el, const std::string& motion) { // a fresh start for the motion
    st.ui.animate = false;
    st.ui.fixedDt = 0;
    st.Build({});
    (void)st.Draw();
    st.ui.animate = true;
    st.ui.gameSpeed = 1;
    st.Build({{"g1", el, "", "", motion}});
    return st.Draw();
  };
  auto run = [&](float seconds, float fps = 60) { // that much time in steps of 1 / fps; the last picture
    const int n = (int)std::lround(seconds * fps);
    Picture p;
    for (int k = 0; k < n; ++k) {
      st.ui.fixedDt = seconds / (float)n;
      p = st.Draw();
    }
    st.ui.fixedDt = 0;
    return p;
  };
  std::string out;
  auto check = [&](const char* name, bool ok) { out += std::format(" {}={}", name, ok ? 1 : 0); };
  auto about = [](int v, int want, int tol = 12) { return std::abs(v - want) <= tol; };
  const std::string panel = R"({"kind":"Panel","position":[100,50],"size":[200,100],"color":[1,0,0,1],"cornerRadius":0,"text":""})";

  Picture p = build(panel, R"({"appear":"Fade","duration":0.4,"ease":"Linear"})");
  const bool start = p.At(200, 100)[0] == 0;
  p = run(0.2f);
  const bool half = about(p.At(200, 100)[0], 127);
  p = run(0.2f);
  check("fade", start && half && p.At(200, 100)[0] == 255);

  const std::string slide = R"({"appear":"FromLeft","duration":0.4,"distance":100,"ease":"Out"})";
  build(panel, slide);
  const Picture at30 = run(0.2f, 30);
  build(panel, slide);
  const Picture at240 = run(0.2f, 240);
  check("framerate", at30.px == at240.px && at30.At(95, 100)[0] > 0 && at30.At(295, 100)[0] == 0);
  p = run(0.25f, 30);
  check("slide", p.At(101, 100)[0] == 255 && p.At(99, 100)[0] == 0 && p.At(299, 100)[0] == 255);

  build(panel, R"({"appear":"Pop","duration":0.2})");
  p = run(0.02f);
  const bool small = p.At(103, 100)[0] == 0 && p.At(200, 100)[0] > 0;
  p = run(0.3f);
  check("pop", small && p.At(101, 100)[0] == 255);

  build(panel, R"({"disappear":"Fade","duration":0.4,"ease":"Linear"})");
  element("g1")->visible = false;
  p = run(0.2f);
  const bool fading = about(p.At(200, 100)[0], 127);
  p = run(0.3f);
  const bool gone = p.At(200, 100)[0] == 0;
  element("g1")->visible = true;
  p = run(0.1f);
  check("disappear", fading && gone && p.At(200, 100)[0] == 255);

  const std::string fade = R"({"appear":"Fade","duration":0.4,"ease":"Linear"})";
  build(panel, fade);
  st.ui.gameSpeed = 0; // the game is stopped: a menu still comes in
  p = run(0.5f);
  const bool menu = p.At(200, 100)[0] == 255;
  build(panel, R"({"appear":"Fade","duration":0.4,"unscaledTime":false})");
  st.ui.gameSpeed = 0;
  p = run(0.5f);
  const bool held = p.At(200, 100)[0] == 0;
  st.ui.gameSpeed = 1;
  p = run(0.5f);
  check("paused", menu && held && p.At(200, 100)[0] == 255);

  const std::string button = R"({"kind":"Button","position":[100,50],"size":[200,100],"color":[1,0,0,1],"cornerRadius":0,"text":""})";
  build(button, R"({"hoverColor":[0,1,0,1],"pressedColor":[0,0,1,1],"hoverScale":1.2,"stateTime":0.1})");
  const bdg::GameUI::Rect view{0, 0, 400, 200};
  st.ui.Input(e->model->scene, view, 200, 100, false);
  p = run(0.05f);
  const bool between = p.At(200, 100)[0] > 40 && p.At(200, 100)[1] > 40;
  p = run(0.1f);
  const bool hovered = p.At(200, 100) == std::array<int, 3>{0, 255, 0} && p.At(85, 100)[1] == 255;
  st.ui.Input(e->model->scene, view, 200, 100, true);
  p = run(0.2f);
  check("hover", between && hovered);
  check("pressed", p.At(200, 100) == std::array<int, 3>{0, 0, 255});
  st.ui.Input(e->model->scene, view, 0, 0, false);
  build(button, R"({"disabledColor":[0.5,0.5,0.5,1],"selectedColor":[1,1,0,1],"selectedScale":1.1,"stateTime":0})");
  st.ui.SetNavFocus("g1");
  p = run(0.02f);
  check("selected", p.At(200, 100) == std::array<int, 3>{255, 255, 0});
  st.ui.SetNavFocus({});
  element("g1")->interactable = false;
  p = run(0.02f);
  check("disabled", about(p.At(200, 100)[0], 127) && about(p.At(200, 100)[2], 127));

  const std::string bar = R"({"kind":"ProgressBar","position":[100,50],"size":[200,40],"color":[0,0,1,1],"fillColor":[0,1,0,1],"value":1,"cornerRadius":0})";
  build(bar, R"({"valueTime":0.4})");
  element("g1")->value = 0.2f;
  p = run(0.1f);
  const bool moving = p.At(180, 70)[1] == 255; // a quarter of the time: eased to about 0.54 (x 207), not yet at 0.2
  p = run(0.4f);
  check("value", moving && p.At(180, 70)[2] == 255 && p.At(130, 70)[1] == 255);

  build(bar, R"({"ghost":true,"ghostColor":[1,0,0,1],"ghostDelay":0.3,"ghostTime":0.2})");
  element("g1")->value = 0.25f;
  p = run(0.25f);
  const bool waits = p.At(280, 70) == std::array<int, 3>{255, 0, 0} && p.At(130, 70)[1] == 255;
  p = run(0.15f); // 0.1 s into the shrink: half of the lost part is gone
  const bool shrinking = p.At(280, 70)[2] == 255 && p.At(200, 70)[0] == 255;
  p = run(0.2f);
  check("ghost", waits && shrinking && p.At(200, 70)[2] == 255);
  st.Close();
  uimotiontest::line = out.substr(1);
  if (const char* dump = std::getenv("BDG_UIMOTION_DUMP")) {
    Stage hud;
    hud.Open(e, 640, 360, {});
    const std::string btn = R"("kind":"Button","anchor":"Center","size":[260,58],"fontSize":28,"cornerRadius":14,"color":[0.98,0.55,0.18,1])";
    const std::string look = R"({"gradient":true,"gradientColor":[0.8,0.2,0.2,1],"outlineWidth":2,"outlineColor":[1,0.92,0.7,1],"shadowColor":[0,0,0,0.5],"textOutlineWidth":2})";
    auto mo = [](const char* kind, float delay) {
      return std::format(R"({{"appear":"{}","duration":0.3,"delay":{},"distance":140,"ease":"Back"}})", kind, delay);
    };
    std::vector<El> els{
        {"mtitle", R"({"kind":"Text","anchor":"Center","position":[0,-110],"size":[500,70],"text":"PAUSED","fontSize":56})",
         R"({"textGradient":true,"textGradientColor":[1,0.5,0.1,1],"textOutlineWidth":4,"textOutlineColor":[0.2,0.05,0.02,1]})", "", mo("Pop", 0)},
        {"mplay", "{" + btn + R"(,"position":[0,-20],"text":"이어 하기"})", look, "", mo("FromLeft", 0.0f)},
        {"mopt", "{" + btn + R"(,"position":[0,52],"text":"설정"})", look, "", mo("FromLeft", 0.07f)},
        {"mquit", "{" + btn + R"(,"position":[0,124],"text":"나가기"})", look, "", mo("FromLeft", 0.14f)},
        {"mhp", R"({"kind":"ProgressBar","position":[20,18],"size":[250,20],"color":[0.08,0.08,0.11,0.9],"fillColor":[0.95,0.25,0.3,1],"value":0.9,"cornerRadius":10})",
         R"({"outlineWidth":2,"outlineColor":[1,1,1,0.8]})", "", R"({"ghost":true,"ghostDelay":0.15,"ghostTime":0.2,"valueTime":0.08})"}};
    hud.ui.animate = false;
    hud.Build({});
    (void)hud.Draw();
    hud.ui.animate = true;
    hud.Build(els);
    const float times[4] = {0.f, 0.1f, 0.2f, 0.4f};
    std::vector<uint8_t> sheet((size_t)640 * 2 * 360 * 2 * 4, 255);
    float now = 0;
    hud.ui.fixedDt = 0;
    (void)hud.Draw();
    if (bdg::SceneObject* o = e->model->scene.Find("mhp"))
      static_cast<bdg::UIElement*>(o->Find("UIElement")->data)->value = 0.45f; // hit as the menu opens
    for (int k = 0; k < 4; ++k) {
      Picture pic;
      const int steps = std::max(1, (int)std::lround((times[k] - now) * 120));
      for (int n = 0; n < steps; ++n) {
        hud.ui.fixedDt = (times[k] - now) / (float)steps;
        pic = hud.Draw({0.16f, 0.24f, 0.3f, 1});
      }
      now = times[k];
      for (int y = 0; y < 360; ++y)
        std::memcpy(&sheet[(((size_t)(k / 2) * 360 + y) * 1280 + (size_t)(k % 2) * 640) * 4], &pic.px[(size_t)y * 640 * 4], 640 * 4);
      for (int y = 0; y < 360; ++y) // a white line between the four
        std::memset(&sheet[(((size_t)(k / 2) * 360 + y) * 1280 + (size_t)(k % 2) * 640) * 4], 255, 8);
      std::memset(&sheet[((size_t)(k / 2) * 360 * 1280 + (size_t)(k % 2) * 640) * 4], 255, 640 * 4 * 2);
    }
    hud.Close();
    bdg::WritePNG(dump, 1280, 720, sheet.data(), false);
  }
}
void ReportUIMotionTest(bdg_engine*) { bdg::LogInfo("uimotion test: {}", uimotiontest::line); }
BDG_EDITOR_TEST("BDG_UIMOTION_TEST", InjectUIMotionTest, ReportUIMotionTest)

// BDG_UISTYLE_TEST=1 (GUI-3): a .uistyle file shared by elements (their own or a parent's), kind and class sections,
// values set on the element win, a changed file is taken up, and the three built-in styles.
namespace uistyletest {
std::string line = "(not run)";
}
void InjectUIStyleTest(bdg_engine* e, int frame, float) {
  using namespace gameuitest;
  if (frame != 3 || !e->model) return;
  e->model->NewScene(bdg::SceneTemplate::Empty);
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "bdg-uistyle-test";
  std::filesystem::create_directories(dir);
  auto write = [&](const char* text) {
    std::ofstream(dir / "game.uistyle", std::ios::binary) << text;
  };
  write(R"({
    // comments and a trailing comma are fine
    "*":     { "UIElement": { "cornerRadius": 0 } },
    "Panel": { "UIElement": { "color": [1,0,0,1] } },
    "good":  { "UIElement": { "color": [0,1,0,1], }, },
  })");
  Stage st;
  st.Open(e, 400, 200, bdg::PathToU8(dir));
  auto panel = [](const char* extra) {
    return std::format(R"({{"kind":"Panel","size":[60,60],"text":""{}}})", extra);
  };
  st.Build({{"box", R"({"kind":"Panel","position":[0,0],"size":[400,200],"cornerRadius":0,"text":""})", R"({"style":"game"})", ""},
            {"a", panel(R"(,"position":[20,20])"), "", "box"},
            {"b", panel(R"(,"position":[100,20])"), R"({"styleClass":"good"})", "box"},
            {"c", panel(R"(,"position":[180,20],"color":[0,0,1,1])"), R"({"styleClass":"good"})", "box"},
            {"d", panel(R"(,"position":[260,20])"), R"({"style":"pixel"})", "box"}});
  std::string out;
  auto check = [&](const char* name, bool ok) { out += std::format(" {}={}", name, ok ? 1 : 0); };
  using C = std::array<int, 3>;
  Picture p = st.Draw();
  check("kind", p.At(50, 50) == C{255, 0, 0} && p.At(200, 150) == C{255, 0, 0}); // the parent's style reaches a child
  check("class", p.At(130, 50) == C{0, 255, 0});
  check("own", p.At(210, 50) == C{0, 0, 255});
  const C pixelFill = p.At(290, 50);
  check("builtin", pixelFill != C{255, 0, 0} && p.At(262, 50) != pixelFill); // its own style: a fill and a thick line
  write(R"({ "Panel": { "UIElement": { "color": [1,1,0,1] } } })");
  std::filesystem::last_write_time(dir / "game.uistyle", std::filesystem::file_time_type::clock::now() + std::chrono::seconds(2));
  const int loads = st.ui.StyleLoads();
  std::this_thread::sleep_for(std::chrono::milliseconds(300)); // the file is looked at a few times a second
  p = st.Draw();
  check("reload", p.At(50, 50) == C{255, 255, 0} && p.At(130, 50) == C{255, 255, 0} && p.At(210, 50) == C{0, 0, 255} && st.ui.StyleLoads() == loads + 1);
  bool builtins = true;
  for (const char* name : {"clean", "action", "pixel"}) {
    bdg::UIStyles styles;
    bdg::UIElement el;
    el.kind = bdg::UIKind::Button;
    bdg::UILook look;
    bdg::UIMotion motion;
    builtins = builtins && styles.Apply(name, "", "", el, look, motion) != 0 && styles.Loads() == 1 && el.color.a > 0;
  }
  check("three", builtins);
  st.Close();
  uistyletest::line = out.substr(1);

  if (const char* dump = std::getenv("BDG_UISTYLE_DUMP")) { // the same screen in the three styles, side by side
    Stage hud;
    hud.Open(e, 420, 420, {});
    std::vector<uint8_t> sheet((size_t)1260 * 420 * 4, 255);
    int k = 0;
    for (const char* name : {"clean", "action", "pixel"}) {
      const std::string root = std::format(R"({{"style":"{}"}})", name);
      hud.Build({{"bg", R"({"kind":"Panel","position":[20,20],"size":[380,380],"text":""})", root, ""},
                 {"t", R"({"kind":"Text","position":[20,14],"size":[340,70],"text":"일시 정지","fontSize":40})", R"({"styleClass":"title"})", "bg"},
                 {"hp", R"({"kind":"ProgressBar","position":[30,96],"size":[320,30],"value":0.65})", "", "bg"},
                 {"v", R"({"kind":"Slider","position":[30,140],"size":[320,34],"value":0.4})", "", "bg"},
                 {"m", R"({"kind":"Toggle","position":[30,184],"size":[320,40],"text":"진동","fontSize":24,"value":1})", "", "bg"},
                 {"b1", R"({"kind":"Button","position":[60,236],"size":[260,54],"text":"이어 하기","fontSize":28})", "", "bg"},
                 {"b2", R"({"kind":"Button","position":[60,304],"size":[260,54],"text":"타이틀로","fontSize":28})", R"({"styleClass":"danger"})", "bg"}});
      const Picture pic = hud.Draw({0.3f, 0.42f, 0.46f, 1});
      for (int y = 0; y < 420; ++y) std::memcpy(&sheet[((size_t)y * 1260 + (size_t)k * 420) * 4], &pic.px[(size_t)y * 420 * 4], 420 * 4);
      ++k;
    }
    hud.Close();
    bdg::WritePNG(dump, 1260, 420, sheet.data(), false);
  }
}
void ReportUIStyleTest(bdg_engine*) { bdg::LogInfo("uistyle test: {}", uistyletest::line); }
BDG_EDITOR_TEST("BDG_UISTYLE_TEST", InjectUIStyleTest, ReportUIStyleTest)

// BDG_UIWIDGETS_TEST=1 (GUI-6, layout and display): separator, wrap and overlay layouts, loading dots and ring, switcher,
// tabs, expander, split, scroll bar, dragging a scroll view, size / scale / safe / mask boxes and rich text, worked by
// the pointer and by the arrows. BDG_UIWIDGETS_DUMP=<png>: all of them in the three built-in styles.
namespace uiwidgetstest {
std::string line = "(not run)";
}
void InjectUIWidgetsTest(bdg_engine* e, int frame, float) {
  using namespace gameuitest;
  if (frame != 3 || !e->model) return;
  e->model->NewScene(bdg::SceneTemplate::Empty);
  Stage st;
  st.Open(e, 400, 300, {});
  st.ui.navigateAlways = true;
  const bdg::GameUI::Rect view{0, 0, 400, 300};
  auto element = [&](const char* id) -> bdg::UIElement& {
    bdg::SceneObject* o = e->model->scene.Find(id);
    static bdg::UIElement none;
    bdg::Component* c = o ? o->Find("UIElement") : nullptr;
    return c ? *static_cast<bdg::UIElement*>(c->data) : none;
  };
  auto comp = [&](const char* id, const char* type, const char* json) {
    gfxtest::Run(e->model.get(), "addcomp", id, std::format(R"({{"type":"{}","value":{}}})", type, json));
  };
  auto click = [&](float x, float y) {
    st.ui.Input(e->model->scene, view, x, y, false);
    st.ui.Input(e->model->scene, view, x, y, true);
    st.ui.Input(e->model->scene, view, x, y, false);
  };
  auto drag = [&](float x, float y, float tx, float ty) {
    st.ui.Input(e->model->scene, view, x, y, false);
    st.ui.Input(e->model->scene, view, x, y, true);
    for (int k = 1; k <= 4; ++k) st.ui.Input(e->model->scene, view, x + (tx - x) * (float)k / 4, y + (ty - y) * (float)k / 4, true);
    st.ui.Input(e->model->scene, view, tx, ty, false);
  };
  auto key = [&](int x, int y, bool activate = false) {
    bdg::GameUI::Pointer p;
    p.x = p.y = -100;
    p.navX = x;
    p.navY = y;
    p.activate = activate;
    st.ui.Input(e->model->scene, view, p);
  };
  auto rect = [&](const char* id) {
    bdg::GameUI::Rect r;
    st.ui.Layout(e->model->scene, view);
    if (!st.ui.ElementRect(id, r)) r = {-1, -1, -1, -1};
    return r;
  };
  std::string out;
  auto check = [&](const char* name, bool ok) { out += std::format(" {}={}", name, ok ? 1 : 0); };
  using C = std::array<int, 3>;
  const C red{255, 0, 0}, green{0, 255, 0}, black{0, 0, 0};
  auto box = [](const char* extra) {
    return std::format(R"({{"kind":"Panel","cornerRadius":0,"text":""{}}})", extra);
  };

  st.Build({{"s", R"({"kind":"Separator","position":[20,20],"size":[200,20],"color":[0,1,0,1]})", "", ""}});
  Picture p = st.Draw();
  check("separator", p.At(100, 30) == green && p.At(100, 22) == black);

  const std::string cell = box(R"(,"size":[80,40],"color":[1,0,0,1])");
  st.Build({{"w", box(R"(,"size":[200,200],"layout":"Wrap","spacing":10,"padding":0)"), "", ""}, {"a", cell, "", "w"}, {"b", cell, "", "w"}, {"c", cell, "", "w"}});
  check("wrap", rect("b").x == 90 && rect("c").x == 0 && rect("c").y == 50);
  st.Build({{"o", box(R"(,"size":[200,100],"layout":"Overlay","padding":10)"), "", ""}, {"a", cell, "", "o"}, {"b", cell, "", "o"}});
  check("overlay", rect("a").w == 180 && rect("b").w == 180 && rect("b").y == 10);

  st.Build({{"t", R"({"kind":"Throbber","position":[20,20],"size":[120,30],"color":[1,1,1,1]})", "", ""},
            {"r", R"({"kind":"Spinner","position":[200,20],"size":[60,60],"color":[1,1,1,1]})", "", ""}});
  st.ui.fixedDt = 0.1f;
  const Picture a = st.Draw(), bb = st.Draw();
  st.ui.fixedDt = 0;
  int dots = 0, ring = 0;
  for (int y = 0; y < 90; ++y)
    for (int x = 0; x < 140; ++x) dots += a.At(x, y) != bb.At(x, y);
  for (int y = 0; y < 90; ++y)
    for (int x = 190; x < 270; ++x) ring += a.At(x, y) != bb.At(x, y);
  check("loading", dots > 20 && ring > 20);

  const std::string red1 = box(R"(,"anchor":"Stretch","position":[0,0],"size":[0,0],"color":[1,0,0,1])");
  const std::string green1 = box(R"(,"anchor":"Stretch","position":[0,0],"size":[0,0],"color":[0,1,0,1])");
  st.Build({{"sw", R"({"kind":"Switcher","size":[200,100],"value":0})", "", ""}, {"a", red1, "", "sw"}, {"b", green1, "", "sw"}});
  p = st.Draw();
  const bool first = p.At(100, 50) == red;
  element("sw").value = 1;
  p = st.Draw();
  check("switcher", first && p.At(100, 50) == green && rect("a").w < 0);

  st.Build({{"tb", R"({"kind":"Tabs","size":[300,200],"options":"One|Two|Three","value":0,"fontSize":20})", "", ""},
            {"a", red1, "", "tb"}, {"b", green1, "", "tb"}, {"c", red1, "", "tb"}});
  p = st.Draw();
  const bool under = p.At(150, 100) == red && rect("a").y == 36;
  click(150, 18); // the second tab
  p = st.Draw();
  const bool clicked = element("tb").value == 1 && p.At(150, 100) == green;
  st.ui.SetNavFocus("tb");
  key(1, 0);
  check("tabs", under && clicked && element("tb").value == 2);

  st.Build({{"v", box(R"(,"size":[300,300],"layout":"Vertical","spacing":0,"padding":0)"), "", ""},
            {"ex", R"({"kind":"Expander","size":[300,120],"text":"More","value":1,"fontSize":20})", "", "v"},
            {"in", green1, "", "ex"}, {"after", box(R"(,"size":[300,40],"color":[1,0,0,1])"), "", "v"}});
  p = st.Draw();
  const bool open = p.At(150, 80) == green && rect("after").y == 120;
  click(100, 18);
  p = st.Draw();
  const bool shut = element("ex").value == 0 && rect("in").w < 0 && rect("after").y == 36;
  st.ui.SetNavFocus("ex");
  key(0, 0, true);
  check("expander", open && shut && element("ex").value == 1);

  st.Build({{"sp", R"({"kind":"Split","size":[310,100],"value":0.5})", "", ""}, {"a", red1, "", "sp"}, {"b", green1, "", "sp"}});
  const bool halves = rect("a").w == 150 && rect("b").x == 160;
  drag(155, 50, 95, 50);
  const bool dragged = std::fabs(element("sp").value - 95.f / 310.f) < 0.01f;
  st.ui.SetNavFocus("sp");
  key(1, 0);
  check("split", halves && dragged && std::fabs(element("sp").value - 95.f / 310.f - 0.05f) < 0.01f);

  st.Build({{"sb", R"({"kind":"ScrollBar","position":[20,20],"size":[20,200],"value":0})", "", ""}});
  comp("sb", "UIRange", R"({"page":0.5})");
  drag(30, 70, 30, 170);
  const bool bar = element("sb").value == 1;
  st.ui.SetNavFocus("sb");
  key(0, -1);
  check("scrollbar", bar && std::fabs(element("sb").value - 0.75f) < 0.01f);

  st.Build({{"sv", R"({"kind":"ScrollView","size":[200,100],"layout":"Vertical","spacing":0,"padding":0})", "", ""},
            {"a", R"({"kind":"Button","size":[200,80]})", "", "sv"}, {"b", R"({"kind":"Button","size":[200,80]})", "", "sv"}, {"c", R"({"kind":"Button","size":[200,80]})", "", "sv"}});
  (void)st.Draw();
  drag(100, 80, 100, 30); // the content, starting on a button
  check("dragscroll", std::fabs(element("sv").scroll.y - 50) < 0.5f && element("a").clicks == 0 && element("b").clicks == 0);

  st.Build({{"m", box(R"(,"size":[50,50])"), "", ""}, {"a", box(R"(,"position":[0,60],"size":[300,100])"), "", ""}});
  comp("m", "UIFit", R"({"minSize":[120,80]})");
  comp("a", "UIFit", R"({"aspect":1})");
  check("sizebox", rect("m").w == 120 && rect("m").h == 80 && rect("a").w == 100 && rect("a").x == 100);
  st.Build({{"sc", box(R"(,"anchor":"Stretch","position":[0,0],"size":[0,0])"), "", ""}, {"a", box(R"(,"size":[100,100])"), "", "sc"}});
  element("sc").anchor = bdg::UIAnchor::TopLeft;
  element("sc").size = {200, 150};
  comp("sc", "UIFit", R"({"scaleContent":true})");
  const bool same = rect("a").w == 100;
  st.Build({{"sc", box(R"(,"size":[200,150])"), "", ""}, {"a", box(R"(,"size":[100,100])"), "", "sc"}});
  comp("sc", "UIFit", R"({"scaleContent":true,"designSize":[100,100]})");
  check("scalebox", same && rect("a").w == 150 && rect("a").x == 25);
  st.Build({{"z", box(R"(,"anchor":"Stretch","position":[0,0],"size":[0,0])"), "", ""}});
  comp("z", "UIFit", R"({"safeArea":true})");
  st.ui.safeInset[0] = 30, st.ui.safeInset[1] = 20;
  const bool safe = rect("z").x == 30 && rect("z").y == 20 && rect("z").w == 370;
  st.ui.safeInset[0] = st.ui.safeInset[1] = 0;
  check("safezone", safe);
  st.Build({{"mk", box(R"(,"position":[20,20],"size":[100,100],"color":[0,0,1,1],"cornerRadius":50)"), "", ""},
            {"a", box(R"(,"size":[100,100],"color":[1,0,0,1])"), "", "mk"}});
  comp("mk", "UIFit", R"({"mask":true})");
  p = st.Draw();
  check("mask", p.At(70, 70) == red && p.At(24, 24) != red && p.At(115, 115) != red);

  st.Build({{"rt", R"({"kind":"RichText","size":[220,200],"fontSize":30,"text":"<color=#ff0000>WWWW</color> <color=#00ff00>WWWW</color> <b>bold</b>"})", "", ""}});
  p = st.Draw();
  check("richtext", p.Count(0, 0, 220, 100, red, 60) > 50 && p.Count(0, 60, 220, 200, green, 60) > 50 && p.Count(0, 0, 220, 60, green, 60) == 0);
  st.Close();
  uiwidgetstest::line = out.substr(1);

  if (const char* dump = std::getenv("BDG_UIWIDGETS_DUMP")) {
    Stage hud;
    hud.Open(e, 420, 640, {});
    std::vector<uint8_t> sheet((size_t)1260 * 640 * 4, 255);
    int k = 0;
    for (const char* name : {"clean", "action", "pixel"}) {
      const std::string root = std::format(R"({{"style":"{}"}})", name);
      hud.Build({{"bg", R"({"kind":"Panel","position":[10,10],"size":[400,620],"text":""})", root, ""},
                 {"tb", R"({"kind":"Tabs","position":[14,14],"size":[372,150],"options":"소리|화면|조작","value":1,"fontSize":22})", "", "bg"},
                 {"tp1", box(""), "", "tb"}, {"tp2", R"({"kind":"RichText","anchor":"Stretch","position":[4,4],"size":[4,4],"fontSize":22,"text":"<b>굵게</b>, <color=#ffcc33>색</color> 있는 글자와 <color=#66ddff>줄 바꿈</color>이 되는 긴 설명 글"})", "", "tb"},
                 {"sep", R"({"kind":"Separator","position":[14,176],"size":[372,8]})", "", "bg"},
                 {"ex", R"({"kind":"Expander","position":[14,192],"size":[372,110],"text":"접는 칸","value":1,"fontSize":22})", "", "bg"},
                 {"exin", R"({"kind":"Text","anchor":"Stretch","position":[0,0],"size":[0,0],"text":"안에 든 내용","fontSize":20})", "", "ex"},
                 {"sp", R"({"kind":"Split","position":[14,314],"size":[372,90],"value":0.4})", "", "bg"},
                 {"spa", R"({"kind":"Panel","fontSize":20,"text":"왼쪽"})", "", "sp"}, {"spb", R"({"kind":"Panel","fontSize":20,"text":"오른쪽"})", "", "sp"},
                 {"sb", R"({"kind":"ScrollBar","position":[14,420],"size":[372,22],"value":0.3})", "", "bg"},
                 {"th", R"({"kind":"Throbber","position":[40,470],"size":[120,40]})", "", "bg"},
                 {"spin", R"({"kind":"Spinner","position":[190,462],"size":[56,56]})", "", "bg"},
                 {"gauge", R"({"kind":"ProgressBar","position":[290,456],"size":[70,70],"value":0.65})", R"({"fillShape":"Radial","thickness":10,"roundCaps":true})", "bg"},
                 {"mk", R"({"kind":"Panel","position":[150,536],"size":[76,76],"color":[0.3,0.5,0.9,1],"cornerRadius":38})", "", "bg"},
                 {"mkin", R"({"kind":"Panel","position":[0,40],"size":[76,36],"color":[1,0.8,0.3,1],"cornerRadius":0})", "", "mk"}});
      comp("mk", "UILook", R"({"corners":[38,38,38,38]})");
      comp("mk", "UIFit", R"({"mask":true})");
      hud.ui.fixedDt = 0.3f;
      const Picture pic = hud.Draw({0.3f, 0.42f, 0.46f, 1});
      for (int y = 0; y < 640; ++y) std::memcpy(&sheet[((size_t)y * 1260 + (size_t)k * 420) * 4], &pic.px[(size_t)y * 420 * 4], 420 * 4);
      ++k;
    }
    hud.Close();
    bdg::WritePNG(dump, 1260, 640, sheet.data(), false);
  }
}
void ReportUIWidgetsTest(bdg_engine*) { bdg::LogInfo("uiwidgets test: {}", uiwidgetstest::line); }
BDG_EDITOR_TEST("BDG_UIWIDGETS_TEST", InjectUIWidgetsTest, ReportUIWidgetsTest)

// BDG_UIINPUT_TEST=1 (GUI-6, inputs): spin box, range slider, text area, radio group, selector, repeating and
// hold-to-confirm buttons, key rebinding and the on-screen joystick, by the pointer and by keys / pad.
// BDG_UIINPUT_DUMP=<png>: all of them in the three built-in styles.
namespace uiinputtest {
std::string line = "(not run)";
}
void InjectUIInputTest(bdg_engine* e, int frame, float) {
  using namespace gameuitest;
  if (frame != 3 || !e->model) return;
  e->model->NewScene(bdg::SceneTemplate::Empty);
  bdg::InputSystem::Instance().UseDefaults(); // Jump and Move, as a project without its own input files
  Stage st;
  st.Open(e, 400, 300, {});
  st.ui.navigateAlways = true;
  st.ui.fixedDt = 0;
  const bdg::GameUI::Rect view{0, 0, 400, 300};
  auto element = [&](const char* id) -> bdg::UIElement& {
    bdg::SceneObject* o = e->model->scene.Find(id);
    static bdg::UIElement none;
    bdg::Component* c = o ? o->Find("UIElement") : nullptr;
    return c ? *static_cast<bdg::UIElement*>(c->data) : none;
  };
  auto comp = [&](const char* id, const char* type, const char* json) {
    gfxtest::Run(e->model.get(), "addcomp", id, std::format(R"({{"type":"{}","value":{}}})", type, json));
  };
  auto at = [&](float x, float y, bool down) { st.ui.Input(e->model->scene, view, x, y, down); };
  auto click = [&](float x, float y) {
    at(x, y, false);
    at(x, y, true);
    at(x, y, false);
  };
  auto key = [&](int x, int y, bool activate = false, bool held = false) {
    bdg::GameUI::Pointer p;
    p.x = p.y = -100;
    p.navX = x;
    p.navY = y;
    p.activate = activate;
    p.activateHeld = held;
    st.ui.Input(e->model->scene, view, p);
  };
  std::string out;
  auto check = [&](const char* name, bool ok) { out += std::format(" {}={}", name, ok ? 1 : 0); };
  auto one = [&](const char* json) {
    st.Build({{"c", json, "", ""}});
    st.ui.SetNavFocus({});
  };

  one(R"({"kind":"SpinBox","size":[200,50],"value":5})");
  comp("c", "UIRange", R"({"min":0,"max":8,"step":1})");
  click(180, 25);
  const bool up = element("c").value == 6;
  click(20, 25);
  at(180, 25, true); // held: repeats after 0.4 s, ten a second
  st.ui.fixedDt = 0.1f;
  for (int k = 0; k < 7; ++k) at(180, 25, true);
  st.ui.fixedDt = 0;
  at(180, 25, false);
  const bool repeated = element("c").value == 8;
  st.ui.SetNavFocus("c");
  key(-1, 0);
  check("spinbox", up && repeated && element("c").value == 7);

  one(R"({"kind":"RangeSlider","size":[330,40],"value":75})");
  comp("c", "UIRange", R"({"min":0,"max":100,"step":1,"low":25})");
  auto low = [&] { return static_cast<bdg::UIRange*>(e->model->scene.Find("c")->Find("UIRange")->data)->low; };
  at(92, 20, false), at(92, 20, true), at(165, 20, true), at(165, 20, false); // the lower knob to the middle
  const bool lower = low() == 50 && element("c").value == 75;
  click(329, 20); // the upper end to the top
  st.ui.SetNavFocus("c");
  key(-1, 0);
  check("range", lower && element("c").value == 99 && low() == 50);

  one(R"({"kind":"TextArea","size":[240,120],"fontSize":20})");
  click(50, 30);
  {
    bdg::GameUI::Pointer p;
    p.x = 50, p.y = 30;
    p.text = "ab";
    p.enter = true;
    st.ui.Input(e->model->scene, view, p);
    p.enter = false;
    p.text = "cd";
    st.ui.Input(e->model->scene, view, p);
  }
  check("textarea", element("c").text == "ab\ncd" && st.ui.Focused() == "c");
  click(390, 290); // elsewhere ends typing

  one(R"({"kind":"RadioGroup","size":[200,150],"options":"A|B|C","value":0})");
  click(20, 125);
  const bool picked = element("c").value == 2;
  st.ui.SetNavFocus("c");
  key(0, -1);
  check("radio", picked && element("c").value == 1);

  one(R"({"kind":"Selector","size":[240,50],"options":"Easy|Normal|Hard","value":1})");
  click(220, 25);
  const bool right = element("c").value == 2;
  click(20, 25);
  st.ui.SetNavFocus("c");
  key(-1, 0);
  check("selector", right && element("c").value == 0);

  one(R"({"kind":"Button","size":[120,60],"text":"+"})");
  comp("c", "UIPress", R"({"repeatRate":5,"repeatDelay":0.3})");
  at(60, 30, false), at(60, 30, true);
  st.ui.fixedDt = 0.1f;
  for (int k = 0; k < 10; ++k) at(60, 30, true);
  st.ui.fixedDt = 0;
  at(60, 30, false);
  check("repeat", element("c").clicks >= 4 && element("c").clicks <= 6); // at once, at 0.3 s, then every 0.2 s

  one(R"({"kind":"Button","size":[200,60],"text":"hold"})");
  comp("c", "UIPress", R"({"holdTime":0.5})");
  click(60, 30);
  const bool not_yet = element("c").clicks == 0;
  at(60, 30, true);
  st.ui.fixedDt = 0.1f;
  for (int k = 0; k < 8; ++k) at(60, 30, true);
  st.ui.fixedDt = 0;
  at(60, 30, false);
  const bool once = element("c").clicks == 1;
  st.ui.SetNavFocus("c");
  st.ui.fixedDt = 0.1f;
  for (int k = 0; k < 8; ++k) key(0, 0, k == 0, true);
  st.ui.fixedDt = 0;
  check("hold", not_yet && once && element("c").clicks == 2);

  one(R"({"kind":"KeyBind","size":[200,60],"text":"Jump"})");
  bdg::InputSystem& in = bdg::InputSystem::Instance();
  const std::vector<std::string> before = bdg::GameSettings::Instance().Bindings("Jump");
  click(50, 30);
  const bool waiting = in.Capturing();
  bdg::InputEvent down{bdg::InputEvent::Type::KeyDown};
  down.key = bdg::Key::J;
  in.Feed(down);
  at(50, 30, false);
  const std::vector<std::string> after = bdg::GameSettings::Instance().Bindings("Jump");
  bdg::GameSettings::Instance().ResetBindings("Jump");
  check("keybind", waiting && after == std::vector<std::string>{"J"} && bdg::GameSettings::Instance().Bindings("Jump") == before);

  one(R"({"kind":"Joystick","position":[20,20],"size":[200,200]})");
  at(120, 120, false), at(120, 120, true), at(320, 120, true); // dragged far right: full deflection
  in.Update(1.0 / 60);
  const bdg::ActionState* move = in.State("Move");
  const bool pushed = move && move->value.x > 0.9f;
  at(320, 120, false);
  in.Update(1.0 / 60);
  move = in.State("Move");
  check("joystick", pushed && move && move->value.x == 0);
  st.Close();
  uiinputtest::line = out.substr(1);

  if (const char* dump = std::getenv("BDG_UIINPUT_DUMP")) {
    Stage hud;
    hud.Open(e, 420, 640, {});
    std::vector<uint8_t> sheet((size_t)1260 * 640 * 4, 255);
    int k = 0;
    for (const char* name : {"clean", "action", "pixel"}) {
      const std::string root = std::format(R"({{"style":"{}"}})", name);
      hud.Build({{"bg", R"({"kind":"Panel","position":[10,10],"size":[400,620],"text":""})", root, ""},
                 {"sp", R"({"kind":"SpinBox","position":[20,16],"size":[180,48],"value":5,"fontSize":24})", "", "bg"},
                 {"rs", R"({"kind":"RangeSlider","position":[20,78],"size":[360,36],"value":80})", "", "bg"},
                 {"ta", R"({"kind":"TextArea","position":[20,126],"size":[360,104],"fontSize":20,"text":"여러 줄 입력: 긴 글은 폭에 맞춰 다음 줄로 넘어갑니다.\n둘째 줄"})", "", "bg"},
                 {"rg", R"({"kind":"RadioGroup","position":[20,244],"size":[170,110],"options":"낮음|보통|높음","value":1,"fontSize":22})", "", "bg"},
                 {"rh", R"({"kind":"RadioGroup","position":[20,366],"size":[360,48],"layout":"Horizontal","options":"창|테두리 없음|전체","value":0,"fontSize":20})", "", "bg"},
                 {"sl", R"({"kind":"Selector","position":[20,428],"size":[360,48],"options":"쉬움|보통|어려움","value":1,"fontSize":24})", "", "bg"},
                 {"kb", R"({"kind":"KeyBind","position":[20,490],"size":[160,52],"text":"Jump","fontSize":22})", "", "bg"},
                 {"hb", R"({"kind":"Button","position":[20,556],"size":[200,54],"text":"길게 눌러 확인","fontSize":22})", "", "bg"},
                 {"js", R"({"kind":"Joystick","position":[250,490],"size":[120,120]})", "", "bg"}});
      const Picture pic = hud.Draw({0.3f, 0.42f, 0.46f, 1});
      for (int y = 0; y < 640; ++y) std::memcpy(&sheet[((size_t)y * 1260 + (size_t)k * 420) * 4], &pic.px[(size_t)y * 420 * 4], 420 * 4);
      ++k;
    }
    hud.Close();
    bdg::WritePNG(dump, 1260, 640, sheet.data(), false);
  }
}
void ReportUIInputTest(bdg_engine*) { bdg::LogInfo("uiinput test: {}", uiinputtest::line); }
BDG_EDITOR_TEST("BDG_UIINPUT_TEST", InjectUIInputTest, ReportUIInputTest)

// BDG_UILISTS_TEST=1 (GUI-6, lists and windows): list / tile / tree views of thousands of lines (only the visible ones
// drawn), a menu, a dialog that holds the input, tooltips, the hint bar, Back on a menu screen and the blurred backdrop.
// BDG_UILISTS_DUMP=<png>: them in the three built-in styles.
namespace uiliststest {
std::string line = "(not run)";
}
void InjectUIListsTest(bdg_engine* e, int frame, float) {
  using namespace gameuitest;
  if (frame != 3 || !e->model) return;
  e->model->NewScene(bdg::SceneTemplate::Empty);
  Stage st;
  st.Open(e, 400, 300, {});
  st.ui.navigateAlways = true;
  st.ui.fixedDt = 0;
  const bdg::GameUI::Rect view{0, 0, 400, 300};
  auto element = [&](const char* id) -> bdg::UIElement& {
    bdg::SceneObject* o = e->model->scene.Find(id);
    static bdg::UIElement none;
    bdg::Component* c = o ? o->Find("UIElement") : nullptr;
    return c ? *static_cast<bdg::UIElement*>(c->data) : none;
  };
  auto comp = [&](const char* id, const char* type, const std::string& json) {
    gfxtest::Run(e->model.get(), "addcomp", id, std::format(R"({{"type":"{}","value":{}}})", type, json));
  };
  auto at = [&](float x, float y, bool down, float wheel = 0) {
    bdg::GameUI::Pointer p{x, y, down};
    p.wheel = wheel;
    st.ui.Input(e->model->scene, view, p);
  };
  auto click = [&](float x, float y) {
    at(x, y, false);
    at(x, y, true);
    at(x, y, false);
  };
  auto key = [&](int x, int y, bool activate = false, bool back = false) {
    bdg::GameUI::Pointer p;
    p.x = p.y = -100;
    p.navX = x;
    p.navY = y;
    p.activate = activate;
    p.back = back;
    st.ui.Input(e->model->scene, view, p);
  };
  std::string out;
  auto check = [&](const char* name, bool ok) { out += std::format(" {}={}", name, ok ? 1 : 0); };
  using C = std::array<int, 3>;
  std::string many, tree = "A\\n\\ta1\\n\\ta2\\nB";
  for (int k = 0; k < 10000; ++k) many += std::format("item {}\\n", k);
  auto one = [&](const char* json, const std::string& list = {}) {
    st.Build({{"c", json, "", ""}});
    if (!list.empty()) comp("c", "UIList", list);
    st.ui.SetNavFocus({});
  };

  one(R"({"kind":"ListView","size":[300,200],"fontSize":20})", std::format(R"({{"items":"{}","itemHeight":40}})", many));
  (void)st.Draw();
  const uint32_t quads = st.batch.QuadsThisFrame();
  const bool few = st.ui.ListRows("c") == 10000 && quads < 200;
  click(100, 60);
  const bool picked = element("c").value == 1;
  at(100, 60, false, -10); // ten notches down
  const bool scrolled = element("c").scroll.y == 400;
  st.ui.SetNavFocus("c");
  key(0, 1);
  check("list", few && picked && scrolled && element("c").value == 2 && element("c").scroll.y == 80);
  element("c").scroll.y = 0;
  at(100, 150, false), at(100, 150, true), at(100, 100, true), at(100, 50, true), at(100, 50, false); // drag (touch)
  check("listdrag", std::fabs(element("c").scroll.y - 100) < 1 && element("c").value == 2);

  { // the cost of a frame with 10,000 lines while it scrolls: input, layout and drawing (the CPU part)
    one(R"({"kind":"ListView","size":[300,200],"fontSize":20})", std::format(R"({{"items":"{}","itemHeight":40}})", many));
    (void)st.Draw();
    bdg::Font* font = e->hasFont ? &e->font : nullptr;
    std::vector<double> took;
    for (int k = 0; k < 120; ++k) {
      element("c").scroll.y = (float)(k * 997 % 390000);
      const auto t0 = std::chrono::steady_clock::now();
      at(100, 100, false);
      e->rhi.BeginRenderTarget(st.rt, {0, 0, 0, 1});
      st.batch.Begin(st.w, st.h);
      st.ui.Draw(e->model->scene, st.batch, font, e->rhi, view, st.assets);
      st.batch.End();
      took.push_back(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
      e->rhi.EndRenderTarget();
    }
    std::sort(took.begin(), took.end()); // the middle one: a single frame the PC spent elsewhere does not count
    const double ms = took[took.size() / 2];
    bdg::LogInfo("uilists time: {:.3f} ms a frame (median, slowest {:.3f}), {} quads (10,000 lines)", ms, took.back(), st.batch.QuadsThisFrame());
    check("fast", ms < 1.0);
  }
  one(R"({"kind":"TileView","size":[300,200],"fontSize":20})", std::format(R"({{"items":"{}","itemHeight":50,"tileWidth":100}})", many));
  (void)st.Draw();
  click(250, 60);
  const bool tile = element("c").value == 5;
  st.ui.SetNavFocus("c");
  key(-1, 0);
  check("tiles", tile && element("c").value == 4);

  one(R"({"kind":"TreeView","size":[300,200],"fontSize":20})", std::format(R"({{"items":"{}","itemHeight":40}})", tree));
  (void)st.Draw();
  const bool open = st.ui.ListRows("c") == 4;
  click(14, 20); // the triangle folds A
  (void)st.Draw();
  const bool folded = st.ui.ListRows("c") == 2;
  st.ui.SetNavFocus("c");
  element("c").value = 0;
  key(1, 0); // right opens it again
  (void)st.Draw();
  check("tree", open && folded && st.ui.ListRows("c") == 4);

  one(R"({"kind":"Menu","size":[160,40],"text":"File","options":"New|Load|Quit","fontSize":20})");
  click(50, 20);
  (void)st.Draw();
  click(50, 100); // the second row
  const bool menu = element("c").value == 1 && element("c").clicks == 1;
  st.ui.SetNavFocus("c");
  key(0, 0, true);
  key(0, 1);
  key(0, 1);
  key(0, 0, true);
  check("menu", menu && element("c").value == 2 && element("c").clicks == 2);

  st.Build({{"b", R"({"kind":"Button","size":[100,40]})", "", ""},
            {"d", R"({"kind":"Dialog","anchor":"Center","size":[300,160],"text":"Sure?","options":"Yes|No","fontSize":20})", "", ""}});
  st.ui.SetNavFocus({});
  click(50, 20); // behind the dialog
  const bool blocked = element("b").clicks == 0;
  const Picture dim = st.Draw({1, 1, 1, 1});
  key(1, 0);
  key(1, 0);
  key(0, 0, true);
  const bool answered = element("d").value == 1 && !element("d").visible;
  click(50, 20);
  const bool freed = element("b").clicks == 1;
  element("d").visible = true;
  key(0, 0, false, true); // Escape / pad B
  check("dialog", blocked && dim.At(10, 290)[0] < 140 && answered && freed && element("d").value == -1 && !element("d").visible);

  one(R"({"kind":"Button","size":[100,40],"text":""})");
  comp("c", "UIHint", R"({"tooltip":"Help","delay":0.3})");
  at(50, 20, false);
  const Picture before = st.Draw();
  st.ui.fixedDt = 0.2f;
  (void)st.Draw();
  const Picture after = st.Draw();
  st.ui.fixedDt = 0;
  int changed = 0;
  for (int y = 45; y < 90; ++y)
    for (int x = 55; x < 140; ++x) changed += before.At(x, y) != after.At(x, y);
  check("tooltip", changed > 500);

  one(R"({"kind":"Hints","size":[400,40],"options":"A:Select|B:Back","fontSize":20})");
  const Picture hints = st.Draw();
  click(390, 20);
  check("hints", element("c").value == 1 && element("c").clicks == 1 && hints.Count(200, 0, 400, 40, {255, 255, 255}, 60) > 100);

  st.Build({{"b", R"({"kind":"Button","size":[100,40]})", "", ""}});
  gfxtest::Run(e->model.get(), "add", "", R"({"id":"menu","name":"Menu"})");
  gfxtest::Run(e->model.get(), "addcomp", "menu", R"({"type":"UICanvas","value":{"referenceSize":[400,300],"order":2,"closeOnBack":true}})");
  gfxtest::Run(e->model.get(), "add", "", R"({"id":"m1","name":"m1","parent":"menu"})");
  gfxtest::Run(e->model.get(), "addcomp", "m1", R"({"type":"UIElement","value":{"kind":"Button","position":[0,100],"size":[100,40]}})");
  click(50, 20); // the screen under the menu takes nothing
  click(50, 120);
  auto* menuCanvas = static_cast<bdg::UICanvas*>(e->model->scene.Find("menu")->Find("UICanvas")->data);
  key(0, 0, false, true);
  const bool asked = menuCanvas->backRequested;
  bdg::UIRuntime runtime;
  runtime.Frame(e->model->scene, e->model->bus, 0.016);
  check("back", element("b").clicks == 0 && element("m1").clicks == 1 && asked && !menuCanvas->visible);
  runtime.End();

  // blur: a picture of black and white halves behind a clear panel
  std::vector<uint8_t> halves(400 * 300 * 4, 255);
  for (int y = 0; y < 300; ++y)
    for (int x = 0; x < 200; ++x) std::memset(&halves[(size_t)(y * 400 + x) * 4], 0, 3);
  bdg::TextureDesc d;
  d.w = 400;
  d.h = 300;
  const bdg::TextureHandle picture = e->rhi.CreateTexture(d, halves.data());
  st.ui.backdrop = {picture, view, false};
  st.Build({{"c", R"({"kind":"Panel","position":[100,50],"size":[200,100],"text":"","cornerRadius":0})", R"({"backgroundBlur":20})", ""}});
  const Picture blurred = st.Draw();
  st.ui.backdrop = {};
  e->rhi.DestroyTexture(picture);
  check("blur", blurred.At(197, 100)[0] > 60 && blurred.At(197, 100)[0] < 200 && blurred.At(110, 100)[0] < 10 && blurred.At(290, 100)[0] > 245);
  { // while OnGUI types, or the pad is in its windows, Escape / pad B do not close the game's menu
    bdg::OnGui& gui = bdg::OnGui::Instance();
    gui.Reset();
    const char* list = R"([["win","w","T",0,10,10,[],[0,0,200,150]],["field","f","",0,0,0,[]],["end"]])";
    yyjson_doc* doc = yyjson_read(list, std::strlen(list), 0);
    (void)gui.Submit("t", yyjson_doc_get_root(doc));
    const bdg::OnGui::Rect screen{0, 0, 400, 300};
    gui.Update({}, screen);
    bdg::OnGui::Rect field;
    const bool found = gui.Find("t", "f", field);
    const glm::vec2 mid{field.x + field.w * 0.5f, field.y + field.h * 0.5f};
    gui.Update({mid, true}, screen);
    gui.Update({mid, false}, screen);
    st.Build({});
    gfxtest::Run(e->model.get(), "add", "", R"({"id":"menu","name":"Menu"})");
    gfxtest::Run(e->model.get(), "addcomp", "menu", R"({"type":"UICanvas","value":{"referenceSize":[400,300],"closeOnBack":true}})");
    gfxtest::Run(e->model.get(), "add", "", R"({"id":"m1","name":"m1","parent":"menu"})");
    gfxtest::Run(e->model.get(), "addcomp", "m1", R"({"type":"UIElement","value":{"kind":"Button","size":[100,40]}})");
    auto* canvas = static_cast<bdg::UICanvas*>(e->model->scene.Find("menu")->Find("UICanvas")->data);
    bdg::InputSystem::UIKeys keys;
    keys.cancel = true;
    auto back = [&](const bdg::OnGui::Capture& held) {
      canvas->backRequested = false;
      st.ui.Input(e->model->scene, view, bdg::GamePointer(bdg::InputSystem::Instance(), keys, held));
      return canvas->backRequested;
    };
    const bdg::OnGui::Capture typing = gui.Guard({-10, -10}, false);
    const bool keptTyping = found && typing.keyboard && !back(typing);
    bdg::OnGui::Input pad;
    pad.padToggle = true;
    gui.Update(pad, screen);
    const bdg::OnGui::Capture inWindows = gui.Guard({-10, -10}, false);
    const bool keptPad = inWindows.pad && !back(inWindows);
    gui.Reset();
    check("ongui", keptTyping && keptPad && back(gui.Guard({-10, -10}, false)));
    yyjson_doc_free(doc);
  }
  st.Close();
  uiliststest::line = out.substr(1);

  if (const char* dump = std::getenv("BDG_UILISTS_DUMP")) {
    Stage hud;
    hud.Open(e, 420, 640, {});
    std::vector<uint8_t> sheet((size_t)1260 * 640 * 4, 255);
    int k = 0;
    for (const char* name : {"clean", "action", "pixel"}) {
      const std::string root = std::format(R"({{"style":"{}"}})", name);
      hud.Build({{"bg", R"({"kind":"Panel","position":[10,10],"size":[400,620],"text":""})", root, ""},
                 {"lv", R"({"kind":"ListView","position":[20,18],"size":[175,200],"value":1,"fontSize":20})", "", "bg"},
                 {"tv", R"({"kind":"TreeView","position":[205,18],"size":[175,200],"value":2,"fontSize":20})", "", "bg"},
                 {"ti", R"({"kind":"TileView","position":[20,230],"size":[360,160],"value":2,"fontSize":20})", "", "bg"},
                 {"mn", R"({"kind":"Menu","position":[20,400],"size":[160,48],"text":"메뉴","options":"새 게임|불러오기","fontSize":22})", "", "bg"},
                 {"tt", R"({"kind":"Button","position":[200,400],"size":[180,48],"text":"도움말","fontSize":22})", "", "bg"},
                 {"hb", R"({"kind":"Hints","position":[20,464],"size":[360,44],"options":"A:확인|B:뒤로|Y:설정","fontSize":20})", "", "bg"},
                 {"dg", R"({"kind":"Panel","position":[20,520],"size":[360,90],"text":"흐린 유리 판","fontSize":22,"color":[1,1,1,0.12]})", "", "bg"}});
      comp("lv", "UIList", R"({"items":"체력 물약\nMP 물약\n해독제\n귀환석\n폭탄\n열쇠","itemHeight":36})");
      comp("tv", "UIList", R"({"items":"무기\n\t검\n\t활\n방어구\n\t투구","itemHeight":36})");
      comp("ti", "UIList", R"({"items":"1\n2\n3\n4\n5\n6\n7\n8","itemHeight":76,"tileWidth":88})");
      comp("tt", "UIHint", R"({"tooltip":"버튼 위에 잠시 두면 뜹니다","delay":0})");
      const bdg::GameUI::Rect r{0, 0, 420, 640};
      hud.ui.Input(e->model->scene, r, {290, 424, false});
      hud.ui.fixedDt = 0.1f;
      (void)hud.Draw({0.3f, 0.42f, 0.46f, 1});
      const Picture pic = hud.Draw({0.3f, 0.42f, 0.46f, 1});
      for (int y = 0; y < 640; ++y) std::memcpy(&sheet[((size_t)y * 1260 + (size_t)k * 420) * 4], &pic.px[(size_t)y * 420 * 4], 420 * 4);
      ++k;
    }
    hud.Close();
    bdg::WritePNG(dump, 1260, 640, sheet.data(), false);
  }
}
void ReportUIListsTest(bdg_engine*) { bdg::LogInfo("uilists test: {}", uiliststest::line); }
BDG_EDITOR_TEST("BDG_UILISTS_TEST", InjectUIListsTest, ReportUIListsTest)

// BDG_UIVIEW3D_TEST=1 (GUI-6): a View3D element shows the scene from the camera object it names (a box only that
// camera sees), through the Game view's host.
namespace uiview3dtest {
std::string line = "(not run)";
}
void InjectUIView3DTest(bdg_engine* e, int frame, float) {
  using namespace gameuitest;
  if (frame != 3 || !e->model) return;
  bdg::EditorModel* m = e->model.get();
  m->NewScene(bdg::SceneTemplate::Empty);
  for (const std::string& id : std::vector<std::string>(m->scene.Roots())) gfxtest::Run(m, "del", id, "{}");
  gfxtest::Run(m, "add", "", R"({"id":"main","name":"Main"})");
  gfxtest::Run(m, "addcomp", "main", R"({"type":"Camera"})");
  gfxtest::Run(m, "add", "", R"({"id":"pc","name":"PreviewCamera"})");
  gfxtest::Run(m, "addcomp", "pc", R"({"type":"Camera"})");
  gfxtest::Run(m, "set", "pc", R"({"path":"Transform.position","value":[100,0,4]})");
  gfxtest::Run(m, "add", "", R"({"id":"box","name":"Box"})");
  gfxtest::Run(m, "addcomp", "box", R"({"type":"MeshRenderer","value":{"mesh":"Cube"}})");
  gfxtest::Run(m, "add", "", R"({"id":"sun","name":"Sun"})");
  gfxtest::Run(m, "set", "sun", R"({"path":"Transform.rotation","value":[-50,30,0]})");
  gfxtest::Run(m, "addcomp", "sun", R"({"type":"Light","value":{"type":"Directional","intensity":4}})");
  gfxtest::Run(m, "set", "box", R"({"path":"Transform.position","value":[100,0,0]})");
  gfxtest::Run(m, "add", "", R"({"id":"can","name":"HUD"})");
  gfxtest::Run(m, "addcomp", "can", R"({"type":"UICanvas","value":{"referenceSize":[400,300]}})");
  gfxtest::Run(m, "add", "", R"({"id":"v","name":"v","parent":"can"})");
  gfxtest::Run(m, "addcomp", "v", R"({"type":"UIElement","value":{"kind":"View3D","anchor":"TopLeft","position":[100,50],"size":[200,200],"text":"PreviewCamera"}})");
  Stage st;
  st.Open(e, 400, 300, {});
  (void)st.Draw();
  bdg::UIViews views;
  views.Render(st.ui, e->rhi, *e->r3d, e->sceneView->Materials(), *m, nullptr, *e->sceneView);
  const Picture p = st.Draw();
  const auto c = p.At(200, 150), corner = p.At(105, 55);
  // the lit box in the middle, the empty scene in the corner; the game's own camera (at the origin) sees neither
  const int apart = std::abs(c[0] - corner[0]) + std::abs(c[1] - corner[1]) + std::abs(c[2] - corner[2]);
  bdg::LogInfo("uiview3d pixels: middle {} {} {} corner {} {} {}", c[0], c[1], c[2], corner[0], corner[1], corner[2]);
  uiview3dtest::line = std::format("views={} picture={}", (int)st.ui.CameraViews().size(), apart > 40 ? 1 : 0);
  views.Shutdown();
  st.Close();
}
void ReportUIView3DTest(bdg_engine*) { bdg::LogInfo("uiview3d test: {}", uiview3dtest::line); }
BDG_EDITOR_TEST("BDG_UIVIEW3D_TEST", InjectUIView3DTest, ReportUIView3DTest)

// BDG_UIPARTS_TEST=1 (GUI-4): every finished part dropped from the palette and worked to its end by the pointer and by
// the pad: title, pause (Back opens and closes it, the game stands still), settings (volume, quality, key: the player's
// settings change), inventory, dialogue, result; nothing cut at 1280x720, 1920x1080 and portrait.
// BDG_UIPARTS_DUMP=<folder>: a picture of each.
namespace uipartstest {
std::string line = "(not run)";
}
void InjectUIPartsTest(bdg_engine* e, int frame, float) {
  using namespace gameuitest;
  if (frame != 3 || !e->model) return;
  bdg::EditorModel* m = e->model.get();
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "bdg-uiparts-test";
  std::filesystem::create_directories(dir);
  _putenv_s("BDG_SETTINGS_DIR", bdg::PathToU8(dir).c_str()); // not the user's settings
  bdg::GameSettings& gs = bdg::GameSettings::Instance();
  gs.Reset();
  bdg::InputSystem::Instance().UseDefaults();
  m->NewScene(bdg::SceneTemplate::Empty);
  Stage st;
  st.Open(e, 1280, 720, {});
  st.ui.fixedDt = 1.f; // every motion over at once
  bdg::UIRuntime runtime;
  const bdg::GameUI::Rect view{0, 0, 1280, 720};
  auto clear = [&] {
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) gfxtest::Run(m, "del", id, "{}");
    runtime.End();
    st.ui.ResetInput();
    st.ui.SetNavFocus({});
  };
  auto add = [&](const char* part) { e->uiDesigner.AddElement(*m, part, 0, 0); };
  auto find = [&](const char* name) -> bdg::SceneObject* {
    std::vector<std::string> stack(m->scene.Roots().begin(), m->scene.Roots().end());
    while (!stack.empty()) {
      bdg::SceneObject* o = m->scene.Find(stack.back());
      stack.pop_back();
      if (!o) continue;
      if (o->name == name) return o;
      stack.insert(stack.end(), o->children.begin(), o->children.end());
    }
    return nullptr;
  };
  auto element = [&](const char* name) -> bdg::UIElement& {
    static bdg::UIElement none;
    bdg::SceneObject* o = find(name);
    bdg::Component* c = o ? o->Find("UIElement") : nullptr;
    return c ? *static_cast<bdg::UIElement*>(c->data) : none;
  };
  auto shown = [&](const char* canvas) {
    bdg::SceneObject* o = find(canvas);
    bdg::Component* c = o ? o->Find("UICanvas") : nullptr;
    return c && static_cast<bdg::UICanvas*>(c->data)->visible;
  };
  auto step = [&] { // a frame: the picture, then what the clicks do
    (void)st.Draw();
    runtime.Frame(m->scene, m->bus, 1.0 / 60);
  };
  auto at = [&](float x, float y, bool down) { st.ui.Input(m->scene, view, x, y, down); };
  auto click = [&](const char* name, float fx = 0.5f, float fy = 0.5f) {
    step();
    bdg::SceneObject* o = find(name);
    bdg::GameUI::Rect r{};
    st.ui.Layout(m->scene, view);
    if (!o || !st.ui.ElementRect(o->id, r)) return false;
    const float x = r.x + r.w * fx, y = r.y + r.h * fy;
    at(x, y, false), at(x, y, true), at(x, y, false);
    step();
    return true;
  };
  auto pad = [&](int x, int y, bool activate = false, bool back = false) {
    bdg::GameUI::Pointer p;
    p.x = p.y = -100;
    p.navX = x, p.navY = y, p.activate = activate, p.back = back;
    st.ui.Input(m->scene, view, p);
    step();
  };
  auto focusName = [&] {
    bdg::SceneObject* o = m->scene.Find(st.ui.NavFocus());
    return o ? o->name : std::string();
  };
  std::string out;
  auto check = [&](const char* name, bool ok) { out += std::format(" {}={}", name, ok ? 1 : 0); };

  clear();
  add("HealthBar"), add("BossBar"), add("Combo");
  step();
  element("health").value = 0.4f;
  step();
  check("hud", find("health") && find("bossHealth") && find("combo") && find("boss"));

  clear();
  add("TitleScreen"), add("SettingsScreen");
  step();
  const bool focus = (pad(0, 1), !focusName().empty());
  pad(0, 0, true); // the first control: the start button
  const bool padStarted = !shown("TitleScreen");
  clear();
  add("TitleScreen"), add("SettingsScreen");
  const bool toSettings = click("optionsButton") && shown("SettingsScreen");
  const bool doneOk = click("settingsDone") && !shown("SettingsScreen"), startOk = click("startButton") && !shown("TitleScreen");
  bdg::LogInfo("uiparts title: focus {} pad {} settings {} done {} start {}", focus, padStarted, toSettings, doneOk, startOk);
  check("title", focus && padStarted && toSettings && doneOk && startOk);

  clear();
  add("PauseMenu"), add("HealthBar");
  bdg::SceneObject* hud = m->scene.Find(m->scene.Roots().back()); // the health bar made its own HUD canvas
  if (bdg::Component* cc = hud ? hud->Find("UICanvas") : nullptr) static_cast<bdg::UICanvas*>(cc->data)->backOpens = "PauseMenu";
  step();
  const bool before = !shown("PauseMenu") && !bdg::UIRuntime::PausesGame(m->scene);
  pad(0, 0, false, true); // Back
  const bool paused = shown("PauseMenu") && bdg::UIRuntime::PausesGame(m->scene);
  const bool resumed = click("resumeButton") && !shown("PauseMenu");
  pad(0, 0, false, true);
  pad(0, 0, false, true); // and Back again closes it
  bdg::LogInfo("uiparts pause: before {} paused {} resumed {} closed {}", before, paused, resumed, !shown("PauseMenu"));
  check("pause", before && paused && resumed && !shown("PauseMenu"));

  clear();
  add("SettingsScreen");
  if (bdg::Component* cc = m->scene.Find(m->scene.Roots().front())->Find("UICanvas")) static_cast<bdg::UICanvas*>(cc->data)->visible = true;
  step();
  click("masterVolume", 0.25f);
  const bool volume = std::fabs(gs.Num("audio.master") - 0.25) < 0.03;
  click("settingsTabs", 0.5f, 0.05f); // the second tab
  click("quality", 0.9f);
  const bool quality = gs.Str("graphics.quality") == "Potato";
  click("settingsTabs", 0.83f, 0.05f);
  bdg::InputSystem& in = bdg::InputSystem::Instance();
  click("bjump");
  bdg::InputEvent down{bdg::InputEvent::Type::KeyDown};
  down.key = bdg::Key::J;
  in.Feed(down);
  at(-10, -10, false);
  step();
  const bool key = gs.Bindings("Jump") == std::vector<std::string>{"J"};
  gs.ResetBindings("Jump");
  st.ui.SetNavFocus({});
  for (int k = 0; k < 12 && focusName() != "settingsDone"; ++k) pad(0, 1);
  pad(0, 0, true);
  bdg::LogInfo("uiparts settings: volume {} {} quality {} {} key {} closed {} file {}", volume, gs.Num("audio.master"), quality, gs.Str("graphics.quality"), key, !shown("SettingsScreen"), std::filesystem::exists(dir / "settings.json"));
  check("settings", volume && quality && key && !shown("SettingsScreen") && std::filesystem::exists(dir / "settings.json"));

  clear();
  add("Inventory");
  if (bdg::Component* cc = m->scene.Find(m->scene.Roots().front())->Find("UICanvas")) static_cast<bdg::UICanvas*>(cc->data)->visible = true;
  const bool picked = click("items", 0.4f, 0.2f) && element("items").value == 1;
  check("inventory", picked && click("inventoryClose") && !shown("Inventory"));

  clear();
  add("Dialogue");
  if (bdg::Component* cc = m->scene.Find(m->scene.Roots().front())->Find("UICanvas")) static_cast<bdg::UICanvas*>(cc->data)->visible = true;
  step();
  const std::string first = element("line").text;
  click("line");
  const bool second = element("line").text != first;
  click("line");
  st.ui.SetNavFocus({});
  pad(0, 1);
  pad(0, 0, true); // the last line said: the pad closes it
  check("dialogue", second && !shown("Dialogue"));

  clear();
  add("Result"), add("TitleScreen");
  if (bdg::Component* cc = find("Result")->Find("UICanvas")) static_cast<bdg::UICanvas*>(cc->data)->visible = true;
  if (bdg::Component* cc = find("TitleScreen")->Find("UICanvas")) static_cast<bdg::UICanvas*>(cc->data)->visible = false;
  check("result", click("homeButton") && !shown("Result") && shown("TitleScreen"));

  // nothing cut at the three sizes, and a picture of each
  const char* dump = std::getenv("BDG_UIPARTS_DUMP");
  std::string cuts;
  st.Close();
  for (const auto& [w, h, tag] : {std::tuple{1280, 720, ""}, std::tuple{1920, 1080, "-1080"}, std::tuple{720, 1280, "-portrait"}}) {
    for (const bdg::UIPart& part : bdg::UIParts()) {
      Stage shot;
      shot.Open(e, w, h, {});
      shot.ui.fixedDt = 5.f;
      for (const std::string& id : std::vector<std::string>(m->scene.Roots())) gfxtest::Run(m, "del", id, "{}");
      add(part.name);
      for (const std::string& id : std::vector<std::string>(m->scene.Roots()))
        if (bdg::Component* cc = m->scene.Find(id)->Find("UICanvas")) static_cast<bdg::UICanvas*>(cc->data)->visible = true;
      (void)shot.Draw({0.22f, 0.3f, 0.36f, 1});
      const Picture pic = shot.Draw({0.22f, 0.3f, 0.36f, 1});
      for (const std::string& c : shot.ui.Cut({0, 0, (float)w, (float)h})) cuts += std::format(" {}:{}:{}", part.name, tag, c);
      if (dump && (std::string(tag) != "-1080")) pic.Save(std::string(dump) + "/" + part.name + tag + ".png");
      shot.Close();
    }
  }
  if (!cuts.empty()) bdg::LogInfo("uiparts cut:{}", cuts);
  check("uncut", cuts.empty());
  runtime.End();
  _putenv_s("BDG_SETTINGS_DIR", "");
  uipartstest::line = out.substr(1);
}
void ReportUIPartsTest(bdg_engine*) { bdg::LogInfo("uiparts test: {}", uipartstest::line); }
BDG_EDITOR_TEST("BDG_UIPARTS_TEST", InjectUIPartsTest, ReportUIPartsTest)

// BDG_UISHOT="<scene>=<out prefix>|...": the UI of each scene file at 1280x720 and 720x1280 (<prefix>.png, -portrait),
// and which elements are cut: the before / after pictures of the templates.
namespace uishottest {
std::string line;
}
void InjectUIShot(bdg_engine* e, int frame, float) {
  using namespace gameuitest;
  if (frame != 3 || !e->model) return;
  const std::string spec = std::getenv("BDG_UISHOT");
  for (size_t a = 0; a < spec.size();) {
    size_t n = spec.find('|', a);
    if (n == std::string::npos) n = spec.size();
    const std::string one = spec.substr(a, n - a);
    a = n + 1;
    const size_t eq = one.find('=');
    if (eq == std::string::npos) continue;
    if (!e->model->OpenScene(one.substr(0, eq))) {
      uishottest::line += " open-failed";
      continue;
    }
    const std::string prefix = one.substr(eq + 1);
    for (const auto& [w, h, tag] : {std::tuple{1280, 720, ""}, std::tuple{720, 1280, "-portrait"}}) {
      Stage st;
      st.Open(e, w, h, {});
      st.ui.animate = false;
      (void)st.Draw({0.3f, 0.42f, 0.52f, 1});
      st.Draw({0.3f, 0.42f, 0.52f, 1}).Save(prefix + tag + ".png");
      for (const std::string& c : st.ui.Cut({0, 0, (float)w, (float)h})) uishottest::line += " " + std::string(tag) + ":" + c;
      uishottest::line += std::format(" elements{}={}", tag, st.ui.Elements());
      st.Close();
    }
  }
}
void ReportUIShot(bdg_engine*) { bdg::LogInfo("uishot:{}", uishottest::line); }
BDG_EDITOR_TEST("BDG_UISHOT", InjectUIShot, ReportUIShot)

// BDG_UIPAUSE_TEST=1 (GUI-4, BDG_SCRIPT_ASSEMBLIES = the samples): while a canvas with pausesGame shows, physics, the C#
// behaviour (Spinner) and the Lua one stand still; hidden again, they go on.
namespace uipausetest {
std::string line = "(not run)";
struct State { float fall = 0, turn = 0, walk = 0; };
State before, during, later, resumed;
}
void InjectUIPauseTest(bdg_engine* e, int frame, float) {
  using namespace uipausetest;
  bdg::EditorModel* m = e->model.get();
  if (!m) return;
  auto read = [&] {
    State s;
    if (bdg::SceneObject* o = m->scene.Find("box")) s.fall = m->scene.WorldMatrix(o->id)[3].y;
    if (bdg::SceneObject* o = m->scene.Find("cs")) s.turn = m->scene.WorldMatrix(o->id)[0].x;
    if (bdg::SceneObject* o = m->scene.Find("lua")) s.walk = m->scene.WorldMatrix(o->id)[3].x;
    return s;
  };
  auto canvas = [&](bool on) {
    if (bdg::SceneObject* o = m->scene.Find("pause"))
      if (bdg::Component* cc = o->Find("UICanvas")) static_cast<bdg::UICanvas*>(cc->data)->visible = on;
  };
  // Frames can take well under a millisecond here: give each one some game time, or nothing would move at all.
  if (frame > 4 && frame < 90) std::this_thread::sleep_for(std::chrono::milliseconds(10));
  if (frame == 2) {
    std::ofstream(std::filesystem::path(bdg::PathU8(e->assets.Root())) / "Walk.lua", std::ios::binary)
        << "local M = Behaviour {}\nfunction M.Update(self) local p = self.transform.position self.transform.position = Vector3(p.x + 0.05, p.y, p.z) end\nreturn M\n";
    e->assets.Refresh();
    m->NewScene(bdg::SceneTemplate::Empty);
    for (const std::string& id : std::vector<std::string>(m->scene.Roots())) gfxtest::Run(m, "del", id, "{}");
    gfxtest::Run(m, "add", "", R"({"id":"box","name":"Box"})");
    gfxtest::Run(m, "set", "box", R"({"path":"Transform.position","value":[0,50,0]})");
    gfxtest::Run(m, "addcomp", "box", R"({"type":"Rigidbody"})");
    gfxtest::Run(m, "addcomp", "box", R"({"type":"Collider"})");
    gfxtest::Run(m, "add", "", R"({"id":"cs","name":"Cs"})");
    gfxtest::Run(m, "addcomp", "cs", R"({"type":"Spinner"})");
    gfxtest::Run(m, "add", "", R"({"id":"lua","name":"Lua"})");
    gfxtest::Run(m, "addcomp", "lua", R"({"type":"LuaBehaviour","value":{"script":"Walk.lua"}})");
    gfxtest::Run(m, "add", "", R"({"id":"pause","name":"PauseMenu"})");
    gfxtest::Run(m, "addcomp", "pause", R"({"type":"UICanvas","value":{"pausesGame":true,"visible":false}})");
  }
  if (frame == 4) TogglePlay(e);
  if (frame == 30) before = read(), canvas(true);
  if (frame == 34) during = read();
  if (frame == 60) later = read(), canvas(false);
  if (frame == 90) {
    resumed = read();
    const bool still = during.fall == later.fall && during.turn == later.turn && during.walk == later.walk;
    const bool fell = resumed.fall < later.fall - 0.05f && before.fall < 50.f, turned = std::fabs(resumed.turn - later.turn) > 0.01f,
               walked = resumed.walk > later.walk + 0.5f && before.walk > 0.5f;
    line = std::format("still={} physics={} csharp={} lua={}", still ? 1 : 0, fell ? 1 : 0, turned ? 1 : 0, walked ? 1 : 0);
    bdg::LogInfo("uipause values: fall {:.2f} {:.2f} {:.2f} turn {:.3f} {:.3f} walk {:.2f} {:.2f} {:.2f}", before.fall, later.fall, resumed.fall, later.turn, resumed.turn, before.walk, later.walk, resumed.walk);
    TogglePlay(e);
  }
}
void ReportUIPauseTest(bdg_engine*) { bdg::LogInfo("uipause test: {}", uipausetest::line); }
BDG_EDITOR_TEST("BDG_UIPAUSE_TEST", InjectUIPauseTest, ReportUIPauseTest)

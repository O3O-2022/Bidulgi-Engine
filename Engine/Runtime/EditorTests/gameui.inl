// Scripted editor checks: the game UI's looks, motion and widgets (Docs/planning/game-ui-2026-12.md, lane E). Included
// by Engine.cpp after uidesigner.inl. The UI is drawn into a render target of its own, so a pixel is a reference pixel.
#include "GameUI/GameUI.h"
#include "GameUI/GameUIComponents.h"
#include "Core/Image.h"
#include "Core/Utf8Path.h"

namespace gameuitest {
// A canvas of w x h with one object per element (name, UIElement JSON, UILook JSON or ""), drawn over `back`.
struct El { std::string id, element, look, parent; };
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

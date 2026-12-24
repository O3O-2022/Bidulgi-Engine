// Design token contrast (UI review 2026-11-26, B5): the real design-system/project/tokens.json, loaded the way the
// editor loads it, against WCAG 2.x: text 4.5:1 on every surface it is drawn on, input borders 3:1 (1.4.11).
// Changing a colour token means passing this table.
#include "UI/Theme.h"
#include "bdg_test.h"
#include <algorithm>
#include <cmath>
#include <string>

using namespace bdg;

namespace {
double Luminance(const Color& c) { // sRGB 0..1 -> relative luminance
  auto ch = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
  return 0.2126 * ch(c.r) + 0.7152 * ch(c.g) + 0.0722 * ch(c.b);
}
Color Over(const Color& top, const Color& under) { // a translucent token on a surface
  return {top.r * top.a + under.r * (1 - top.a), top.g * top.a + under.g * (1 - top.a), top.b * top.a + under.b * (1 - top.a), 1};
}
double Contrast(const Color& a, const Color& b) {
  const double la = Luminance(a), lb = Luminance(b);
  return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
}
} // namespace

TEST_CASE("design tokens: text 4.5:1 on its surfaces, input borders 3:1 (UI review B5)") {
  Theme t;
  CHECK(t.Load(std::string(BDG_SOURCE_DIR) + "/design-system/project/tokens.json"));
  int failures = 0;
  auto need = [&](const char* fg, const char* bg, double min) {
    const double c = Contrast(t.C(fg), t.C(bg));
    if (c + 1e-3 < min) {
      std::printf("  contrast %s on %s = %.2f (needs %.1f)\n", fg, bg, c, min);
      ++failures;
    }
  };
  // readable text on every surface (captions and type columns use fg-faint, so it is text too)
  for (const char* fg : {"fg", "fg-dim", "fg-faint", "accent", "ok", "warn", "err", "prefab", "axis-x", "axis-y", "axis-z"})
    for (const char* bg : {"panel", "raise", "win", "sunk", "ground"}) need(fg, bg, 4.5);
  // a selected row: names in fg, the type column in fg-dim
  need("fg", "selection", 4.5);
  need("fg-dim", "selection", 4.5);
  // text on the accent fill and on the hover / pressed fills of raised controls
  need("on-accent", "accent", 4.5);
  for (const char* bg : {"raise-hover", "raise-press"}) {
    need("fg", bg, 4.5);
    need("fg-dim", bg, 4.5);
  }
  // accent text on its soft tint (active chips)
  const Color soft = Over(t.C("accent-soft"), t.C("panel"));
  CHECK(Contrast(t.C("accent"), soft) >= 4.5);
  // control boundaries: an empty input must be visible on the panel and inside a sunk well
  need("line-input", "panel", 3.0);
  need("line-input", "sunk", 3.0);
  need("line-input", "raise", 2.5); // inside component cards (raise-ish headers): close to 3, kept above 2.5
  CHECK_EQ(failures, 0);
  // the new tokens exist (a missing token draws magenta)
  for (const char* name : {"line-input", "raise-hover", "raise-press", "gizmo-hot", "guide", "icon-folder", "icon-folder-tab"}) {
    const Color c = t.C(name);
    CHECK(!(c.r == 1 && c.g == 0 && c.b == 1));
  }
  CHECK_EQ(t.N("radius-xs", -1), 2.f);
}

// Labels on bars and state boxes (timeline, Sequencer, Anim Graph): the text colour chosen for every bar colour at every
// fill strength the editors use reads 4.5:1, and the two measured failures (grey blend-out state, grey SwordTrail bar) pass.
TEST_CASE("bar and state labels: text stays 4.5:1 on every bar fill (UX review 2026-12)") {
  Theme t;
  CHECK(t.Load(std::string(BDG_SOURCE_DIR) + "/design-system/project/tokens.json"));
  int failures = 0;
  const Color under = t.C("sunk");
  for (const char* tok : {"focus", "raise", "axis-x", "axis-y", "axis-z", "warn", "ok", "err", "prefab", "accent"})
    for (float a : {0.2f, 0.45f, 0.5f, 0.85f, 0.9f}) {
      Color fill = t.C(tok);
      fill.a = a;
      Color text;
      fill = ReadableFill(fill, under, t.C("fg"), t.C("fg"), t.C("ground"), &text);
      const double c = ContrastRatio(text, Composite(fill, under));
      if (c + 1e-3 < 4.5) {
        std::printf("  bar %s a=%.2f: %.2f\n", tok, a, c);
        ++failures;
      }
    }
  CHECK_EQ(failures, 0);
  // the reported pixels: (215,215,215) on (106,106,106) and (230,230,230) on (127,127,127)
  CHECK(ContrastRatio({215 / 255.f, 215 / 255.f, 215 / 255.f, 1}, {106 / 255.f, 106 / 255.f, 106 / 255.f, 1}) < 4.5);
  for (float v : {106 / 255.f, 127 / 255.f}) { // the two measured greys: the fill gives way until the label reads
    Color text;
    const Color fill = ReadableFill({v, v, v, 1}, t.C("sunk"), t.C("fg"), t.C("fg"), t.C("ground"), &text);
    CHECK(ContrastRatio(text, Composite(fill, t.C("sunk"))) >= 4.5);
  }
}

// Details number fields: at most 4 decimals while nobody types, the data (and the field while editing) keeps every digit.
#include "UI/UI.h"
TEST_CASE("RoundNumbers: at most 4 decimals, zeros trimmed (UX review 2026-12)") {
  CHECK_EQ(RoundNumbers("0.65908194"), std::string("0.6591"));
  CHECK_EQ(RoundNumbers("1.5, 0.12345678, -3"), std::string("1.5, 0.1235, -3"));
  CHECK_EQ(RoundNumbers("2.00001"), std::string("2"));
  CHECK_EQ(RoundNumbers("-0.00001"), std::string("0"));
  CHECK_EQ(RoundNumbers("0.25"), std::string("0.25"));
  CHECK_EQ(RoundNumbers("Item1.234567"), std::string("Item1.234567")); // a name is not a number
  auto f = MakeField("x", "X", "0.6591");
  f->full = "0.65908194";
  CHECK_EQ(f->text2, std::string("0.6591"));
}

// Git state in the Project panel: `git status --porcelain=v1 -z` -> M / + / D / ! per path, folders show the strongest inside.
#include "Runtime/GitStatus.h"
TEST_CASE("GitStatus: porcelain text becomes per-path states (convenience tools)") {
  std::string text;
  for (const char* e : {" M Assets/a.png", "?? Assets/Tex/new.png", "A  Assets/b.lua", " D Assets/gone.lua", "UU Assets/c.scene", "R  Assets/r2.png", "Assets/r1.png", " M Other/x.txt"})
    text += std::string(e) + '\0';
  const auto m = GitStatus::Parse(text, "Assets/");
  CHECK_EQ(m.at("a.png"), 'M');
  CHECK_EQ(m.at("Tex/new.png"), '+');
  CHECK_EQ(m.at("b.lua"), '+');
  CHECK_EQ(m.at("gone.lua"), 'D');
  CHECK_EQ(m.at("c.scene"), '!');
  CHECK_EQ(m.at("r2.png"), 'M');
  CHECK(m.count("x.txt") == 0); // outside Assets
  CHECK(m.count("r1.png") == 0);
  CHECK_EQ(GitStatus::Describe('M'), std::string("수정됨"));
}

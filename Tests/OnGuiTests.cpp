// GUI-5: OnGUI layout and input (Docs/features/on-gui.md).
#include "GameUI/OnGui.h"
#include "bdg_test.h"
#include <yyjson.h>
#include <string>

using bdg::OnGui;

namespace {
const OnGui::Rect kScreen{0, 0, 1280, 720};

// one frame: the script submits `list`, then the engine lays out and takes the input; returns the submit's answer
std::string Frame(OnGui& g, const char* list, OnGui::Input in = {}) {
  g.BeginFrame();
  yyjson_doc* d = yyjson_read(list, std::strlen(list), 0);
  const std::string answer = g.Submit("g1", yyjson_doc_get_root(d));
  yyjson_doc_free(d);
  g.Update(in, kScreen);
  return answer;
}
OnGui::Input At(const OnGui::Rect& r, bool down, float dx = 0.5f) {
  OnGui::Input in;
  in.mouse = {r.x + r.w * dx, r.y + r.h * 0.5f};
  in.down = down;
  return in;
}
bool Has(const std::string& s, const char* part) { return s.find(part) != std::string::npos; }
// press and release on a control; returns the answers, which carry the result
std::string Click(OnGui& g, const char* list, const char* id, float dx = 0.5f) {
  OnGui::Rect r;
  Frame(g, list);
  CHECK(g.Find("g1", id, r));
  std::string answers = Frame(g, list, At(r, true, dx)); // a slider's value is already there after the press
  answers += Frame(g, list, At(r, false, dx));
  return answers + Frame(g, list);
}

const char* kList = R"([["win","w","Debug",0,20,20,[],[0,0,300,0]],
  ["label","l","hello"],["button","b","Press"],["toggle","t","on",0],["slider","s","speed",5,0,10],
  ["toolbar","bar","",0,0,0,["a","b","c"]],["grid","gr","",0,2,0,["p","q","r","s"]],
  ["field","f","ab"],["h","row"],["button","x","X"],["button","y","Y"],["end"],["end"]])";
}

TEST_CASE("ongui: controls are stacked in a window, a row shares its width") {
  OnGui g;
  Frame(g, kList);
  OnGui::Rect w, a, b, x, y;
  CHECK(g.Find("g1", "w", w) && g.Find("g1", "l", a) && g.Find("g1", "b", b) && g.Find("g1", "x", x) && g.Find("g1", "y", y));
  CHECK_EQ(w.x, 20.f);
  CHECK_EQ(w.w, 300.f);
  CHECK(b.y >= a.y + a.h);
  CHECK_EQ(x.y, y.y);
  CHECK(y.x >= x.x + x.w);
  CHECK(x.w < 160 && x.w > 120);
  CHECK(y.y + y.h <= w.y + w.h);
}

TEST_CASE("ongui: a click is press and release on the same control, reported once") {
  OnGui g;
  CHECK(Has(Click(g, kList, "b"), "\"b\":true"));
  CHECK(!Has(Frame(g, kList), "\"b\""));
  OnGui::Rect r, other;
  Frame(g, kList);
  g.Find("g1", "b", r);
  g.Find("g1", "l", other);
  Frame(g, kList, At(r, true));
  Frame(g, kList, At(other, false)); // released elsewhere
  CHECK(!Has(Frame(g, kList), "\"b\""));
}

TEST_CASE("ongui: toggle, slider, toolbar, grid and field give new values") {
  OnGui g;
  CHECK(Has(Click(g, kList, "t"), "\"t\":true"));
  CHECK(Has(Click(g, kList, "s", 1.0f - 0.001f), "\"s\":10"));
  CHECK(Has(Click(g, kList, "bar", 0.9f), "\"bar\":2"));
  OnGui::Rect r;
  Frame(g, kList);
  g.Find("g1", "gr", r);
  OnGui::Input in;
  in.mouse = {r.x + r.w * 0.75f, r.y + r.h * 0.75f}; // the fourth cell of two columns
  in.down = true;
  Frame(g, kList, in);
  in.down = false;
  Frame(g, kList, in);
  CHECK(Has(Frame(g, kList), "\"gr\":3"));
  Click(g, kList, "f");
  OnGui::Input typed;
  typed.text = "c";
  Frame(g, kList, typed);
  CHECK(Has(Frame(g, kList), "\"f\":\"abc\""));
  OnGui::Input erase;
  erase.backspaces = 1;
  Frame(g, kList, erase);
  CHECK(Has(Frame(g, kList), "\"f\":\"a\"")); // the script had not taken "abc" over, so its "ab" loses one
}

TEST_CASE("ongui: a window is dragged by its title and collapses") {
  OnGui g;
  Frame(g, kList);
  OnGui::Rect w;
  g.Find("g1", "w", w);
  OnGui::Input in;
  in.mouse = {w.x + 100, w.y + 8};
  in.down = true;
  Frame(g, kList, in);
  in.mouse += glm::vec2(200, 100);
  Frame(g, kList, in);
  in.down = false;
  Frame(g, kList, in);
  Frame(g, kList);
  OnGui::Rect moved, b;
  g.Find("g1", "w", moved);
  CHECK_EQ(moved.x, w.x + 200);
  CHECK_EQ(moved.y, w.y + 100);
  in.mouse = {moved.x + moved.w - 10, moved.y + 10}; // the collapse button
  in.down = true;
  Frame(g, kList, in);
  in.down = false;
  Frame(g, kList, in);
  Frame(g, kList);
  CHECK(!g.Find("g1", "b", b));
  g.Find("g1", "w", moved);
  CHECK(moved.h < 30);
}

TEST_CASE("ongui: debug windows are left out of a shipped game") {
  OnGui g;
  g.debugEnabled = false;
  const std::string answer = Frame(g, R"([["win","d","Debug",1,0,0,[],[0,0,200,0]],["button","b","B"],["end"],["button","free","F"]])");
  CHECK(Has(answer, "\"debug\":false"));
  OnGui::Rect r;
  CHECK(!g.Find("g1", "b", r));
  CHECK(g.Find("g1", "free", r));
}

TEST_CASE("ongui: the game does not get presses on a window, nor keys while typing") {
  OnGui g;
  Frame(g, kList);
  OnGui::Rect b, f;
  g.Find("g1", "b", b);
  g.Find("g1", "f", f);
  CHECK(g.Guard({b.x + 2, b.y + 2}, true).pointer);
  CHECK(g.Guard({900, 600}, true).pointer); // it began on the window: still the window's while held
  CHECK(!g.Guard({900, 600}, false).pointer);
  CHECK(!g.Guard({900, 600}, true).pointer); // began outside: the game's, even when it passes over the window
  CHECK(!g.Guard({b.x + 2, b.y + 2}, true).pointer);
  g.Guard({900, 600}, false);
  CHECK(!g.Guard({900, 600}, false).keyboard);
  Click(g, kList, "f");
  CHECK(g.Guard({900, 600}, false).keyboard);
}

TEST_CASE("ongui: the pad moves a focus through the controls and presses") {
  OnGui g;
  OnGui::Input back;
  back.padToggle = true;
  Frame(g, kList, back);
  CHECK(g.Guard({0, 700}, false).pad);
  OnGui::Input down, a;
  down.navY = 1;
  a.activate = true;
  Frame(g, kList, down); // past the window's collapse button onto the first control, "Press"
  Frame(g, kList, a);
  CHECK(Has(Frame(g, kList), "\"b\":true"));
  Frame(g, kList, back);
  CHECK(!g.Guard({0, 700}, false).pad);
}

TEST_CASE("ongui: a scroll group clips and scrolls with the wheel") {
  OnGui g;
  const char* list = R"([["win","w","W",0,0,0,[],[0,0,200,0]],["scroll","sc","",0,60],
    ["button","b1","1"],["button","b2","2"],["button","b3","3"],["button","b4","4"],["button","b5","5"],["end"],["end"]])";
  Frame(g, list);
  OnGui::Rect first, after;
  g.Find("g1", "b1", first);
  OnGui::Input in;
  in.mouse = {first.x + 5, first.y + 5};
  in.wheel = -1;
  Frame(g, list, in);
  Frame(g, list);
  g.Find("g1", "b1", after);
  CHECK(after.y < first.y);
}

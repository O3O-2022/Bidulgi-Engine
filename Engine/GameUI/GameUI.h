#pragma once
// In-game UI (queue 7-3, runtime): lays out and draws the UICanvas / UIElement objects of a scene over the game
// view, and turns the mouse and keys into control input. Used by the editor's Game view, the UI designer's preview
// and the game player.
//
//   GameUI ui;                                    one per view
//   ui.Input(scene, rect, pointer);               while playing: hover, press, click (UIElement.clicks + 1), toggles
//                                                 flip, sliders follow the drag, input fields take typed text, scroll
//                                                 views scroll with the wheel, dropdowns open and pick
//   ui.Draw(scene, batch, font, rect, rhi, assets folder);
//
// rect is the game view in the caller's units (editor: UI units; player: pixels); mouse positions are in the same.
#include "Core/Math.h"
#include "GameUI/GameUIComponents.h"
#include "RHI/RHI.h"
#include <deque>
#include <map>
#include <set>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class Scene;
class Batch2D;
class Font;
class UIStyles;
class UIPaint;

class GameUI {
public:
  GameUI();
  ~GameUI();
  // Motion (UIMotion). Off (the editor while not playing): everything is drawn at rest.
  bool animate = true;
  float gameSpeed = 1.f;  // the game's time next to real time: 0 while paused (elements with unscaledTime off stop)
  float fixedDt = -1.f;   // seconds per Draw; < 0 = measured with a clock (tests and fixed-frame runs give it)
  std::string assets;     // where .uistyle files are looked for (Draw sets it)
  float safeInset[4] = {0, 0, 0, 0}; // notch / rounded corners in view units: left, top, right, bottom (UIFit.safeArea)
  int StyleLoads() const; // style files parsed so far (tests)
  int ListRows(const std::string& objectId) const; // rows a list / tree shows (tests)
  struct Rect { float x = 0, y = 0, w = 0, h = 0; };
  // The picture behind the UI, for UILook.backgroundBlur: the texture drawn over `area` (flip: a render target).
  struct Backdrop { TextureHandle texture; Rect area; bool flip = true; };
  Backdrop backdrop;
  // Elements whose text is wider than they are, or that reach outside the view (after Draw): none in a screen that fits.
  std::vector<std::string> Cut(const Rect& view) const;
  // View3D elements: the scene as the camera object named by their `text` sees it. The host renders each one named by
  // CameraViews() (as the last Layout placed it) and puts its picture into cameraPictures before drawing.
  struct CameraView { std::string camera; int w = 0, h = 0; };
  std::vector<CameraView> CameraViews() const;
  std::map<std::string, TextureHandle> cameraPictures; // camera name -> render target colour (bottom-up)
  // One frame of input for the UI: the mouse, and what the keyboard / wheel gave since the last frame.
  struct Pointer {
    float x = 0, y = 0;
    bool down = false;     // left button held
    float wheel = 0;       // notches, + = scroll up
    std::string text;      // typed UTF-8 text (input fields)
    int backspaces = 0;
    bool enter = false;    // ends editing an input field
    int navX = 0, navY = 0;     // arrows / d-pad: move the focus (a focused slider: left / right change it)
    bool activate = false;      // Enter / Space / pad A: press the focused control
    bool activateHeld = false;  // ... is down now (hold to confirm, repeating buttons)
    bool back = false;          // Escape / pad B
  };
  void Layout(Scene& scene, const Rect& view);           // element rects (also done by Draw / Input)
  void Input(Scene& scene, const Rect& view, const Pointer& p);
  void Input(Scene& scene, const Rect& view, float mouseX, float mouseY, bool mouseDown) { Input(scene, view, Pointer{mouseX, mouseY, mouseDown}); }
  void Draw(Scene& scene, Batch2D& batch, Font* font, RHI& rhi, const Rect& view, const std::string& assetsDir);
  void Shutdown(RHI& rhi); // the images and fonts it loaded
  void ResetInput() { pressedOn_.clear(); sliding_.clear(); focused_.clear(); openList_.clear(); wasDown_ = false; } // no focus, press or open list
  bool ElementRect(const std::string& objectId, Rect& out) const; // after Layout (tests, tools)
  // Where each element was placed by the last Layout, in drawing order (the UI designer turns dragged rects back
  // into anchor / position / size with the parent's rect and the canvas scale).
  // clip: inside a scroll view; laidOut: placed by its parent's layout group (its position is not used)
  struct Placed { std::string object, parent, canvas; Rect r, parentRect; float scale = 1; bool clipped = false; Rect clip; bool laidOut = false; };
  std::vector<Placed> Placement() const;
  size_t Elements() const { return layout_.size(); }
  uint64_t ImageBytes() const; // the UI images on the GPU (Profiler)
  int Clicks() const { return clicks_; } // clicks seen since the view started (tests)
  const std::string& Focused() const { return focused_; } // the input field that has the keyboard ("" = none)
  // Keyboard / pad navigation only works while a menu is up (a screen opened with UIScreen / UI.Open), so a game that uses the
  // arrow keys, Space or Enter for play is not taken over by its HUD; true: always (a game that is only menus).
  bool navigateAlways = false;
  const std::string& NavFocus() const { return navFocus_; } // the control the arrows / pad are on ("" = none yet)
  void SetNavFocus(const std::string& objectId) { navFocus_ = objectId; }
  // A dropdown's open list: the row rect of option `index` (after Draw / Input); false when that list is not open.
  bool DropdownRow(const std::string& objectId, int index, Rect& out) const;
  // 9-slice: the rect cut into 3 x 3 parts with `border` (in the rect's units, at most half of it) and the matching
  // texture coordinates for a texW x texH image whose border is `slicePx` image pixels. Fills 9 (x, y, w, h) and
  // (u0, v0, u1, v1), row by row from the top left.
  static void NineSlice(const Rect& r, float border, float slicePx, int texW, int texH, Rect out[9], float uv[9][4]);

private:
  // Where an element's motion is.
  struct Anim {
    uint64_t seen = 0;                 // the last Draw that had it (gone for a Draw: it appears again)
    float t = 0, out = 0, from = 1;    // seconds since shown / hidden, how far it was when it began to go
    bool hiding = false, started = false;
    float hover = 0, press = 0, select = 0, off = 0; // state weights 0..1
    float shown = 0, start = 0, target = 0, valueT = 0;
    size_t text = 0;                   // hash of the text last seen (bump)
    float raw = 0, bumpT = 10, shakeT = 10; // the value last seen, seconds since a change / a loss
    float ghost = 0, ghostFrom = 0, wait = 0, ghostT = 0;
    float Presence(const UIMotion& m) const;
  };
  struct Item {
    std::string object;
    UIElement* e = nullptr;
    UIElement* v = nullptr; // as it looks: e, or a copy with the style's values
    const UILook* look = nullptr; // never null (a plain one when the object has no UILook)
    Rect r;
    float scale = 1;
    int order = 0;
    std::string parent, canvas; // parent element or canvas object, the canvas object
    Rect parentRect;
    bool clipped = false;       // inside a scroll view: drawn and hit only within `clip`
    Rect clip;
    float contentH = 0;         // scroll views: how tall their content is (reference pixels)
    bool laidOut = false;       // placed by the parent's layout group
    Rect hit;                   // where the pointer finds it (r without the state's size change)
    float alpha = 1;            // its own and its parents' fading
    bool leaving = false;       // on its way out: drawn, not touched
    const UIMotion* motion = nullptr;
    const Anim* anim = nullptr;
    const UIFit* fit = nullptr;
    const UIRange* range = nullptr;
    const UIPress* press = nullptr;
    const UIList* list = nullptr;
    const UIHint* help = nullptr;
    bool modal = false;         // a dialog or inside one
    bool shut = false;          // behind a dialog or a menu above: not touched
    float clipRadius = 0;       // inside a mask: the clip is rounded
    Rect head;                  // tabs / expander: the header the pointer acts on
    bool flat = false;          // a container's cell or page: no shadow from a style
    const std::string* styleName = nullptr; // the .uistyle it is under (for its tooltip)
  };
  const Item* Hit(float x, float y, bool controlsOnly) const;
  std::vector<std::string> Options(const UIElement& e) const;
  std::vector<Item> layout_; // drawing order
  std::unique_ptr<UIPaint> paint_; // drawing helpers and the image / font caches
  std::string pressedOn_;    // object id of the control the press started on
  std::string sliding_;      // slider being dragged
  std::string focused_;      // input field with the keyboard
  std::string openList_;     // dropdown whose list is open
  std::string navFocus_;     // the control keyboard / pad navigation is on
  void Navigate(Scene& scene, const Pointer& p);
  bool wasDown_ = false;
  int clicks_ = 0;
  std::map<std::string, Anim> anims_;
  std::unique_ptr<UIStyles> styles_;
  std::deque<UIElement> styled_;  // this Layout's styled copies (Item pointers stay valid: deques do not move them)
  std::deque<UILook> styledLooks_;
  std::deque<UIMotion> styledMotions_;
  uint64_t frame_ = 1;      // Draw count
  bool stepping_ = false;   // the Layout inside Draw moves the motion on
  float dt_ = 0;
  double time_ = 0;         // shown time so far (spinners)
  std::string scrolling_;   // a scroll view being dragged by its content or bar
  float dragFrom_ = 0, scrollFrom_ = 0;
  bool scrollMoved_ = false, barDrag_ = false;
  double lastInput_ = 0;
  std::string held_;        // a UIPress button being held, how long, and how many times it repeated
  float heldFor_ = 0;
  int repeats_ = 0;
  std::string capture_;     // the KeyBind waiting for a key
  std::string joystick_;    // the joystick the pointer holds, and where its knob is (-1..1, y up)
  float joyX_ = 0, joyY_ = 0;
  bool upperKnob_ = true;   // range slider: which end the arrows / drag move
  std::string rangeFor_;
  void Click(Scene& scene, const Item& i);
  void Capture(Scene& scene);                       // KeyBind: take the key once it arrives
  void Held(Scene& scene, const Pointer& p, float dt); // repeating / hold-to-confirm buttons and spin boxes
  void DrawInputWidget(const Item& i);
  // lists, menus, dialogs, tooltips, hint bars (UIMenus.cpp)
  struct ListCache {
    std::string source;
    std::vector<std::pair<size_t, size_t>> lines; // start, length (leading tabs left out)
    std::vector<int> depth;
    std::set<int> closed;     // tree: folded lines
    std::vector<int> shown;   // the lines not under a folded one
    bool dirty = true;
  };
  std::map<std::string, ListCache> lists_;
  ListCache& ListFor(const std::string& id, const UIList& list);
  int Columns(const Item& i) const;
  void DrawList(const Item& i);
  void ClickList(const Item& i, const Pointer& p);
  bool NavList(const Item& i, const Pointer& p);
  void DrawDialog(const Item& i, const Rect& view);
  void DrawHints(const Item& i);
  Rect HintChip(const Item& i, int index) const;
  Rect DialogButton(const Item& i, int index) const;
  void DrawTooltip(const Rect& view);
  void Blur(const Item& i, float radius);
  int picked_ = 0;            // the highlighted row of an open menu / button of a dialog
  float mouseX_ = 0, mouseY_ = 0;
  std::string hintOn_;
  double hintSince_ = 0;
  // widgets (UIWidgets.cpp)
  void DrawWidget(const Item& i);
  void DrawRichText(const Item& i);
  void SpinStep(const Item& i, const Pointer& p);
  bool WidgetPress(const Item& i, const Pointer& p);   // true: it takes the drag
  void WidgetDrag(const Item& i, const Pointer& p);
  void WidgetClick(const Item& i, const Pointer& p);
  bool WidgetNav(const Item& i, const Pointer& p);     // true: the arrows were used
  double lastClock_ = 0;
  Anim* Move(const std::string& id, const UIElement& e, const UIMotion& m);
};

} // namespace bdg

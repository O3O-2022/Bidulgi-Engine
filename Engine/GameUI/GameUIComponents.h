#pragma once
// In-game UI (queue 7-3, runtime part): screen-space UI the game draws over its view, in the editor's Game view and
// in the built player. An object with a UICanvas holds child objects with a UIElement each (text, image, panel,
// button, progress bar); the object's name is the element's name for scripts (C# UI.Text("score")). Elements are
// placed in the canvas's reference size and scaled with the screen (Unity's Canvas Scaler); a child element is placed
// inside its parent element. The UI designer (Runtime/UIDesigner) edits them in the "UI Designer" workspace.
// Controls (round 7): Toggle (value 0 / 1, a click flips it), Slider (value 0..1, dragged), InputField (text typed
// after a click; placeholder while empty), ScrollView (clips its children; the wheel scrolls them), Dropdown
// (options "A|B|C", value = the chosen index; a click opens the list).
// Layout groups: an element with a layout places its children in a row, a column or a grid (their own anchor and
// position are not used; their size is, or the grid's cell size). Images with a slice border draw 9-sliced: the
// corners keep their size, the edges stretch one way, the middle both (panels and buttons from one small image).
#include "Core/Reflection.h"
#include <string>

namespace bdg {

BENUM()
enum class UIAnchor { TopLeft, Top, TopRight, Left, Center, Right, BottomLeft, Bottom, BottomRight, Stretch };
BENUM()
enum class UIKind {
  Panel, Text, Image, Button, ProgressBar, Toggle, Slider, InputField, ScrollView, Dropdown,
  Separator, Spacer, Throbber, Spinner, Switcher, Tabs, Expander, Split, ScrollBar, RichText,
  SpinBox, RangeSlider, TextArea, RadioGroup, Selector, KeyBind, Joystick,
  ListView, TileView, TreeView, Menu, Dialog, Hints, View3D
};
BENUM()
enum class UITextAlign { Left, Center, Right };
BENUM()
enum class UILayout { None, Horizontal, Vertical, Grid, Wrap, Overlay };
BENUM()
enum class UIFillShape { Right, Left, Up, Down, Radial };
BENUM()
enum class UIAnim { None, Fade, FromLeft, FromRight, FromTop, FromBottom, Pop };
BENUM()
enum class UIEase { Out, InOut, Back, Linear };

BCLASS(Component)
struct UICanvas {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "The size the elements are laid out in (pixels); scaled to fit the screen") Vec2 referenceSize{1920, 1080};
  BPROPERTY(Edit, Range = "0,1", Tooltip = "Scale by the screen's width (0), height (1) or between") float matchHeight = 1.f;
  BPROPERTY(Edit, Tooltip = "Canvases with a higher order are drawn on top") int32_t order = 0;
  BPROPERTY(Edit) bool visible = true;
  BPROPERTY(Edit, Tooltip = "A menu screen: Escape / pad B closes it (a screen opened by UI.Open), and only the topmost such canvas takes input") bool closeOnBack = false;
  bool backRequested = false; // not saved: Back was pressed on it (UIRuntime closes it)
  BPROPERTY(Edit, Tooltip = "While it shows, the game stands still (the UI goes on): pause menus, dialogue, results") bool pausesGame = false;
  BPROPERTY(Edit, Tooltip = "Escape / pad B with no menu up shows this canvas (by object name) or opens this screen: a HUD opening its pause menu") std::string backOpens;
  bool openRequested = false; // not saved
};

BCLASS(Component)
struct UIElement {
  GENERATED_BODY()
public:
  BPROPERTY(Edit) UIKind kind = UIKind::Text;
  BPROPERTY(Edit, Header = "Place", Tooltip = "Which point of the parent (canvas or element) it is attached to; its own same point sits there") UIAnchor anchor = UIAnchor::TopLeft;
  BPROPERTY(Edit, Tooltip = "Offset from the anchor in reference pixels (+x right, +y down). Stretch: left / top inset") Vec2 position;
  BPROPERTY(Edit, Tooltip = "Width and height in reference pixels. Stretch: right / bottom inset") Vec2 size{300, 60};
  BPROPERTY(Edit, Header = "Look") std::string text;
  BPROPERTY(Edit, Range = "4,400") float fontSize = 36.f;
  BPROPERTY(Edit) UITextAlign align = UITextAlign::Center;
  BPROPERTY(Edit) Color textColor{1, 1, 1, 1};
  BPROPERTY(Edit, Tooltip = "Panel / button / bar background; an image's tint") Color color{0, 0, 0, 0};
  BPROPERTY(Edit, Tooltip = "Progress bar fill") Color fillColor{0.35f, 0.8f, 0.4f, 1};
  BPROPERTY(Edit, Tooltip = "Progress bar fill and slider position (0..1), toggle on (1) / off (0), dropdown choice (0, 1, ...)") float value = 1.f;
  BPROPERTY(Edit, Tooltip = "Input field: shown dimmed while the text is empty") std::string placeholder;
  BPROPERTY(Edit, Tooltip = "Dropdown: the choices, separated by |") std::string options;
  BPROPERTY(Edit, Tooltip = "Scroll view: how far its content is scrolled (reference pixels, +y down)") Vec2 scroll;
  BPROPERTY(Edit, Tooltip = "Image file (Assets-relative): PNG, JPG") std::string image;
  BPROPERTY(Edit, Range = "0,200") float cornerRadius = 8.f;
  BPROPERTY(Edit, Range = "0,512", Tooltip = "Image: border kept unstretched, in the image's pixels (9-slice); 0 = stretched whole") float slice = 0.f;
  BPROPERTY(Edit, Header = "Layout", Tooltip = "Places the children in a row, a column or a grid (their anchor and position are not used)") UILayout layout = UILayout::None;
  BPROPERTY(Edit, Range = "0,1000", Tooltip = "Layout: gap between children (reference pixels)") float spacing = 8.f;
  BPROPERTY(Edit, Range = "0,1000", Tooltip = "Layout: space inside the edges (reference pixels)") float padding = 0.f;
  BPROPERTY(Edit, Tooltip = "Grid layout: each child's cell (reference pixels)") Vec2 cellSize{100, 100};
  BPROPERTY(Edit) bool visible = true;
  BPROPERTY(Edit, Tooltip = "Buttons react to the mouse") bool interactable = true;
  BPROPERTY(ReadOnly, Tooltip = "Times this button was clicked while playing (scripts read it)") int32_t clicks = 0;
  BPROPERTY(Edit, Header = "Bind / Events", Tooltip = "Shows a value: Object.Component.field (Player.Health.current). Text: the value; bar / slider: 0..1; toggle: bool; input field: text") std::string bind;
  BPROPERTY(Edit, Tooltip = "Bar / slider: the value the bound one is divided by (Player.Health.maxHealth)") std::string bindMax;
  BPROPERTY(Edit, Tooltip = "Text: the bound value goes where {} is (\"HP {}\")") std::string bindFormat;
  BPROPERTY(Edit, Tooltip = "Runs on a click: Object.Component.Function (a function of that component) or Object:Method (an event to its C#, Lua and Graph behaviours)") std::string onClick;
  BPROPERTY(Edit, Tooltip = "Runs when the player changes the control; gets the new value: Object.Component.Function or Object:Method") std::string onChanged;
  BPROPERTY(Edit, Tooltip = "Arrow keys and the gamepad can move the focus here; Enter / Space / A presses it") bool navigable = true;
  BPROPERTY(Transient, ReadOnly, Tooltip = "The pointer is over the control now (Lua: UI.Button(n).hovered)") bool hovered = false;
  BPROPERTY(Transient, ReadOnly, Tooltip = "The control is held down now (Lua: UI.Button(n).down)") bool pressed = false;
  bool focused = false, open = false;    // not saved: input field has the keyboard, dropdown list is open
};

// Looks (GUI-1), on the same object as a UIElement: outline, shadow, two-colour gradient, a radius per corner, the text's
// own font / outline / shadow / gradient, and how a progress bar fills (direction, ring, image). Every default draws
// the element as it is without this component.
BCLASS(Component)
struct UILook {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Header = "Style", Tooltip = "A .uistyle file (Assets-relative) or clean / action / pixel; empty = the one of the element it is inside. Values set here win") std::string style;
  BPROPERTY(Edit, Tooltip = "A named section of the style (title, combo, danger, ...)") std::string styleClass;
  BPROPERTY(Edit, Header = "Box", Tooltip = "Background: blend from the colour to the gradient colour") bool gradient = false;
  BPROPERTY(Edit, ShowIf = "gradient") Color gradientColor{0, 0, 0, 1};
  BPROPERTY(Edit, ShowIf = "gradient", Range = "0,360", Tooltip = "Direction: 0 = left to right, 90 = top to bottom") float gradientAngle = 90.f;
  BPROPERTY(Edit, Range = "0,100", Tooltip = "Line inside the edges (reference pixels)") float outlineWidth = 0.f;
  BPROPERTY(Edit, Range = "0,60", Tooltip = "The game's picture behind the box, blurred (frosted glass); reference pixels") float backgroundBlur = 0.f;
  BPROPERTY(Edit) Color outlineColor{0, 0, 0, 1};
  BPROPERTY(Edit, Tooltip = "Drop shadow; alpha 0 = none") Color shadowColor{0, 0, 0, 0};
  BPROPERTY(Edit) Vec2 shadowOffset{0, 6};
  BPROPERTY(Edit, Range = "0,200", Tooltip = "How soft the shadow's edge is") float shadowBlur = 12.f;
  BPROPERTY(Edit, Tooltip = "Radius of the top left, top right, bottom right, bottom left corner; -1 = the element's cornerRadius") Vec4 corners{-1, -1, -1, -1};
  BPROPERTY(Edit, Header = "Knob / box", Tooltip = "Slider knob and toggle box; alpha 0 = as usual (white knob, dark box)") Color knobColor{0, 0, 0, 0};
  BPROPERTY(Edit, Range = "-1,200", Tooltip = "Their corner radius (and the slider track's); -1 = round knob, slightly rounded box; 0 = square") float knobCorner = -1.f;
  BPROPERTY(Edit, Range = "-1,40", Tooltip = "Line around them; -1 = as usual") float knobOutlineWidth = -1.f;
  BPROPERTY(Edit) Color knobOutlineColor{1, 1, 1, 1};
  BPROPERTY(Edit, Tooltip = "Radio marks drawn as diamonds") bool knobDiamond = false;
  BPROPERTY(Edit, Header = "Text", Tooltip = "Font file (Assets-relative): .ttf or .otf; empty = the engine's") std::string font;
  BPROPERTY(Edit, Range = "0,6", Tooltip = "Heavier letters: each grows by this much (reference pixels)") float textWeight = 0.f;
  BPROPERTY(Edit) bool textGradient = false;
  BPROPERTY(Edit, ShowIf = "textGradient") Color textGradientColor{1, 0.6f, 0.1f, 1};
  BPROPERTY(Edit, ShowIf = "textGradient", Range = "0,360") float textGradientAngle = 90.f;
  BPROPERTY(Edit, Range = "0,40", Tooltip = "Line around the letters (reference pixels, up to 6% of the text size)") float textOutlineWidth = 0.f;
  BPROPERTY(Edit) Color textOutlineColor{0, 0, 0, 1};
  BPROPERTY(Edit, Tooltip = "Text shadow; alpha 0 = none") Color textShadowColor{0, 0, 0, 0};
  BPROPERTY(Edit) Vec2 textShadowOffset{0, 3};
  BPROPERTY(Edit, Range = "0,40") float textShadowBlur = 0.f;
  BPROPERTY(Edit, Header = "Fill", Tooltip = "Progress bar: which way it fills; Radial = a round gauge") UIFillShape fillShape = UIFillShape::Right;
  BPROPERTY(Edit, Tooltip = "Image drawn for the filled part (cut, not stretched); the element's image is the empty bar") std::string fillImage;
  BPROPERTY(Edit) bool fillGradient = false;
  BPROPERTY(Edit, ShowIf = "fillGradient") Color fillGradientColor{1, 0.85f, 0.2f, 1};
  BPROPERTY(Edit, ShowIf = "fillGradient", Range = "0,360") float fillGradientAngle = 0.f;
  BPROPERTY(Edit, Range = "-1,100", Tooltip = "Gap between the bar's edge and its fill; -1 = the usual small one") float fillPadding = -1.f;
  BPROPERTY(Edit, ShowIf = "fillShape == Radial", Range = "0,360", Tooltip = "Where the gauge starts: degrees clockwise from the top") float arcStart = 0.f;
  BPROPERTY(Edit, ShowIf = "fillShape == Radial", Range = "-360,360", Tooltip = "How far round it goes when full; negative = the other way") float arcSweep = 360.f;
  BPROPERTY(Edit, ShowIf = "fillShape == Radial", Range = "0,400", Tooltip = "Ring thickness (reference pixels); 0 = a full pie") float thickness = 18.f;
  BPROPERTY(Edit, ShowIf = "fillShape == Radial") bool roundCaps = false;
};

// Motion (GUI-2), on the same object as a UIElement: colours and sizes per state, how it appears and goes, and a bar
// that follows its value smoothly. It runs while playing (and in the UI Designer's preview).
BCLASS(Component)
struct UIMotion {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Header = "State colours", Tooltip = "Background while the pointer is over it; alpha 0 = as usual") Color hoverColor{0, 0, 0, 0};
  BPROPERTY(Edit, Tooltip = "While held down") Color pressedColor{0, 0, 0, 0};
  BPROPERTY(Edit, Tooltip = "While the keyboard / gamepad focus is on it") Color selectedColor{0, 0, 0, 0};
  BPROPERTY(Edit, Tooltip = "While not interactable") Color disabledColor{0, 0, 0, 0};
  BPROPERTY(Edit, Header = "State sizes", Range = "0.5,2") float hoverScale = 1.f;
  BPROPERTY(Edit, Range = "0.5,2") float pressedScale = 1.f;
  BPROPERTY(Edit, Range = "0.5,2") float selectedScale = 1.f;
  BPROPERTY(Edit, Range = "0,2", Tooltip = "Seconds to change between states") float stateTime = 0.1f;
  BPROPERTY(Edit, Header = "Appear / go", Tooltip = "When it becomes visible (a screen opening, visible = true)") UIAnim appear = UIAnim::None;
  BPROPERTY(Edit, Tooltip = "When it is hidden or its screen closes") UIAnim disappear = UIAnim::None;
  BPROPERTY(Edit, Range = "0,5", Tooltip = "Seconds") float duration = 0.25f;
  BPROPERTY(Edit, Range = "0,10", Tooltip = "Seconds before it appears (stagger the buttons of a menu)") float delay = 0.f;
  BPROPERTY(Edit, Range = "0,2000", Tooltip = "How far it slides in (reference pixels)") float distance = 80.f;
  BPROPERTY(Edit) UIEase ease = UIEase::Out;
  BPROPERTY(Edit, Range = "0,1", Tooltip = "A quick pop when the text or value changes (0.3 = grows by 30% and settles): combo counters, scores") float bump = 0.f;
  BPROPERTY(Edit, Range = "0,60", Tooltip = "Shakes when the value goes down (reference pixels): a health bar taking a hit") float shake = 0.f;
  BPROPERTY(Edit, Header = "Value", Range = "0,5", Tooltip = "Bar: seconds to reach a new value; 0 = at once") float valueTime = 0.f;
  BPROPERTY(Edit, Tooltip = "Bar: the lost part stays for a moment, then shrinks (a fighting game's health bar)") bool ghost = false;
  BPROPERTY(Edit, ShowIf = "ghost") Color ghostColor{1, 1, 1, 0.85f};
  BPROPERTY(Edit, ShowIf = "ghost", Range = "0,5") float ghostDelay = 0.5f;
  BPROPERTY(Edit, ShowIf = "ghost", Range = "0,5") float ghostTime = 0.35f;
  BPROPERTY(Edit, Header = "Time", Tooltip = "Moves while the game is paused or slowed (menus); off = follows the game's time") bool unscaledTime = true;
};

// Sizing (GUI-6), on the same object as a UIElement: limits, a fixed ratio, scaled content, the notch-free area and a
// shaped cut.
BCLASS(Component)
struct UIFit {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Never smaller than this (reference pixels); 0 = no limit") Vec2 minSize{0, 0};
  BPROPERTY(Edit, Tooltip = "Never larger than this; 0 = no limit") Vec2 maxSize{0, 0};
  BPROPERTY(Edit, Range = "0,10", Tooltip = "Width / height kept, as large as fits in its place; 0 = free") float aspect = 0.f;
  BPROPERTY(Edit, Tooltip = "The children are laid out in designSize and scaled to fill the element's place (letterboxed)") bool scaleContent = false;
  BPROPERTY(Edit, ShowIf = "scaleContent", Tooltip = "0 = the element's size") Vec2 designSize{0, 0};
  BPROPERTY(Edit, Tooltip = "Keeps out of the screen's notch and rounded corners") bool safeArea = false;
  BPROPERTY(Edit, Tooltip = "Children are cut to its shape (rounded by its corner radius: a round portrait)") bool mask = false;
};

// Numbers of a control that steps (scroll bars; spin boxes and range sliders), on the same object as a UIElement.
BCLASS(Component)
struct UIRange {
  GENERATED_BODY()
public:
  BPROPERTY(Edit) float min = 0.f;
  BPROPERTY(Edit) float max = 100.f;
  BPROPERTY(Edit, Range = "0,1000", Tooltip = "One press of an arrow or a button") float step = 1.f;
  BPROPERTY(Edit, Tooltip = "Range slider: the lower end (the element's value is the upper one)") float low = 25.f;
  BPROPERTY(Edit, Range = "0.02,1", Tooltip = "Scroll bar: the thumb's share of the track") float page = 0.2f;
};

// Held buttons (GUI-6): repeating while held, or a click only after holding (to confirm), on a Button.
BCLASS(Component)
struct UIPress {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Range = "0,30", Tooltip = "Clicks per second while held (after repeatDelay); 0 = once") float repeatRate = 0.f;
  BPROPERTY(Edit, Range = "0,3") float repeatDelay = 0.4f;
  BPROPERTY(Edit, Range = "0,5", Tooltip = "Seconds to hold before it clicks (a bar fills); 0 = an ordinary click") float holdTime = 0.f;
};

// The lines of a list, tile or tree view (GUI-6). Only the lines in view are made, so it holds thousands.
BCLASS(Component)
struct UIList {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "One item a line: name, or name|icon|count (icon: an image file, or shape:potion / mana / bomb / key / map / torch / gem / sword / shield / coin); in a tree, leading tabs put a line under the one above") std::string items;
  BPROPERTY(Edit, Range = "8,400") float itemHeight = 48.f;
  BPROPERTY(Edit, Range = "8,1000", Tooltip = "Tile view: width of a tile") float tileWidth = 120.f;
};

// Hover help (GUI-6), on the same object as a UIElement.
BCLASS(Component)
struct UIHint {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "Shown after the pointer (or the pad's focus) rests on the element") std::string tooltip;
  BPROPERTY(Edit, Range = "0,3") float delay = 0.4f;
};

// A UI screen that opens when play starts: the .ui asset (a UI prefab) named by `screen`. UI.Open / UI.Close do it by name
// from C#, Lua and Graph (GameUI/UIRuntime.h).
BCLASS(Component)
struct UIScreen {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Tooltip = "The .ui asset (name or path), made in the UI Designer") std::string screen;
  BPROPERTY(Edit, Tooltip = "Open it when play starts") bool openOnStart = true;
};

// Subtitles (1.0 game basics): on a Text element, shows one line for a time. Show / Hide are Callable, so a sequence's call
// track, an animation event, a Graph or a script drives it; Subtitle.Show("text", 3) (C#, Lua, Graph) shows a line on every
// SubtitleText. The size follows the player's subtitle size setting (access.subtitleSize).
BCLASS(Component)
struct SubtitleText {
  GENERATED_BODY()
public:
  BPROPERTY(Edit, Range = "8,200", Tooltip = "Text size at the player's subtitle size 1.0 (reference pixels)") float baseSize = 40.f;
  BPROPERTY(Edit, Tooltip = "Hide the element while there is no line") bool hideWhenEmpty = true;
  BFUNCTION(Callable) void Show(std::string text, float seconds) {
    line = std::move(text);
    remaining = seconds > 0 ? seconds : 3.f;
  }
  BFUNCTION(Callable) void Hide() {
    line.clear();
    remaining = 0;
  }
  std::string line;      // not saved
  float remaining = 0.f; // seconds left, not saved
};

} // namespace bdg

#pragma once
// How a node graph looks, in one place for every graph canvas (the visual script editor and the animation graph): the
// node box with a header band in its kind's colour, title and subtitle, pins inside the node (exec = arrow, value =
// circle, pose = square; hollow while nothing is connected), smooth wires and the selected / error / running marks.
//
// It only draws: callers own their documents, layout and hit tests. Positions and sizes are screen units; the k...
// constants are graph units (multiply by the zoom). A pin sits kPinInset inside its node's side; wires end on the
// node's side at the pin's height, and Pin() draws the short piece between the side and the pin.
#include "RHI/RHI.h"
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bdg {
class Batch2D;
class UIContext;

namespace nodestyle {

constexpr float kHeader = 26;          // header band with a title only
constexpr float kHeaderSub = 38;       // header band with a title and a subtitle
constexpr float kRow = 22;             // one pin row
constexpr float kRadius = 6;           // corner of a node
constexpr float kPinInset = 12;        // a pin's centre, inside the node's left / right side
constexpr float kPinSize = 9;          // a pin's diameter
constexpr float kLabelGap = 24;        // where a pin's name starts, from the node's side

enum class Kind { Event, Flow, Function, Value, Pose, State, Output, Other };
enum class PinShape { Exec, Value, Pose };
struct Marks { bool selected = false, hovered = false, error = false, running = false; };

// The header's colour by kind. One switch in NodeStyle.cpp turns every header neutral grey.
Color HeaderColor(Kind kind, const UIContext& ui);
// What flows on a pin or wire: "exec", "number", "bool", "vector", "text", "object", "pose", anything else = "any".
Color TypeColor(std::string_view type);

// Text sizes at a zoom: they shrink more slowly than the nodes, so a title still reads when the graph is zoomed out.
float TitleSize(const UIContext& ui, float zoom);
float LabelSize(const UIContext& ui, float zoom);
bool ShowLabels(float zoom); // pin names and value boxes are worth drawing
bool ShowTitle(float zoom);
// `text` cut with "…" so that it is at most `width` wide at `size`.
std::string Fit(const UIContext& ui, std::string_view text, float size, float width);

// The box: shadow, body, header band, title (and subtitle) cut to fit, outline and marks. `header` = the band's height
// on screen (kHeader or kHeaderSub times zoom; h for a node that is all header; 0 = no band and no title).
void Node(Batch2D& b, UIContext& ui, float x, float y, float w, float h, float header, float zoom, Kind kind, std::string_view title,
          std::string_view subtitle = {}, const Marks& marks = {});

// A pin centred at (cx, cy). edgeX: the node's side the wire ends on (a connected pin is joined to it); pass cx for none.
void Pin(Batch2D& b, const UIContext& ui, float cx, float cy, float edgeX, float zoom, PinShape shape, Color color, bool connected);

// A wire through the points (a routed, right-angled path): every corner rounded by up to `radius`.
void Wire(Batch2D& b, const std::vector<std::pair<float, float>>& points, float radius, float thickness, Color color);
// A free wire from (x0, y0), leaving rightwards, to (x1, y1), arriving rightwards: a cubic curve.
void Curve(Batch2D& b, float x0, float y0, float x1, float y1, float thickness, Color color);
// The points Curve / Wire draw (for hit tests and labels on a wire).
std::vector<std::pair<float, float>> CurvePoints(float x0, float y0, float x1, float y1);
std::vector<std::pair<float, float>> RoundedPath(const std::vector<std::pair<float, float>>& points, float radius);

} // namespace nodestyle
} // namespace bdg

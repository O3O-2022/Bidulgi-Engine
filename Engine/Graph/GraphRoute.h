#pragma once
// Right-angled wire routing for the graph editor (queue 5-2). Pure geometry, no UI: given the two ends of every wire it
// returns each wire's polyline so that no two wires share a vertical run. Wires whose vertical run falls in the same
// gap between node columns get their own lane (spaced `lane` apart), ordered by target height so they cross as little
// as possible: of the wires going down, the one that goes farthest takes the leftmost lane (its last horizontal run
// then does not cut through the others'). Wires that run backwards (target left of the source) loop through the middle.
#include <utility>
#include <vector>

namespace bdg {

struct WireEnds {
  float x0, y0, x1, y1; // output pin (left), input pin (right)
};
using WirePath = std::vector<std::pair<float, float>>;

std::vector<WirePath> RouteWires(const std::vector<WireEnds>& wires, float lane = 9.f, float stub = 20.f);

} // namespace bdg

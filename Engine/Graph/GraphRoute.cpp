#include "Graph/GraphRoute.h"
#include <algorithm>
#include <cmath>
#include <numeric>

namespace bdg {

std::vector<WirePath> RouteWires(const std::vector<WireEnds>& w, float lane, float stub) {
  std::vector<WirePath> out(w.size());
  std::vector<size_t> fwd, back;
  for (size_t i = 0; i < w.size(); ++i) (w[i].x1 >= w[i].x0 + 2 * stub ? fwd : back).push_back(i);

  // forward wires: cluster by the middle of their span (the same gap), one lane each inside a cluster
  std::sort(fwd.begin(), fwd.end(), [&](size_t a, size_t b) { return (w[a].x0 + w[a].x1) < (w[b].x0 + w[b].x1); });
  for (size_t s = 0; s < fwd.size();) {
    const float first = (w[fwd[s]].x0 + w[fwd[s]].x1) * 0.5f;
    size_t e = s;
    while (e < fwd.size() && (w[fwd[e]].x0 + w[fwd[e]].x1) * 0.5f - first < 50.f) ++e;
    std::vector<size_t> group(fwd.begin() + (std::ptrdiff_t)s, fwd.begin() + (std::ptrdiff_t)e);
    float center = 0;
    for (size_t i : group) center += (w[i].x0 + w[i].x1) * 0.5f;
    center /= (float)group.size();
    // down-going: the farthest target takes the leftmost lane; up-going ones follow on the right, nearest first
    std::sort(group.begin(), group.end(), [&](size_t a, size_t b) {
      const bool da = w[a].y1 >= w[a].y0, db = w[b].y1 >= w[b].y0;
      if (da != db) return da;
      if (w[a].y1 != w[b].y1) return da ? w[a].y1 > w[b].y1 : w[a].y1 < w[b].y1;
      return w[a].y0 < w[b].y0;
    });
    for (size_t k = 0; k < group.size(); ++k) {
      const WireEnds& c = w[group[k]];
      float x = center + ((float)k - (float)(group.size() - 1) * 0.5f) * lane;
      x = std::clamp(x, c.x0 + stub * 0.5f, c.x1 - stub * 0.5f);
      out[group[k]] = {{c.x0, c.y0}, {x, c.y0}, {x, c.y1}, {c.x1, c.y1}};
    }
    s = e;
  }
  // backward wires: out, down (or up) to a middle row, back across, in; wires on the same row get their own
  std::sort(back.begin(), back.end(), [&](size_t a, size_t b) { return (w[a].y0 + w[a].y1) < (w[b].y0 + w[b].y1); });
  for (size_t s = 0; s < back.size();) {
    const float first = (w[back[s]].y0 + w[back[s]].y1) * 0.5f;
    size_t e = s;
    while (e < back.size() && (w[back[e]].y0 + w[back[e]].y1) * 0.5f - first < 24.f) ++e;
    for (size_t k = s; k < e; ++k) {
      const WireEnds& c = w[back[k]];
      const float n = (float)(k - s);
      const float ym = (c.y0 + c.y1) * 0.5f + n * lane, ox = c.x0 + stub + n * lane, ix = c.x1 - stub - n * lane;
      out[back[k]] = {{c.x0, c.y0}, {ox, c.y0}, {ox, ym}, {ix, ym}, {ix, c.y1}, {c.x1, c.y1}};
    }
    s = e;
  }
  return out;
}

} // namespace bdg

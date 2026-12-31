#include "AI/NavMesh.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <functional>
#include <queue>

namespace bdg::nav {
namespace {
constexpr int kDx[4] = {1, 0, -1, 0}, kDz[4] = {0, 1, 0, -1};

struct Span {
  float lo, hi;
  bool walk;
};
void AddSpan(std::vector<Span>& list, Span s) {
  for (size_t i = 0; i < list.size();) {
    const Span& o = list[i];
    if (o.lo > s.hi + 1e-3f || s.lo > o.hi + 1e-3f) {
      ++i;
      continue;
    }
    if (o.hi > s.hi + 1e-3f) s.walk = o.walk;
    else if (o.hi > s.hi - 1e-3f) s.walk = s.walk || o.walk;
    s.lo = std::min(s.lo, o.lo);
    s.hi = std::max(s.hi, o.hi);
    list.erase(list.begin() + i);
  }
  list.insert(std::upper_bound(list.begin(), list.end(), s, [](const Span& a, const Span& b) { return a.lo < b.lo; }), s);
}

// The part of a triangle over one square column: its lowest and highest height. False: they do not meet.
bool ClipToCell(const glm::vec3 (&tri)[3], float x0, float z0, float x1, float z1, float& lo, float& hi) {
  glm::vec3 a[10], b[10];
  int n = 3;
  std::copy(tri, tri + 3, a);
  const auto clip = [&](int axis, float limit, float sign) {
    int m = 0;
    for (int i = 0; i < n; ++i) {
      const glm::vec3 &p = a[i], &q = a[(i + 1) % n];
      const float dp = (p[axis] - limit) * sign, dq = (q[axis] - limit) * sign;
      if (dp >= 0) b[m++] = p;
      if ((dp >= 0) != (dq >= 0)) b[m++] = p + (q - p) * (dp / (dp - dq));
    }
    n = m;
    std::copy(b, b + m, a);
  };
  clip(0, x0, 1);
  clip(0, x1, -1);
  clip(2, z0, 1);
  clip(2, z1, -1);
  if (!n) return false;
  lo = hi = a[0].y;
  for (int i = 1; i < n; ++i) {
    lo = std::min(lo, a[i].y);
    hi = std::max(hi, a[i].y);
  }
  return true;
}
glm::vec3 NormalOf(const glm::vec3 (&t)[3]) {
  const glm::vec3 n = glm::cross(t[1] - t[0], t[2] - t[0]);
  const float l = glm::length(n);
  return l > 1e-12f ? n / l : glm::vec3(0);
}
} // namespace

void Geometry::AddTriangle(const glm::vec3& a, const glm::vec3& b, const glm::vec3& c) {
  surface.insert(surface.end(), {a, b, c});
}
void Geometry::AddSolid(std::vector<glm::vec3> points, std::vector<uint32_t> indices) {
  solids.push_back({std::move(points), std::move(indices)});
}
void Geometry::AddBox(const glm::vec3& c, const glm::vec3& h, float yaw, float pitch, float roll) {
  const float cy = std::cos(glm::radians(yaw)), sy = std::sin(glm::radians(yaw));
  const float cp = std::cos(glm::radians(pitch)), sp = std::sin(glm::radians(pitch));
  const float cr = std::cos(glm::radians(roll)), sr = std::sin(glm::radians(roll));
  std::vector<glm::vec3> p;
  for (int i = 0; i < 8; ++i) {
    glm::vec3 v{i & 1 ? h.x : -h.x, i & 2 ? h.y : -h.y, i & 4 ? h.z : -h.z};
    v = {v.x * cr - v.y * sr, v.x * sr + v.y * cr, v.z};
    v = {v.x, v.y * cp - v.z * sp, v.y * sp + v.z * cp};
    v = {v.x * cy + v.z * sy, v.y, -v.x * sy + v.z * cy};
    p.push_back(c + v);
  }
  AddSolid(std::move(p), {0, 2, 3, 0, 3, 1, 4, 5, 7, 4, 7, 6, 0, 1, 5, 0, 5, 4, 2, 6, 7, 2, 7, 3, 0, 4, 6, 0, 6, 2, 1, 3, 7, 1, 7, 5});
}

void NavMesh::Clear() {
  nodes_.clear();
  columns_.clear();
  region_.clear();
  obstacles_.clear();
  nx_ = nz_ = 0;
  ++revision_;
}

bool NavMesh::Build(const Geometry& g, const Settings& settings) {
  const auto t0 = std::chrono::steady_clock::now();
  Clear();
  settings_ = settings;
  settings_.cellSize = std::clamp(settings_.cellSize, 0.05f, 2.f);
  settings_.agentRadius = std::clamp(settings_.agentRadius, 0.f, 10.f);
  const float cs = settings_.cellSize;

  glm::vec3 lo(1e30f), hi(-1e30f);
  const auto grow = [&](const glm::vec3& p) {
    lo = glm::min(lo, p);
    hi = glm::max(hi, p);
  };
  for (const glm::vec3& p : g.surface) grow(p);
  for (const Geometry::Solid& s : g.solids)
    for (const glm::vec3& p : s.points) grow(p);
  for (const Geometry::Field& f : g.fields)
    if (f.samples > 1 && f.heights.size() == size_t(f.samples) * f.samples) {
      const auto [a, b] = std::minmax_element(f.heights.begin(), f.heights.end());
      grow(f.origin + glm::vec3(0, *a, 0));
      grow(f.origin + glm::vec3(f.spacing.x * (f.samples - 1), *b, f.spacing.y * (f.samples - 1)));
    }
  if (lo.x > hi.x) return false;
  origin_ = {std::floor(lo.x / cs) * cs, 0, std::floor(lo.z / cs) * cs};
  const double wide = std::ceil((double(hi.x) - origin_.x) / cs), deep = std::ceil((double(hi.z) - origin_.z) / cs);
  if (wide < 1 || deep < 1 || wide * deep > kMaxCells) return false;
  nx_ = int(wide);
  nz_ = int(deep);

  std::vector<std::vector<Span>> spans(size_t(nx_) * nz_);
  const auto range = [&](float a, float b, float origin, int n, int& i0, int& i1) {
    i0 = std::clamp(int(std::floor((a - origin) / cs)), 0, n - 1);
    i1 = std::clamp(int(std::floor((b - origin) / cs)), 0, n - 1);
  };
  const float walkY = std::cos(glm::radians(settings_.maxSlope)) - 1e-4f;

  for (size_t i = 0; i + 2 < g.surface.size(); i += 3) {
    const glm::vec3 t[3] = {g.surface[i], g.surface[i + 1], g.surface[i + 2]};
    const bool walk = NormalOf(t).y >= walkY;
    int x0, x1, z0, z1;
    range(std::min({t[0].x, t[1].x, t[2].x}), std::max({t[0].x, t[1].x, t[2].x}), origin_.x, nx_, x0, x1);
    range(std::min({t[0].z, t[1].z, t[2].z}), std::max({t[0].z, t[1].z, t[2].z}), origin_.z, nz_, z0, z1);
    for (int z = z0; z <= z1; ++z)
      for (int x = x0; x <= x1; ++x) {
        float a, b;
        if (ClipToCell(t, origin_.x + x * cs, origin_.z + z * cs, origin_.x + (x + 1) * cs, origin_.z + (z + 1) * cs, a, b))
          AddSpan(spans[size_t(z) * nx_ + x], {a, b, walk});
      }
  }

  struct Top { float lo = 1e30f, hi = -1e30f, up = 0; };
  std::vector<Top> tops;
  for (const Geometry::Solid& s : g.solids) {
    if (s.points.empty()) continue;
    glm::vec3 a = s.points[0], b = s.points[0];
    for (const glm::vec3& p : s.points) {
      a = glm::min(a, p);
      b = glm::max(b, p);
    }
    int x0, x1, z0, z1;
    range(a.x, b.x, origin_.x, nx_, x0, x1);
    range(a.z, b.z, origin_.z, nz_, z0, z1);
    const int w = x1 - x0 + 1;
    tops.assign(size_t(w) * (z1 - z0 + 1), {});
    for (size_t i = 0; i + 2 < s.indices.size(); i += 3) {
      const glm::vec3 t[3] = {s.points[s.indices[i]], s.points[s.indices[i + 1]], s.points[s.indices[i + 2]]};
      const float up = std::abs(NormalOf(t).y); // the winding does not matter: the highest face is the top
      int tx0, tx1, tz0, tz1;
      range(std::min({t[0].x, t[1].x, t[2].x}), std::max({t[0].x, t[1].x, t[2].x}), origin_.x, nx_, tx0, tx1);
      range(std::min({t[0].z, t[1].z, t[2].z}), std::max({t[0].z, t[1].z, t[2].z}), origin_.z, nz_, tz0, tz1);
      for (int z = std::max(tz0, z0); z <= std::min(tz1, z1); ++z)
        for (int x = std::max(tx0, x0); x <= std::min(tx1, x1); ++x) {
          float l, h;
          const float e = cs * 0.001f; // a box that ends on a cell border stays out of the next cell
          if (!ClipToCell(t, origin_.x + x * cs + e, origin_.z + z * cs + e, origin_.x + (x + 1) * cs - e, origin_.z + (z + 1) * cs - e, l, h)) continue;
          Top& c = tops[size_t(z - z0) * w + (x - x0)];
          c.lo = std::min(c.lo, l);
          if (h > c.hi + 1e-3f) c.hi = h, c.up = up;
          else if (h > c.hi - 1e-3f) c.hi = std::max(c.hi, h), c.up = std::max(c.up, up);
        }
    }
    for (int z = z0; z <= z1; ++z)
      for (int x = x0; x <= x1; ++x) {
        const Top& c = tops[size_t(z - z0) * w + (x - x0)];
        if (c.lo <= c.hi) AddSpan(spans[size_t(z) * nx_ + x], {c.lo, c.hi, c.up >= walkY});
      }
  }

  for (const Geometry::Field& f : g.fields) {
    if (f.samples < 2 || f.heights.size() != size_t(f.samples) * f.samples) continue;
    const float w = f.spacing.x * (f.samples - 1), d = f.spacing.y * (f.samples - 1);
    const auto at = [&](float x, float z) {
      const float u = std::clamp(x / f.spacing.x, 0.f, float(f.samples - 1)), v = std::clamp(z / f.spacing.y, 0.f, float(f.samples - 1));
      const int i = std::min(int(u), f.samples - 2), j = std::min(int(v), f.samples - 2);
      const float fx = u - i, fz = v - j;
      const auto h = [&](int a, int b) { return f.heights[size_t(b) * f.samples + a]; };
      return glm::mix(glm::mix(h(i, j), h(i + 1, j), fx), glm::mix(h(i, j + 1), h(i + 1, j + 1), fx), fz);
    };
    int x0, x1, z0, z1;
    range(f.origin.x, f.origin.x + w, origin_.x, nx_, x0, x1);
    range(f.origin.z, f.origin.z + d, origin_.z, nz_, z0, z1);
    for (int z = z0; z <= z1; ++z)
      for (int x = x0; x <= x1; ++x) {
        const float lx = origin_.x + (x + 0.5f) * cs - f.origin.x, lz = origin_.z + (z + 0.5f) * cs - f.origin.z;
        if (lx < 0 || lz < 0 || lx > w || lz > d) continue;
        const float h = f.origin.y + at(lx, lz);
        const float gx = (at(lx + cs / 2, lz) - at(lx - cs / 2, lz)) / cs, gz = (at(lx, lz + cs / 2) - at(lx, lz - cs / 2)) / cs;
        AddSpan(spans[size_t(z) * nx_ + x], {h - 1000.f, h, 1.f / std::sqrt(1 + gx * gx + gz * gz) >= walkY});
      }
  }

  // floors: walkable tops with room above
  std::vector<Node> nodes;
  std::vector<float> ceiling;
  std::vector<uint32_t> columns(size_t(nx_) * nz_ + 1, 0);
  for (int z = 0; z < nz_; ++z)
    for (int x = 0; x < nx_; ++x) {
      const size_t c = size_t(z) * nx_ + x;
      columns[c] = uint32_t(nodes.size());
      const std::vector<Span>& s = spans[c];
      for (size_t i = 0; i < s.size(); ++i) {
        const float above = i + 1 < s.size() ? s[i + 1].lo : 1e30f;
        if (!s[i].walk || above - s[i].hi < settings_.agentHeight - 1e-3f) continue;
        Node n;
        n.y = s[i].hi;
        n.x = x;
        n.z = z;
        nodes.push_back(n);
        ceiling.push_back(above);
      }
    }
  columns.back() = uint32_t(nodes.size());
  for (Node& n : nodes) {
    const size_t self = &n - nodes.data();
    for (int d = 0; d < 4; ++d) {
      const int x = n.x + kDx[d], z = n.z + kDz[d];
      if (x < 0 || z < 0 || x >= nx_ || z >= nz_) continue;
      const size_t c = size_t(z) * nx_ + x;
      float best = settings_.stepHeight + 1e-3f;
      for (uint32_t i = columns[c]; i < columns[c + 1]; ++i) {
        const float dy = std::abs(nodes[i].y - n.y);
        if (dy <= best && std::min(ceiling[i], ceiling[self]) - std::max(nodes[i].y, n.y) >= settings_.agentHeight - 1e-3f)
          best = dy, n.next[d] = int32_t(i);
      }
    }
  }

  // stay the agent radius away from walls and drops
  nodes_ = std::move(nodes);
  std::vector<float> dist(nodes_.size(), 1e30f);
  using Item = std::pair<float, int32_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
  for (size_t i = 0; i < nodes_.size(); ++i)
    for (int d = 0; d < 4; ++d)
      if (nodes_[i].next[d] < 0) {
        dist[i] = cs * 0.5f;
        open.push({dist[i], int32_t(i)});
        break;
      }
  while (!open.empty()) {
    const auto [d, i] = open.top();
    open.pop();
    if (d > dist[i] || d > settings_.agentRadius + cs) continue;
    const auto relax = [&](int32_t j, float cost) {
      if (j >= 0 && d + cost < dist[j]) dist[j] = d + cost, open.push({dist[j], j});
    };
    for (int k = 0; k < 4; ++k) relax(nodes_[i].next[k], cs);
    for (int dx : {-1, 1})
      for (int dz : {-1, 1}) relax(Diagonal(i, dx, dz), cs * 1.414f);
  }
  std::vector<int32_t> remap(nodes_.size(), -1);
  std::vector<Node> kept;
  columns_.assign(size_t(nx_) * nz_ + 1, 0);
  for (size_t c = 0; c + 1 < columns.size(); ++c) {
    columns_[c] = uint32_t(kept.size());
    for (uint32_t i = columns[c]; i < columns[c + 1]; ++i)
      if (dist[i] + cs * 0.25f >= settings_.agentRadius) {
        remap[i] = int32_t(kept.size());
        kept.push_back(nodes_[i]);
      }
  }
  columns_.back() = uint32_t(kept.size());
  for (Node& n : kept)
    for (int32_t& j : n.next)
      if (j >= 0) j = remap[j];
  nodes_ = std::move(kept);
  dirty_ = true;
  Refresh();
  buildMs_ = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
  return !nodes_.empty();
}

void NavMesh::Refresh() {
  if (!dirty_) return;
  dirty_ = false;
  region_.assign(nodes_.size(), -1);
  std::vector<int32_t> stack;
  int32_t regions = 0;
  for (size_t i = 0; i < nodes_.size(); ++i) {
    if (region_[i] >= 0 || nodes_[i].blocked) continue;
    region_[i] = regions;
    stack.push_back(int32_t(i));
    while (!stack.empty()) {
      const int32_t a = stack.back();
      stack.pop_back();
      for (int32_t b : nodes_[a].next)
        if (b >= 0 && region_[b] < 0 && !nodes_[b].blocked) region_[b] = regions, stack.push_back(b);
    }
    ++regions;
  }
}

glm::vec3 NavMesh::Center(int node) const {
  const Node& n = nodes_[node];
  return {origin_.x + (n.x + 0.5f) * settings_.cellSize, n.y, origin_.z + (n.z + 0.5f) * settings_.cellSize};
}

int NavMesh::NodeAt(const glm::vec3& p, float tolerance) const {
  if (nodes_.empty()) return -1;
  const float fx = std::floor((p.x - origin_.x) / settings_.cellSize), fz = std::floor((p.z - origin_.z) / settings_.cellSize);
  if (!(fx >= 0 && fz >= 0 && fx < nx_ && fz < nz_)) return -1;
  const size_t c = size_t(fz) * nx_ + size_t(fx);
  int best = -1;
  for (uint32_t i = columns_[c]; i < columns_[c + 1]; ++i) {
    const float dy = std::abs(nodes_[i].y - p.y);
    if (dy <= tolerance) tolerance = dy, best = int(i);
  }
  return best;
}

int NavMesh::NearestNode(const glm::vec3& p, float maxDistance, int region) const {
  if (nodes_.empty()) return -1;
  const int here = NodeAt(p, settings_.stepHeight + 0.1f);
  if (here >= 0 && !nodes_[here].blocked && (region < 0 || region_[here] == region)) return here;
  const float cs = settings_.cellSize;
  const int cx = int(std::floor((p.x - origin_.x) / cs)), cz = int(std::floor((p.z - origin_.z) / cs));
  const int rings = int(std::ceil(maxDistance / cs));
  int best = -1;
  float bestScore = 1e30f;
  for (int r = 0; r <= rings; ++r) {
    if (best >= 0 && (r - 1) * cs > bestScore) break;
    for (int z = std::max(cz - r, 0); z <= std::min(cz + r, nz_ - 1); ++z)
      for (int x = std::max(cx - r, 0); x <= std::min(cx + r, nx_ - 1); ++x) {
        if (std::max(std::abs(x - cx), std::abs(z - cz)) != r) continue;
        const size_t c = size_t(z) * nx_ + x;
        for (uint32_t i = columns_[c]; i < columns_[c + 1]; ++i) {
          if (nodes_[i].blocked || (region >= 0 && region_[i] != region)) continue;
          const glm::vec3 q = Center(int(i));
          const float flat = glm::length(glm::vec2(q.x - p.x, q.z - p.z));
          const float score = flat + std::abs(q.y - p.y);
          if (flat <= maxDistance + cs && score < bestScore) bestScore = score, best = int(i);
        }
      }
  }
  return best;
}

bool NavMesh::Nearest(const glm::vec3& point, float maxDistance, glm::vec3& out) const {
  const int n = NearestNode(point, maxDistance);
  if (n < 0) return false;
  out = Center(n);
  return true;
}

bool NavMesh::Walkable(const glm::vec3& point) const {
  const int n = NodeAt(point, 1.f);
  return n >= 0 && !nodes_[n].blocked;
}

bool NavMesh::Height(const glm::vec3& point, float& y) const {
  const int n = NodeAt(point, 1.f);
  if (n < 0) return false;
  const glm::vec3 c = Center(n);
  y = c.y;
  const float fx = (point.x - c.x) / settings_.cellSize, fz = (point.z - c.z) / settings_.cellSize; // -0.5 .. 0.5
  const int32_t ax = nodes_[n].next[fx >= 0 ? 0 : 2], az = nodes_[n].next[fz >= 0 ? 1 : 3];
  if (ax >= 0) y += (nodes_[ax].y - c.y) * std::abs(fx);
  if (az >= 0) y += (nodes_[az].y - c.y) * std::abs(fz);
  return true;
}

int NavMesh::Diagonal(int node, int dx, int dz) const {
  const int x = dx > 0 ? 0 : 2, z = dz > 0 ? 1 : 3;
  const int a = nodes_[node].next[x], b = nodes_[node].next[z];
  if (a < 0 || b < 0 || nodes_[a].blocked || nodes_[b].blocked) return -1;
  const int c = nodes_[a].next[z];
  return c >= 0 && c == nodes_[b].next[x] ? c : -1;
}

bool NavMesh::Walk(int from, const glm::vec2& a, const glm::vec2& b, int* end) const {
  int node = from;
  int x = nodes_[node].x, z = nodes_[node].z;
  const int tx = int(std::floor(b.x)), tz = int(std::floor(b.y));
  const glm::vec2 d = b - a;
  const int sx = d.x > 0 ? 1 : -1, sz = d.y > 0 ? 1 : -1;
  const float stepX = d.x != 0 ? 1 / std::abs(d.x) : 1e30f, stepZ = d.y != 0 ? 1 / std::abs(d.y) : 1e30f;
  float nextX = d.x != 0 ? (d.x > 0 ? x + 1 - a.x : a.x - x) * stepX : 1e30f;
  float nextZ = d.y != 0 ? (d.y > 0 ? z + 1 - a.y : a.y - z) * stepZ : 1e30f;
  int limit = std::abs(tx - x) + std::abs(tz - z) + 2;
  while ((x != tx || z != tz) && limit-- > 0) {
    if (x != tx && z != tz && std::abs(nextX - nextZ) < 1e-4f) { // through a corner: both ways round must be open
      node = Diagonal(node, sx, sz);
      x += sx, z += sz, nextX += stepX, nextZ += stepZ;
    } else if (z == tz || (x != tx && nextX < nextZ)) {
      node = nodes_[node].next[sx > 0 ? 0 : 2];
      x += sx, nextX += stepX;
    } else {
      node = nodes_[node].next[sz > 0 ? 1 : 3];
      z += sz, nextZ += stepZ;
    }
    if (node < 0 || nodes_[node].blocked) return false;
  }
  if (end) *end = node;
  return x == tx && z == tz;
}

bool NavMesh::SegmentClear(const glm::vec3& a, const glm::vec3& b) const {
  const int from = NodeAt(a, 1.f);
  if (from < 0 || nodes_[from].blocked) return false;
  const auto cell = [&](const glm::vec3& p) { return glm::vec2((p.x - origin_.x), (p.z - origin_.z)) / settings_.cellSize; };
  return Walk(from, cell(a), cell(b), nullptr);
}

bool NavMesh::FindPath(const glm::vec3& from, const glm::vec3& to, std::vector<glm::vec3>& path) const {
  path.clear();
  const int start = NearestNode(from, std::max(1.f, settings_.agentRadius * 2.5f));
  if (start < 0) return false;
  // The goal may be inside something that stands on the floor (a character, a lever): the nearest cell the start is
  // connected to stands for it. So a goal on another island fails at once, without a search.
  const float reach = std::max(1.5f, settings_.agentRadius * 4.f);
  const int goal = NearestNode(to, reach, dirty_ ? -1 : region_[start]);
  if (goal < 0) return false;

  // A* over the cells; scratch arrays per thread (paths are found on job workers)
  struct Scratch {
    std::vector<float> cost;
    std::vector<int32_t> parent;
    std::vector<uint32_t> stamp;
    uint32_t generation = 0;
  };
  thread_local Scratch s;
  if (s.stamp.size() < nodes_.size()) {
    s.cost.resize(nodes_.size());
    s.parent.resize(nodes_.size());
    s.stamp.resize(nodes_.size(), 0);
  }
  if (++s.generation == 0) {
    std::fill(s.stamp.begin(), s.stamp.end(), 0);
    s.generation = 1;
  }
  const auto heuristic = [&](int n) {
    const int dx = std::abs(nodes_[n].x - nodes_[goal].x), dz = std::abs(nodes_[n].z - nodes_[goal].z);
    return (std::max(dx, dz) + 0.41421f * std::min(dx, dz)) * 1.001f;
  };
  using Item = std::pair<float, int32_t>;
  std::priority_queue<Item, std::vector<Item>, std::greater<Item>> open;
  s.cost[start] = 0;
  s.parent[start] = -1;
  s.stamp[start] = s.generation;
  open.push({heuristic(start), start});
  bool found = false;
  while (!open.empty()) {
    const auto [f, i] = open.top();
    open.pop();
    if (i == goal) {
      found = true;
      break;
    }
    if (f > s.cost[i] + heuristic(i) + 1e-3f) continue;
    const auto visit = [&](int32_t j, float step) {
      if (j < 0 || nodes_[j].blocked) return;
      const float c = s.cost[i] + step;
      if (s.stamp[j] == s.generation && s.cost[j] <= c) return;
      s.stamp[j] = s.generation;
      s.cost[j] = c;
      s.parent[j] = i;
      open.push({c + heuristic(j), j});
    };
    for (int k = 0; k < 4; ++k) visit(nodes_[i].next[k], 1.f);
    for (int dx : {-1, 1})
      for (int dz : {-1, 1}) visit(Diagonal(i, dx, dz), 1.41421f);
  }
  if (!found) return false;
  std::vector<int32_t> cells;
  for (int32_t i = goal; i >= 0; i = s.parent[i]) cells.push_back(i);
  std::reverse(cells.begin(), cells.end());

  // the exact ends when they lie in the end cells, else the cell centres
  const auto exact = [&](const glm::vec3& p, int node) {
    return NodeAt(p, settings_.stepHeight + 0.1f) == node ? glm::vec3(p.x, nodes_[node].y, p.z) : Center(node);
  };
  const glm::vec3 first = exact(from, start), last = exact(to, goal);
  const auto point = [&](size_t k) { return k == 0 ? first : k + 1 == cells.size() ? last : Center(cells[k]); };
  const auto cell = [&](const glm::vec3& p) { return glm::vec2((p.x - origin_.x), (p.z - origin_.z)) / settings_.cellSize; };
  const auto sees = [&](size_t a, size_t b) {
    int end = -1;
    return Walk(cells[a], cell(point(a)), cell(point(b)), &end) && end == cells[b];
  };
  // string pulling: from each corner the farthest cell in straight reach (probe in doubling steps, then halve)
  path.push_back(first);
  const size_t end = cells.size() - 1;
  for (size_t anchor = 0; anchor < end;) {
    size_t good = anchor + 1, bad = 0;
    for (size_t jump = 2; good < end; jump *= 2) {
      const size_t j = std::min(anchor + jump, end);
      if (j == good) continue;
      if (!sees(anchor, j)) {
        bad = j;
        break;
      }
      good = j;
    }
    while (bad > good + 1) {
      const size_t mid = (good + bad) / 2;
      if (sees(anchor, mid)) good = mid;
      else bad = mid;
    }
    path.push_back(point(good));
    anchor = good;
  }
  if (end == 0) path.push_back(last);
  return true;
}

void NavMesh::Mark(Placed& p) {
  const Obstacle& o = p.shape;
  const float cs = settings_.cellSize, r = settings_.agentRadius;
  const float c = std::cos(glm::radians(o.yaw)), s = std::sin(glm::radians(o.yaw));
  const float ex = o.cylinder ? o.halfExtents.x : std::abs(c) * o.halfExtents.x + std::abs(s) * o.halfExtents.z;
  const float ez = o.cylinder ? o.halfExtents.x : std::abs(s) * o.halfExtents.x + std::abs(c) * o.halfExtents.z;
  const int x0 = std::max(int(std::floor((o.center.x - ex - r - origin_.x) / cs)), 0);
  const int x1 = std::min(int(std::floor((o.center.x + ex + r - origin_.x) / cs)), nx_ - 1);
  const int z0 = std::max(int(std::floor((o.center.z - ez - r - origin_.z) / cs)), 0);
  const int z1 = std::min(int(std::floor((o.center.z + ez + r - origin_.z) / cs)), nz_ - 1);
  const float bottom = o.center.y - o.halfExtents.y, top = o.center.y + o.halfExtents.y;
  p.cells.clear();
  for (int z = z0; z <= z1; ++z)
    for (int x = x0; x <= x1; ++x) {
      const float dx = origin_.x + (x + 0.5f) * cs - o.center.x, dz = origin_.z + (z + 0.5f) * cs - o.center.z;
      float away; // from the cell centre to the obstacle's footprint
      if (o.cylinder) away = std::sqrt(dx * dx + dz * dz) - o.halfExtents.x;
      else {
        const float lx = std::abs(c * dx - s * dz) - o.halfExtents.x, lz = std::abs(s * dx + c * dz) - o.halfExtents.z;
        away = std::sqrt(std::max(lx, 0.f) * std::max(lx, 0.f) + std::max(lz, 0.f) * std::max(lz, 0.f));
      }
      if (away > r - cs * 0.25f) continue;
      const size_t col = size_t(z) * nx_ + x;
      for (uint32_t i = columns_[col]; i < columns_[col + 1]; ++i)
        if (bottom < nodes_[i].y + settings_.agentHeight && top > nodes_[i].y + 0.05f) p.cells.push_back(i);
    }
}

int NavMesh::AddObstacle(const Obstacle& o) {
  const int id = nextObstacle_++;
  Placed& p = obstacles_[id];
  p.shape = o;
  if (!nodes_.empty()) Mark(p);
  for (uint32_t i : p.cells) ++nodes_[i].blocked;
  if (!p.cells.empty()) ++revision_, dirty_ = true;
  return id;
}

void NavMesh::MoveObstacle(int id, const Obstacle& o) {
  const auto it = obstacles_.find(id);
  if (it == obstacles_.end()) return;
  Placed next;
  next.shape = o;
  if (!nodes_.empty()) Mark(next);
  const bool same = next.cells == it->second.cells;
  if (!same) {
    for (uint32_t i : it->second.cells) --nodes_[i].blocked;
    for (uint32_t i : next.cells) ++nodes_[i].blocked;
    ++revision_, dirty_ = true;
  }
  it->second = std::move(next);
}

void NavMesh::RemoveObstacle(int id) {
  const auto it = obstacles_.find(id);
  if (it == obstacles_.end()) return;
  for (uint32_t i : it->second.cells) --nodes_[i].blocked;
  if (!it->second.cells.empty()) ++revision_, dirty_ = true;
  obstacles_.erase(it);
}

std::vector<NavMesh::Quad> NavMesh::Quads() const {
  std::vector<Quad> out;
  std::vector<uint8_t> done(nodes_.size(), 0);
  const float cs = settings_.cellSize;
  for (size_t i = 0; i < nodes_.size(); ++i) {
    if (done[i]) continue;
    const bool blocked = nodes_[i].blocked != 0;
    const auto fits = [&](int32_t j) {
      return j >= 0 && !done[j] && (nodes_[j].blocked != 0) == blocked && std::abs(nodes_[j].y - nodes_[i].y) < 0.05f;
    };
    std::vector<int32_t> row{int32_t(i)};
    done[i] = 1;
    while (fits(nodes_[row.back()].next[0])) {
      row.push_back(nodes_[row.back()].next[0]);
      done[row.back()] = 1;
    }
    int depth = 1;
    std::vector<int32_t> below(row.size());
    std::vector<int32_t> current = row;
    for (;;) {
      bool all = true;
      for (size_t k = 0; k < current.size() && all; ++k) {
        below[k] = nodes_[current[k]].next[1];
        all = fits(below[k]);
      }
      if (!all) break;
      for (int32_t j : below) done[j] = 1;
      current = below;
      ++depth;
    }
    const float x0 = origin_.x + nodes_[i].x * cs, z0 = origin_.z + nodes_[i].z * cs, y = nodes_[i].y;
    const float x1 = x0 + row.size() * cs, z1 = z0 + depth * cs;
    out.push_back({{{x0, y, z0}, {x1, y, z0}, {x1, y, z1}, {x0, y, z1}}, blocked});
  }
  return out;
}

} // namespace bdg::nav

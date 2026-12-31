#include "Anim/Morph.h"
#include <algorithm>
#include <cmath>

namespace bdg {
size_t ApplyMorph(const std::vector<Vertex3D>& base, const std::vector<MorphTarget>& targets, const std::vector<float>& weights, std::vector<Vertex3D>& out) {
  out = base;
  size_t moved = 0;
  bool normals = false;
  for (const MorphTarget& t : targets) {
    const float w = (size_t)t.index < weights.size() ? weights[(size_t)t.index] : 0.f;
    if (std::fabs(w) < 1e-5f || t.dPos.size() != base.size()) continue;
    ++moved;
    for (size_t v = 0; v < out.size(); ++v) {
      out[v].px += t.dPos[v].x * w;
      out[v].py += t.dPos[v].y * w;
      out[v].pz += t.dPos[v].z * w;
    }
    if (t.dNormal.size() == base.size()) {
      normals = true;
      for (size_t v = 0; v < out.size(); ++v) {
        out[v].nx += t.dNormal[v].x * w;
        out[v].ny += t.dNormal[v].y * w;
        out[v].nz += t.dNormal[v].z * w;
      }
    }
  }
  if (normals)
    for (Vertex3D& v : out) {
      const float len = std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz);
      if (len > 1e-6f) { v.nx /= len; v.ny /= len; v.nz /= len; }
      else { v.nx = 0; v.ny = 1; v.nz = 0; }
    }
  return moved;
}

bool SyncMorphNames(MorphTargets& comp, const std::vector<std::string>& names, const std::vector<float>& rest) {
  if (comp.names == names && comp.values.size() == names.size()) return false;
  std::vector<float> values(names.size(), 0.f);
  for (size_t i = 0; i < names.size(); ++i) {
    const auto it = std::find(comp.names.begin(), comp.names.end(), names[i]);
    const size_t at = (size_t)(it - comp.names.begin());
    values[i] = it != comp.names.end() && at < comp.values.size() ? comp.values[at] : i < rest.size() ? rest[i] : 0.f;
  }
  comp.names = names;
  comp.values = std::move(values);
  return true;
}

std::vector<float> MorphWeightsFor(const MorphTargets* comp, const std::vector<std::string>& names, const std::vector<float>& rest) {
  std::vector<float> w(names.size(), 0.f);
  for (size_t i = 0; i < names.size() && i < rest.size(); ++i) w[i] = rest[i];
  if (comp)
    for (size_t i = 0; i < comp->names.size() && i < comp->values.size(); ++i) {
      const auto it = std::find(names.begin(), names.end(), comp->names[i]);
      if (it != names.end()) w[(size_t)(it - names.begin())] = comp->values[i];
    }
  return w;
}
} // namespace bdg

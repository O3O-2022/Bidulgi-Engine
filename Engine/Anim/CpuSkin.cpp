#include "Anim/CpuSkin.h"
#include <algorithm>
#include <cmath>

namespace bdg {
void SkinVerticesCpu(const std::vector<Vertex3D>& bind, const std::vector<SkinVertex>& skin, const std::vector<glm::mat4>& joints, std::vector<Vertex3D>& out) {
  out.resize(bind.size());
  const size_t n = std::min(bind.size(), skin.size());
  const size_t jc = joints.size();
  if (!jc) {
    out = bind;
    return;
  }
  for (size_t i = 0; i < n; ++i) {
    const SkinVertex& sv = skin[i];
    float a[12] = {}; // the blended matrix, three rows of four columns (the last row of a skin matrix is 0 0 0 1)
    for (int k = 0; k < 4; ++k) {
      const float w = sv.weight[k];
      if (w <= 0.f) continue;
      const glm::mat4& j = joints[std::min<size_t>(sv.joint[k], jc - 1)];
      for (int c = 0; c < 4; ++c) {
        a[c * 3 + 0] += j[c][0] * w;
        a[c * 3 + 1] += j[c][1] * w;
        a[c * 3 + 2] += j[c][2] * w;
      }
    }
    const Vertex3D& v = bind[i];
    Vertex3D& o = out[i];
    o = v; // uv, the tangent sign and the lightmap coordinates stay
    o.px = a[0] * v.px + a[3] * v.py + a[6] * v.pz + a[9];
    o.py = a[1] * v.px + a[4] * v.py + a[7] * v.pz + a[10];
    o.pz = a[2] * v.px + a[5] * v.py + a[8] * v.pz + a[11];
    float nx = a[0] * v.nx + a[3] * v.ny + a[6] * v.nz, ny = a[1] * v.nx + a[4] * v.ny + a[7] * v.nz, nz = a[2] * v.nx + a[5] * v.ny + a[8] * v.nz;
    float len = nx * nx + ny * ny + nz * nz;
    if (len > 0.f) {
      len = 1.f / std::sqrt(len);
      o.nx = nx * len; o.ny = ny * len; o.nz = nz * len;
    } else {
      o.nx = 0.f; o.ny = 1.f; o.nz = 0.f;
    }
    const float tx = a[0] * v.tx + a[3] * v.ty + a[6] * v.tz, ty = a[1] * v.tx + a[4] * v.ty + a[7] * v.tz, tz = a[2] * v.tx + a[5] * v.ty + a[8] * v.tz;
    len = tx * tx + ty * ty + tz * tz;
    if (len > 0.f) {
      len = 1.f / std::sqrt(len);
      o.tx = tx * len; o.ty = ty * len; o.tz = tz * len;
    } else {
      o.tx = tx; o.ty = ty; o.tz = tz;
    }
  }
}
} // namespace bdg

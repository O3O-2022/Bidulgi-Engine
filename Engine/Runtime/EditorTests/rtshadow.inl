// GFX-13 sun shadows by ray (BDG_RTSHADOW_TEST=1, --frames 12). Own renderer (Stage of rtreflect.inl), the "Shadow" view (the
// visibility of the sun as grey), compared with many rays per pixel toward the sun's disc through the same triangles:
//   sharp    a box on the floor and a slab high above it, a small sun: the whole picture agrees
//   soft     a wide sun: the slab's shadow gets a penumbra that agrees too
//   skinned  a skinned box (its vertices exist on the GPU only) casts the shadow of the plain box, and follows its joint
//   leaf     an alpha-masked sheet casts the shadow of its solid half only
//   ghost    a box that jumps leaves little of its old shadow eight frames later
// Without a ray tracing GPU the setting must leave the picture alone ("unsupported").
namespace edtest_rtshadow {
using namespace edtest_rtreflect;
struct Out {
  int ran = 0, sharp = 0, soft = 0, skinned = 0, leaf = 0, ghost = 0, unsupported = 0, same = 0, width = 0, fence = 0;
  double wider = -1, fenceErr = -1, fenceSeen = -1;
  double err[2] = {}, edge[2] = {}, skin = -1, leafErr = -1, left = -1;
  int edgeN[2] = {};
};
Out out;

float Grey(const std::vector<uint8_t>& px, int x, int y) { return px[At(x, y)] / 255.f; }
// Mean error over the surface pixels against the traced visibility; `edge`: over the pixels in half shadow.
void Compare(const Stage& s, const std::vector<bdg::DrawItem3D>& casters, const std::vector<uint8_t>& px, float sunDeg, int onlyItem, double& err, double& edge, int& edgeN, int* halfGot = nullptr) {
  bdg::PathReference ref;
  ref.Build(casters);
  const glm::mat4 inv = glm::inverse(s.ViewProj());
  const glm::vec3 L = glm::normalize(s.light.toLight), a = glm::normalize(glm::cross(L, glm::vec3(0, 1, 0))), b = glm::cross(L, a);
  const size_t first = casters[(size_t)onlyItem].mesh->source->indices.size() / 3; // item 0 is the floor: its triangles come first
  const float r = std::tan(glm::radians(sunDeg));
  double sum = 0, sumEdge = 0;
  int n = 0;
  edgeN = 0;
  for (int y = 3; y < kH - 3; y += 4)
    for (int x = 3; x < kW - 3; x += 4) {
      const glm::vec2 ndc = glm::vec2((x + 0.5f) / kW, 1.f - (y + 0.5f) / kH) * 2.f - 1.f;
      const glm::vec4 farP = inv * glm::vec4(ndc, 1.f, 1.f);
      const glm::vec3 d = glm::normalize(glm::vec3(farP) / farP.w - s.cam.position);
      bdg::RayHit h;
      if (!ref.scene.Intersect(s.cam.position, d, 1e30f, h) || h.tri >= first) continue; // the floor only: what a box's own side shows is settled by N.L
      const glm::vec3 p = s.cam.position + d * h.t + glm::vec3(0, 0.002f, 0);
      int seen = 0;
      const int samples = 128;
      for (int k = 0; k < samples; ++k) {
        const float u1 = (k + 0.5f) / samples, phi = 6.2831853f * glm::fract(k * 0.618034f), rr = std::sqrt(u1) * r;
        const glm::vec3 dir = glm::normalize(L + a * (rr * std::cos(phi)) + b * (rr * std::sin(phi)));
        seen += !ref.scene.Occluded(p, dir, 1e30f);
      }
      const float want = seen / (float)samples, got = Grey(px, x, y);
      sum += std::fabs(got - want);
      ++n;
      if (want > 0.1f && want < 0.9f) sumEdge += std::fabs(got - want), ++edgeN;
      if (halfGot && got > 0.1f && got < 0.9f) ++*halfGot;
    }
  err = n ? sum / n : -1;
  edge = edgeN ? sumEdge / edgeN : 0;
}

void Run(bdg::RHI& rhi) {
  Stage s(rhi);
  const auto* box = s.Mesh(bdg::MakeBox(1, 1, 1));
  s.Add(box, {0, -0.1f, 0}, {30, 0.2f, 30}, {0.8f, 0.8f, 0.8f, 1}, 0.9f, 0.f); // 0: floor
  s.Add(box, {-1.5f, 0.5f, -3.f}, {1, 1, 1}, {0.6f, 0.3f, 0.2f, 1}, 0.8f, 0.f); // 1: a box on it
  s.Add(box, {1.5f, 2.5f, -4.f}, {1.5f, 0.1f, 1.5f}, {0.2f, 0.5f, 0.6f, 1}, 0.8f, 0.f); // 2: a slab high above
  s.light.toLight = glm::normalize(glm::vec3(0.35f, 1.f, 0.25f));
  s.cam.fovY = 45;
  s.cam.position = {0, 5.f, 2.f};
  s.cam.target = {0, 0, -3.5f};
  s.q.rtShadow = 0;
  const std::vector<uint8_t> off = s.Shot(3, bdg::DebugView::Shadow);
  s.q.rtShadow = 1;
  s.q.rtSunSize = 0.3f;
  const std::vector<uint8_t> sharp = s.Shot(24, bdg::DebugView::Shadow);
  if (!s.r.Stats().rtShadow) {
    out.unsupported = 1;
    out.same = sharp == off;
    out.ran = 1;
    return;
  }
  Save(sharp, "shadow-sharp");
  Save(off, "shadow-map");
  Compare(s, s.items, sharp, 0.3f, 0, out.err[0], out.edge[0], out.edgeN[0]);
  out.sharp = out.err[0] >= 0 && out.err[0] < 0.02;
  s.q.rtSunSize = 4.f;
  const std::vector<uint8_t> soft = s.Shot(48, bdg::DebugView::Shadow);
  Save(soft, "shadow-soft");
  int halfGot = 0;
  Compare(s, s.items, soft, 4.f, 0, out.err[1], out.edge[1], out.edgeN[1], &halfGot);
  out.wider = out.edgeN[1] ? halfGot / (double)out.edgeN[1] : -1; // the penumbra's width against the reference's
  out.width = out.wider > 0.5 && out.wider <= 1.3;
  out.soft = out.err[1] >= 0 && out.err[1] < 0.03 && out.edgeN[1] > 100 && out.edge[1] < 0.12;
  // a jumping box: what is left of its old shadow
  s.q.rtSunSize = 0.5f;
  const std::vector<uint8_t> before = s.Shot(24, bdg::DebugView::Shadow);
  const glm::mat4 home = s.items[1].model;
  s.items[1].model = glm::translate(glm::mat4(1), glm::vec3(0.5f, 0, 0)) * home;
  const std::vector<uint8_t> after = s.Shot(8, bdg::DebugView::Shadow), settled = s.Shot(32, bdg::DebugView::Shadow);
  out.left = Left(before, after, settled);
  out.ghost = out.left >= 0 && out.left < 0.25;
  s.items[1].model = home;
  // skinned
  {
    const std::vector<uint8_t> plain = s.Shot(32, bdg::DebugView::Shadow);
    const bdg::MeshData data = bdg::MakeBox(1, 1, 1);
    bdg::Renderer3D::SkinSource source = s.r.CreateSkinSource(data, std::vector<bdg::SkinVertex>(data.vertices.size()));
    bdg::Mesh3D target = s.r.CreateSkinTarget(data);
    bdg::BufferHandle joints = rhi.CreateBuffer(bdg::BufferUsage::Storage, &home, sizeof(home), true);
    s.r.Skin(source, joints, target);
    s.r.SkinBarrier();
    const bdg::DrawItem3D keep = s.items[1];
    s.items[1].mesh = &target;
    s.items[1].model = glm::mat4(1.f);
    const std::vector<uint8_t> skinned = s.Shot(32, bdg::DebugView::Shadow);
    Save(skinned, "shadow-skinned");
    out.skin = MeanDiff(plain, skinned, 0, 0, kW, kH);
    const glm::mat4 moved = glm::translate(glm::mat4(1), glm::vec3(1.f, 0, 0)) * home;
    rhi.UpdateBuffer(joints, &moved, sizeof(moved));
    s.r.Skin(source, joints, target);
    s.r.SkinBarrier();
    const std::vector<uint8_t> followed = s.Shot(32, bdg::DebugView::Shadow);
    out.skinned = out.skin < 0.002 && MeanDiff(skinned, followed, 0, 0, kW, kH) > 0.002;
    s.items[1] = keep;
    rhi.DestroyBuffer(joints);
    s.r.DestroyMesh(target);
    s.r.DestroySkinSource(source);
  }
  // a fence: bars 4 cm thick, 0.6 m above the floor, cast thin shadows that must stay
  {
    std::vector<bdg::DrawItem3D> keep = s.items;
    for (int k = 0; k < 8; ++k) s.Add(box, {-2.f + 0.45f * k, 0.6f, -2.2f}, {0.04f, 0.04f, 2.f}, {0.3f, 0.3f, 0.3f, 1}, 0.8f, 0.f);
    s.q.rtSunSize = 0.265f;
    const std::vector<uint8_t> bars = s.Shot(40, bdg::DebugView::Shadow);
    Save(bars, "shadow-fence");
    // the pixels the reference says the bars darken: compare there
    bdg::PathReference with, without;
    with.Build(s.items);
    without.Build(keep);
    const glm::mat4 inv = glm::inverse(s.ViewProj());
    const glm::vec3 L = glm::normalize(s.light.toLight);
    double sum = 0, seen = 0;
    int n = 0;
    for (int y = 1; y < kH - 1; ++y)
      for (int x = 1; x < kW - 1; ++x) {
        const glm::vec2 ndc = glm::vec2((x + 0.5f) / kW, 1.f - (y + 0.5f) / kH) * 2.f - 1.f;
        const glm::vec4 farP = inv * glm::vec4(ndc, 1.f, 1.f);
        const glm::vec3 d = glm::normalize(glm::vec3(farP) / farP.w - s.cam.position);
        bdg::RayHit h;
        if (!with.scene.Intersect(s.cam.position, d, 1e30f, h) || h.tri >= 12) continue; // the floor
        const glm::vec3 p = s.cam.position + d * h.t + glm::vec3(0, 0.002f, 0);
        if (!with.scene.Occluded(p, L, 1e30f) || without.scene.Occluded(p, L, 1e30f)) continue; // shadow of a bar alone
        const float got = Grey(bars, x, y);
        sum += got, seen += got < 0.5f, ++n;
      }
    out.fenceErr = n ? sum / n : -1;  // how lit the engine leaves what the bars shadow
    out.fenceSeen = n ? seen / n : -1; // ... and the share of it that is more dark than light
    out.fence = n > 200 && out.fenceErr < 0.35 && out.fenceSeen > 0.7;
    s.items = keep;
  }
  // an alpha-masked sheet: the left half of its picture is see-through
  {
    std::vector<uint8_t> texels(64 * 64 * 4, 255);
    for (int y = 0; y < 64; ++y)
      for (int x = 0; x < 32; ++x) texels[(y * 64 + x) * 4 + 3] = 0;
    bdg::TextureDesc td;
    td.w = td.h = 64;
    td.format = bdg::TextureFormat::SRGBA8;
    bdg::TextureHandle leaf = rhi.CreateTexture(td, texels.data());
    bdg::MeshData sheet; // 2 x 2 in the x-z plane, facing up, u along x
    const float xz[4][2] = {{-1, -1}, {-1, 1}, {1, 1}, {1, -1}};
    for (const auto& c : xz) sheet.vertices.push_back({c[0], 0, c[1], 0, 1, 0, (c[0] + 1) * 0.5f, (c[1] + 1) * 0.5f});
    sheet.indices = {0, 1, 2, 0, 2, 3};
    s.Add(s.Mesh(sheet), {0.f, 1.5f, -2.f}, {1, 1, 1}, {0.3f, 0.6f, 0.2f, 1}, 0.8f, 0.f);
    s.items.back().material.baseMap = leaf;
    s.items.back().material.alpha = bdg::Material3D::Alpha::Mask;
    s.items.back().material.doubleSided = true;
    s.q.rtSunSize = 0.3f;
    const std::vector<uint8_t> masked = s.Shot(24, bdg::DebugView::Shadow);
    Save(masked, "shadow-leaf");
    std::vector<bdg::DrawItem3D> solid = s.items; // the same, with only the solid half there
    bdg::MeshData half = sheet;
    for (bdg::Vertex3D& v : half.vertices) v.px = v.px < 0 ? 0.f : v.px;
    solid.back().mesh = s.Mesh(half);
    double edge = 0;
    int edgeN = 0;
    Compare(s, solid, masked, 0.3f, 0, out.leafErr, edge, edgeN);
    out.leaf = out.leafErr >= 0 && out.leafErr < 0.03;
    s.items.pop_back();
    rhi.DestroyTexture(leaf);
  }
  out.ran = 1;
}
} // namespace edtest_rtshadow

void InjectRtShadowTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_rtshadow::Run(e->rhi);
}
void ReportRtShadowTest(bdg_engine*) {
  const auto& o = edtest_rtshadow::out;
  if (o.unsupported) {
    bdg::LogInfo("rtshadow test: unsupported same={} ran={}", o.same, o.ran);
    return;
  }
  bdg::LogInfo("rtshadow test: ran={} sharp={} soft={} skinned={} leaf={} ghost={} width={} fence={}", o.ran, o.sharp, o.soft, o.skinned, o.leaf, o.ghost, o.width, o.fence);
  bdg::LogInfo("rtshadow test: penumbra width against the reference {:.2f}; under thin bars the floor is left {:.2f} lit, {:.2f} of it dark", o.wider, o.fenceErr, o.fenceSeen);
  bdg::LogInfo("rtshadow test: visibility error against 128 rays: small sun {:.4f} (half shadow {:.3f}, {} px), wide sun {:.4f} (half shadow {:.3f}, {} px), leaf {:.4f}; skinned against plain {:.5f}; old shadow left after a jump {:.2f}",
               o.err[0], o.edge[0], o.edgeN[0], o.err[1], o.edge[1], o.edgeN[1], o.leafErr, o.skin, o.left);
}
BDG_EDITOR_TEST("BDG_RTSHADOW_TEST", InjectRtShadowTest, ReportRtShadowTest)

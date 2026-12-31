#include "AI/NavView.h"
#include "AI/NavComponents.h"
#include "Debug/DebugDraw.h"
#include "Runtime/EditorModel.h"

namespace bdg {

int NavView::Draw(Batch2D& b, UIContext* ui, const Camera3D& camera, int pw, int ph, float x, float y, float w, float h, const EditorModel& model) {
  Scene& scene = const_cast<Scene&>(model.scene); // reading only
  const NavSurface* surface = NavWorld::Surface(scene);
  quads_ = 0;
  const NavWorld* world = model.playing ? NavWorld::Current() : nullptr;
  const bool mesh = surface && surface->showMesh, paths = world && (!surface || surface->showPaths);
  if (!mesh && !paths) return 0;
  if (mesh && !model.playing) {
    const auto now = std::chrono::steady_clock::now();
    // after an edit, at most a few times a second (a gizmo drag edits every frame)
    if ((model.bus.Revision() != revision_ || scene.ObjectCount() != objects_) && now - baked_ > std::chrono::milliseconds(300)) {
      revision_ = model.bus.Revision();
      objects_ = scene.ObjectCount();
      preview_.Bake(scene, model.assets);
      baked_ = now;
    }
    world = &preview_;
  }
  if (!world) return 0;
  DebugDraw lines;
  if (mesh && world->Baked()) {
    const std::vector<nav::NavMesh::Quad> quads = world->Mesh().Quads();
    quads_ = quads.size();
    const glm::vec3 lift(0, 0.03f, 0);
    for (const nav::NavMesh::Quad& q : quads) {
      const Color color = q.blocked ? Color{0.95f, 0.35f, 0.3f, 0.8f} : Color{0.25f, 0.8f, 0.95f, 0.55f};
      for (int i = 0; i < 4; ++i) lines.Line(q.p[i] + lift, q.p[(i + 1) % 4] + lift, color);
    }
  }
  if (paths)
    for (const std::vector<glm::vec3>& p : world->Paths())
      for (size_t i = 1; i < p.size(); ++i) lines.Line(p[i - 1] + glm::vec3(0, 0.1f, 0), p[i] + glm::vec3(0, 0.1f, 0), {1, 0.85f, 0.2f, 1});
  return lines.Draw(b, ui, camera, pw, ph, x, y, w, h);
}

} // namespace bdg

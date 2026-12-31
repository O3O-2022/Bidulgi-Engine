#include "Runtime/UIViews.h"
#include "Runtime/SceneView.h"
#include "UI/UI.h"

namespace bdg {
UIViews::UIViews() = default;
UIViews::~UIViews() = default;

void UIViews::Render(GameUI& ui, RHI& rhi, Renderer3D& renderer, MaterialLibrary* materials, EditorModel& model, const AssetDatabase* assets,
                     const SceneView& main) {
  ui.cameraPictures.clear();
  for (const GameUI::CameraView& v : ui.CameraViews()) {
    auto& view = views_[v.camera];
    if (!view) {
      view = std::make_unique<SceneView>();
      if (!view->Init(rhi, renderer)) {
        view.reset();
        continue;
      }
      view->SetMaterials(materials);
      view->viewCamera = v.camera;
    }
    view->quality = main.quality;
    view->waterTime = main.waterTime;
    Widget area;
    area.w = (float)v.w;
    area.h = (float)v.h;
    view->RenderGame(model, assets, area, 1.f);
    ui.cameraPictures[v.camera] = view->GameColor();
  }
}

void UIViews::Shutdown() {
  for (auto& [name, view] : views_)
    if (view) view->Shutdown();
  views_.clear();
}
} // namespace bdg

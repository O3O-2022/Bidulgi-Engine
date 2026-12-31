#pragma once
// The pictures of the game UI's View3D elements (GUI-6): one extra SceneView a camera, rendered before the UI is drawn.
#include "GameUI/GameUI.h"
#include <map>
#include <memory>
#include <string>

namespace bdg {
class AssetDatabase;
class EditorModel;
class MaterialLibrary;
class Renderer3D;
class SceneView;

class UIViews {
public:
  UIViews();
  ~UIViews();
  // Renders what `ui` asks for (its last layout) and hands the pictures to it. `quality`: the main view's.
  void Render(GameUI& ui, RHI& rhi, Renderer3D& renderer, MaterialLibrary* materials, EditorModel& model, const AssetDatabase* assets,
              const SceneView& main);
  void Shutdown();

private:
  std::map<std::string, std::unique_ptr<SceneView>> views_;
};
} // namespace bdg

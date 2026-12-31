#pragma once
// Game UI styles (GUI-3): one .uistyle text file that many elements share (UILook.style, or an ancestor's). Sections are
// "*" (every element), a kind ("Button", "ProgressBar", ...) or a class name (UILook.styleClass), later ones winning:
//
//   { "*":      { "UILook": { "textShadowColor": [0,0,0,0.5] } },
//     "Button": { "UIElement": { "color": [0.2,0.4,0.9,1] }, "UIMotion": { "hoverScale": 1.05 } },
//     "title":  { "UIElement": { "fontSize": 72 } } }
//
// A value the element changed itself (anything but the default) stays. Three styles are built in: "clean", "action",
// "pixel"; a project file of the same path wins. Files are read again when they change.
#include "GameUI/GameUIComponents.h"
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace bdg {

class UIStyles {
public:
  UIStyles();
  ~UIStyles();
  // Writes the style's values into the element's copies where they are still the default. `look` and `motion` may
  // start as plain defaults. Returns which of them took something (1 element, 2 look, 4 motion).
  int Apply(const std::string& style, const std::string& styleClass, const std::string& assetsDir, UIElement& e, UILook& look,
            UIMotion& motion);
  static const char* BuiltIn(const std::string& name); // the text of "clean" / "action" / "pixel", or nullptr
  // The project's Assets folder as the last view drew with it (UI.Close looks its styles up there).
  static void SetAssetsDir(const std::string& dir);
  static const std::string& AssetsDir();
  int Loads() const { return loads_; }                 // files parsed so far (tests: hot reload)

private:
  struct Sheet;
  Sheet* Find(const std::string& style, const std::string& assetsDir);
  std::map<std::string, std::unique_ptr<Sheet>> sheets_;
  int loads_ = 0;
};

} // namespace bdg

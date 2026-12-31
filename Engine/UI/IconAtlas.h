#pragma once
// Editor icons: the PNGs in Assets/Icons (made by tools/make_icons.py with PhotoCraft) packed into one texture at
// start-up. Batch2D samples it through its own slot, so icons never split the UI's single draw call.
#include "RHI/RHI.h"
#include <array>
#include <filesystem>
#include <string>
#include <unordered_map>
#include <vector>

namespace bdg {

struct IconAtlas {
  TextureHandle texture;
  int32_t w = 0, h = 0;
  // file stem -> u0, v0, u1, v1 of each size's own drawing, small to large (kIconSizes); a missing size has u1 = 0
  static constexpr int kSizes[4] = {16, 24, 32, 64};
  std::unordered_map<std::string, std::array<std::array<float, 4>, 4>> uv;
  // The drawing for an icon `pixels` wide on screen: the nearest size when one is within 15 % (then it is drawn
  // unscaled, `exact` = its size), else the next larger one scaled down (`exact` = 0). nullptr: no such icon.
  const std::array<float, 4>* Pick(const std::string& name, float pixels, int& exact) const;
};

// Every 64 x 64 *.png in `dir` and its small drawings in dir/16, dir/24 and dir/32 (optional), with 4 px of padding,
// colours spread into transparent pixels so mipmaps keep clean edges. false (with a reason) when the folder has no icons.
bool BuildIconAtlas(RHI& rhi, const std::filesystem::path& dir, IconAtlas& out, std::string* error = nullptr);

// The icon for a file or folder name (by extension; "" for a name without one = folder). Empty: no icon for it.
const char* FileIconName(const std::string& name);
// The icon for a component by its type or display name ("MeshRenderer", "Mesh Renderer"); "comp-component" when there is
// no own one (a script component: the caller shows its language).
const char* ComponentIconName(const std::string& name);
// The icon that tells best what an object is, from its component types ("obj-object" when only a Transform; "obj-group"
// for one that only holds others).
const char* ObjectIconName(const std::vector<std::string>& componentTypes, bool hasChildren);
// The icon of a dock panel by its id ("hierarchy", "anim.graph"); nullptr for an unknown one.
const char* PanelIconName(const std::string& panelId);

} // namespace bdg

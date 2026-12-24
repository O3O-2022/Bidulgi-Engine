#pragma once
// A layered view of folders: which file wins when several layers have the same path (packages now, mods later).
//
//   LayeredFs fs;
//   fs.Mount({"game", "C:/Game/Assets", "", false});                       // the base
//   fs.Mount({"com.studio.ui", "C:/Game/Assets/Packages/com.studio.ui", "Packages/com.studio.ui", true});
//   fs.Mount({"BetterTrees", "C:/Game/Mods/BetterTrees", "", true});        // MOD-2: shadows the game's own files
//   fs.Resolve("Trees/Oak.prefab")  -> the mod's file (the last layer that has it wins)
//   fs.Writable("Packages/com.studio.ui/Button.prefab") -> false (read-only layer; embed the package to edit it)
//
// A layer is a folder shown at a mount point ("" = the root of the view). Later layers are above earlier ones. A
// path is answered by the topmost layer whose mount covers it and that has the file. List() is the merged listing,
// each path once, with the layers it shadows: what a mod manager or `bdg pkg list --files` shows. Paths use '/'.
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace bdg {

class LayeredFs {
public:
  struct Layer {
    std::string name;  // "game", a package or mod name
    std::string dir;   // the folder (UTF-8)
    std::string mount; // where it appears in the view ("" = root, "Packages/com.x")
    bool readOnly = true;
  };
  struct Hit {
    size_t layer = 0;             // index in Layers()
    std::filesystem::path file;   // the real file
  };
  struct Entry {
    std::string path;                // in the view
    size_t layer = 0;                // the winner
    std::vector<size_t> shadowed;    // lower layers that also have it
  };

  void Mount(Layer l);   // above the ones mounted before
  void Clear() { layers_.clear(); }
  const std::vector<Layer>& Layers() const { return layers_; }

  std::optional<Hit> Resolve(const std::string& path) const;
  // The layer a new or changed file at `path` goes to: the topmost layer whose mount covers it. Writable = that layer
  // is not read-only (a read-only package, an unembedded file).
  std::optional<size_t> Owner(const std::string& path) const;
  bool Writable(const std::string& path) const;
  std::vector<Entry> List(const std::string& under = "") const; // sorted by path

private:
  static bool Covers(const Layer& l, const std::string& path, std::string* inside);
  std::vector<Layer> layers_;
};

} // namespace bdg

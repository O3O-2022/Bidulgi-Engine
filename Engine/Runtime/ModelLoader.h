#pragma once
// Model files read off the main thread (Docs/features/lod.md): a big FBX takes seconds to import, and the editor
// stays usable meanwhile. SceneView asks every frame until the model is there; one finished model is handed out per
// frame, so that their GPU uploads do not add up in one.
#include "Assets/ModelImport.h"
#include <cstdint>
#include <filesystem>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <utility>

namespace bdg {

struct LoadedModel {
  ImportedModel model;
  std::string error;
  bool ok = false;
};

class ModelLoader {
public:
  void NewFrame() { given_ = false; }
  // The model once it has been read (then it is forgotten here); null while it is still being read.
  std::unique_ptr<LoadedModel> Take(const std::filesystem::path& file, uint64_t hash);
  size_t Loading() const { return reading_.size(); }

private:
  static constexpr size_t kAtOnce = 2; // files read side by side
  std::map<std::pair<std::filesystem::path, uint64_t>, std::future<std::unique_ptr<LoadedModel>>> reading_;
  bool given_ = false;
};

} // namespace bdg

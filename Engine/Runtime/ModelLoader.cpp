#include "Runtime/ModelLoader.h"
#include <chrono>

namespace bdg {

std::unique_ptr<LoadedModel> ModelLoader::Take(const std::filesystem::path& file, uint64_t hash) {
  const std::pair<std::filesystem::path, uint64_t> key{file, hash};
  const auto it = reading_.find(key);
  if (it == reading_.end()) {
    size_t running = 0;
    for (const auto& [k, f] : reading_) running += f.wait_for(std::chrono::seconds(0)) != std::future_status::ready ? 1 : 0;
    if (running < kAtOnce)
      reading_.emplace(key, std::async(std::launch::async, [file] {
        auto loaded = std::make_unique<LoadedModel>();
        loaded->ok = ImportModel(file, loaded->model, &loaded->error);
        return loaded;
      }));
    return nullptr;
  }
  if (given_ || it->second.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return nullptr;
  given_ = true;
  std::unique_ptr<LoadedModel> loaded = it->second.get();
  reading_.erase(it);
  return loaded;
}

} // namespace bdg

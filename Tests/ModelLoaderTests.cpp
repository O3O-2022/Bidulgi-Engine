// Models read off the main thread (Docs/features/lod.md).
#include "Runtime/ModelLoader.h"
#include "bdg_test.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using namespace bdg;

namespace {
std::unique_ptr<LoadedModel> Wait(ModelLoader& l, const std::filesystem::path& file, uint64_t hash) {
  for (int i = 0; i < 1000; ++i) {
    l.NewFrame();
    if (auto m = l.Take(file, hash)) return m;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  return nullptr;
}
}

TEST_CASE("model loader: a model arrives a few frames later, a broken file says why") {
  const auto dir = std::filesystem::temp_directory_path() / "bdg-modelloader";
  std::filesystem::create_directories(dir);
  std::ofstream(dir / "tri.obj") << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
  ModelLoader l;
  CHECK(l.Take(dir / "tri.obj", 1) == nullptr); // the first look only asks
  CHECK_EQ(l.Loading(), size_t(1));
  const auto m = Wait(l, dir / "tri.obj", 1);
  CHECK(m && m->ok && m->model.primitives.size() == 1);
  CHECK_EQ(l.Loading(), size_t(0));
  const auto bad = Wait(l, dir / "none.obj", 2);
  CHECK(bad && !bad->ok && !bad->error.empty());
}

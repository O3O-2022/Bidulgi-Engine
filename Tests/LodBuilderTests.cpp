// Levels of detail built off the main thread (Docs/features/lod.md).
#include "Render3D/LodBuilder.h"
#include "bdg_test.h"
#include <cstdio>
#include <filesystem>
#include <memory>

using namespace bdg;

namespace {
std::filesystem::path Folder(const char* name) {
  const auto dir = std::filesystem::temp_directory_path() / "bdg-lodtests" / name;
  std::filesystem::remove_all(dir);
  return dir;
}
std::shared_ptr<const MeshData> Ball() { return std::make_shared<const MeshData>(MakeSphere(1.f, 96, 64)); }
}

TEST_CASE("lod: a dense mesh gets thinner levels, a small one none") {
  const auto ball = Ball();
  const std::vector<LodLevel> levels = BuildLods(*ball);
  CHECK(levels.size() >= 2);
  size_t last = ball->indices.size();
  float error = 0;
  for (const LodLevel& l : levels) {
    CHECK(l.indices.size() % 3 == 0 && l.indices.size() < last);
    CHECK(l.error >= error);
    last = l.indices.size();
    error = l.error;
  }
  CHECK(BuildLods(MakeBox(1, 1, 1)).empty());
}

TEST_CASE("lod: the cache gives back what was saved and refuses another mesh") {
  const auto ball = Ball();
  const auto file = Folder("cache") / "a.lod";
  const std::vector<LodLevel> levels = BuildLods(*ball);
  CHECK(SaveLods(file, *ball, levels));
  std::vector<LodLevel> read;
  CHECK(LoadLods(file, *ball, read));
  CHECK_EQ(read.size(), levels.size());
  CHECK(!read.empty() && read[0].indices == levels[0].indices && read[0].error == levels[0].error);
  CHECK(!LoadLods(file, MakeSphere(1.f, 32, 16), read));
  CHECK(!LoadLods(file.parent_path() / "none.lod", *ball, read));
  std::filesystem::resize_file(file, std::filesystem::file_size(file) / 2); // a write that was cut short
  CHECK(!LoadLods(file, *ball, read));
}

TEST_CASE("lod: levels come from a worker, the second time from the cache") {
  const auto folder = Folder("queue");
  int uploads = 0;
  const LodBuilder::Upload upload = [&](const void*, size_t) { ++uploads; return BufferHandle{}; };
  for (int pass = 0; pass < 2; ++pass) {
    LodBuilder b;
    b.SetCacheFolder(folder);
    b.SetWait(true);
    SharedList<Mesh3DLod> list, copy;
    list.Own();
    copy = list;
    b.Request(list.Own(), Ball(), 77);
    b.Pump(upload);
    CHECK(copy.size() >= 2); // every copy of the mesh sees them
    CHECK_EQ(b.Pending(), size_t(0));
    CHECK_EQ(b.Totals().computed, uint64_t(pass == 0 ? 1 : 0));
    CHECK_EQ(b.Totals().cached, uint64_t(pass == 0 ? 0 : 1));
  }
  CHECK(uploads >= 4);
}

TEST_CASE("lod: a destroyed mesh gets no buffers, and an upload keeps to its budget") {
  LodBuilder b;
  int uploads = 0;
  const LodBuilder::Upload upload = [&](const void*, size_t) { ++uploads; return BufferHandle{}; };
  SharedList<Mesh3DLod> gone, one, two;
  b.Request(gone.Own(), Ball(), 1);
  gone.Kill();
  b.SetWait(true);
  b.Pump(upload);
  CHECK_EQ(uploads, 0);
  b.SetWait(false);
  b.Request(one.Own(), Ball(), 2);
  b.Request(two.Own(), Ball(), 3);
  while (b.Pending() > 0) {
    const size_t before = one.size() + two.size();
    b.Pump(upload, 1); // one mesh at a time however small the budget
    CHECK(one.size() + two.size() <= before + 3);
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
  }
  CHECK(one.size() >= 2 && two.size() >= 2);
}

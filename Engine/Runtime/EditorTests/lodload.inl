// Scripted measurement of opening a heavy scene (Docs/features/lod.md). Included by Engine.cpp with the other
// EditorTests files.

// BDG_LODLOAD_TEST=1 (with BDG_SCENE_FILE; run with a generous --frames N): runs until the models are read and their
// levels of detail are in, then quits and reports the longest time between two frames, which is how long
// the main thread stood still, and the time until the first frame after the scene opened. BDG_LOD_ASYNC=1 keeps the
// levels of detail in the background as an interactive editor does (automated runs otherwise wait for them).
namespace lodloadtest {
std::chrono::steady_clock::time_point last, start;
double longest = 0, second = 0;
int longestAt = 0, settled = 0;
void Report() {
  const bdg::LodBuilder::Counts c = bdg::LodBuilder::Instance().Totals();
  bdg::LogInfo("lodload test: longest_stall={:.3f}s (frame {}) next={:.3f}s total={:.1f}s settled={} computed={} cached={}", longest, longestAt, second,
               std::chrono::duration<double>(last - start).count(), settled >= 30 ? 1 : 0, c.computed, c.cached);
}
}
void InjectLodLoadTest(bdg_engine* e, int frame, float) {
  using namespace lodloadtest;
  const auto now = std::chrono::steady_clock::now();
  if (frame <= 1) start = now;
  else {
    const double gap = std::chrono::duration<double>(now - last).count();
    if (gap > longest) second = longest, longest = gap, longestAt = frame;
    else second = std::max(second, gap);
  }
  last = now;
  // thirty quiet frames after the last model and level arrived, so their uploads are inside the measurement
  const bool busy = (e->sceneView && e->sceneView->ModelsLoading() > 0) || bdg::LodBuilder::Instance().Pending() > 0;
  settled = frame > 30 && !busy ? settled + 1 : 0;
  if (settled == 30) {
    Report();
    e->quitNow = true;
  }
}
BDG_EDITOR_TEST("BDG_LODLOAD_TEST", InjectLodLoadTest, nullptr)

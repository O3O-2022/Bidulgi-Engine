#pragma once
// Profiler additions (queue 7-3b): memory per category, allocations per frame, the biggest assets, and frame captures to save
// and compare. The editor feeds it (Engine.cpp); the Profiler tab draws it beside the frame-time graph.
//
//   memory:  텍스처 / 메시 (GPU buffers) / 렌더 타깃 (RHI's own counts), 오디오 (file sizes of the clips the scene's AudioSources use),
//            스크립트 (what Lua scripts allocated), UI (the game UI's images), and the process's working set
//   allocs:  how many C++ allocations (operator new) the last frames made and their bytes (the editor and the player count them)
//   capture: "캡처 저장" writes <project>/Captures/frame-<time>.json (frame time, memory, allocations, biggest assets);
//            "마지막과 비교" compares the newest saved capture with now, as lines of differences
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace bdg {
class Batch2D;
class UIContext;

void AllocCounterAdd(size_t bytes); // called by the replaced operator new (Editor/alloc_hook.cpp)

class ProfilerStats {
public:
  struct Memory {
    uint64_t textures = 0, meshes = 0, targets = 0, audio = 0, scripts = 0, ui = 0, process = 0;
    uint64_t Total() const { return textures + meshes + targets + audio + scripts + ui; }
  };
  struct Capture {
    std::string name; // file name without folder
    double frameMs = 0;
    Memory mem;
    uint64_t allocs = 0, allocBytes = 0; // per frame
    std::vector<std::pair<std::string, uint64_t>> top;
    std::string ToJson() const;
    static bool FromJson(const std::string& json, Capture& out);
  };

  static ProfilerStats& Instance();

  Memory memory;                                            // set by the editor about twice a second
  std::vector<std::pair<std::string, uint64_t>> topAssets;  // biggest first (set from the asset database)
  std::string note;                                         // the last capture / compare result, shown in the panel
  double frameMs = 0;                                       // average of the last frames

  void FrameEnd(double ms); // the frame just ended: its allocations and time
  uint64_t AllocsPerFrame() const { return allocsPerFrame_; }
  uint64_t AllocBytesPerFrame() const { return allocBytesPerFrame_; }
  const std::vector<float>& AllocHistory() const { return allocHistory_; }

  Capture Take() const;
  bool SaveCapture(const std::string& folder, std::string* path, std::string* error = nullptr); // <folder>/frame-<time>.json
  static std::vector<std::string> ListCaptures(const std::string& folder);                        // newest first
  static bool LoadCapture(const std::string& path, Capture& out);
  static std::string Compare(const Capture& before, const Capture& after);                        // lines of differences

  // The memory bars, allocation numbers, top assets and the note, in the box (x, y, w, h).
  void Draw(Batch2D& b, UIContext& ui, float x, float y, float w, float h) const;

private:
  uint64_t lastCount_ = 0, lastBytes_ = 0, allocsPerFrame_ = 0, allocBytesPerFrame_ = 0;
  std::vector<float> allocHistory_, times_;
};

std::string FormatBytes(uint64_t bytes); // "1.5 MB"

} // namespace bdg

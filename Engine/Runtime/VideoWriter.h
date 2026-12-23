#pragma once
// Convenience tools: screen recording. Writes the editor frames as an H.264 MP4 through Windows' own Media Foundation
// (nothing to download); when the encoder is not there (or the file cannot be created) it falls back to an image sequence
// (frame-00001.png ...) in a folder. Docs/planning/convenience-features.md.
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bdg {
class VideoWriter {
public:
  VideoWriter();
  ~VideoWriter();
  // `base` = path without extension ("Captures/Rec-20261223-101500"). Opens <base>.mp4, else the folder <base>/.
  bool Open(const std::string& base, int w, int h, int fps);
  // One frame as the renderer reads it back: RGBA, bottom-up rows. `seconds` = time since Open (real time).
  bool AddFrame(const std::vector<uint8_t>& rgba, double seconds);
  void Close();
  bool IsOpen() const { return mode_ != Mode::None; }
  bool IsVideo() const { return mode_ == Mode::Video; }
  int Frames() const { return frames_; }
  const std::string& Output() const { return output_; } // the .mp4 or the folder

private:
  enum class Mode { None, Video, Images };
  Mode mode_ = Mode::None;
  int w_ = 0, h_ = 0, srcW_ = 0, srcH_ = 0, fps_ = 30, frames_ = 0; // w_ x h_: the video (even); srcW_ x srcH_: the frames given
  std::string output_;
  double lastSeconds_ = 0;
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace bdg

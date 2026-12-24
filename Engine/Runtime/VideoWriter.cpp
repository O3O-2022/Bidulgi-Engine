#include "Runtime/VideoWriter.h"
#include "Core/Image.h"
#include "Core/Log.h"
#include "Core/Utf8Path.h"
#include <algorithm>
#include <filesystem>
#include <format>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>
#endif

namespace bdg {
#ifdef _WIN32
struct VideoWriter::Impl {
  Microsoft::WRL::ComPtr<IMFSinkWriter> writer;
  DWORD stream = 0;
  bool started = false;
  bool comInit = false;
};
#else
struct VideoWriter::Impl {};
#endif

VideoWriter::VideoWriter() = default;
VideoWriter::~VideoWriter() { Close(); }

bool VideoWriter::Open(const std::string& base, int w, int h, int fps) {
  Close();
  srcW_ = w;
  srcH_ = h;
  w_ = std::max(2, w & ~1); // H.264 wants even sizes
  h_ = std::max(2, h & ~1);
  fps_ = std::clamp(fps, 5, 60);
  frames_ = 0;
  lastSeconds_ = 0;
  impl_ = std::make_unique<Impl>();
#ifdef _WIN32
  const std::filesystem::path file = PathU8(base + ".mp4");
  bool ok = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
  if (ok) impl_->started = true;
  using Microsoft::WRL::ComPtr;
  ComPtr<IMFAttributes> attrs;
  if (ok) ok = SUCCEEDED(MFCreateAttributes(&attrs, 1)) && SUCCEEDED(attrs->SetUINT32(MF_READWRITE_ENABLE_HARDWARE_TRANSFORMS, 1));
  if (ok) ok = SUCCEEDED(MFCreateSinkWriterFromURL(file.wstring().c_str(), nullptr, attrs.Get(), &impl_->writer));
  ComPtr<IMFMediaType> out, in;
  if (ok) {
    ok = SUCCEEDED(MFCreateMediaType(&out));
    if (ok) {
      out->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
      out->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_H264);
      out->SetUINT32(MF_MT_AVG_BITRATE, 8'000'000);
      out->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
      MFSetAttributeSize(out.Get(), MF_MT_FRAME_SIZE, (UINT32)w_, (UINT32)h_);
      MFSetAttributeRatio(out.Get(), MF_MT_FRAME_RATE, (UINT32)fps_, 1);
      MFSetAttributeRatio(out.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
      ok = SUCCEEDED(impl_->writer->AddStream(out.Get(), &impl_->stream));
    }
  }
  if (ok) {
    ok = SUCCEEDED(MFCreateMediaType(&in));
    if (ok) {
      in->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
      in->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_RGB32);
      in->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
      in->SetUINT32(MF_MT_DEFAULT_STRIDE, (UINT32)(w_ * 4)); // positive: top-down rows
      MFSetAttributeSize(in.Get(), MF_MT_FRAME_SIZE, (UINT32)w_, (UINT32)h_);
      MFSetAttributeRatio(in.Get(), MF_MT_FRAME_RATE, (UINT32)fps_, 1);
      MFSetAttributeRatio(in.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
      ok = SUCCEEDED(impl_->writer->SetInputMediaType(impl_->stream, in.Get(), nullptr));
    }
  }
  if (ok) ok = SUCCEEDED(impl_->writer->BeginWriting());
  if (ok) {
    mode_ = Mode::Video;
    output_ = PathToU8(file);
    return true;
  }
  LogWarn("record: the Windows H.264 encoder is not available here, saving an image sequence instead");
  impl_->writer.Reset();
  std::error_code ec;
  std::filesystem::remove(file, ec);
#endif
  std::error_code dirEc;
  const std::filesystem::path dir = PathU8(base);
  std::filesystem::create_directories(dir, dirEc);
  if (dirEc) { Close(); return false; }
  mode_ = Mode::Images;
  output_ = PathToU8(dir);
  return true;
}

bool VideoWriter::AddFrame(const std::vector<uint8_t>& rgba, double seconds) {
  if (mode_ == Mode::None || rgba.size() != (size_t)srcW_ * (size_t)srcH_ * 4) return false; // the window changed size: skip
  if (mode_ == Mode::Images) {
    const bool ok = WritePNG(PathToU8(PathU8(output_) / std::format("frame-{:05d}.png", frames_ + 1)).c_str(), srcW_, srcH_, rgba.data(), true);
    if (ok) ++frames_;
    return ok;
  }
#ifdef _WIN32
  using Microsoft::WRL::ComPtr;
  ComPtr<IMFMediaBuffer> buf;
  const DWORD bytes = (DWORD)(w_ * h_ * 4);
  if (FAILED(MFCreateMemoryBuffer(bytes, &buf))) return false;
  BYTE* dst = nullptr;
  if (FAILED(buf->Lock(&dst, nullptr, nullptr))) return false;
  const size_t srcStride = (size_t)srcW_ * 4, dstStride = (size_t)w_ * 4; // rows are flipped and RGBA -> BGRA; an odd last column / row is cut
  for (int y = 0; y < h_; ++y) {
    const uint8_t* s = rgba.data() + (size_t)(srcH_ - 1 - y) * srcStride;
    BYTE* d = dst + (size_t)y * dstStride;
    for (int x = 0; x < w_; ++x, s += 4, d += 4) { d[0] = s[2]; d[1] = s[1]; d[2] = s[0]; d[3] = 255; }
  }
  buf->Unlock();
  buf->SetCurrentLength(bytes);
  ComPtr<IMFSample> sample;
  if (FAILED(MFCreateSample(&sample))) return false;
  sample->AddBuffer(buf.Get());
  sample->SetSampleTime((LONGLONG)(seconds * 10'000'000.0));
  sample->SetSampleDuration((LONGLONG)(std::max(seconds - lastSeconds_, 1.0 / fps_) * 10'000'000.0));
  lastSeconds_ = seconds;
  if (FAILED(impl_->writer->WriteSample(impl_->stream, sample.Get()))) return false;
  ++frames_;
  return true;
#else
  return false;
#endif
}

void VideoWriter::Close() {
#ifdef _WIN32
  if (impl_) {
    if (impl_->writer) impl_->writer->Finalize();
    impl_->writer.Reset();
    if (impl_->started) MFShutdown();
  }
#endif
  impl_.reset();
  mode_ = Mode::None;
}
} // namespace bdg

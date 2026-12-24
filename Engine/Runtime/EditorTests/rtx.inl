// GFX-9 ray tracing beside OpenGL (BDG_RTX_TEST=1, --frames 8). A machine without a ray tracing GPU reports
// "unsupported" and passes.
//   share    what Vulkan writes into a shared texture is what OpenGL reads, 1000 exchanges, pixel for pixel
//   unsynced 200 exchanges without a readback in between, then the last one read
//   resize   images of many sizes made and dropped, each right
//   lost     after a lost device nothing is submitted and nothing hangs
//   again    everything shut down and set up a second time
#include "RT/VulkanRT.h"

namespace edtest_rtx {
struct Out {
  int supported = 0, share = 0, unsynced = 0, resize = 0, lost = 0, again = 0, messages = 0, validating = 0, ran = 0;
  double msExchange = 0;
  std::string why;
};
Out out;

bool Right(bdg::RHI& rhi, const bdg::rt::SharedImage& im, uint32_t frame) {
  std::vector<float> px;
  if (!rhi.ReadTexture(im.texture, im.w, im.h, px)) return false;
  for (int y = 0; y < im.h; ++y)
    for (int x = 0; x < im.w; ++x) {
      const float* p = &px[((size_t)y * im.w + x) * 4];
      if (p[0] != (float)(x % 256) || p[1] != (float)(y % 256) || p[2] != (float)(frame % 1024) || p[3] != 1.f) return false;
    }
  return true;
}

void Run(bdg::RHI& rhi) {
  auto rt = bdg::rt::VulkanRT::Create(rhi, out.why);
  out.ran = 1;
  if (!rt) return;
  out.supported = 1;
  bdg::rt::SharedImage im = rt->CreateImage(256, 128);
  if (!im.Valid()) return;
  int good = 0;
  const auto t0 = std::chrono::steady_clock::now();
  for (uint32_t f = 0; f < 1000; ++f) good += rt->DispatchPattern(im, f) && Right(rhi, im, f);
  out.msExchange = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 1000;
  out.share = good == 1000;
  bool sent = true;
  for (uint32_t f = 0; f < 200; ++f) sent = rt->DispatchPattern(im, 5000 + f) && sent;
  out.unsynced = sent && Right(rhi, im, 5199);
  rt->DestroyImage(im);
  int sizes = 0, right = 0;
  for (const glm::ivec2 size : {glm::ivec2(1, 1), {7, 3}, {640, 360}, {1920, 1080}, {333, 777}, {64, 64}, {1280, 720}, {8, 8}})
    for (int again = 0; again < 3; ++again, ++sizes) {
      bdg::rt::SharedImage s = rt->CreateImage(size.x, size.y);
      right += s.Valid() && rt->DispatchPattern(s, (uint32_t)sizes) && Right(rhi, s, (uint32_t)sizes);
      rt->DestroyImage(s);
    }
  out.resize = right == sizes;
  im = rt->CreateImage(32, 32);
  const bool before = rt->DispatchPattern(im, 7) && Right(rhi, im, 7);
  rt->DebugLoseDevice();
  out.lost = before && rt->Lost() && !rt->DispatchPattern(im, 8) && !rt->CreateImage(8, 8).Valid() && Right(rhi, im, 7);
  out.validating = rt->Validating();
  out.messages = rt->ValidationMessages();
  rt.reset(); // the image left over goes with it
  rt = bdg::rt::VulkanRT::Create(rhi, out.why);
  if (rt) {
    im = rt->CreateImage(100, 50);
    out.again = rt->DispatchPattern(im, 3) && Right(rhi, im, 3);
    out.messages += rt->ValidationMessages();
  }
}
} // namespace edtest_rtx

void InjectRtxTest(bdg_engine* e, int frame, float) {
  if (frame == 3) edtest_rtx::Run(e->rhi);
}
void ReportRtxTest(bdg_engine*) {
  const auto& o = edtest_rtx::out;
  if (!o.supported) {
    bdg::LogInfo("rtx test: unsupported ({}) ran={}", o.why, o.ran);
    return;
  }
  bdg::LogInfo("rtx test: share={} unsynced={} resize={} lost={} again={} messages={} ran={}", o.share, o.unsynced, o.resize, o.lost, o.again, o.messages, o.ran);
  bdg::LogInfo("rtx test: validation layer {}, one exchange with a full readback {:.2f} ms", o.validating ? "on" : "not installed or not asked for", o.msExchange);
}
BDG_EDITOR_TEST("BDG_RTX_TEST", InjectRtxTest, ReportRtxTest)

#pragma once
// Denoiser for half-size ray results (GFX-12 reflections, GFX-13 sun shadows; Docs/features/ray-reflections.md).
//
// The raw image has one sample per texel: rgb = what the ray brought, a = +(1 + s) when it found something, -(1 + s)
// when it found nothing (what is behind is the caller's), 0 where no ray is wanted. s (0..1) is how widely the ray was
// scattered (a reflection: the surface's roughness); it sets how far neighbours are mixed in.
//
//   temporal  the history of the surface point under the camera's motion, thrown away where the depth does not match
//             and held inside what this frame's neighbours show (no trails behind things that move)
//   spatial   three a-trous passes over neighbours of like depth and normal, wider for larger s
//
// The result: rgb = what was found, a = the share of samples that found something.
#include "RHI/RHI.h"

#include <glm/glm.hpp>

namespace bdg {
// How hard to work: the indirect light's one cosine ray is far noisier than a mirror ray.
struct RtDenoiseSettings {
  float minWeight = 0.08f; // of a new frame against a long history
  float room = 1.f;        // times the neighbourhood's spread the history may stand off from its mean
  int passes = 3;          // a-trous steps 1, 2, 4, ...
  // Sun shadows: s is the penumbra's half width in pixels / 16 (0 where the ray got through). Neighbours are mixed
  // only where a penumbra is wide, and no further than a quarter of it: hard and thin shadows stay as the rays found them.
  bool penumbra = false;
};

class RtDenoise {
public:
  struct Camera {
    glm::mat4 invViewProj{1.f}, prevViewProj{1.f};
    glm::vec3 pos{0}, fwd{0, 0, -1}, prevPos{0}, prevFwd{0, 0, -1};
  };
  // The history of one picture (a camera into a target).
  struct View {
    RenderTargetHandle color[2], info[2], filter[2];
    int32_t w = 0, h = 0;
    int cur = 0;
    bool valid = false;
  };
  // Of the last Run: history length, view depth (< 0: no ray there), s. For putting a half-size result on a full picture.
  TextureHandle Info(const View& view) const;
  using Settings = RtDenoiseSettings;
  // `base`: a full-screen triangle pipeline without its fragment shader.
  bool Init(RHI& rhi, PipelineDesc base);
  void Shutdown();
  void Destroy(View& view);
  // raw: w x h; geo: normal and view depth (w > 60000 = sky), any size. valid = false starts the history again.
  TextureHandle Run(View& view, TextureHandle raw, TextureHandle geo, int32_t w, int32_t h, const Camera& cam, bool valid, BufferHandle fullscreen,
                    const Settings& settings = {});

private:
  RHI* rhi_ = nullptr;
  PipelineHandle info_, temporal_, filter_;
  BufferHandle ubo_;
};
}

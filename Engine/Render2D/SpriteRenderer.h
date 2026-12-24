#pragma once
// Sprites (queue 2D-1): every Sprite component of a scene drawn as a textured quad. Collect() reads the scene,
// Draw() runs inside the 3D renderer's "transparent" callback (after the opaque objects, depth tested, no depth
// writes, linear light before tone mapping). Sorted by layer, then order, then distance (far first); quads that
// follow each other with the same image go out in one draw. Unlit.
#include "RHI/RHI.h"
#include <glm/glm.hpp>
#include <map>
#include <string>
#include <vector>

namespace bdg {
class Scene;

class SpriteRenderer {
public:
  struct Quad { // one sprite as the scene describes it this frame
    glm::vec3 corner[4]; // world: bottom left, bottom right, top right, top left (of the unflipped image)
    glm::vec3 centre{0};
    glm::vec4 color{1};
    glm::vec4 uv{0, 0, 1, 1}; // u0, v0, u1, v1 of the image (v0 = top row), already flipped
    int layer = 0, order = 0;
    int image = -1;           // index into images_
    std::string owner;        // object id (picking, outline)
  };

  void SetAssetRoot(const std::string& root);       // where Sprite.image paths are read from
  void Collect(RHI& rhi, const Scene& scene);       // every Sprite in the scene -> quads (new images are loaded here)
  size_t Draw(RHI& rhi, const glm::mat4& view, const glm::mat4& proj); // sorted, batched; returns sprites drawn
  void Shutdown(RHI& rhi);
  const std::vector<Quad>& Quads() const { return quads_; }
  size_t LastDrawCalls() const { return drawCalls_; }
  float LastCollectMs() const { return collectMs_; } // CPU time of the last Collect / Draw (the log prints them with BDG_SPRITE_STATS=1)
  float LastDrawMs() const { return drawMs_; }

  // The nearest sprite the ray hits (front-most by distance), or "" ; `t` is the distance along the ray.
  std::string Pick(const glm::vec3& origin, const glm::vec3& dir, float& t) const;
  // World-space box of an object's sprite(s); false when it has none.
  bool Bounds(const std::string& owner, glm::vec3& lo, glm::vec3& hi) const;

private:
  struct Image { std::string path; TextureHandle texture; int w = 0, h = 0; bool nearest = false, tried = false; };
  int ImageIndex(RHI& rhi, const std::string& path);
  void Load(RHI& rhi, Image& img);
  std::string root_;
  std::vector<Image> images_;
  std::map<std::string, int> byPath_;
  std::vector<Quad> quads_;
  std::vector<uint32_t> order_;
  PipelineHandle pipeline_;
  BufferHandle vertices_, frame_;
  size_t capacity_ = 0, drawCalls_ = 0;
  float collectMs_ = 0, drawMs_ = 0;
  int frames_ = 0;
  bool failed_ = false;
};
} // namespace bdg

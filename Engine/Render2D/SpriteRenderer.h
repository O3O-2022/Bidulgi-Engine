#pragma once
// Sprites (queue 2D-1): every Sprite component of a scene drawn as a textured quad. Begin() / Add() take what the scene walk finds,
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
struct Sprite;
struct Tilemap;

class SpriteRenderer {
public:
  struct Quad { // one sprite as the scene describes it this frame
    glm::vec3 origin{0}, ex{0}, ey{0}; // world: the bottom left corner and the two edges (right, up) of the unflipped image
    glm::vec3 Corner(int k) const { return k == 0 ? origin : k == 1 ? origin + ex : k == 2 ? origin + ex + ey : origin + ey; } // bottom left, bottom right, top right, top left
    glm::vec3 centre{0};
    float radius = 0;     // of the sphere around the quad (culling)
    glm::vec4 color{1};
    glm::vec4 uv{0, 0, 1, 1}; // u0, v0, u1, v1 of the image (v0 = top row), already flipped
    int layer = 0, order = 0;
    int image = -1;           // index into images_
    std::string owner;        // object id (picking, outline)
  };

  void SetAssetRoot(const std::string& root);       // where Sprite.image paths are read from
  // The scene walk is the caller's (SceneView::BuildItems already visits every object): Begin, then Add per Sprite.
  void Begin();
  void Add(RHI& rhi, const std::string& owner, const Sprite& sprite, const glm::mat4& world);
  void AddTiles(RHI& rhi, const std::string& owner, const Tilemap& map, const glm::mat4& world); // every painted tile of a Tilemap (2D-4)
  size_t Draw(RHI& rhi, const glm::mat4& view, const glm::mat4& proj); // sorted, batched; returns sprites drawn
  void ReloadImages();                              // read every image (and its .meta) again on the next frame
  void Shutdown(RHI& rhi);
  const std::vector<Quad>& Quads() const { return quads_; }
  size_t LastDrawCalls() const { return drawCalls_; }
  size_t LastCulled() const { return culled_; }
  // CPU time of the last Draw (the log prints it with BDG_SPRITE_STATS=1)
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
  // Add(): the previous sprite's image path and its index (most sprites share one image)
  std::string lastKey_;
  int lastIndex_ = -1;
  PipelineHandle pipeline_;
  BufferHandle instances_, frame_, quadVertices_, quadIndices_;
  size_t capacity_ = 0, drawCalls_ = 0;
  void AddOne(RHI& rhi, const std::string& owner, const Sprite& sprite, const glm::mat4& world);
  float drawMs_ = 0, addMs_ = 0;
  size_t culled_ = 0;
  struct Key { int layer, order, step, image; uint32_t index; };
  std::vector<Key> keys_;
  int frames_ = 0;
  bool failed_ = false;
};
} // namespace bdg

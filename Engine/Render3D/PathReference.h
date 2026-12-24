#pragma once
// A brute-force reference for the traced probe grid (Docs/features/global-illumination.md, quality assurance): the ambient
// light (irradiance / pi) at a point from many cosine-distributed paths through the scene's triangles, bounced up to 12 times,
// lit by the sun (shadow rays) and the sky. Slow (seconds for a dozen points); for tests and checks only.
#include "Render3D/DynamicGI.h"
#include "Render3D/Renderer3D.h"
#include "Render3D/RayScene.h"
#include <atomic>
#include <functional>
#include <random>
#include <vector>

namespace bdg {
struct PathReference {
  RayScene scene;
  std::vector<glm::vec3> albedo, normal;
  Light3D light;
  glm::vec3 L{0, 1, 0};
  // one generator per thread (a picture is traced in parallel); the first thread's is seeded the same every run
  static std::mt19937& Rng() {
    static std::atomic<unsigned> next{12345};
    thread_local std::mt19937 r(next.fetch_add(7919));
    return r;
  }
  float U() { return std::uniform_real_distribution<float>(0.f, 1.f)(Rng()); }
  // the triangles and colours a traced grid already holds (textured surfaces with the tracer's mean colours)
  void BuildFrom(const DynamicGI& gi) {
    scene = gi.Scene();
    albedo = gi.Albedos();
    normal = gi.Normals();
  }
  void Build(const std::vector<DrawItem3D>& items) {
    std::vector<glm::vec3> corners;
    for (const DrawItem3D& it : items) {
      const MeshData& src = *it.mesh->source;
      const glm::vec3 a(it.material.baseColor.r, it.material.baseColor.g, it.material.baseColor.b);
      for (size_t t = 0; t + 2 < src.indices.size(); t += 3) {
        glm::vec3 p[3];
        for (int c = 0; c < 3; ++c) {
          const Vertex3D& v = src.vertices[src.indices[t + c]];
          p[c] = glm::vec3(it.model * glm::vec4(v.px, v.py, v.pz, 1));
          corners.push_back(p[c]);
        }
        normal.push_back(glm::normalize(glm::cross(p[1] - p[0], p[2] - p[0])));
        albedo.push_back(a);
      }
    }
    scene.Build(std::move(corners));
  }
  std::function<glm::vec3(const glm::vec3&)> sky; // radiance of a ray that leaves the scene
  glm::vec3 CosineDir(const glm::vec3& n) {
    const float u1 = U(), u2 = U(), r = std::sqrt(u1), phi = 6.2831853f * u2;
    const glm::vec3 t = glm::normalize(std::fabs(n.x) > 0.5f ? glm::cross(n, glm::vec3(0, 1, 0)) : glm::cross(n, glm::vec3(1, 0, 0)));
    const glm::vec3 b = glm::cross(n, t);
    return glm::normalize(t * (r * std::cos(phi)) + b * (r * std::sin(phi)) + n * std::sqrt(1 - u1));
  }
  // radiance arriving along a ray (one path, depth bounces left)
  glm::vec3 Radiance(const glm::vec3& o, const glm::vec3& d, int depth) {
    RayHit hit;
    if (!scene.Intersect(o, d, 1e30f, hit)) return sky ? sky(d) : glm::vec3(0.f);
    if (hit.backface) return glm::vec3(0.f);
    const glm::vec3 p = o + d * hit.t, n = normal[hit.tri], a = albedo[hit.tri];
    glm::vec3 e(0.f);
    const float nl = glm::dot(n, L);
    if (nl > 0 && !scene.Occluded(p + n * 0.01f, L, 1e30f)) e = glm::vec3(light.color.r, light.color.g, light.color.b) * light.intensity * nl;
    glm::vec3 ind(0.f);
    if (depth > 0) ind = Radiance(p + n * 0.01f, CosineDir(n), depth - 1);
    return a * (e / 3.14159265f + ind);
  }
  glm::vec3 Ambient(const glm::vec3& p, const glm::vec3& n, int samples) {
    glm::vec3 sum(0.f);
    for (int i = 0; i < samples; ++i) sum += Radiance(p + n * 0.02f, CosineDir(n), 11);
    return sum / (float)samples;
  }
};
}

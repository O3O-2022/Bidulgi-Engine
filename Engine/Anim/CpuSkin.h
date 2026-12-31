#pragma once
// Skinning on the CPU (queue: web skinning). Where the RHI has no compute shaders (WebGL2) the skinned vertices are made here and
// uploaded to a dynamic vertex buffer, so every pass (shadows, reflections, depth) draws the same pose. The maths is that of the GPU
// pass (Renderer3D kSkinCS): linear blend of up to four joint matrices, normals and tangents through the blended upper 3x3.
#include "Anim/Skeleton.h"
#include "Render3D/MeshGen.h"
#include <glm/glm.hpp>
#include <vector>

namespace bdg {
// out = the bind-pose `bind` vertices moved by joints[] (jointModel * inverseBind, as AnimationSystem::Pose::skin). Texture
// coordinates and the tangent sign are copied. `skin` must have one entry per vertex.
void SkinVerticesCpu(const std::vector<Vertex3D>& bind, const std::vector<SkinVertex>& skin, const std::vector<glm::mat4>& joints, std::vector<Vertex3D>& out);
} // namespace bdg

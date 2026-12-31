#pragma once
// glTF 2.0 import (queue 3-1): .gltf (external or data-URI buffers) and .glb, through cgltf (MIT).
// glTF is right-handed, Y up, metres, like the engine (Core/Space.h): no axis conversion. Triangle primitives
// only; every primitive goes through meshoptimizer (vertex dedup, vertex cache, overdraw, vertex fetch order).
// cgltf types stay inside GltfImport.cpp.
#include "Anim/Skeleton.h"
#include "Render3D/MeshGen.h"
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <glm/glm.hpp>
#include <memory>
#include "Core/DDS.h"

namespace bdg {
struct ImportedTexture {
  std::string name;
  int32_t w = 0, h = 0;
  std::vector<uint8_t> rgba; // top row first
  // A DDS file kept as it is (block-compressed, its own mips; rgba stays empty): the renderer uploads the blocks
  // when the driver has the format, else decodes them (Core/DDS.h).
  std::shared_ptr<const DdsImage> dds;
  bool Valid() const { return !rgba.empty() || (dds && !dds->mips.empty()); }
  bool srgb = false;         // colour data (base colour, emissive); others are linear data
  bool nearest = false;      // glTF sampler asks for NEAREST magnification (pixel art, probes)
  bool clamp = false;        // glTF sampler wraps with CLAMP_TO_EDGE (default REPEAT)
};

struct ImportedMaterial {
  enum class Alpha { Opaque, Mask, Blend };
  std::string name;
  float baseColor[4] = {1, 1, 1, 1}; // linear
  float metallic = 1, roughness = 1;  // glTF defaults
  float emissive[3] = {0, 0, 0};      // linear, strength applied
  float normalScale = 1, occlusionStrength = 1, alphaCutoff = 0.5f;
  Alpha alpha = Alpha::Opaque;
  bool doubleSided = false, unlit = false;
  int baseColorTex = -1, metalRoughTex = -1, normalTex = -1, occlusionTex = -1, emissiveTex = -1; // ImportedModel::textures
};

// ANIM-8: one morph target (glTF blend shape) of one primitive: how far each vertex moves (and its normal turns) at weight 1.
struct MorphTarget {
  int index = 0;                  // into ImportedModel::morphNames (targets with the same name share one weight)
  std::vector<glm::vec3> dPos;    // per vertex of the primitive (after the vertex optimisation)
  std::vector<glm::vec3> dNormal; // empty when the target has no normals
};

struct ImportedPrimitive {
  MeshData mesh;
  std::vector<MorphTarget> morphs; // empty = a mesh without blend shapes
  int material = -1;             // -1 = default material
  std::vector<SkinVertex> skin;  // 7-1: per vertex (indices into ImportedModel::skinned->skeleton) when skinned
};

struct ImportedModel {
  std::vector<ImportedPrimitive> primitives;
  std::vector<ImportedMaterial> materials;
  std::vector<ImportedTexture> textures;
  struct Instance { int primitive; glm::mat4 world; std::string node; };
  std::vector<Instance> instances; // node hierarchy flattened (world matrices of the default scene); skinned: identity
  // 7-1: skeleton and clips (null without a skin). Skinned primitives are in model space at bind time; the joints move them.
  std::shared_ptr<SkinnedModelData> skinned;
  std::vector<std::string> morphNames; // ANIM-8: every blend shape of the file by name (one weight each, meshes share by name)
  std::vector<float> morphRest;        // the weights the file starts with
  glm::vec3 boundsMin{0}, boundsMax{0}; // of all instances, world space
  struct Stats { size_t sourceVertices = 0, vertices = 0, triangles = 0, skippedPrimitives = 0; float acmrBefore = 0, acmrAfter = 0; } stats;
};

// images = false skips decoding textures (the animation system only wants skeletons and clips).
bool ImportGltf(const std::filesystem::path& path, ImportedModel& out, std::string* error = nullptr, bool images = true);
// meshoptimizer pass every importer uses: dedup, vertex cache, overdraw, fetch order. Returns ACMR {before, after}.
std::pair<float, float> OptimizeMesh(MeshData& m);
std::pair<float, float> OptimizeMesh(MeshData& m, std::vector<SkinVertex>& skin); // keeps the skin stream in step
// Same with morph targets (and optionally a skin) kept in step: vertices only merge when every stream agrees (ANIM-8).
std::pair<float, float> OptimizeMeshMorph(MeshData& m, std::vector<SkinVertex>* skin, std::vector<MorphTarget>& morphs);
// The model's box over all instances (skinned primitives in their rest pose); both importers call it last.
void ComputeModelBounds(ImportedModel& out);
// Same from bytes already in memory (.gltf text or .glb); relative URIs resolve against baseDir.
bool ImportGltfMemory(const void* data, size_t size, const std::filesystem::path& baseDir, ImportedModel& out, std::string* error = nullptr,
                      bool images = true);
}

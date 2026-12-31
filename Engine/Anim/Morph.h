#pragma once
// Morph targets (blend shapes, queue ANIM-8, Docs/features/animation.md): the CPU side. The importer reads the glTF targets
// (Assets/GltfImport.h: MorphTarget), the MorphTargets component holds one weight per target by name, and ApplyMorph makes the
// morphed vertices the renderer draws (static meshes) or skins (skinned ones: the morph comes first, like the glTF spec says).
#include "Assets/GltfImport.h"
#include "Scene/Components.h"
#include <string>
#include <vector>

namespace bdg {
// out = base + sum(weight * delta) for the positions, and for the normals (renormalised) when a target has them. Targets
// whose weight is (nearly) zero cost nothing; returns the number of targets that moved something.
size_t ApplyMorph(const std::vector<Vertex3D>& base, const std::vector<MorphTarget>& targets, const std::vector<float>& weights,
                  std::vector<Vertex3D>& out);
// Makes `comp` list every name of the model once, in the model's order (a weight the object already had keeps its value, new
// ones start at `rest`). Returns true when the component changed.
bool SyncMorphNames(MorphTargets& comp, const std::vector<std::string>& names, const std::vector<float>& rest);
// The weight of each model target for an object: the file's rest weights, then the component's values by name.
std::vector<float> MorphWeightsFor(const MorphTargets* comp, const std::vector<std::string>& names, const std::vector<float>& rest);
} // namespace bdg

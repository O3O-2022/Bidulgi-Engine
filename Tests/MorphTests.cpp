// Morph targets (queue ANIM-8): the glTF importer reads blend shapes and weight animation, ApplyMorph moves the vertices, clips
// animate weights next to joints, the component and its Callable functions. The glTFs are made by code (a quad with two targets,
// the second with normals; the skinned one has a jaw joint and a clip with a joint and a weights channel).
#include "Anim/CpuSkin.h"
#include "Anim/Morph.h"
#include "Anim/Skeleton.h"
#include "Assets/GltfImport.h"
#include "Assets/ModelImport.h"
#include "Scene/Components.h"
#include "bdg_test.h"
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <glm/gtc/matrix_transform.hpp>
#include <cstring>
#include <string>

using namespace bdg;

namespace {
const char* kSkinned = R"GLTF({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"JOINTS_0":6,"WEIGHTS_0":7},"indices":2,"targets":[{"POSITION":3},{"POSITION":4,"NORMAL":5}]}],"weights":[0.5,0.0],"extras":{"targetNames":["Smile","Wide"]}}],"skins":[{"joints":[1],"inverseBindMatrices":8}],"animations":[{"name":"Talk","samplers":[{"input":9,"output":10},{"input":9,"output":11}],"channels":[{"sampler":0,"target":{"node":1,"path":"translation"}},{"sampler":1,"target":{"node":0,"path":"weights"}}]}],"nodes":[{"mesh":0,"name":"Face","skin":0},{"name":"Jaw"}],"accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":2,"componentType":5123,"count":6,"type":"SCALAR"},{"bufferView":3,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[0,0.5,0]},{"bufferView":4,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[0.5,0,0]},{"bufferView":5,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":6,"componentType":5121,"count":4,"type":"VEC4"},{"bufferView":7,"componentType":5126,"count":4,"type":"VEC4"},{"bufferView":8,"componentType":5126,"count":1,"type":"MAT4"},{"bufferView":9,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]},{"bufferView":10,"componentType":5126,"count":2,"type":"VEC3"},{"bufferView":11,"componentType":5126,"count":4,"type":"SCALAR"}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":12},{"buffer":0,"byteOffset":108,"byteLength":48},{"buffer":0,"byteOffset":156,"byteLength":48},{"buffer":0,"byteOffset":204,"byteLength":48},{"buffer":0,"byteOffset":252,"byteLength":16},{"buffer":0,"byteOffset":268,"byteLength":64},{"buffer":0,"byteOffset":332,"byteLength":64},{"buffer":0,"byteOffset":396,"byteLength":8},{"buffer":0,"byteOffset":404,"byteLength":24},{"buffer":0,"byteOffset":428,"byteLength":16}],"buffers":[{"byteLength":444,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAACAPwAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAABAAIAAAACAAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAD8AAAAAAAAAAAAAAD8AAAAAAAAAAAAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAAAAAAIA/AAAAAAAAgD8AAAAAAAAAAAAAAAAAAAAAAACAPgAAAAAAAAAAAAAAAAAAgD8AAIA/"}]})GLTF";
const char* kStaticAnim = R"GLTF({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2,"targets":[{"POSITION":3},{"POSITION":4,"NORMAL":5}]}],"weights":[0.5,0.0],"extras":{"targetNames":["Smile","Wide"]}}],"nodes":[{"mesh":0,"name":"Face"}],"accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":2,"componentType":5123,"count":6,"type":"SCALAR"},{"bufferView":3,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[0,0.5,0]},{"bufferView":4,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[0.5,0,0]},{"bufferView":5,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":6,"componentType":5126,"count":2,"type":"SCALAR","min":[0],"max":[1]},{"bufferView":7,"componentType":5126,"count":4,"type":"SCALAR"}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":12},{"buffer":0,"byteOffset":108,"byteLength":48},{"buffer":0,"byteOffset":156,"byteLength":48},{"buffer":0,"byteOffset":204,"byteLength":48},{"buffer":0,"byteOffset":252,"byteLength":8},{"buffer":0,"byteOffset":260,"byteLength":16}],"buffers":[{"byteLength":276,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAACAPwAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAABAAIAAAACAAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAD8AAAAAAAAAAAAAAD8AAAAAAAAAAAAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAgD8AAAAAAAAAAAAAgD8AAIA/"}],"animations":[{"name":"Talk","samplers":[{"input":6,"output":7}],"channels":[{"sampler":0,"target":{"node":0,"path":"weights"}}]}]})GLTF";
const char* kStatic = R"GLTF({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"meshes":[{"primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2,"targets":[{"POSITION":3},{"POSITION":4,"NORMAL":5}]}],"weights":[0.5,0.0],"extras":{"targetNames":["Smile","Wide"]}}],"nodes":[{"mesh":0,"name":"Face"}],"accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[1,1,0]},{"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":2,"componentType":5123,"count":6,"type":"SCALAR"},{"bufferView":3,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[0,0.5,0]},{"bufferView":4,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[0.5,0,0]},{"bufferView":5,"componentType":5126,"count":4,"type":"VEC3"}],"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":12},{"buffer":0,"byteOffset":108,"byteLength":48},{"buffer":0,"byteOffset":156,"byteLength":48},{"buffer":0,"byteOffset":204,"byteLength":48}],"buffers":[{"byteLength":252,"uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAACAPwAAgD8AAAAAAAAAAAAAgD8AAAAAAAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAAAAAAAAAAAAIA/AAABAAIAAAACAAMAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAD8AAAAAAAAAAAAAAD8AAAAAAAAAAAAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAPwAAAAAAAAAAAAAAAAAAAAAAAAAA"}]})GLTF";

bool Import(const char* text, ImportedModel& m, std::string* err = nullptr) { return ImportGltfMemory(text, std::strlen(text), ".", m, err, false); }
// the vertex of the imported quad that started at (x, y)
size_t VertexAt(const MeshData& m, float x, float y) {
  for (size_t i = 0; i < m.vertices.size(); ++i)
    if (std::fabs(m.vertices[i].px - x) < 1e-5f && std::fabs(m.vertices[i].py - y) < 1e-5f) return i;
  return (size_t)-1;
}
}

TEST_CASE("morph targets: the glTF importer reads names, rest weights, position and normal deltas (ANIM-8)") {
  ImportedModel m;
  std::string err;
  CHECK(Import(kStatic, m, &err));
  CHECK(m.skinned == nullptr);
  CHECK(m.morphNames == (std::vector<std::string>{"Smile", "Wide"}));
  CHECK(m.morphRest.size() == 2 && std::fabs(m.morphRest[0] - 0.5f) < 1e-6f && m.morphRest[1] == 0.f);
  CHECK(m.primitives.size() == 1 && m.primitives[0].morphs.size() == 2);
  const ImportedPrimitive& p = m.primitives[0];
  CHECK(p.mesh.vertices.size() == 4); // the vertex optimisation keeps four distinct vertices
  const MorphTarget &smile = p.morphs[0], &wide = p.morphs[1];
  CHECK(smile.index == 0 && wide.index == 1);
  CHECK(smile.dPos.size() == 4 && wide.dPos.size() == 4 && smile.dNormal.empty() && wide.dNormal.size() == 4);
  const size_t top = VertexAt(p.mesh, 1, 1), bottom = VertexAt(p.mesh, 0, 0), right = VertexAt(p.mesh, 1, 0);
  CHECK(top < 4 && bottom < 4 && right < 4);
  CHECK(std::fabs(smile.dPos[top].y - 0.5f) < 1e-6f && smile.dPos[bottom].y == 0.f); // the deltas followed their vertices through the reorder
  CHECK(std::fabs(wide.dPos[right].x - 0.5f) < 1e-6f && wide.dPos[bottom].x == 0.f);
}

TEST_CASE("morph targets: ApplyMorph moves positions and normals by the weights, zero weights cost nothing (ANIM-8)") {
  ImportedModel m;
  CHECK(Import(kStatic, m));
  const ImportedPrimitive& p = m.primitives[0];
  const size_t top = VertexAt(p.mesh, 1, 1), bottom = VertexAt(p.mesh, 0, 0), right = VertexAt(p.mesh, 1, 0);
  std::vector<Vertex3D> out;
  CHECK(ApplyMorph(p.mesh.vertices, p.morphs, {0.f, 0.f}, out) == 0);
  CHECK(out[top].py == p.mesh.vertices[top].py); // nothing active: the base
  CHECK(ApplyMorph(p.mesh.vertices, p.morphs, {1.f, 0.f}, out) == 1);
  CHECK(std::fabs(out[top].py - 1.5f) < 1e-6f && std::fabs(out[bottom].py) < 1e-6f);
  CHECK(ApplyMorph(p.mesh.vertices, p.morphs, {0.5f, 1.f}, out) == 2);
  CHECK(std::fabs(out[top].py - 1.25f) < 1e-6f && std::fabs(out[right].px - 1.5f) < 1e-6f);
  const float len = std::sqrt(out[right].nx * out[right].nx + out[right].ny * out[right].ny + out[right].nz * out[right].nz);
  CHECK(std::fabs(len - 1.f) < 1e-5f && out[right].nx > 0.4f); // the normal turned toward +x and stayed unit length
  CHECK(std::fabs(out[bottom].nx) < 1e-6f && std::fabs(out[bottom].nz - 1.f) < 1e-6f);
  // weights beyond the list are ignored, never read out of range
  CHECK(ApplyMorph(p.mesh.vertices, p.morphs, {1.f}, out) == 1);
}

TEST_CASE("morph targets: a skinned model keeps its morphs and its clips animate weights next to joints (ANIM-8)") {
  ImportedModel m;
  std::string err;
  CHECK(Import(kSkinned, m, &err));
  CHECK(m.skinned != nullptr);
  const Skeleton& sk = m.skinned->skeleton;
  CHECK(sk.morphNames == m.morphNames && sk.morphRest == m.morphRest);
  CHECK(m.primitives[0].morphs.size() == 2 && !m.primitives[0].skin.empty() && m.primitives[0].skin.size() == m.primitives[0].mesh.vertices.size());
  CHECK(m.skinned->clips.size() == 1);
  const AnimClip& clip = m.skinned->clips[0];
  int weightChannels = 0, jointChannels = 0;
  for (const AnimChannel& c : clip.channels) (c.path == AnimChannel::Weight ? weightChannels : jointChannels) += 1;
  CHECK(weightChannels == 2 && jointChannels == 1);
  LocalPose pose;
  RestPose(sk, pose);
  CHECK(pose.w.size() == 2 && std::fabs(pose.w[0] - 0.5f) < 1e-6f && pose.wSet.size() == 2 && !pose.wSet[0] && !pose.wSet[1]);
  SampleClip(clip, 0.5f, pose);
  CHECK(pose.wSet[0] && pose.wSet[1]);
  CHECK(std::fabs(pose.w[0] - 0.5f) < 1e-6f && std::fabs(pose.w[1] - 0.5f) < 1e-6f); // both weights go 0 -> 1 over the clip: half way
  CHECK(std::fabs(pose.t[0].y - 0.125f) < 1e-6f); // the jaw moved too
  SampleClip(clip, 5.f, pose); // past the end: the last key
  CHECK(std::fabs(pose.w[0] - 1.f) < 1e-6f && std::fabs(pose.w[1] - 1.f) < 1e-6f);
  // blending two poses blends the weights and remembers which ones a clip drove
  LocalPose a, b;
  RestPose(sk, a);
  RestPose(sk, b);
  b.w = {1.f, 1.f};
  b.wSet = {0, 1};
  BlendPose(a, b, 0.5f);
  CHECK(std::fabs(a.w[0] - 0.75f) < 1e-6f && std::fabs(a.w[1] - 0.5f) < 1e-6f && !a.wSet[0] && a.wSet[1]);
}

TEST_CASE("morph targets: MorphTargets sets and reads weights by name, lists the model's names once (ANIM-8)") {
  MorphTargets mt;
  mt.SetWeight("Smile", 0.7f); // not listed yet: added
  CHECK(mt.names.size() == 1 && std::fabs(mt.GetWeight("Smile") - 0.7f) < 1e-6f && mt.GetWeight("Nope") == 0.f);
  const std::vector<std::string> names{"Wide", "Smile", "Blink"};
  const std::vector<float> rest{0.1f, 0.2f, 0.3f};
  CHECK(SyncMorphNames(mt, names, rest));
  CHECK(mt.names == names && mt.values.size() == 3);
  CHECK(std::fabs(mt.values[1] - 0.7f) < 1e-6f); // the weight the object had stayed with its name
  CHECK(std::fabs(mt.values[0] - 0.1f) < 1e-6f && std::fabs(mt.values[2] - 0.3f) < 1e-6f); // new ones start at the file's weight
  CHECK(!SyncMorphNames(mt, names, rest)); // nothing to do the second time
  const std::vector<float> w = MorphWeightsFor(&mt, names, rest);
  CHECK(w.size() == 3 && std::fabs(w[1] - 0.7f) < 1e-6f);
  CHECK(MorphWeightsFor(nullptr, names, rest) == rest); // no component: the file's weights
}

TEST_CASE("cpu skinning: the same linear blend as the GPU pass (web skinning)") {
  std::vector<Vertex3D> bind(3);
  bind[0] = Vertex3D{1, 0, 0, 1, 0, 0, 0.25f, 0.75f, 0, 1, 0, 1}; // position, normal (+x), uv, tangent (+y, sign 1)
  bind[1] = bind[0];
  bind[2] = bind[0];
  std::vector<SkinVertex> skin(3);
  skin[0].joint[0] = 0; skin[0].weight[0] = 1.f;                                              // joint 0 only
  skin[1].joint[0] = 1; skin[1].weight[0] = 1.f;                                              // joint 1 only
  skin[2].joint[0] = 0; skin[2].joint[1] = 1; skin[2].weight[0] = 0.5f; skin[2].weight[1] = 0.5f; // half and half
  std::vector<glm::mat4> joints{glm::mat4(1.f), glm::translate(glm::mat4(1.f), glm::vec3(0, 2, 0)) * glm::rotate(glm::mat4(1.f), glm::radians(90.f), glm::vec3(0, 0, 1))};
  std::vector<Vertex3D> out;
  SkinVerticesCpu(bind, skin, joints, out);
  CHECK(out.size() == 3);
  CHECK(std::fabs(out[0].px - 1.f) < 1e-6f && std::fabs(out[0].py) < 1e-6f && std::fabs(out[0].nx - 1.f) < 1e-6f); // untouched
  CHECK(std::fabs(out[1].px) < 1e-5f && std::fabs(out[1].py - 3.f) < 1e-5f);                                        // turned to +y, then up by 2
  CHECK(std::fabs(out[1].nx) < 1e-5f && std::fabs(out[1].ny - 1.f) < 1e-5f);                                        // the normal turned with it
  CHECK(std::fabs(out[1].tx + 1.f) < 1e-5f && std::fabs(out[1].ty) < 1e-5f);                                        // +y turned to -x
  CHECK(std::fabs(out[2].px - 0.5f) < 1e-5f && std::fabs(out[2].py - 1.5f) < 1e-5f);                              // the average of the two positions
  const float nl = std::sqrt(out[2].nx * out[2].nx + out[2].ny * out[2].ny + out[2].nz * out[2].nz);
  CHECK(std::fabs(nl - 1.f) < 1e-5f);                                                                               // the blended normal is renormalised
  CHECK(out[1].u == 0.25f && out[1].v == 0.75f && out[1].tw == 1.f);                                               // uv and the tangent sign stay
  SkinVerticesCpu(bind, skin, {}, out); // no joints: the bind pose, no crash
  CHECK(out[1].px == 1.f);
}

TEST_CASE("morph targets: an FBX blend shape deformer is read like the glTF one (ufbx, ANIM-8)") {
  const std::filesystem::path dir = std::filesystem::temp_directory_path() / "bdg_morph_fbx";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::filesystem::path file = dir / "quad.fbx";
  std::ifstream in(std::string(BDG_SOURCE_DIR) + "/Tests/Morph/morph_quad.fbx", std::ios::binary);
  CHECK(in.good());
  std::ofstream(file, std::ios::binary) << in.rdbuf();
  ImportedModel m;
  std::string err;
  CHECK(ImportModel(file, m, &err, false));
  CHECK(m.morphNames.size() == 3);
  CHECK(m.morphNames == (std::vector<std::string>{"Smile", "Wide", "Fold"}));
  CHECK(m.morphRest.size() == 3 && std::fabs(m.morphRest[0] - 0.5f) < 1e-5f && std::fabs(m.morphRest[1]) < 1e-6f); // DeformPercent 50 -> 0.5
  CHECK(m.primitives.size() == 1 && m.primitives[0].morphs.size() == 3);
  const ImportedPrimitive& p = m.primitives[0];
  const size_t top = VertexAt(p.mesh, 1, 1), right = VertexAt(p.mesh, 1, 0), bottom = VertexAt(p.mesh, 0, 0);
  CHECK(top < p.mesh.vertices.size() && right < p.mesh.vertices.size() && bottom < p.mesh.vertices.size());
  std::vector<Vertex3D> out;
  CHECK(ApplyMorph(p.mesh.vertices, p.morphs, {1.f, 0.f, 0.f}, out) == 1);
  CHECK(std::fabs(out[top].py - 1.5f) < 1e-5f && std::fabs(out[bottom].py) < 1e-6f);
  CHECK(ApplyMorph(p.mesh.vertices, p.morphs, {0.f, 1.f, 0.f}, out) == 1);
  CHECK(std::fabs(out[right].px - 1.5f) < 1e-5f && std::fabs(out[bottom].px) < 1e-6f);
  // the Fold shape has no normals in the file: they are derived. The top edge rises by 0.5 (z), so the flat quad tips and its
  // normal turns toward -y; the bottom corners' faces turn too (one triangle each side, all on one smooth surface)
  CHECK(p.morphs[2].dNormal.size() == p.mesh.vertices.size());
  CHECK(ApplyMorph(p.mesh.vertices, p.morphs, {0.f, 0.f, 1.f}, out) == 1);
  float turned = 0;
  for (const Vertex3D& v : out) turned = std::max(turned, -v.ny);
  CHECK(turned > 0.3f);
  for (const Vertex3D& v : out) CHECK(std::fabs(std::sqrt(v.nx * v.nx + v.ny * v.ny + v.nz * v.nz) - 1.f) < 1e-4f);
  std::filesystem::remove_all(dir, ec);
}

TEST_CASE("morph targets: a model with blend shapes but no skeleton still plays its weight clips (ANIM-8)") {
  ImportedModel m;
  std::string err;
  CHECK(Import(kStaticAnim, m, &err));
  CHECK(m.skinned != nullptr); // the clips travel with the (joint-less) skeleton record
  const Skeleton& sk = m.skinned->skeleton;
  CHECK(sk.joints.empty() && sk.morphNames == (std::vector<std::string>{"Smile", "Wide"}));
  CHECK(m.skinned->clips.size() == 1 && m.skinned->clips[0].channels.size() == 2);
  LocalPose pose;
  RestPose(sk, pose);
  CHECK(pose.Size() == 0 && pose.w.size() == 2);
  SampleClip(m.skinned->clips[0], 0.5f, pose);
  CHECK(std::fabs(pose.w[0] - 0.5f) < 1e-6f && std::fabs(pose.w[1] - 0.5f) < 1e-6f && pose.wSet[0] && pose.wSet[1]);
  // a model without clips keeps the plain static path
  ImportedModel plain;
  CHECK(Import(kStatic, plain) && plain.skinned == nullptr);
}

TEST_CASE("cpu skinning: twenty characters of 10,000 vertices and 52 joints cost well under a frame (number printed, loose bound)") {
  const size_t n = 10000, joints = 52;
  std::vector<Vertex3D> bind(n);
  std::vector<SkinVertex> skin(n);
  for (size_t i = 0; i < n; ++i) {
    bind[i] = Vertex3D{(float)(i % 100) * 0.01f, (float)(i / 100) * 0.02f, 0, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const size_t j = std::min<size_t>(i / 200, joints - 2);
    skin[i].joint[0] = (uint16_t)j;
    skin[i].joint[1] = (uint16_t)(j + 1);
    skin[i].weight[0] = 0.6f;
    skin[i].weight[1] = 0.4f;
  }
  std::vector<glm::mat4> pose(joints);
  for (size_t k = 0; k < joints; ++k) pose[k] = glm::rotate(glm::mat4(1.f), 0.02f * (float)k, glm::vec3(0, 0, 1));
  std::vector<Vertex3D> out;
  SkinVerticesCpu(bind, skin, pose, out); // warm up
  const auto t0 = std::chrono::steady_clock::now();
  for (int c = 0; c < 20; ++c) SkinVerticesCpu(bind, skin, pose, out);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
  std::printf("  cpu skinning: 20 x 10,000 vertices, 52 joints: %.2f ms (native, this PC, shared)\n", ms);
  CHECK(out.size() == n);
  CHECK(ms < 40.0); // 20 characters well within a 60 fps frame even on a busy machine
}

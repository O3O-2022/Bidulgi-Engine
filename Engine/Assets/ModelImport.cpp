#include "Assets/ModelImport.h"
#include "Assets/AssetImport.h"
#include "Core/DDS.h"
#include "Core/Image.h"
#include "Core/Log.h"
#include <ufbx.h>
#include <algorithm>
#include <cmath>
#include <format>
#include <functional>
#include <fstream>
#include <map>
#include <sstream>

namespace bdg {
namespace fs = std::filesystem;
namespace {

std::string Lower(std::string s) {
  for (char& c : s) c = (char)std::tolower((unsigned char)c);
  return s;
}
std::string ExtOf(const std::string& p) {
  const size_t dot = p.find_last_of('.');
  return dot == std::string::npos ? Lower(p) : Lower(p.substr(dot));
}
fs::path U8(const std::string& s) { return fs::path(std::u8string((const char8_t*)s.c_str())); }
std::string Str(const ufbx_string& s) { return std::string(s.data, s.length); }

glm::mat4 ToGlm(const ufbx_matrix& m) {
  glm::mat4 r(1.f);
  for (int c = 0; c < 4; ++c)
    for (int k = 0; k < 3; ++k) r[c][k] = (float)m.cols[c].v[k];
  return r;
}

// Image bytes into the texture: a DDS stays block-compressed with its mips (the renderer uploads or decodes it),
// anything else is decoded to RGBA8.
bool TakeImage(const uint8_t* data, size_t size, const std::string& name, ImportedTexture& out) {
  if (IsDDS(data, size)) {
    auto dds = std::make_shared<DdsImage>();
    std::string why;
    if (!ParseDDS(data, size, *dds, &why)) {
      LogWarn("model: texture '{}': {}", name, why);
      return false;
    }
    if (dds->format == DdsFormat::BC6H) {
      LogWarn("model: texture '{}' is BC6H (HDR), which is not supported yet", name);
      return false;
    }
    out.w = dds->w;
    out.h = dds->h;
    out.dds = std::move(dds);
    return true;
  }
  return DecodeImageRGBA(data, size, out.w, out.h, out.rgba);
}

// Share of a texture's texels that are see-through (alpha < 0.5), from a small level (DDS) or every 4th texel:
// cut-out textures (leaves, fences, grates) are mostly fully on or off.
float SeeThroughShare(const ImportedTexture& t) {
  std::vector<uint8_t> px;
  int32_t w = 0, h = 0;
  if (t.dds) {
    if (t.dds->format == DdsFormat::BC4 || t.dds->format == DdsFormat::BC5 || t.dds->format == DdsFormat::BGRX8 || t.dds->format == DdsFormat::BGR8) return 0;
    int mip = 0;
    while (mip + 1 < (int)t.dds->mips.size() && std::max(t.dds->w >> (mip + 1), t.dds->h >> (mip + 1)) >= 32) ++mip;
    if (!DecodeDDS(*t.dds, mip, px, w, h)) return 0;
  }
  const std::vector<uint8_t>& src = t.dds ? px : t.rgba;
  const size_t step = t.dds ? 4 : 16;
  size_t clear = 0, n = 0;
  for (size_t i = 3; i < src.size(); i += step, ++n) clear += src[i] < 128;
  return n ? (float)clear / (float)n : 0.f;
}

// Where a texture named `name` is looked for, in order: as written (from the model's folder), then the file name
// alone next to the model (a path from the artist's machine).
std::vector<fs::path> TexturePlaces(const std::string& name, const fs::path& dir) {
  fs::path p = U8(name);
  if (p.is_relative()) p = dir / p;
  return {p, dir / U8(name).filename()};
}

// A texture of the file: embedded bytes, else the file next to the model, else the path written in the file.
bool LoadTexture(const ufbx_texture* t, const fs::path& dir, ImportedTexture& out) {
  out.name = Str(t->relative_filename).empty() ? Str(t->filename) : Str(t->relative_filename);
  if (t->content.size > 0 && TakeImage((const uint8_t*)t->content.data, t->content.size, out.name, out)) return true;
  std::vector<uint8_t> bytes;
  std::error_code ec;
  for (const std::string& cand : {Str(t->relative_filename), Str(t->filename), Str(t->absolute_filename)}) {
    if (cand.empty()) continue;
    for (const fs::path& p : TexturePlaces(cand, dir)) {
      if (!fs::exists(p, ec)) continue;
      if (ReadFileBytes(p, bytes) && TakeImage(bytes.data(), bytes.size(), out.name, out)) return true;
      break;
    }
  }
  return false;
}

// 7-1: the skeleton of every node a skin cluster binds plus their ancestors (the scene root excepted), parents first.
void BuildFbxSkeleton(const ufbx_scene* scene, std::map<const ufbx_node*, int>& nodeJoint, Skeleton& sk) {
  std::map<const ufbx_node*, bool> want;
  std::map<const ufbx_node*, const ufbx_skin_cluster*> firstCluster;
  for (size_t i = 0; i < scene->skin_deformers.count; ++i) {
    const ufbx_skin_deformer* d = scene->skin_deformers.data[i];
    for (size_t c = 0; c < d->clusters.count; ++c) {
      const ufbx_skin_cluster* cl = d->clusters.data[c];
      if (!cl->bone_node) continue;
      firstCluster.emplace(cl->bone_node, cl);
      for (const ufbx_node* n = cl->bone_node; n && !n->is_root; n = n->parent) want[n] = true;
    }
  }
  std::function<void(const ufbx_node*, int)> visit = [&](const ufbx_node* n, int parent) {
    int self = parent;
    if (!n->is_root && want.count(n)) {
      Joint j;
      j.name = Str(n->name);
      j.parent = parent;
      const ufbx_transform& t = n->local_transform;
      j.t = {(float)t.translation.x, (float)t.translation.y, (float)t.translation.z};
      j.r = glm::normalize(glm::quat((float)t.rotation.w, (float)t.rotation.x, (float)t.rotation.y, (float)t.rotation.z));
      j.s = {(float)t.scale.x, (float)t.scale.y, (float)t.scale.z};
      if (auto it = firstCluster.find(n); it != firstCluster.end()) {
        j.skinned = true;
        j.inverseBind = ToGlm(it->second->geometry_to_bone);
      }
      self = nodeJoint[n] = (int)sk.joints.size();
      sk.joints.push_back(std::move(j));
    }
    for (size_t c = 0; c < n->children.count; ++c) visit(n->children.data[c], self);
  };
  if (scene->root_node) visit(scene->root_node, -1);
  int best = -1, bestDepth = 1 << 30;
  for (size_t j = 0; j < sk.joints.size(); ++j) {
    if (!sk.joints[j].skinned) continue;
    int depth = 0;
    for (int p = sk.joints[j].parent; p >= 0; p = sk.joints[p].parent) ++depth;
    if (depth < bestDepth) { best = (int)j; bestDepth = depth; }
  }
  sk.root = best;
}

// 7-1: every animation stack sampled at 30 frames per second (ufbx evaluates layers, curves and constraints); a value
// that never changes keeps one key.
// ANIM-8: normal deltas of a blend shape that has none. Every triangle's face normal is taken before and after the shape at weight 1;
// that change is given to its three corners, then each corner averages it with the corners of the same mesh vertex whose base normal
// points about the same way (so a hard edge keeps its two sides apart, a smooth surface turns as one).
void DeriveMorphNormals(const MeshData& md, const std::vector<uint32_t>& cornerVert, MorphTarget& t) {
  const size_t n = md.vertices.size();
  std::vector<glm::vec3> change(n, glm::vec3(0.f));
  auto pos = [&](size_t i, bool morphed) {
    glm::vec3 p(md.vertices[i].px, md.vertices[i].py, md.vertices[i].pz);
    return morphed && i < t.dPos.size() ? p + t.dPos[i] : p;
  };
  auto face = [&](size_t a, size_t b, size_t c, bool morphed) {
    const glm::vec3 f = glm::cross(pos(b, morphed) - pos(a, morphed), pos(c, morphed) - pos(a, morphed));
    const float l = glm::length(f);
    return l > 1e-12f ? f / l : glm::vec3(0.f);
  };
  for (size_t i = 0; i + 2 < n; i += 3) { // the corners of one triangle are consecutive until the optimiser runs
    const glm::vec3 d = face(i, i + 1, i + 2, true) - face(i, i + 1, i + 2, false);
    for (size_t k = 0; k < 3; ++k) change[i + k] = d;
  }
  std::map<uint32_t, std::vector<size_t>> byVertex;
  for (size_t i = 0; i < n && i < cornerVert.size(); ++i) byVertex[cornerVert[i]].push_back(i);
  t.dNormal.assign(n, glm::vec3(0.f));
  for (const auto& [vert, corners] : byVertex)
    for (size_t i : corners) {
      const glm::vec3 ni(md.vertices[i].nx, md.vertices[i].ny, md.vertices[i].nz);
      glm::vec3 sum(0.f);
      int count = 0;
      for (size_t j : corners)
        if (glm::dot(ni, glm::vec3(md.vertices[j].nx, md.vertices[j].ny, md.vertices[j].nz)) > 0.9f) { sum += change[j]; ++count; }
      t.dNormal[i] = count ? sum / (float)count : glm::vec3(0.f);
    }
}

void ReadFbxClips(const ufbx_scene* scene, const std::map<const ufbx_node*, int>& nodeJoint, const std::map<const ufbx_blend_channel*, int>& morphIndex,
                  std::vector<AnimClip>& clips) {
  constexpr double kRate = 30.0;
  for (size_t si = 0; si < scene->anim_stacks.count; ++si) {
    const ufbx_anim_stack* st = scene->anim_stacks.data[si];
    const double len = std::max(0.0, st->time_end - st->time_begin);
    const size_t frames = (size_t)std::ceil(len * kRate - 1e-6) + 1;
    AnimClip clip;
    clip.name = Str(st->name).empty() ? std::format("Clip{}", si) : Str(st->name);
    if (const size_t bar = clip.name.find('|'); bar != std::string::npos) clip.name = clip.name.substr(bar + 1); // "Armature|Run"
    clip.duration = (float)len;
    for (const auto& [node, joint] : nodeJoint) {
      AnimChannel ch[3];
      for (int k = 0; k < 3; ++k) {
        ch[k].joint = joint;
        ch[k].path = (AnimChannel::Path)k;
        ch[k].times.resize(frames);
        ch[k].values.resize(frames);
      }
      for (size_t f = 0; f < frames; ++f) {
        const double local = std::min(len, f / kRate);
        const ufbx_transform t = ufbx_evaluate_transform(st->anim, node, st->time_begin + local);
        glm::vec4 q((float)t.rotation.x, (float)t.rotation.y, (float)t.rotation.z, (float)t.rotation.w);
        if (f > 0 && glm::dot(q, ch[1].values[f - 1]) < 0.f) q = -q; // keep neighbouring keys on one hemisphere
        ch[0].values[f] = {(float)t.translation.x, (float)t.translation.y, (float)t.translation.z, 0.f};
        ch[1].values[f] = q;
        ch[2].values[f] = {(float)t.scale.x, (float)t.scale.y, (float)t.scale.z, 0.f};
        for (int k = 0; k < 3; ++k) ch[k].times[f] = (float)local;
      }
      for (AnimChannel& c : ch) {
        bool constant = true;
        for (size_t f = 1; f < frames && constant; ++f) constant = glm::all(glm::lessThan(glm::abs(c.values[f] - c.values[0]), glm::vec4(1e-6f)));
        if (constant) {
          c.times.resize(1);
          c.values.resize(1);
        }
        clip.channels.push_back(std::move(c));
      }
    }
    for (const auto& [channel, index] : morphIndex) { // ANIM-8: blend shape weights (ufbx evaluates 0..1), the same 30 fps sampling
      AnimChannel c;
      c.joint = index;
      c.path = AnimChannel::Weight;
      c.times.resize(frames);
      c.values.resize(frames);
      for (size_t f = 0; f < frames; ++f) {
        const double local = std::min(len, f / kRate);
        c.times[f] = (float)local;
        c.values[f] = {(float)ufbx_evaluate_blend_weight(st->anim, channel, st->time_begin + local), 0.f, 0.f, 0.f};
      }
      bool constant = true;
      for (size_t f = 1; f < frames && constant; ++f) constant = std::fabs(c.values[f].x - c.values[0].x) < 1e-6f;
      if (constant) {
        c.times.resize(1);
        c.values.resize(1);
      }
      clip.channels.push_back(std::move(c));
    }
    if (!clip.channels.empty()) clips.push_back(std::move(clip));
  }
}

} // namespace

bool IsModelFile(const std::string& p) {
  const std::string e = ExtOf(p);
  return e == ".glb" || e == ".gltf" || e == ".fbx" || e == ".obj";
}

bool ImportModel(const fs::path& path, ImportedModel& out, std::string* error, bool images) {
  const std::string e = Lower(path.extension().string());
  if (e == ".fbx" || e == ".obj") return ImportFbxObj(path, out, error, images);
  return ImportGltf(path, out, error, images);
}

bool ImportFbxObj(const fs::path& path, ImportedModel& out, std::string* error, bool images) {
  out = {};
  ufbx_load_opts opts = {};
  opts.target_axes = ufbx_axes_right_handed_y_up;
  opts.target_unit_meters = 1.0f;
  opts.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
  opts.generate_missing_normals = true;
  opts.load_external_files = true;            // OBJ .mtl
  opts.ignore_missing_external_files = true;
  ufbx_error err;
  const std::u8string u8 = path.u8string();
  ufbx_scene* scene = ufbx_load_file_len((const char*)u8.data(), u8.size(), &opts, &err);
  if (!scene) {
    if (error) *error = std::string(err.description.data, err.description.length);
    return false;
  }
  const fs::path dir = path.parent_path();

  // materials and their textures (shared textures load once)
  std::map<const ufbx_material*, int> materialIndex;
  std::map<const ufbx_texture*, int> textureIndex;
  auto texture = [&](const ufbx_texture* t, bool srgb) {
    if (!t) return -1;
    if (auto it = textureIndex.find(t); it != textureIndex.end()) return it->second;
    ImportedTexture it;
    it.srgb = srgb;
    int index = -1;
    if (!images) { // skeletons and clips only
    } else if (LoadTexture(t, dir, it)) {
      index = (int)out.textures.size();
      out.textures.push_back(std::move(it));
    } else {
      LogWarn("model: texture '{}' of {} not found; the material uses its colour only", Str(t->filename), path.filename().string());
    }
    textureIndex[t] = index;
    return index;
  };
  auto material = [&](const ufbx_material* m) {
    if (!m) return -1;
    if (auto it = materialIndex.find(m); it != materialIndex.end()) return it->second;
    ImportedMaterial o;
    o.name = Str(m->name);
    const ufbx_material_pbr_maps& p = m->pbr;
    const double factor = p.base_factor.has_value ? p.base_factor.value_real : 1.0;
    o.baseColor[0] = (float)(p.base_color.value_vec4.x * factor);
    o.baseColor[1] = (float)(p.base_color.value_vec4.y * factor);
    o.baseColor[2] = (float)(p.base_color.value_vec4.z * factor);
    o.baseColor[3] = p.opacity.has_value ? (float)p.opacity.value_real : 1.f;
    o.metallic = p.metalness.has_value ? (float)p.metalness.value_real : 0.f; // FBX Phong materials are not metal
    o.roughness = p.roughness.has_value ? (float)std::clamp(p.roughness.value_real, 0.0, 1.0) : 0.6f;
    const double ef = p.emission_factor.has_value ? p.emission_factor.value_real : 1.0;
    for (int k = 0; k < 3; ++k) o.emissive[k] = (float)(p.emission_color.value_vec4.v[k] * ef);
    if (o.baseColor[3] < 0.999f) o.alpha = ImportedMaterial::Alpha::Blend;
    o.baseColorTex = texture(p.base_color.texture, true);
    o.normalTex = texture(p.normal_map.texture, false);
    o.emissiveTex = texture(p.emission_color.texture, true);
    // FBX has no alpha mode: a base colour texture whose texels are partly see-through is a cut-out (Mask)
    if (o.alpha == ImportedMaterial::Alpha::Opaque && o.baseColorTex >= 0 && SeeThroughShare(out.textures[(size_t)o.baseColorTex]) > 0.02f) {
      o.alpha = ImportedMaterial::Alpha::Mask;
      o.alphaCutoff = 0.5f;
    }
    // double-sided: the material's own flag where the exporter wrote one, else the ".DoubleSided" name suffix some
    // exporters use (Amazon Lumberyard Bistro)
    const std::string lname = Lower(o.name);
    o.doubleSided = lname.find("doublesided") != std::string::npos || lname.find("double_sided") != std::string::npos ||
                    (m->features.double_sided.enabled);
    // metal / roughness packed in the FBX "specular" slot, glTF layout (G roughness, B metal), as NVIDIA's ORCA scenes
    // (Bistro: *_Specular.dds) store it; plain specular colour maps are left alone
    if (const ufbx_texture* st = m->fbx.specular_color.texture; st && o.metalRoughTex < 0) {
      const std::string sn = Lower(Str(st->relative_filename).empty() ? Str(st->filename) : Str(st->relative_filename));
      if (sn.find("_specular.") != std::string::npos || sn.find("_orm.") != std::string::npos || sn.find("_metalrough") != std::string::npos) {
        o.metalRoughTex = texture(st, false);
        if (o.metalRoughTex >= 0) {
          o.metallic = 1; // the map carries both (factors multiply it, glTF)
          o.roughness = 1;
        }
      }
    }
    if (o.baseColorTex >= 0) o.baseColor[0] = o.baseColor[1] = o.baseColor[2] = 1.f; // the map carries the colour
    const int index = (int)out.materials.size();
    out.materials.push_back(o);
    materialIndex[m] = index;
    return index;
  };

  // ANIM-8: the blend channels of the file, one weight each by name (a channel named alike in two meshes shares its weight)
  std::map<const ufbx_blend_channel*, int> morphIndex;
  for (size_t mi = 0; mi < scene->meshes.count; ++mi)
    for (const ufbx_blend_deformer* bd : scene->meshes.data[mi]->blend_deformers)
      for (const ufbx_blend_channel* ch : bd->channels) {
        if (!ch->target_shape || morphIndex.count(ch)) continue;
        std::string name = Str(ch->name);
        if (const size_t dot = name.find('.'); dot != std::string::npos && dot + 1 < name.size()) name = name.substr(dot + 1); // "Mesh.Smile"
        if (name.empty()) name = std::format("Target{}", out.morphNames.size());
        auto it = std::find(out.morphNames.begin(), out.morphNames.end(), name);
        if (it == out.morphNames.end()) {
          out.morphNames.push_back(name);
          out.morphRest.push_back((float)ch->weight);
          it = out.morphNames.end() - 1;
        }
        morphIndex[ch] = (int)(it - out.morphNames.begin());
      }

  std::map<const ufbx_node*, int> nodeJoint; // 7-1
  if (scene->skin_deformers.count || (!out.morphNames.empty() && scene->anim_stacks.count)) { // (blend shapes alone: weight clips without a skeleton)
    out.skinned = std::make_shared<SkinnedModelData>();
    BuildFbxSkeleton(scene, nodeJoint, out.skinned->skeleton);
    ReadFbxClips(scene, nodeJoint, morphIndex, out.skinned->clips);
    out.skinned->skeleton.morphNames = out.morphNames;
    out.skinned->skeleton.morphRest = out.morphRest;
  }

  // one primitive per mesh material part; instances per node using the mesh
  std::map<const ufbx_mesh*, std::vector<int>> meshPrims;
  std::vector<uint32_t> tri;
  double cacheBefore = 0, cacheAfter = 0;
  for (size_t mi = 0; mi < scene->meshes.count; ++mi) {
    const ufbx_mesh* mesh = scene->meshes.data[mi];
    tri.resize(mesh->max_face_triangles * 3);
    std::vector<int>& prims = meshPrims[mesh];
    for (size_t pi = 0; pi < mesh->material_parts.count; ++pi) {
      const ufbx_mesh_part& part = mesh->material_parts.data[pi];
      if (part.num_triangles == 0) continue;
      ImportedPrimitive ip;
      ip.material = part.index < mesh->materials.count ? material(mesh->materials.data[part.index]) : -1;
      MeshData& md = ip.mesh;
      const ufbx_skin_deformer* skinDef = out.skinned && mesh->skin_deformers.count ? mesh->skin_deformers.data[0] : nullptr;
      std::vector<const ufbx_blend_channel*> channels; // this mesh's blend channels
      for (const ufbx_blend_deformer* bd : mesh->blend_deformers)
        for (const ufbx_blend_channel* ch : bd->channels)
          if (morphIndex.count(ch)) channels.push_back(ch);
      std::vector<uint32_t> cornerVert; // the mesh vertex of each corner (for the normal deltas)
      ip.morphs.resize(channels.size());
      for (size_t k = 0; k < channels.size(); ++k) ip.morphs[k].index = morphIndex[channels[k]];
      for (size_t fi = 0; fi < part.face_indices.count; ++fi) {
        const ufbx_face face = mesh->faces.data[part.face_indices.data[fi]];
        const uint32_t n = ufbx_triangulate_face(tri.data(), tri.size(), mesh, face);
        for (uint32_t k = 0; k < n * 3; ++k) {
          const uint32_t ix = tri[k];
          Vertex3D v{};
          const ufbx_vec3 p = ufbx_get_vertex_vec3(&mesh->vertex_position, ix);
          v.px = (float)p.x; v.py = (float)p.y; v.pz = (float)p.z;
          if (mesh->vertex_normal.exists) {
            const ufbx_vec3 nn = ufbx_get_vertex_vec3(&mesh->vertex_normal, ix);
            v.nx = (float)nn.x; v.ny = (float)nn.y; v.nz = (float)nn.z;
          } else v.ny = 1;
          if (mesh->vertex_uv.exists) {
            const ufbx_vec2 uv = ufbx_get_vertex_vec2(&mesh->vertex_uv, ix);
            v.u = (float)uv.x;
            v.v = 1.f - (float)uv.y; // FBX / OBJ: v up from the bottom; the engine (like glTF): from the top
          }
          md.indices.push_back((uint32_t)md.vertices.size());
          md.vertices.push_back(v);
          cornerVert.push_back(mesh->vertex_indices.data[ix]);
          for (size_t ch = 0; ch < channels.size(); ++ch) { // the offset of this vertex in each blend shape
            const ufbx_blend_shape* shape = channels[ch]->target_shape;
            const ufbx_vec3 d = ufbx_get_blend_shape_vertex_offset(shape, mesh->vertex_indices.data[ix]);
            ip.morphs[ch].dPos.push_back({(float)d.x, (float)d.y, (float)d.z});
            if (shape->normal_offsets.count == shape->position_offsets.count && shape->normal_offsets.count) { // normals from the file
              const uint32_t oi = ufbx_get_blend_shape_offset_index(shape, mesh->vertex_indices.data[ix]);
              const ufbx_vec3 nd = oi != UFBX_NO_INDEX ? shape->normal_offsets.data[oi] : ufbx_vec3{0, 0, 0};
              ip.morphs[ch].dNormal.push_back({(float)nd.x, (float)nd.y, (float)nd.z});
            }
          }
          if (skinDef) {
            const uint32_t vert = mesh->vertex_indices.data[ix];
            int joints[8];
            float weights[8];
            int count = 0;
            if (vert < skinDef->vertices.count) {
              const ufbx_skin_vertex& sv = skinDef->vertices.data[vert];
              for (uint32_t w = 0; w < sv.num_weights && count < 8; ++w) {
                const ufbx_skin_weight& sw = skinDef->weights.data[sv.weight_begin + w];
                const ufbx_node* bone = sw.cluster_index < skinDef->clusters.count ? skinDef->clusters.data[sw.cluster_index]->bone_node : nullptr;
                const auto it = bone ? nodeJoint.find(bone) : nodeJoint.end();
                joints[count] = it == nodeJoint.end() ? -1 : it->second;
                weights[count++] = (float)sw.weight;
              }
            }
            ip.skin.push_back(MakeSkinVertex(joints, weights, count));
          }
        }
      }
      if (md.indices.empty()) continue;
      for (MorphTarget& t : ip.morphs) // no normals in the file: turn the base normals with the faces (hard edges stay)
        if (t.dNormal.size() != md.vertices.size()) DeriveMorphNormals(md, cornerVert, t);
      out.stats.sourceVertices += md.vertices.size();
      auto [b, a] = !ip.morphs.empty() ? OptimizeMeshMorph(md, ip.skin.empty() ? nullptr : &ip.skin, ip.morphs)
                    : ip.skin.empty()  ? OptimizeMesh(md)
                                       : OptimizeMesh(md, ip.skin);
      cacheBefore += b * md.indices.size();
      cacheAfter += a * md.indices.size();
      out.stats.vertices += md.vertices.size();
      out.stats.triangles += md.indices.size() / 3;
      prims.push_back((int)out.primitives.size());
      out.primitives.push_back(std::move(ip));
    }
  }
  if (out.stats.triangles) {
    out.stats.acmrBefore = (float)(cacheBefore / (out.stats.triangles * 3.0));
    out.stats.acmrAfter = (float)(cacheAfter / (out.stats.triangles * 3.0));
  }
  for (size_t ni = 0; ni < scene->nodes.count; ++ni) {
    const ufbx_node* node = scene->nodes.data[ni];
    if (!node->mesh) continue;
    const glm::mat4 world = ToGlm(node->geometry_to_world);
    for (int prim : meshPrims[node->mesh]) // skinned parts: the joints place them (geometry_to_bone includes the node)
      out.instances.push_back({prim, out.primitives[prim].skin.empty() ? world : glm::mat4(1.f), Str(node->name)});
  }
  ufbx_free_scene(scene);
  if (out.skinned)
    LogInfo("model: {} -> skeleton of {} joints, {} clips", std::string((const char*)path.filename().u8string().c_str()), out.skinned->skeleton.joints.size(),
            out.skinned->clips.size());

  ComputeModelBounds(out);
  if (out.instances.empty()) {
    if (error) *error = "no meshes";
    return false;
  }
  return true;
}

std::vector<std::string> ModelDependencies(const fs::path& path) {
  const std::string e = Lower(path.extension().string());
  if (e == ".gltf") return GltfDependencies(path);
  std::vector<std::string> out;
  if (e != ".obj") return out;
  auto add = [&](std::string p) {
    while (!p.empty() && (p.back() == '\r' || p.back() == ' ')) p.pop_back();
    std::replace(p.begin(), p.end(), '\\', '/');
    if (p.empty() || U8(p).is_absolute() || std::find(out.begin(), out.end(), p) != out.end()) return;
    out.push_back(p);
  };
  auto lines = [](const fs::path& p, auto&& fn) {
    std::ifstream in(p, std::ios::binary);
    for (std::string l; std::getline(in, l);) fn(l);
  };
  std::vector<std::string> mtls;
  lines(path, [&](const std::string& l) {
    if (l.rfind("mtllib ", 0) == 0) mtls.push_back(l.substr(7));
  });
  for (const std::string& m : mtls) {
    const size_t before = out.size();
    add(m);
    if (out.size() == before) continue;
    lines(path.parent_path() / U8(out.back()), [&](const std::string& l) { // map_Kd textures/rock.png (last word = file)
      std::string t = l;
      while (!t.empty() && (t.front() == ' ' || t.front() == '\t')) t.erase(t.begin());
      if (t.rfind("map_", 0) != 0 && t.rfind("bump ", 0) != 0 && t.rfind("norm ", 0) != 0) return;
      const size_t sp = t.find_last_of(" \t");
      if (sp != std::string::npos) add(t.substr(sp + 1));
    });
  }
  return out;
}

bool ModelFiles(const fs::path& path, std::vector<fs::path>& out) {
  const std::string e = Lower(path.extension().string());
  const fs::path dir = path.parent_path();
  std::error_code ec;
  auto add = [&](const fs::path& p) {
    if (fs::is_regular_file(p, ec)) out.push_back(p.lexically_normal());
  };
  if (e == ".gltf" || e == ".glb") {
    std::vector<std::string> uris;
    if (!GltfUris(path, uris)) return false;
    for (const std::string& u : uris) add(dir / U8(u));
    return true;
  }
  if (e != ".fbx" && e != ".obj") return false;
  ufbx_load_opts opts = {};
  opts.ignore_geometry = true;
  opts.ignore_animation = true;
  opts.ignore_embedded = true;
  opts.load_external_files = true; // OBJ .mtl
  opts.ignore_missing_external_files = true;
  ufbx_error err;
  const std::u8string u8 = path.u8string();
  ufbx_scene* scene = ufbx_load_file_len((const char*)u8.data(), u8.size(), &opts, &err);
  if (!scene) return false;
  for (const ufbx_texture* t : scene->textures)
    for (const std::string& name : {Str(t->relative_filename), Str(t->filename), Str(t->absolute_filename)}) {
      if (name.empty()) continue;
      for (const fs::path& p : TexturePlaces(name, dir)) add(p);
    }
  ufbx_free_scene(scene);
  if (e == ".obj") {
    for (const std::string& d : ModelDependencies(path)) add(dir / U8(d)); // mtllib and the map_ lines
    add(fs::path(path).replace_extension(".mtl"));                         // ufbx also finds it by the model's name
  }
  return true;
}

} // namespace bdg

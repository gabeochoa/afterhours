#pragma once

// Low-detail models by vertex clustering, moved here from cartographer's
// mesh_decimate.h where it built the LOD showcase's middle and heavy levels.
//
// Every vertex falls into a cube of side `cell`, vertices sharing a cube
// merge into their average, and triangles that collapse to a line or a point
// drop out. That is the whole algorithm, which is its appeal and its limit:
// it never invents topology and it runs in one pass, but it does not know a
// silhouette from a flat wall, so it spends its triangles evenly where a
// quadric simplifier would spend them on the outline. For the far level of a
// chain, where cards take over soon after, even is enough. For a hero asset
// seen at arm's length it is not, and no cell size will make it so.
//
// UVs take the first vertex in each cluster rather than the average, because
// averaging across a texture atlas lands in whatever sprite sits between the
// two. The seam this leaves is smaller than the bleed it avoids.
//
//   raylib::Model low = mesh_decimate::decimate_model(full, 0.12f);
//   // ... draw it ...
//   mesh_decimate::unload_decimated_model(low);
//
// The result shares the source's textures, so unload it with the function
// above rather than raylib::UnloadModel, which would free textures the
// source is still drawing with. Skinned meshes come back as copies, since
// merging vertices without merging their bone weights tears the skin, and a
// cell so large that every triangle collapses also returns a copy instead of
// an empty mesh. Both cases say so in the log. Indices are 16-bit in raylib,
// so a mesh still over 65,535 clusters after merging is copied too.
//
// Requires a GL context: the meshes it returns are already uploaded, the way
// raylib's loaders return them.

#ifdef AFTER_HOURS_USE_RAYLIB

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <tuple>
#include <vector>

#include <afterhours/src/logging.h>
#include <afterhours/src/plugins/models.h>

namespace afterhours::mesh_decimate {

namespace detail {
template <typename T> inline T *copy_array(const T *src, size_t count) {
  if (src == nullptr || count == 0) return nullptr;
  auto *out = static_cast<T *>(std::calloc(count, sizeof(T)));
  std::memcpy(out, src, count * sizeof(T));
  return out;
}
} // namespace detail

// A deep copy of one mesh's CPU data, skinning included, uploaded fresh. The
// donor copied only positions, normals, UVs, colours and indices, so its
// "copy" quietly dropped tangents and bones.
inline raylib::Mesh copy_mesh(const raylib::Mesh &src) {
  raylib::Mesh out{};
  out.vertexCount = src.vertexCount;
  out.triangleCount = src.triangleCount;
  const auto vertices = static_cast<size_t>(std::max(src.vertexCount, 0));
  out.vertices = detail::copy_array(src.vertices, vertices * 3);
  out.texcoords = detail::copy_array(src.texcoords, vertices * 2);
  out.texcoords2 = detail::copy_array(src.texcoords2, vertices * 2);
  out.normals = detail::copy_array(src.normals, vertices * 3);
  out.tangents = detail::copy_array(src.tangents, vertices * 4);
  out.colors = detail::copy_array(src.colors, vertices * 4);
  out.indices = detail::copy_array(
      src.indices, static_cast<size_t>(std::max(src.triangleCount, 0)) * 3);
  out.animVertices = detail::copy_array(src.animVertices, vertices * 3);
  out.animNormals = detail::copy_array(src.animNormals, vertices * 3);
  out.boneIds = detail::copy_array(src.boneIds, vertices * 4);
  out.boneWeights = detail::copy_array(src.boneWeights, vertices * 4);
  out.boneCount = src.boneCount;
  // boneMatrices belong to the model's animation state, not to a mesh copy,
  // and raylib frees them with the mesh. Sharing the pointer would double
  // free, so a skinned copy still needs its owner to hand matrices back.
  raylib::UploadMesh(&out, false);
  return out;
}

namespace detail {
inline raylib::Mesh decimate_mesh(const raylib::Mesh &src, float cell,
                                  int halvings_left) {
  if (src.vertexCount == 0 || src.vertices == nullptr || cell <= 0.f)
    return copy_mesh(src);
  if (src.boneIds != nullptr) {
    log_warn("mesh_decimate: a skinned mesh cannot be clustered without its "
             "bone weights, copying it whole");
    return copy_mesh(src);
  }
  raylib::BoundingBox bounds = raylib::GetMeshBoundingBox(src);

  std::map<std::tuple<int, int, int>, int> clusters;
  std::vector<std::array<float, 3>> sum_pos;
  std::vector<std::array<float, 3>> sum_normal;
  std::vector<std::array<float, 2>> first_uv;
  std::vector<std::array<float, 4>> sum_color;
  std::vector<int> counts;
  std::vector<int> vertex_cluster(static_cast<size_t>(src.vertexCount), -1);
  const bool has_colors = src.colors != nullptr;

  for (int i = 0; i < src.vertexCount; i++) {
    float x = src.vertices[i * 3 + 0];
    float y = src.vertices[i * 3 + 1];
    float z = src.vertices[i * 3 + 2];
    std::tuple<int, int, int> key{
        static_cast<int>(std::floor((x - bounds.min.x) / cell)),
        static_cast<int>(std::floor((y - bounds.min.y) / cell)),
        static_cast<int>(std::floor((z - bounds.min.z) / cell))};
    auto [it, inserted] =
        clusters.try_emplace(key, static_cast<int>(sum_pos.size()));
    int cluster = it->second;
    if (inserted) {
      sum_pos.push_back({0.f, 0.f, 0.f});
      sum_normal.push_back({0.f, 0.f, 0.f});
      first_uv.push_back({src.texcoords ? src.texcoords[i * 2 + 0] : 0.f,
                          src.texcoords ? src.texcoords[i * 2 + 1] : 0.f});
      sum_color.push_back({0.f, 0.f, 0.f, 0.f});
      counts.push_back(0);
    }
    const auto c = static_cast<size_t>(cluster);
    sum_pos[c][0] += x;
    sum_pos[c][1] += y;
    sum_pos[c][2] += z;
    if (src.normals) {
      sum_normal[c][0] += src.normals[i * 3 + 0];
      sum_normal[c][1] += src.normals[i * 3 + 1];
      sum_normal[c][2] += src.normals[i * 3 + 2];
    }
    if (has_colors)
      for (int k = 0; k < 4; k++)
        sum_color[c][static_cast<size_t>(k)] += src.colors[i * 4 + k];
    counts[c]++;
    vertex_cluster[static_cast<size_t>(i)] = cluster;
  }

  if (sum_pos.size() >= 65535) {
    log_warn("mesh_decimate: {} clusters still exceed raylib's 16-bit "
             "indices, copying the mesh whole",
             sum_pos.size());
    return copy_mesh(src);
  }

  std::vector<unsigned short> indices;
  indices.reserve(static_cast<size_t>(src.triangleCount) * 3);
  for (int t = 0; t < src.triangleCount; t++) {
    int corner[3];
    bool usable = true;
    for (int k = 0; k < 3; k++) {
      int vertex = src.indices ? src.indices[t * 3 + k] : t * 3 + k;
      // A non-indexed mesh whose triangle count outruns its vertices, or an
      // index into nowhere, loses that triangle rather than the process.
      if (vertex < 0 || vertex >= src.vertexCount) {
        usable = false;
        break;
      }
      corner[k] = vertex_cluster[static_cast<size_t>(vertex)];
    }
    if (!usable) continue;
    if (corner[0] == corner[1] || corner[1] == corner[2] ||
        corner[0] == corner[2])
      continue; // collapsed to a line or a point
    for (int k = 0; k < 3; k++)
      indices.push_back(static_cast<unsigned short>(corner[k]));
  }
  if (indices.empty()) {
    // Every triangle was smaller than the cell it sat in, which says the
    // cell is wrong for this mesh rather than that the mesh is irreducible.
    if (halvings_left > 0) return decimate_mesh(src, cell * 0.5f, halvings_left - 1);
    log_warn("mesh_decimate: no cell down to {} leaves a triangle standing, "
             "copying the mesh whole",
             cell);
    return copy_mesh(src);
  }

  raylib::Mesh out{};
  out.vertexCount = static_cast<int>(sum_pos.size());
  out.triangleCount = static_cast<int>(indices.size()) / 3;
  out.vertices = static_cast<float *>(
      std::calloc(sum_pos.size() * 3, sizeof(float)));
  out.normals = static_cast<float *>(
      std::calloc(sum_pos.size() * 3, sizeof(float)));
  out.texcoords = static_cast<float *>(
      std::calloc(sum_pos.size() * 2, sizeof(float)));
  if (has_colors)
    out.colors = static_cast<unsigned char *>(
        std::calloc(sum_pos.size() * 4, sizeof(unsigned char)));
  for (size_t i = 0; i < sum_pos.size(); i++) {
    float count = static_cast<float>(counts[i]);
    for (int k = 0; k < 3; k++)
      out.vertices[i * 3 + static_cast<size_t>(k)] =
          sum_pos[i][static_cast<size_t>(k)] / count;
    float nx = sum_normal[i][0], ny = sum_normal[i][1], nz = sum_normal[i][2];
    float len = std::sqrt(nx * nx + ny * ny + nz * nz);
    if (len < 1e-6f) {
      // Opposing faces merged, or the source had no normals at all.
      nx = 0.f, ny = 1.f, nz = 0.f, len = 1.f;
    }
    out.normals[i * 3 + 0] = nx / len;
    out.normals[i * 3 + 1] = ny / len;
    out.normals[i * 3 + 2] = nz / len;
    out.texcoords[i * 2 + 0] = first_uv[i][0];
    out.texcoords[i * 2 + 1] = first_uv[i][1];
    if (has_colors)
      for (int k = 0; k < 4; k++)
        out.colors[i * 4 + static_cast<size_t>(k)] =
            static_cast<unsigned char>(
                sum_color[i][static_cast<size_t>(k)] / count);
  }
  out.indices = detail::copy_array(indices.data(), indices.size());
  raylib::UploadMesh(&out, false);
  return out;
}

} // namespace detail

// Merges vertices closer than `cell`, in the model's own units.
inline raylib::Mesh decimate_mesh(const raylib::Mesh &src, float cell) {
  return detail::decimate_mesh(src, cell, 8);
}

// Every mesh at a cell of `cell_fraction` of its own largest side, so one
// number works across a scene whose models were authored at different
// scales. cartographer's showcase used 0.12 for its middle level and 0.35
// for the heavy one. Zero or less copies the model.
inline raylib::Model decimate_model(const raylib::Model &src,
                                    float cell_fraction) {
  raylib::Model out{};
  out.meshCount = src.meshCount;
  out.materialCount = src.materialCount;
  out.meshes = static_cast<raylib::Mesh *>(
      std::calloc(static_cast<size_t>(std::max(src.meshCount, 1)),
                  sizeof(raylib::Mesh)));
  out.meshMaterial = detail::copy_array(
      src.meshMaterial, static_cast<size_t>(std::max(src.meshCount, 0)));
  out.materials = static_cast<raylib::Material *>(
      std::calloc(static_cast<size_t>(std::max(src.materialCount, 1)),
                  sizeof(raylib::Material)));
  for (int i = 0; i < src.materialCount; i++) {
    out.materials[i] = src.materials[i];
    // Its own map array, so retinting or reshading the low model does not
    // reach back into the full one. The textures inside stay shared, which
    // is what unload_decimated_model knows about.
    out.materials[i].maps =
        detail::copy_array(src.materials[i].maps, MAX_MATERIAL_MAPS);
  }
  for (int i = 0; i < src.meshCount; i++) {
    if (cell_fraction <= 0.f || src.meshes[i].vertices == nullptr) {
      out.meshes[i] = copy_mesh(src.meshes[i]);
      continue;
    }
    raylib::BoundingBox bounds = raylib::GetMeshBoundingBox(src.meshes[i]);
    float extent = std::max({bounds.max.x - bounds.min.x,
                             bounds.max.y - bounds.min.y,
                             bounds.max.z - bounds.min.z});
    out.meshes[i] = decimate_mesh(src.meshes[i], extent * cell_fraction);
  }
  out.transform = src.transform;
  // No bones: a skinned model's meshes came back as copies, and they draw
  // in bind pose. Posing a low level is work this tool does not pretend to
  // have done.
  out.boneCount = 0;
  out.bones = nullptr;
  return out;
}

// Frees a decimated model without touching the textures it shares with its
// source. raylib::UnloadModel here would leave the full model drawing with
// freed texture ids, which is the bug the donor shipped with.
inline void unload_decimated_model(raylib::Model &model) {
  for (int i = 0; i < model.meshCount; i++) raylib::UnloadMesh(model.meshes[i]);
  for (int i = 0; i < model.materialCount; i++) std::free(model.materials[i].maps);
  std::free(model.meshes);
  std::free(model.meshMaterial);
  std::free(model.materials);
  model = {};
}

} // namespace afterhours::mesh_decimate

#endif // AFTER_HOURS_USE_RAYLIB

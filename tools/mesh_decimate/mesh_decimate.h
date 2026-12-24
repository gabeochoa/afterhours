#pragma once

// Vertex clustering: even spend, no new topology; far levels only. UVs take
// the cluster's first vertex (averaging crosses atlas sprites). Results share
// source textures -- unload_decimated_model, never UnloadModel. Needs GL.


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

inline raylib::Mesh decimate_mesh(const raylib::Mesh &src, float cell) {
  return detail::decimate_mesh(src, cell, 8);
}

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
  out.boneCount = 0;
  out.bones = nullptr;
  return out;
}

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

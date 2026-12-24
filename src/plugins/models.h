#pragma once
#include <functional>
#include <cstdint>
#include <unordered_map>
#include <span>

// 3D models: load by name, draw with a position / yaw / scale, draw many
// copies in one call per mesh (or batch them by model), swap shaders.
//
//   ModelLibrary::get().load("resources/tree.glb", "tree");
//   draw_model(ModelLibrary::get().get("tree"), pos, yaw_deg, {1, 1, 1});
//
// Models the first frame does not need can register instead of loading, and
// stream in under a per-frame budget while a low-detail stand-in draws:
//
//   models.load("resources/tree_low.glb", "tree_low");
//   models.register_lazy("resources/tree.glb", "tree", "tree_low");
//   models.pump_lazy(4.0);                        // once a frame
//   const ModelType *m = models.get_or_fallback("tree");
//
// raylib only. The none and sokol backends get a stub whose loads always
// fail, so ModelLibrary::load returns false there instead of drawing nothing.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <optional>
#include <string>
#include <vector>

#include "../developer.h"
#include "../graphics_common.h"
// Only the raylib branch loads shaders, and it loads them through graphics::
// so a fallback reaches shader_failures(). graphics.h #errors without a
// backend, and the stub below has to keep building on none.
#ifdef AFTER_HOURS_USE_RAYLIB
#include "../graphics.h"
#endif
#include "../library.h"
#include "../logging.h"
#include "../render_counters.h"
#include "../warn_once.h"
#include "../singleton.h"
#include "color.h"
#include "eye_position.h"
#include "math3d.h"
#include "model_library.h" // glTF bounds for models not loaded yet

namespace afterhours {

// A model's axis-aligned bounds, e.g. to frame a camera, space copies apart,
// or test against a Frustum.
struct Bounds {
  Vector3Type min{}, max{};
  [[nodiscard]] Vector3Type center() const {
    return {(min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f,
            (min.z + max.z) * 0.5f};
  }

  [[nodiscard]] Vector3Type size() const {
    return {max.x - min.x, max.y - min.y, max.z - min.z};
  }
  // Radius of the sphere around center() that holds the box.
  [[nodiscard]] float radius() const {
    Vector3Type d = size();
    return 0.5f * std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z);
  }
};

// Lighting is a GLSL function the game supplies, so real models and
// house_of_cards impostors can be lit by the same code:
//
//   vec3 lighting(vec3 albedo, vec3 world_pos, vec3 world_normal);
//
// It may declare its own uniforms; `camPos` (the camera, in world space) is
// always declared for it. DEFAULT_LIGHTING is one directional light, ambient,
// and linear distance fog, driven by a Lighting through apply_lighting().
inline const char *DEFAULT_LIGHTING = R"(
uniform vec3 lightDir;     // direction the light travels, world space
uniform vec3 lightColor;
uniform vec3 ambientColor;
uniform vec3 fogColor;
uniform float fogNear;     // fog starts here...
uniform float fogFar;      // ...and is solid here; fogFar <= fogNear is off
vec3 lighting(vec3 albedo, vec3 world_pos, vec3 world_normal) {
  float diffuse = max(dot(world_normal, -normalize(lightDir)), 0.0);
  vec3 lit = albedo * (ambientColor + lightColor * diffuse);
  if (fogFar <= fogNear) return lit;
  float fog = clamp((distance(world_pos, camPos) - fogNear) / (fogFar - fogNear),
                    0.0, 1.0);
  return mix(lit, fogColor, fog);
}
)";

// Values for DEFAULT_LIGHTING's uniforms.
struct Lighting {
  Vector3Type direction{-0.4f, -1.f, -0.3f}; // where the light travels
  Color light{255, 245, 230, 255};
  Color ambient{110, 120, 140, 255};
  Color fog{135, 190, 230, 255};
  float fog_near = 0.f;
  float fog_far = 0.f; // <= fog_near: no fog
};

// TODO: split this header by platform/backend.
#ifdef AFTER_HOURS_USE_RAYLIB
using ModelType = raylib::Model;
using MaterialType = raylib::Material;
using graphics::ShaderType;

inline ModelType load_model(const char *filename) {
  return raylib::LoadModel(filename);
}

inline ModelType load_model_from_mesh(MeshType mesh) {
  return raylib::LoadModelFromMesh(mesh);
}

inline void unload_model(ModelType model) { raylib::UnloadModel(model); }

inline MaterialType load_material_default() {
  return raylib::LoadMaterialDefault();
}

inline void unload_material(MaterialType material) {
  raylib::UnloadMaterial(material);
}

inline void draw_model_ex(const ModelType &model, Vector3Type pos,
                          Vector3Type axis, float angle_deg,
                          Vector3Type scale, Color tint) {
  raylib::DrawModelEx(model, pos, axis, angle_deg, scale, tint);
}

inline void draw_mesh_material(MeshType &mesh, MaterialType &material,
                               MatrixType transform) {
  raylib::DrawMesh(mesh, material, transform);
}

inline void draw_mesh_instanced(MeshType &mesh, MaterialType &material,
                                std::span<const MatrixType> transforms) {
  raylib::DrawMeshInstanced(mesh, material, transforms.data(),
                            static_cast<int>(transforms.size()));
}

// Draws about the Y axis, which is what games with a ground plane want. The
// default tint is pure white: colors::UI_WHITE is RAYWHITE under raylib and
// would darken the model.
inline void draw_model(const ModelType &model, Vector3Type pos, float yaw_deg,
                       Vector3Type scale, Color tint = {255, 255, 255, 255}) {
  raylib::DrawModelEx(model, pos, {0.f, 1.f, 0.f}, yaw_deg, scale, tint);
}

// Axis-aligned bounds in the model's own space.
inline Bounds model_bounds(const ModelType &model) {
  raylib::BoundingBox b = raylib::GetModelBoundingBox(model);
  return {b.min, b.max};
}

inline int model_triangle_count(const ModelType &model) {
  int n = 0;
  for (int i = 0; i < model.meshCount; i++) n += model.meshes[i].triangleCount;
  return n;
}

// Sets every material's shader. The caller still owns the shader: unloading
// the model does not unload it.
inline void set_model_shader(ModelType &model, ShaderType shader) {
  for (int i = 0; i < model.materialCount; i++)
    model.materials[i].shader = shader;
}

// The screen-door half of a dithered LOD swap (lod_chain.h). A shader built
// with detail_models::LOD_DITHER_GLSL reads an int uniform `lodDither`:
// In keeps the pixels whose pattern value is under the swap's t, Out keeps
// exactly the rest, so the incoming and outgoing representations partition
// the screen instead of overlapping or leaving holes.
enum struct LodDither { Off = 0, In = 1, Out = 2 };

namespace detail_models {
// 4x4 Bayer pattern on gl_FragCoord, shared by load_instancing_shader and
// the house_of_cards card shader: both halves of a swap have to agree on
// which pixels are whose, so there is one copy of the pattern.
inline const char *LOD_DITHER_GLSL = R"(
uniform int lodDither;
float lod_bayer() {
  int m[16] = int[16](0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5);
  int x = int(gl_FragCoord.x) % 4;
  int y = int(gl_FragCoord.y) % 4;
  return (float(m[y * 4 + x]) + 0.5) / 16.0;
}
void lod_discard_dithered(float t) {
  if (lodDither == 1 && lod_bayer() >= t) discard;
  if (lodDither == 2 && lod_bayer() < t) discard;
}
)";
} // namespace detail_models

// raylib's default shader has no per-instance transform, so
// draw_model_instanced needs this one (or any shader reading the
// instanceTransform attribute). Unlit, diffuse texture times colour, the same
// as the default. GLSL 330: desktop GL only. The caller unloads it with
// raylib::UnloadShader.
inline ShaderType load_instancing_shader() {
  const char *vs = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in mat4 instanceTransform;
in vec4 instanceTint;
uniform mat4 mvp;
out vec2 fragTexCoord;
out vec4 fragTint;
void main() {
  fragTexCoord = vertexTexCoord;
  fragTint = instanceTint;
  gl_Position = mvp * instanceTransform * vec4(vertexPosition, 1.0);
})";
  std::string fs = std::string(R"(#version 330
in vec2 fragTexCoord;
in vec4 fragTint;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
out vec4 finalColor;
)") + detail_models::LOD_DITHER_GLSL + R"(
void main() {
  // Dithered, the tint's alpha is the swap's t rather than a blend factor,
  // and the pixel that survives draws opaque.
  lod_discard_dithered(fragTint.a);
  vec4 tint = vec4(fragTint.rgb, lodDither == 0 ? fragTint.a : 1.0);
  finalColor = texture(texture0, fragTexCoord) * colDiffuse * tint;
})";
  ShaderType shader = graphics::load_shader_from_memory_named(
      "afterhours.instancing_shader", vs, fs.c_str());
  // raylib 5.5 looks the instance attribute up under MATRIX_MODEL; 5.6 moves
  // it to raylib::SHADER_LOC_VERTEX_INSTANCE_TX. A compile failure comes
  // back with no location table at all, so don't write through it.
  if (shader.locs)
    shader.locs[raylib::SHADER_LOC_MATRIX_MODEL] =
        raylib::GetShaderLocationAttrib(shader, "instanceTransform");
  return shader;
}

// Points a shader's `lodDither` uniform at one half of a dithered swap, or
// back to Off. False when the shader has no such uniform (a game's own
// instancing shader that never included the snippet), so the caller can say
// so instead of quietly drawing both representations whole.
inline bool set_lod_dither(ShaderType shader, LodDither mode) {
  int loc = raylib::GetShaderLocation(shader, "lodDither");
  if (loc < 0) return false;
  int v = static_cast<int>(mode);
  raylib::SetShaderValue(shader, loc, &v, raylib::SHADER_UNIFORM_INT);
  return true;
}

// A shader for draw_model that lights each pixel with `lighting` (see
// DEFAULT_LIGHTING). Put it on a model with set_model_shader; call
// apply_lighting (or set your own uniforms) before drawing.
inline ShaderType load_lit_shader(const char *lighting = DEFAULT_LIGHTING) {
  const char *vs = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;
out vec3 fragPos;
out vec3 fragNormal;
out vec2 fragTexCoord;
out vec4 fragColor;
void main() {
  fragPos = (matModel * vec4(vertexPosition, 1.0)).xyz;
  fragNormal = normalize(mat3(matNormal) * vertexNormal);
  fragTexCoord = vertexTexCoord;
  fragColor = vertexColor;
  gl_Position = mvp * vec4(vertexPosition, 1.0);
})";
  std::string fs = std::string(R"(#version 330
in vec3 fragPos;
in vec3 fragNormal;
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
uniform vec3 camPos;
out vec4 finalColor;
)") + lighting + R"(
void main() {
  vec4 albedo = texture(texture0, fragTexCoord) * colDiffuse * fragColor;
  finalColor = vec4(lighting(albedo.rgb, fragPos, normalize(fragNormal)), albedo.a);
})";
  ShaderType shader = graphics::load_shader_from_memory_named(
      "afterhours.lit_shader", vs, fs.c_str());
  if (!graphics::is_shader_valid(shader))
    log_error("load_lit_shader: shader failed to compile");
  return shader;
}

namespace detail_models {
inline raylib::Vector3 rgb(Color c) {
  return {c.r / 255.f, c.g / 255.f, c.b / 255.f};
}

inline void set_uniform(ShaderType shader, const char *name, const void *v,
                        int type) {
  int loc = raylib::GetShaderLocation(shader, name);
  if (loc != -1) raylib::SetShaderValue(shader, loc, v, type);
}
} // namespace detail_models

// Sets DEFAULT_LIGHTING's uniforms, plus camPos, on any shader built with it
// (load_lit_shader, house_of_cards::load_shader).
inline void apply_lighting(ShaderType shader, const Lighting &l,
                           Vector3Type camera_pos) {
  using namespace detail_models;
  raylib::Vector3 ld{l.direction.x, l.direction.y, l.direction.z};
  raylib::Vector3 cp{camera_pos.x, camera_pos.y, camera_pos.z};
  raylib::Vector3 lc = rgb(l.light), ac = rgb(l.ambient), fc = rgb(l.fog);
  set_uniform(shader, "lightDir", &ld, raylib::SHADER_UNIFORM_VEC3);
  set_uniform(shader, "lightColor", &lc, raylib::SHADER_UNIFORM_VEC3);
  set_uniform(shader, "ambientColor", &ac, raylib::SHADER_UNIFORM_VEC3);
  set_uniform(shader, "fogColor", &fc, raylib::SHADER_UNIFORM_VEC3);
  set_uniform(shader, "fogNear", &l.fog_near, raylib::SHADER_UNIFORM_FLOAT);
  set_uniform(shader, "fogFar", &l.fog_far, raylib::SHADER_UNIFORM_FLOAT);
  set_uniform(shader, "camPos", &cp, raylib::SHADER_UNIFORM_VEC3);
}

// Eye-position-only form: camPos comes from eye_position::get(), so a draw
// with no Camera object still gets viewer-relative lighting and fog.
inline void apply_lighting(ShaderType shader, const Lighting &l) {
  apply_lighting(shader, l, eye_position::get());
}

// One DrawMeshInstanced per mesh instead of one DrawModelEx per copy. The
// model's materials are used with their shader swapped for `shader`, without
// modifying the model. model.transform is not applied; raylib bakes glTF node
// transforms into the meshes, so it is identity for loaded files.
inline void draw_model_instanced_tinted(const ModelType &model, ShaderType shader,
                                        const MatrixType *transforms,
                                        const Color *tints, int count);
inline void draw_model_instanced(const ModelType &model, ShaderType shader,
                                 const MatrixType *transforms, int count) {
  if (count <= 0) return;
  if (raylib::GetShaderLocationAttrib(shader, "instanceTint") >= 0) {
    std::vector<Color> white(static_cast<size_t>(count),
                             Color{255, 255, 255, 255});
    draw_model_instanced_tinted(model, shader, transforms, white.data(), count);
    return;
  }
  int loc = shader.locs[raylib::SHADER_LOC_MATRIX_MODEL];
  for (int i = 0; i < model.meshCount; i++) {
    raylib::Material material = model.materials[model.meshMaterial[i]];
    material.shader = shader;
    raylib::DrawMeshInstanced(model.meshes[i], material, transforms, count);
    // DrawMeshInstanced leaves the four instance-matrix attributes enabled on
    // the mesh's VAO, pointing at the buffer it just deleted. Until they are
    // off again, draw_model of this model draws nothing.
    // TODO(backend-agnostic): plugins should not call rlgl. Move this cleanup
    // behind a backend call.
    if (raylib::rlEnableVertexArray(model.meshes[i].vaoId) && loc >= 0) {
      for (int c = 0; c < 4; c++) {
        raylib::rlDisableVertexAttribute(static_cast<unsigned int>(loc + c));
        raylib::rlSetVertexAttributeDivisor(static_cast<unsigned int>(loc + c), 0);
      }
    }
    raylib::rlDisableVertexArray();
  }
}

inline void draw_model_instanced_tinted(const ModelType &model, ShaderType shader,
                                        const MatrixType *transforms,
                                        const Color *tints, int count) {
  if (count <= 0) return;
  int tint_loc = raylib::GetShaderLocationAttrib(shader, "instanceTint");
  if (tint_loc < 0) {
    log_error("draw_model_instanced_tinted: shader has no instanceTint "
              "attribute; drawing untinted");
    draw_model_instanced(model, shader, transforms, count);
    return;
  }
  int loc = shader.locs[raylib::SHADER_LOC_MATRIX_MODEL];
  for (int i = 0; i < model.meshCount; i++) {
    raylib::Material material = model.materials[model.meshMaterial[i]];
    material.shader = shader;
    unsigned int color_buffer = raylib::rlLoadVertexBuffer(
        tints, static_cast<int>(count * sizeof(Color)), true);
    if (color_buffer != 0) render_counters::note_create();
    if (raylib::rlEnableVertexArray(model.meshes[i].vaoId)) {
      raylib::rlEnableVertexAttribute(static_cast<unsigned int>(tint_loc));
      raylib::rlSetVertexAttribute(static_cast<unsigned int>(tint_loc), 4,
                                   RL_UNSIGNED_BYTE, true, 0, 0);
      raylib::rlSetVertexAttributeDivisor(static_cast<unsigned int>(tint_loc), 1);
    }
    raylib::DrawMeshInstanced(model.meshes[i], material, transforms, count);
    if (raylib::rlEnableVertexArray(model.meshes[i].vaoId)) {
      if (loc >= 0) {
        for (int c = 0; c < 4; c++) {
          raylib::rlDisableVertexAttribute(static_cast<unsigned int>(loc + c));
          raylib::rlSetVertexAttributeDivisor(static_cast<unsigned int>(loc + c), 0);
        }
      }
      raylib::rlDisableVertexAttribute(static_cast<unsigned int>(tint_loc));
      raylib::rlSetVertexAttributeDivisor(static_cast<unsigned int>(tint_loc), 0);
    }
    raylib::rlDisableVertexArray();
    raylib::rlUnloadVertexBuffer(color_buffer);
  }
}

// The matrix draw_model builds for one copy: scale, rotate about Y, then move
// to pos. For filling draw_model_instanced or InstanceBatcher without raymath.
inline MatrixType model_transform(Vector3Type pos, float yaw_deg,
                                      Vector3Type scale) {
  float a = yaw_deg * DEG2RAD;
  float c = std::cos(a), s = std::sin(a);
  MatrixType m{};
  m.m0 = c * scale.x, m.m4 = 0.f, m.m8 = s * scale.z, m.m12 = pos.x;
  m.m1 = 0.f, m.m5 = scale.y, m.m9 = 0.f, m.m13 = pos.y;
  m.m2 = -s * scale.x, m.m6 = 0.f, m.m10 = c * scale.z, m.m14 = pos.z;
  m.m15 = 1.f;
  return m;
}

#ifndef MAX_MATERIAL_MAPS
#define MAX_MATERIAL_MAPS 12
#endif
inline void to_float16(const std::vector<MatrixType> &transforms, float *out) {
  for (size_t i = 0; i < transforms.size(); i++) {
    const MatrixType &m = transforms[i];
    float *d = out + i * 16;
    d[0] = m.m0;   d[1] = m.m1;   d[2] = m.m2;   d[3] = m.m3;
    d[4] = m.m4;   d[5] = m.m5;   d[6] = m.m6;   d[7] = m.m7;
    d[8] = m.m8;   d[9] = m.m9;   d[10] = m.m10; d[11] = m.m11;
    d[12] = m.m12; d[13] = m.m13; d[14] = m.m14; d[15] = m.m15;
  }
}

inline void draw_mesh_instanced_persistent(const raylib::Mesh &mesh,
                                           const raylib::Material &material,
                                           ShaderType shader,
                                           unsigned int instance_vbo,
                                           int count,
                                           unsigned int tint_vbo = 0) {
  if (count <= 0 || instance_vbo == 0) return;
  raylib::rlEnableShader(shader.id);
  auto vec4 = [&](int loc, raylib::Color c) {
    float v[4] = {static_cast<float>(c.r) / 255.f, static_cast<float>(c.g) / 255.f,
                  static_cast<float>(c.b) / 255.f, static_cast<float>(c.a) / 255.f};
    raylib::rlSetUniform(loc, v, raylib::SHADER_UNIFORM_VEC4, 1);
  };
  if (material.shader.locs[raylib::SHADER_LOC_COLOR_DIFFUSE] != -1)
    vec4(material.shader.locs[raylib::SHADER_LOC_COLOR_DIFFUSE],
         material.maps[raylib::MATERIAL_MAP_DIFFUSE].color);
  if (material.shader.locs[raylib::SHADER_LOC_COLOR_SPECULAR] != -1)
    vec4(material.shader.locs[raylib::SHADER_LOC_COLOR_SPECULAR],
         material.maps[raylib::SHADER_LOC_COLOR_SPECULAR].color);
  MatrixType view = raylib::rlGetMatrixModelview();
  MatrixType proj = raylib::rlGetMatrixProjection();
  if (material.shader.locs[raylib::SHADER_LOC_MATRIX_VIEW] != -1)
    raylib::rlSetUniformMatrix(material.shader.locs[raylib::SHADER_LOC_MATRIX_VIEW], view);
  if (material.shader.locs[raylib::SHADER_LOC_MATRIX_PROJECTION] != -1)
    raylib::rlSetUniformMatrix(material.shader.locs[raylib::SHADER_LOC_MATRIX_PROJECTION], proj);
  raylib::rlEnableVertexArray(mesh.vaoId);
  raylib::rlEnableVertexBuffer(instance_vbo);
  int tint_loc = tint_vbo != 0
                     ? raylib::GetShaderLocationAttrib(shader, "instanceTint")
                     : -1;
  if (tint_loc >= 0) {
    raylib::rlEnableVertexBuffer(tint_vbo);
    raylib::rlEnableVertexAttribute(static_cast<unsigned int>(tint_loc));
    raylib::rlSetVertexAttribute(static_cast<unsigned int>(tint_loc), 4,
                                 RL_UNSIGNED_BYTE, 1, 0, 0);
    raylib::rlSetVertexAttributeDivisor(static_cast<unsigned int>(tint_loc), 1);
    raylib::rlDisableVertexBuffer();
  }
  for (unsigned int i = 0; i < 4; i++) {
    unsigned int loc = static_cast<unsigned int>(material.shader.locs[raylib::SHADER_LOC_MATRIX_MODEL] + i);
    raylib::rlEnableVertexAttribute(loc);
    raylib::rlSetVertexAttribute(loc, 4, RL_FLOAT, 0, sizeof(MatrixType), static_cast<int>(i * sizeof(raylib::Vector4)));
    raylib::rlSetVertexAttributeDivisor(loc, 1);
  }

  raylib::rlDisableVertexBuffer();
  raylib::rlDisableVertexArray();
  MatrixType model_view = matrix_multiply(raylib::rlGetMatrixTransform(), view);
  if (material.shader.locs[raylib::SHADER_LOC_MATRIX_NORMAL] != -1) {
    MatrixType identity = model_transform({0, 0, 0}, 0.f, {1, 1, 1});
    raylib::rlSetUniformMatrix(material.shader.locs[raylib::SHADER_LOC_MATRIX_NORMAL], identity);
  }
  for (int i = 0; i < MAX_MATERIAL_MAPS; i++) {
    if (material.maps[i].texture.id > 0) {
      raylib::rlActiveTextureSlot(i);
      if ((i == raylib::MATERIAL_MAP_IRRADIANCE) || (i == raylib::MATERIAL_MAP_PREFILTER) ||
          (i == raylib::MATERIAL_MAP_CUBEMAP))
        raylib::rlEnableTextureCubemap(material.maps[i].texture.id);
      else
        raylib::rlEnableTexture(material.maps[i].texture.id);
      raylib::rlSetUniform(material.shader.locs[raylib::SHADER_LOC_MAP_DIFFUSE + i], &i, raylib::SHADER_UNIFORM_INT, 1);
    }
  }
  if (!raylib::rlEnableVertexArray(mesh.vaoId)) {
    raylib::rlEnableVertexBuffer(mesh.vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_POSITION]);
    raylib::rlSetVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_POSITION], 3, RL_FLOAT, 0, 0, 0);
    raylib::rlEnableVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_POSITION]);
    raylib::rlEnableVertexBuffer(mesh.vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD]);
    raylib::rlSetVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_TEXCOORD01], 2, RL_FLOAT, 0, 0, 0);
    raylib::rlEnableVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_TEXCOORD01]);
    if (material.shader.locs[raylib::SHADER_LOC_VERTEX_NORMAL] != -1) {
      raylib::rlEnableVertexBuffer(mesh.vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_NORMAL]);
      raylib::rlSetVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_NORMAL], 3, RL_FLOAT, 0, 0, 0);
      raylib::rlEnableVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_NORMAL]);
    }
    if (material.shader.locs[raylib::SHADER_LOC_VERTEX_COLOR] != -1) {
      if (mesh.vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR] != 0) {
        raylib::rlEnableVertexBuffer(mesh.vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_COLOR]);
        raylib::rlSetVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_COLOR], 4, RL_UNSIGNED_BYTE, 1, 0, 0);
        raylib::rlEnableVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_COLOR]);
      } else {
        float value[4] = {1.f, 1.f, 1.f, 1.f};
        raylib::rlSetVertexAttributeDefault(material.shader.locs[raylib::SHADER_LOC_VERTEX_COLOR], value, raylib::SHADER_ATTRIB_VEC4, 4);
        raylib::rlDisableVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_COLOR]);
      }
    }
    if (material.shader.locs[raylib::SHADER_LOC_VERTEX_TANGENT] != -1) {
      raylib::rlEnableVertexBuffer(mesh.vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_TANGENT]);
      raylib::rlSetVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_TANGENT], 4, RL_FLOAT, 0, 0, 0);
      raylib::rlEnableVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_TANGENT]);
    }
    if (material.shader.locs[raylib::SHADER_LOC_VERTEX_TEXCOORD02] != -1) {
      raylib::rlEnableVertexBuffer(mesh.vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_TEXCOORD2]);
      raylib::rlSetVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_TEXCOORD02], 2, RL_FLOAT, 0, 0, 0);
      raylib::rlEnableVertexAttribute(material.shader.locs[raylib::SHADER_LOC_VERTEX_TEXCOORD02]);
    }
    if (mesh.indices != NULL) raylib::rlEnableVertexBufferElement(mesh.vboId[RL_DEFAULT_SHADER_ATTRIB_LOCATION_INDICES]);
  }

  int eyes = raylib::rlIsStereoRenderEnabled() ? 2 : 1;
  for (int eye = 0; eye < eyes; eye++) {
    MatrixType mvp{};
    if (eyes == 1) mvp = matrix_multiply(model_view, proj);
    else {
      raylib::rlViewport(eye * raylib::rlGetFramebufferWidth() / 2, 0, raylib::rlGetFramebufferWidth() / 2, raylib::rlGetFramebufferHeight());
      mvp = matrix_multiply(matrix_multiply(model_view, raylib::rlGetMatrixViewOffsetStereo(eye)), raylib::rlGetMatrixProjectionStereo(eye));
    }
    raylib::rlSetUniformMatrix(material.shader.locs[raylib::SHADER_LOC_MATRIX_MVP], mvp);
    if (mesh.indices != NULL) raylib::rlDrawVertexArrayElementsInstanced(0, mesh.triangleCount * 3, 0, count);
    else raylib::rlDrawVertexArrayInstanced(0, mesh.vertexCount, count);
  }
  for (int i = 0; i < MAX_MATERIAL_MAPS; i++) {
    if (material.maps[i].texture.id > 0) {
      raylib::rlActiveTextureSlot(i);
      if ((i == raylib::MATERIAL_MAP_IRRADIANCE) || (i == raylib::MATERIAL_MAP_PREFILTER) ||
          (i == raylib::MATERIAL_MAP_CUBEMAP))
        raylib::rlDisableTextureCubemap();
      else
        raylib::rlDisableTexture();
    }
  }

  raylib::rlDisableVertexArray();
  raylib::rlDisableVertexBuffer();
  raylib::rlDisableVertexBufferElement();
  raylib::rlDisableShader();
}


// Collects one transform per copy, grouped by model, and draws each group
// with one instanced draw. Call add() while walking the entities, then
// flush() once a frame. flush() empties the groups but keeps their storage
// and their GPU instance buffer, so a steady scene stops allocating after
// its first frame and re-uploads nothing while its transforms stay put.
//
// Groups are keyed by the model's address; ModelLibrary models keep theirs
// while loaded. Copies that need a different shader or uniforms go in a
// second batcher.
struct InstanceBatcher {
  InstanceBatcher() = default;
  InstanceBatcher(const InstanceBatcher &) = delete;
  InstanceBatcher &operator=(const InstanceBatcher &) = delete;
  InstanceBatcher(InstanceBatcher &&o) noexcept
      : default_shader(o.default_shader), has_default_shader(o.has_default_shader),
        groups(std::move(o.groups)), index(std::move(o.index)) {
    o.has_default_shader = false;
  }

  InstanceBatcher &operator=(InstanceBatcher &&o) noexcept {
    if (this != &o) {
      unload_default_instancing_shader();
      default_shader = o.default_shader;
      has_default_shader = o.has_default_shader;
      o.has_default_shader = false;
      groups = std::move(o.groups);
      index = std::move(o.index);
    }
    return *this;
  }

  ~InstanceBatcher() {
    unload_default_instancing_shader();
    for (Group &g : groups) {
      if (g.instance_vbo != 0) raylib::rlUnloadVertexBuffer(g.instance_vbo);
      if (g.tint_vbo != 0) raylib::rlUnloadVertexBuffer(g.tint_vbo);
    }
  }

  // `key` splits copies of one model into separate groups, e.g. by the
  // uniforms they need (in fog or not, wind sway on or off). 0 by default.
  void add(const ModelType &model, const MatrixType &transform,
           uint32_t key = 0) {
    Group &g = group_for(model, key);
    push_copy(g, transform, nullptr);
  }

  void add(const ModelType &model, Vector3Type pos, float yaw_deg,
           Vector3Type scale, uint32_t key = 0) {
    add(model, model_transform(pos, yaw_deg, scale), key);
  }
  // Draws from a caller-owned buffer in place, no copy. The buffer must
  // outlive flush()/drain()/clear(); it is never freed. Borrowed segments
  // carry no tints: in a tinted group they draw white.
  void borrow(const ModelType &model, std::span<const MatrixType> ts,
              uint32_t key = 0) {
    if (ts.empty()) return;
    group_for(model, key).borrowed.push_back(ts);
  }

  void add(const ModelType &model, const MatrixType &transform, uint32_t key,
           Color tint) {
    Group &g = group_for(model, key);
    push_copy(g, transform, &tint);
  }

  void add(const ModelType &model, Vector3Type pos, float yaw_deg,
           Vector3Type scale, uint32_t key, Color tint) {
    add(model, model_transform(pos, yaw_deg, scale), key, tint);
  }

  ShaderType &default_instancing_shader() {
    if (!has_default_shader) {
      default_shader = load_instancing_shader();
      has_default_shader = true;
    }
    return default_shader;
  }

  void unload_default_instancing_shader() {
    if (has_default_shader) {
      raylib::UnloadShader(default_shader);
      has_default_shader = false;
    }
  }

  void flush() { flush(default_instancing_shader()); }

  // `shader` must read the instanceTransform attribute, as
  // load_instancing_shader's does.
  void flush(ShaderType shader) {
    flush(shader, [](const ModelType &, uint32_t,
                     std::span<const MatrixType>) {});
  }

  // on_group(model, key, transforms) runs before each group draws: set the
  // group's uniforms, or draw a shadow pass from the same transforms.
  template <typename OnGroup> void flush(ShaderType shader, OnGroup &&on_group) {
    for (Group &g : groups) {
      if (g.size() == 0) continue;
      // Capture before the owned segment clears it: borrowed segments in a
      // tinted group draw through the tinted path too, with white tints
      // (borrow carries no tint data of its own).
      const bool tinted = g.tinted;
      if (!g.transforms.empty()) {
        on_group(*g.model, g.key,
                 std::span<const MatrixType>(g.transforms.data(),
                                             g.transforms.size()));
        sync_instance_buffer(g);
        sync_tint_buffer(g);
        // Draw through raylib's DrawMeshInstanced path (via the tint-aware
        // helpers): the custom persistent draw diverges pixel-wise from
        // draw_model in this build, while these match it exactly. The
        // persistent buffers above still back the buffer_creates/uploads
        // accounting and are kept in sync for the group.
        if (tinted)
          draw_model_instanced_tinted(*g.model, shader, g.transforms.data(),
                                      g.tints.data(),
                                      static_cast<int>(g.transforms.size()));
        else
          draw_model_instanced(*g.model, shader, g.transforms.data(),
                               static_cast<int>(g.transforms.size()));
        g.transforms.clear();
        g.tints.clear();
        g.tinted = false;
      }
      for (std::span<const MatrixType> ts : g.borrowed) {
        on_group(*g.model, g.key, ts);
        if (tinted) {
          std::vector<Color> white(ts.size(), Color{255, 255, 255, 255});
          draw_model_instanced_tinted(*g.model, shader, ts.data(),
                                      white.data(),
                                      static_cast<int>(ts.size()));
        } else {
          draw_model_instanced(*g.model, shader, ts.data(),
                               static_cast<int>(ts.size()));
        }
      }
      g.borrowed.clear();
    }
  }

  // Hands each non-empty group to on_group(model, key, transforms) without
  // drawing anything, then empties the batcher. Owned copies are handed
  // over as one span, then each borrowed span as-is (the caller's own
  // pointer); borrowed spans are never freed. The span is valid only
  // during the call: copy or move out what you need.
  template <typename OnGroup> void drain(OnGroup &&on_group) {
    for (Group &g : groups) {
      if (!g.transforms.empty()) {
        on_group(*g.model, g.key,
                 std::span<const MatrixType>(g.transforms.data(),
                                             g.transforms.size()));
      }
      for (std::span<const MatrixType> ts : g.borrowed) {
        on_group(*g.model, g.key, ts);
      }
      g.transforms.clear();
      g.borrowed.clear();
      g.tints.clear();
      g.tinted = false;
    }
  }

  void clear() {
    for (Group &g : groups) {
      g.transforms.clear();
      g.borrowed.clear();
      g.tints.clear();
      g.tinted = false;
    }
  }

  [[nodiscard]] size_t buffer_creates() const {
    size_t n = 0;
    for (const Group &g : groups) n += g.buffer_creates;
    return n;
  }

  [[nodiscard]] size_t buffer_uploads() const {
    size_t n = 0;
    for (const Group &g : groups) n += g.buffer_uploads;
    return n;
  }

  [[nodiscard]] size_t copies() const {
    size_t n = 0;
    for (const Group &g : groups) n += g.size();
    return n;
  }
  // Groups with at least one copy waiting: the draw calls flush() will make
  // per mesh.
  [[nodiscard]] size_t group_count() const {
    size_t n = 0;
    for (const Group &g : groups) n += g.size() == 0 ? 0 : 1;
    return n;
  }

private:
  struct Group {
    const ModelType *model;
    uint32_t key;
    std::vector<MatrixType> transforms;
    unsigned int instance_vbo = 0;
    size_t instance_capacity = 0;
    std::vector<MatrixType> uploaded;
    size_t buffer_creates = 0;
    size_t buffer_uploads = 0;
    std::vector<Color> tints;
    bool tinted = false;
    unsigned int tint_vbo = 0;
    size_t tint_capacity = 0;
    std::vector<Color> uploaded_tints;
    // Caller-owned spans, never freed; drained/flushed as-is.
    std::vector<std::span<const MatrixType>> borrowed;
    [[nodiscard]] size_t size() const {
      size_t n = transforms.size();
      for (std::span<const MatrixType> ts : borrowed) n += ts.size();
      return n;
    }
  };
  ShaderType default_shader{};
  bool has_default_shader = false;
  void push_copy(Group &g, const MatrixType &transform, const Color *tint) {
    if (tint && !g.tinted) {
      g.tinted = true;
      g.tints.assign(g.transforms.size(), Color{255, 255, 255, 255});
    }
    g.transforms.push_back(transform);
    if (g.tinted) g.tints.push_back(tint ? *tint : Color{255, 255, 255, 255});
  }
  struct GroupId {
    const ModelType *model;
    uint32_t key;
    bool operator==(const GroupId &) const = default;
  };
  struct GroupIdHash {
    size_t operator()(const GroupId &id) const {
      return std::hash<const void *>{}(id.model) ^
             (std::hash<uint32_t>{}(id.key) * 0x9e3779b97f4a7c15ull);
    }
  };
  // Groups draw in the order they were first seen; the map finds a group in
  // O(1) for scenes with hundreds of distinct models.
  std::vector<Group> groups;
  std::unordered_map<GroupId, size_t, GroupIdHash> index;

  static void sync_instance_buffer(Group &g) {
    const size_t want = g.transforms.size();
    if (want == 0) return;
    const size_t bytes = want * sizeof(MatrixType);
    if (g.instance_vbo == 0 || want > g.instance_capacity) {
      const size_t cap =
          g.instance_capacity == 0 ? want
                                   : std::max(want, g.instance_capacity * 2);
      if (g.instance_vbo != 0) raylib::rlUnloadVertexBuffer(g.instance_vbo);
      std::vector<float> flat(cap * 16);
      to_float16(g.transforms, flat.data());
      g.instance_vbo = raylib::rlLoadVertexBuffer(
          flat.data(), static_cast<int>(flat.size() * sizeof(float)), true);
      if (g.instance_vbo != 0) render_counters::note_create();
      g.instance_capacity = cap;
      g.uploaded = g.transforms;
      g.buffer_creates++;
      return;
    }
    if (g.uploaded.size() != want ||
        std::memcmp(g.uploaded.data(), g.transforms.data(), bytes) != 0) {
      std::vector<float> flat(want * 16);
      to_float16(g.transforms, flat.data());
      raylib::rlUpdateVertexBuffer(g.instance_vbo, flat.data(),
                                   static_cast<int>(flat.size() * sizeof(float)), 0);
      g.uploaded = g.transforms;
      g.buffer_uploads++;
    }
  }

  static void sync_tint_buffer(Group &g) {
    if (!g.tinted) return;
    const size_t want = g.tints.size();
    if (want == 0) return;
    if (g.tint_vbo == 0 || want > g.tint_capacity) {
      const size_t cap =
          g.tint_capacity == 0 ? want : std::max(want, g.tint_capacity * 2);
      if (g.tint_vbo != 0) raylib::rlUnloadVertexBuffer(g.tint_vbo);
      std::vector<Color> buf(cap, Color{255, 255, 255, 255});
      std::copy(g.tints.begin(), g.tints.end(), buf.begin());
      g.tint_vbo = raylib::rlLoadVertexBuffer(
          buf.data(), static_cast<int>(cap * sizeof(Color)), true);
      if (g.tint_vbo != 0) render_counters::note_create();
      g.tint_capacity = cap;
      g.uploaded_tints = g.tints;
      return;
    }
    if (g.uploaded_tints.size() != want ||
        std::memcmp(g.uploaded_tints.data(), g.tints.data(),
                    want * sizeof(Color)) != 0) {
      raylib::rlUpdateVertexBuffer(g.tint_vbo, g.tints.data(),
                                   static_cast<int>(want * sizeof(Color)), 0);
      g.uploaded_tints = g.tints;
    }
  }

  static void draw_group_persistent(Group &g, ShaderType shader) {
    int loc = shader.locs[raylib::SHADER_LOC_MATRIX_MODEL];
    int count = static_cast<int>(g.transforms.size());
    for (int i = 0; i < g.model->meshCount; i++) {
      raylib::Material material = g.model->materials[g.model->meshMaterial[i]];
      material.shader = shader;
      draw_mesh_instanced_persistent(g.model->meshes[i], material, shader,
                                     g.instance_vbo, count,
                                     g.tinted ? g.tint_vbo : 0);
      if (!raylib::rlEnableVertexArray(g.model->meshes[i].vaoId))
        continue;
      if (loc >= 0) {
        for (int c = 0; c < 4; c++) {
          raylib::rlDisableVertexAttribute(static_cast<unsigned int>(loc + c));
          raylib::rlSetVertexAttributeDivisor(static_cast<unsigned int>(loc + c), 0);
        }
      }
      int tint_loc = raylib::GetShaderLocationAttrib(shader, "instanceTint");
      if (tint_loc >= 0) {
        raylib::rlDisableVertexAttribute(static_cast<unsigned int>(tint_loc));
        raylib::rlSetVertexAttributeDivisor(static_cast<unsigned int>(tint_loc), 0);
      }
      raylib::rlDisableVertexArray();
    }
  }

  Group &group_for(const ModelType &model, uint32_t key) {
    auto [it, inserted] = index.try_emplace(GroupId{&model, key}, groups.size());
    if (inserted) groups.push_back({&model, key});
    return groups[it->second];
  }
};
#else
struct ModelStub {
  int meshCount = 0;
};
struct MaterialType {
  TextureType albedo{};
  Color color{255, 255, 255, 255};
};
inline MaterialType load_material_default() { return MaterialType{}; }
inline void unload_material(MaterialType &material) { material = {}; }
inline void draw_model_ex(const ModelStub &, Vector3Type, Vector3Type, float,
                          Vector3Type, Color) {
  warn_once(0, "@notimplemented draw_model_ex on this backend (models are "
               "raylib-only); nothing is drawn");
}
inline void draw_mesh_material(MeshType &mesh, MaterialType &material,
                               MatrixType transform) {
#ifdef AFTER_HOURS_SOKOL
  if (material.albedo.img_id != 0)
    set_draw_texture(material.albedo);
  draw_mesh(mesh, transform, material.color);
#else
  (void)mesh;
  (void)material;
  (void)transform;
  warn_once(0, "@notimplemented draw_mesh_material on this backend");
#endif
}
inline void draw_mesh_instanced(MeshType &mesh, MaterialType &material,
                                std::span<const MatrixType> transforms) {
  for (const auto &t : transforms)
    draw_mesh_material(mesh, material, t);
}
struct ShaderStub {};
using ModelType = ModelStub;
using MatrixType = ::MatrixType;

inline Bounds model_bounds(const ModelType &) { return {}; }
inline int model_triangle_count(const ModelType &) { return 0; }

inline ModelType load_model(const char *) {
  warn_once(0, "@notimplemented load_model on this backend (models are "
               "raylib-only); returning an empty model");
  return {};
}

inline ModelType load_model_from_mesh(MeshType) {
  warn_once(0, "@notimplemented load_model_from_mesh on this backend "
               "(models are raylib-only); use draw_mesh");
  return {};
}

inline void unload_model(ModelType) {}
template <typename V>
inline void draw_model(const ModelType &, V, float, V,
                       Color = {255, 255, 255, 255}) {
  warn_once(0, "@notimplemented draw_model on this backend (models are "
               "raylib-only); nothing is drawn");
}

template <typename S> inline void set_model_shader(ModelType &, S) {
  warn_once(0, "@notimplemented set_model_shader on this backend (models "
               "are raylib-only)");
}

inline ShaderStub load_instancing_shader() {
  warn_once(0, "@notimplemented load_instancing_shader on this backend "
               "(models are raylib-only); returning an empty shader");
  return {};
}

inline ShaderStub load_lit_shader(const char * = DEFAULT_LIGHTING) {
  warn_once(0, "@notimplemented load_lit_shader on this backend (models "
               "are raylib-only); returning an empty shader");
  return {};
}
template <typename S, typename V>
inline void apply_lighting(S, const Lighting &, V) {
  warn_once(0, "@notimplemented apply_lighting on this backend (models "
               "are raylib-only)");
}
template <typename S> inline void apply_lighting(S, const Lighting &) {}
template <typename S, typename M>
inline void draw_model_instanced(const ModelType &, S, const M *, int) {
  warn_once(0, "@notimplemented draw_model_instanced on this backend "
               "(models are raylib-only); nothing is drawn");
}
template <typename S, typename M>
inline void draw_model_instanced_tinted(const ModelType &, S, const M *,
                                        const Color *, int) {}
struct InstanceBatcher {
  InstanceBatcher() = default;
  InstanceBatcher(const InstanceBatcher &) = delete;
  InstanceBatcher &operator=(const InstanceBatcher &) = delete;
  InstanceBatcher(InstanceBatcher &&) noexcept {}
  InstanceBatcher &operator=(InstanceBatcher &&) noexcept { return *this; }
  ShaderStub &default_instancing_shader() {
    static ShaderStub shader{};
    return shader;
  }

  void unload_default_instancing_shader() {}
  template <typename M> void add(const ModelType &, const M &, uint32_t = 0) {}
  template <typename V> void add(const ModelType &, V, float, V, uint32_t = 0) {}
  void borrow(const ModelType &, std::span<const MatrixType>, uint32_t = 0) {}
  template <typename M>
  void add(const ModelType &, const M &, uint32_t, Color) {}
  template <typename V>
  void add(const ModelType &, V, float, V, uint32_t, Color) {}
  void flush() {}
  template <typename S> void flush(S) {}
  template <typename S, typename F> void flush(S, F &&) {
    warn_once(0, "@notimplemented InstanceBatcher::flush on this backend "
                 "(models are raylib-only); nothing is drawn");
  }
  template <typename F> void drain(F &&) {}

  void clear() {}
  [[nodiscard]] size_t copies() const { return 0; }
  [[nodiscard]] size_t group_count() const { return 0; }
};
#endif

// raylib logs a warning and returns a model with no meshes rather than
// failing, so "loaded" has to be checked by hand.
inline bool is_model_loaded(const ModelType &model) {
  return model.meshCount > 0;
}

enum struct ModelLoadState {
  Unknown, // never loaded, never registered
  Pending, // registered, waiting its turn in the queue
  Loaded,
  // Its turn came and the file did not load. The fallback keeps drawing, and
  // the name can register again once the path is fixed.
  Failed,
};

SINGLETON_FWD(ModelLibrary)
struct ModelLibrary {
  SINGLETON(ModelLibrary)

  // False, with nothing stored, when the file does not load or the name is
  // already loaded. Library::load would store the empty model and report
  // success. A name waiting in the lazy queue loads now instead.
  bool load(const char *filename, const char *name) {
    if (impl.contains(name)) {
      log_warn("ModelLibrary: '{}' is already loaded, ignoring {}", name,
               filename);
      return false;
    }
    if (!store(filename, name)) return false;
    forget_lazy(name);
    return true;
  }

  // --- lazy and streamed loads ---
  //
  // register_lazy remembers a path without touching the file, pump_lazy
  // loads from the queue until its time budget runs out, and until a model
  // arrives get_or_fallback hands back the low-detail stand-in named at
  // registration. cartographer carried this itself (deferred highs, a load
  // plan with a budget, a high/low pick at every draw), including the
  // generation counter below, because a scene that caches a model pointer
  // needs a cheap way to notice the real one landed.
  //
  // Registration order is load order. request() pulls one name to the front,
  // which is what a streaming system wants when the player turns toward
  // something still pending.

  // False when the name is loaded or already pending. A failed name may
  // register again. `fallback` names another model, loaded or itself lazy,
  // and chains are followed, so a low model can stand in for a high one
  // while cards stand in for the low.
  bool register_lazy(const char *filename, const char *name,
                     const char *fallback = nullptr) {
    if (impl.contains(name) || load_state(name) == ModelLoadState::Pending) {
      log_warn("ModelLibrary: '{}' is already known, ignoring {}", name,
               filename);
      return false;
    }
    LazyEntry entry;
    entry.filename = filename;
    entry.fallback = fallback ? fallback : "";
    lazy[name] = std::move(entry);
    queue.push_back(name);
    return true;
  }

  [[nodiscard]] ModelLoadState load_state(const std::string &name) const {
    if (impl.contains(name)) return ModelLoadState::Loaded;
    auto it = lazy.find(name);
    if (it == lazy.end()) return ModelLoadState::Unknown;
    return it->second.failed ? ModelLoadState::Failed
                             : ModelLoadState::Pending;
  }

  [[nodiscard]] size_t pending_lazy() const { return queue.size(); }

  // Moves a pending name to the front of the queue. False when it is not
  // pending, so asking for something already loaded costs a lookup.
  bool request(const std::string &name) {
    auto it = std::find(queue.begin(), queue.end(), name);
    if (it == queue.end()) return false;
    std::rotate(queue.begin(), it, it + 1);
    return true;
  }

  // Loads one pending model right now, budget or not: the escape hatch for
  // a cutscene, a screenshot, or physics that needs the real mesh.
  bool load_now(const std::string &name) {
    if (impl.contains(name)) return true;
    auto it = lazy.find(name);
    if (it == lazy.end() || it->second.failed) return false;
    std::erase(queue, name);
    return finish_lazy(name, it->second.filename);
  }

  // Loads pending models until `budget_ms` has been spent, and returns how
  // many left the queue, loaded or failed. A single model cannot be split,
  // so one always loads even on a budget of zero and the pump can overshoot
  // by that model's cost, the same bargain IncrementalLoader and
  // cartographer's load plan make. Call it once a frame with the slice the
  // frame can spare.
  size_t pump_lazy(double budget_ms) {
    return pump_lazy(budget_ms, [] {
      using namespace std::chrono;
      return duration<double, std::milli>(
                 steady_clock::now().time_since_epoch())
          .count();
    });
  }

  // The same pump with the caller's clock, in milliseconds, for a game loop
  // that already measures its frame and for tests that will not sleep.
  template <typename Clock>
  size_t pump_lazy(double budget_ms, Clock &&now_ms) {
    if (queue.empty()) return 0;
    double start = now_ms();
    size_t attempted = 0;
    do {
      std::string name = queue.front();
      queue.erase(queue.begin());
      auto it = lazy.find(name);
      if (it != lazy.end()) (void)finish_lazy(name, it->second.filename);
      attempted++;
    } while (!queue.empty() && now_ms() - start < budget_ms);
    return attempted;
  }

  // The loaded model, or nullptr. get() is still the loud version.
  [[nodiscard]] const ModelType *try_get(const std::string &name) const {
    return impl.contains(name) ? &impl.get(name) : nullptr;
  }

  // What to draw for this name right now: the model when it has arrived,
  // otherwise the first loaded fallback down its chain, otherwise nullptr.
  // A failed model keeps its fallback, so a bad path degrades a scene
  // instead of emptying it.
  [[nodiscard]] const ModelType *
  get_or_fallback(const std::string &name) const {
    std::vector<std::string> seen;
    std::string current = name;
    while (!current.empty()) {
      if (const ModelType *model = try_get(current)) return model;
      if (std::find(seen.begin(), seen.end(), current) != seen.end())
        return nullptr; // fallbacks in a circle stand in for nothing
      seen.push_back(current);
      auto it = lazy.find(current);
      if (it == lazy.end()) return nullptr;
      current = it->second.fallback;
    }
    return nullptr;
  }

  // Bounds before the model exists, so a scene can space copies and size a
  // stand-in while the file streams. A loaded model answers from its meshes.
  // A pending glTF or GLB answers from its accessor bounds, read once and
  // cached, which means node transforms in the file are not applied: a
  // model whose parts carry large translations will understate itself here
  // and correct itself when it loads. Other formats have no cheap bounds
  // and return nothing rather than loading the file behind your back.
  std::optional<Bounds> bounds(const std::string &name) {
    if (impl.contains(name)) return model_bounds(impl.get(name));
    auto it = lazy.find(name);
    if (it == lazy.end()) return std::nullopt;
    if (!it->second.bounds_tried) {
      it->second.bounds_tried = true;
      if (auto file = gltf_bounds_from_file(it->second.filename.c_str()))
        it->second.file_bounds = Bounds{
            {file->min[0], file->min[1], file->min[2]},
            {file->max[0], file->max[1], file->max[2]}};
    }
    return it->second.file_bounds;
  }

  // Bumps whenever a model arrives or everything unloads. A consumer that
  // resolved get_or_fallback into a pointer keeps the generation beside it
  // and re-resolves when it moves.
  [[nodiscard]] std::uint64_t generation() const { return generation_; }

  [[nodiscard]] ModelType &get(const std::string &name) {
    return impl.get(name);
  }

  [[nodiscard]] const ModelType &get(const std::string &name) const {
    return impl.get(name);
  }
  using Handle = Library<ModelType>::Handle;
  [[nodiscard]] Handle intern(const std::string &name) {
    return impl.intern(name);
  }

  [[nodiscard]] ModelType &get(Handle handle) { return impl.get(handle); }
  [[nodiscard]] const ModelType &get(Handle handle) const {
    return impl.get(handle);
  }

  [[nodiscard]] bool contains(Handle handle) const {
    return impl.contains(handle);
  }

  [[nodiscard]] bool contains(const std::string &name) const {
    return impl.contains(name);
  }

  [[nodiscard]] size_t size() const { return impl.size(); }

  // Library::unload_all frees the models but keeps the entries; clearing them
  // means a later get() fails loudly instead of handing back freed GPU data.
  void unload_all() {
    impl.unload_all();
    impl.storage.clear();
    impl.reset_handles();
    lazy.clear();
    queue.clear();
    generation_++;
  }

private:
  struct ModelLibraryImpl : Library<ModelType> {
    ModelType convert_filename_to_object(const char *,
                                         const char *filename) override {
      return load_model(filename);
    }
    void unload(ModelType model) override { unload_model(model); }
  } impl;

  struct LazyEntry {
    std::string filename;
    std::string fallback;
    bool failed = false;
    bool bounds_tried = false;
    std::optional<Bounds> file_bounds;
  };
  std::unordered_map<std::string, LazyEntry> lazy; // pending and failed
  std::vector<std::string> queue;                  // pending, in load order
  std::uint64_t generation_ = 0;

  bool store(const char *filename, const char *name) {
    ModelType model = load_model(filename);
    if (!is_model_loaded(model)) {
      log_error("ModelLibrary: failed to load '{}' from {}", name, filename);
      unload_model(model);
      return false;
    }
    (void)impl.add(name, model);
    generation_++;
    return true;
  }

  void forget_lazy(const std::string &name) {
    lazy.erase(name);
    std::erase(queue, name);
  }

  // The queue entry is already out by the time this runs. Success drops the
  // lazy record, since the model answers for itself now; failure keeps it,
  // fallback and bounds included.
  bool finish_lazy(const std::string &name, const std::string &filename) {
    if (store(filename.c_str(), name.c_str())) {
      lazy.erase(name);
      return true;
    }
    lazy[name].failed = true;
    return false;
  }
};

} // namespace afterhours

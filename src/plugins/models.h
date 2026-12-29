#pragma once
#include <functional>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <span>

// 3D models: load by name, draw with a position / yaw / scale, draw many
// copies in one call per mesh (or batch them by model), swap shaders.
//
//   ModelLibrary::get().load("resources/tree.glb", "tree");
//   draw_model(ModelLibrary::get().get("tree"), pos, yaw_deg, {1, 1, 1});
//
// Models the first frame does not need can queue instead of loading, and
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
#include <deque>
#include <filesystem>
#include <limits>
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
#include "../drawing_helpers_3d.h"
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
#include "shaders_generated.h"
#include "model_library.h"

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
// src/plugins/shaders/default_lighting.glsl
inline const char *DEFAULT_LIGHTING = shaders::DEFAULT_LIGHTING;

// Values for DEFAULT_LIGHTING's uniforms.
struct Lighting {
  Vector3Type direction{-0.4f, -1.f, -0.3f}; // where the light travels
  Color light{255, 245, 230, 255};
  Color ambient{110, 120, 140, 255};
  Color fog{135, 190, 230, 255};
  float fog_near = 0.f;
  float fog_far = 0.f; // <= fog_near: no fog
};

struct LitShaderOptions {
  const char *lighting = DEFAULT_LIGHTING;
  // Splice shaders/shadow_map.glsl in above the lighting function and
  // define AH_SHADOW_MAP, so DEFAULT_LIGHTING shadows its direct light and
  // a game's own function can call afterhours_shadow_factor(). The shader
  // then needs apply_shadow_map() and a material carrying the map before
  // it draws.
  bool shadow_map = false;
};

#ifdef AFTER_HOURS_USE_RAYLIB
// rlgl can't say whether culling is on. Declared rather than included: the
// platform GL header differs everywhere this builds, this symbol doesn't.
extern "C" unsigned char glIsEnabled(unsigned int);
#endif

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

// The screen-door half of a dithered LOD swap (lod_chain.h). A shader
// carrying shaders/lod_dither.glsl reads an int uniform `lodDither`: In
// keeps the pixels whose pattern value is under the swap's t, Out keeps
// exactly the rest, so the two representations partition the screen instead
// of overlapping or leaving holes.
enum struct LodDither { Off = 0, In = 1, Out = 2 };

namespace detail_models {
inline const char *LOD_DITHER_GLSL = shaders::LOD_DITHER;
} // namespace detail_models

// raylib's default shader has no per-instance transform, so
// draw_model_instanced needs this one (or any shader reading the
// instanceTransform attribute). Unlit, diffuse texture times colour, the same
// as the default. GLSL 330: desktop GL only. The caller unloads it with
// raylib::UnloadShader.
inline ShaderType load_instancing_shader() {
  const char *vs = shaders::MODELS_INSTANCING_VS;
  const std::string fs = std::string(shaders::MODELS_INSTANCING_FS_HEAD) +
                         shaders::LOD_DITHER + shaders::MODELS_INSTANCING_FS_BODY;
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
// back to Off. False when the shader has no such uniform, so the caller can
// say so instead of quietly drawing both representations whole.
inline bool set_lod_dither(ShaderType shader, LodDither mode) {
  const int loc = raylib::GetShaderLocation(shader, "lodDither");
  if (loc < 0) return false;
  const int v = static_cast<int>(mode);
  raylib::SetShaderValue(shader, loc, &v, raylib::SHADER_UNIFORM_INT);
  return true;
}

// A shader for draw_model that lights each pixel with `lighting` (see
// DEFAULT_LIGHTING). Put it on a model with set_model_shader; call
// apply_lighting (or set your own uniforms) before drawing.
inline ShaderType load_lit_shader(LitShaderOptions options) {
  const char *vs = shaders::MODELS_LIT_VS;
  // Head, the game's lighting function, body: the two halves are files
  // because the middle isn't ours. The shadow snippet goes above the
  // lighting, with the define that tells DEFAULT_LIGHTING to call it.
  std::string fs = std::string(shaders::MODELS_LIT_FS_HEAD) +
                   (options.shadow_map
                        ? std::string("#define AH_SHADOW_MAP\n") +
                              shaders::SHADOW_MAP
                        : std::string()) +
                   (options.lighting ? options.lighting : DEFAULT_LIGHTING) +
                   shaders::MODELS_LIT_FS_BODY;
  ShaderType shader = graphics::load_shader_from_memory_named(
      "afterhours.lit_shader", vs, fs.c_str());
  if (shader.locs)
    shader.locs[raylib::SHADER_LOC_MAP_OCCLUSION] =
        raylib::GetShaderLocation(shader, "ahShadowTex");
  if (!graphics::is_shader_valid(shader))
    log_error("load_lit_shader: shader failed to compile");
  return shader;
}
inline ShaderType load_lit_shader(const char *lighting = DEFAULT_LIGHTING) {
  return load_lit_shader(LitShaderOptions{lighting, false});
}

// A depth-only shader for real models in a shadow pass. No alpha test, so
// a foliage quad casts as its quad; house_of_cards has its own caster,
// which knows where the baked surface was.
inline ShaderType load_depth_shader() {
  ShaderType shader = graphics::load_shader_from_memory_named(
      "afterhours.depth_shader", shaders::MODELS_DEPTH_VS,
      shaders::MODELS_DEPTH_FS);
  if (!graphics::is_shader_valid(shader))
    log_error("load_depth_shader: shader failed to compile");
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

// ---------------------------------------------------------------- shadow map
// One directional shadow map: enough for lit models and house_of_cards
// impostors to cast on a ground and on each other, and deliberately not a
// shadow system. There are no cascades, no point or spot lights, and no
// filtering beyond a 3x3 PCF, because a game that needs those already has
// opinions about its scene that a library default would fight. Blob
// shadows stay the cheap contact cue beside it.
//
// Two ways in, one map underneath. The object frames itself on bounds and
// owns the caster and receiver draws:
//
//   ShadowMap shadows;
//   shadows.render(light_direction, scene_bounds, [&] {
//     shadows.draw_caster(house, model_transform(pos, yaw, scale));
//     draw_everything_else();  // callback draws write depth too
//   });
//   shadows.draw_receiver(ground, material, shader, identity);
//
// The free functions take an explicit view, which is what cards want,
// because their caster shader reconstructs the baked surface:
//
//   ShadowMap shadows = load_shadow_map(1024);
//   begin_shadow_map(shadows, shadow_view(centre, light.direction, radius));
//     house_of_cards::draw_shadow_casters(cards, caster, transforms, n, shadows);
//   end_shadow_map(shadows);
//   apply_shadow_map(ground, shadows); set_model_shadow_map(model, shadows);
//
// Instanced batches have no special entry point and don't need one: run
// the same draw callback in both passes. A shader of your own that should
// receive carries SHADOW_MAP_GLSL, multiplies its sun term by
// afterhours_shadow_factor(), and takes its uniforms from apply_to(); the
// depth texture rides the material's occlusion slot, which nothing here
// uses, because raylib binds maps by slot and a sampler bound by hand
// would be overwritten by the next draw.

inline constexpr const char *SHADOW_MAP_GLSL = shaders::SHADOW_MAP;

struct ShadowMapConfig {
  int size = 1024;
  float bias = 0.0015f;        // depth units, across the light's range
  float normal_offset = 0.04f; // world units along the receiver's normal
  float strength = 0.8f;
  float pcf_radius = 1.f; // texels; 0 makes the 3x3 PCF read one texel
  float slope_scale = 0.f; // extra bias multiple at a grazing angle
};

struct ShadowView {
  raylib::Camera3D camera{};
  float near_plane = 0.1f;
  float far_plane = 100.f;
};

// An orthographic box around a sphere, looking along `light_direction`
// (where the light travels, matching Lighting::direction). The clip planes
// are tight on purpose: raylib's defaults span 0.01..1000, over which a
// bias that looks small in depth units is half a world unit.
inline ShadowView shadow_view(Vector3Type centre, Vector3Type light_direction,
                              float radius) {
  const Vector3Type d = vector3_length(light_direction) > 0.f
                            ? vector3_normalize(light_direction)
                            : Vector3Type{0.f, -1.f, 0.f};
  const float distance = radius * 2.5f + 1.f;
  ShadowView view;
  view.camera.position = vector3_subtract(centre, vector3_scale(d, distance));
  view.camera.target = centre;
  view.camera.up = std::fabs(d.y) > 0.999f ? Vector3Type{0, 0, 1}
                                            : Vector3Type{0, 1, 0};
  view.camera.fovy = radius * 2.f; // orthographic height, in units
  view.camera.projection = raylib::CAMERA_ORTHOGRAPHIC;
  view.near_plane = std::max(0.1f, distance - radius * 1.2f);
  view.far_plane = distance + radius * 1.2f;
  return view;
}

struct ShadowMap {
  ShadowMapConfig config;
  raylib::RenderTexture2D target{};
  MatrixType light_vp{}; // from the last pass that opened
  raylib::Camera3D camera{};

  explicit ShadowMap(ShadowMapConfig config = {}) : config(config) {}
  ShadowMap(const ShadowMap &) = delete;
  ShadowMap &operator=(const ShadowMap &) = delete;
  ShadowMap(ShadowMap &&other) noexcept { *this = std::move(other); }
  ShadowMap &operator=(ShadowMap &&other) noexcept {
    if (this == &other) return *this;
    unload();
    config = other.config;
    target = other.target;
    light_vp = other.light_vp;
    camera = other.camera;
    depth_shader = other.depth_shader;
    open = other.open;
    has_rendered = other.has_rendered;
    saved_near = other.saved_near;
    saved_far = other.saved_far;
    saved_culling = other.saved_culling;
    saved_scissor = other.saved_scissor;
    other.target = {};
    other.depth_shader = {};
    other.open = other.has_rendered = false;
    return *this;
  }
  ~ShadowMap() { unload(); }

  [[nodiscard]] bool valid() const { return target.id != 0; }
  [[nodiscard]] bool rendered() const { return has_rendered; }
  [[nodiscard]] raylib::Camera3D light_camera() const { return camera; }
  [[nodiscard]] MatrixType light_matrix() const { return light_vp; }
  [[nodiscard]] TextureType depth_texture() const { return target.depth; }

  // Frames the light camera on bounds and opens the depth pass. False
  // means nothing opened: a zero direction, empty bounds, a framebuffer
  // the driver refused, or a pass that's already open.
  bool begin(Vector3Type light_direction, Bounds bounds) {
    const Vector3Type direction = vector3_normalize(light_direction);
    const float radius = bounds.radius();
    if (vector3_length(direction) == 0.f || radius <= 0.f) {
      log_error("ShadowMap::begin needs a real direction and non-empty bounds");
      return false;
    }
    const Vector3Type centre = bounds.center();
    // Any up that isn't parallel to the light will do; ortho has no roll
    // the receiver can notice, as long as the matrix matches the render.
    Vector3Type right = vector3_cross_product(direction, {0.f, 1.f, 0.f});
    if (vector3_length(right) < 1e-4f)
      right = vector3_cross_product(direction, {1.f, 0.f, 0.f});
    right = vector3_normalize(right);
    const float distance = radius + 1.f;
    ShadowView view;
    view.camera = {vector3_subtract(centre, vector3_scale(direction, distance)),
                   centre, vector3_cross_product(right, direction),
                   radius * 2.f, raylib::CAMERA_ORTHOGRAPHIC};
    view.near_plane = 0.1f;
    view.far_plane = distance + radius + 1.f;
    return begin(view);
  }

  // Opens the depth pass on an explicit view, recording the light's
  // view-projection from the matrices raylib actually set up rather than
  // rebuilding them and hoping the two agree.
  bool begin(const ShadowView &view) {
    if (open) {
      log_error("ShadowMap::begin called while a pass is open");
      return false;
    }
    if (!valid() && !load_resources()) return false;
    camera = view.camera;
    saved_near = raylib::rlGetCullDistanceNear();
    saved_far = raylib::rlGetCullDistanceFar();
    saved_culling = glIsEnabled(0x0B44) != 0; // GL_CULL_FACE
    raylib::rlSetClipPlanes(view.near_plane, view.far_plane);
    saved_scissor = draw_transform_detail::scissor();
    if (saved_scissor)
      end_scissor_mode();
    if (!begin_texture_mode(target)) {
      raylib::rlSetClipPlanes(saved_near, saved_far);
      if (saved_scissor)
        begin_scissor_mode((*saved_scissor)[0], (*saved_scissor)[1],
                           (*saved_scissor)[2], (*saved_scissor)[3]);
      return false;
    }
    raylib::ClearBackground(Color{255, 255, 255, 255});
    Camera3D light = view.camera;
    begin_3d(light);
    light_vp = matrix_multiply(raylib::rlGetMatrixModelview(),
                               raylib::rlGetMatrixProjection());
    raylib::rlDisableBackfaceCulling();
    open = true;
    return true;
  }

  void end() {
    if (!open) return;
    raylib::rlDrawRenderBatchActive();
    if (saved_culling) raylib::rlEnableBackfaceCulling();
    end_3d();
    end_texture_mode();
    raylib::rlSetClipPlanes(saved_near, saved_far);
    if (saved_scissor)
      begin_scissor_mode((*saved_scissor)[0], (*saved_scissor)[1],
                         (*saved_scissor)[2], (*saved_scissor)[3]);
    open = false;
    has_rendered = true;
  }

  template <typename Casters>
  bool render(Vector3Type light_direction, Bounds bounds, Casters &&casters) {
    if (!begin(light_direction, bounds)) return false;
    casters();
    end();
    return true;
  }

  // Alpha-tested, so foliage casts leaves. load_depth_shader() is the
  // untested version, for a caller that wants the quad.
  void draw_caster(MeshType &mesh, const MaterialType &material,
                   MatrixType transform) {
    if (depth_shader.id == 0)
      depth_shader = graphics::load_shader_from_memory_named(
          "afterhours.shadow_depth", shaders::SHADOW_MAP_DEPTH_VS,
          shaders::SHADOW_MAP_DEPTH_FS);
    MaterialType depth = material;
    depth.shader = depth_shader;
    raylib::DrawMesh(mesh, depth, transform);
  }
  void draw_caster(const ModelType &model, MatrixType transform) {
    for (int i = 0; i < model.meshCount; i++)
      draw_caster(model.meshes[i], model.materials[model.meshMaterial[i]],
                  transform);
  }

  // Uniforms for a shader carrying SHADOW_MAP_GLSL, including pointing
  // raylib's occlusion slot at the shadow sampler. False when the shader
  // has no chunk. A map nothing has rendered into yet answers enabled=0,
  // so receivers draw unshadowed rather than black.
  bool apply_to(ShaderType shader) const {
    const int map = raylib::GetShaderLocation(shader, "ahShadowTex");
    if (map < 0 || !shader.locs) return false;
    shader.locs[raylib::SHADER_LOC_MAP_OCCLUSION] = map;
    raylib::SetShaderValueMatrix(
        shader, raylib::GetShaderLocation(shader, "ahLightVP"), light_vp);
    const float params[4] = {1.f / static_cast<float>(std::max(config.size, 1)),
                             config.normal_offset, config.bias,
                             has_rendered ? 1.f : 0.f};
    raylib::SetShaderValue(shader,
                           raylib::GetShaderLocation(shader, "ahShadowParams"),
                           params, raylib::SHADER_UNIFORM_VEC4);
    const float style[2] = {std::clamp(config.strength, 0.f, 1.f),
                            std::max(config.pcf_radius, 0.f)};
    raylib::SetShaderValue(shader,
                           raylib::GetShaderLocation(shader, "ahShadowStyle"),
                           style, raylib::SHADER_UNIFORM_VEC2);
    detail_models::set_uniform(shader, "ahShadowSlope", &config.slope_scale,
                               raylib::SHADER_UNIFORM_FLOAT);
    return true;
  }

  void draw_receiver(MeshType &mesh, const MaterialType &material,
                     ShaderType shader, MatrixType transform) {
    if (!apply_to(shader)) {
      log_error("ShadowMap::draw_receiver: shader has no SHADOW_MAP_GLSL");
      return;
    }
    MaterialType lit = material;
    lit.shader = shader;
    if (has_rendered)
      lit.maps[raylib::MATERIAL_MAP_OCCLUSION].texture = target.depth;
    raylib::DrawMesh(mesh, lit, transform);
  }
  void draw_receiver(const ModelType &model, ShaderType shader,
                     MatrixType transform) {
    for (int i = 0; i < model.meshCount; i++)
      draw_receiver(model.meshes[i], model.materials[model.meshMaterial[i]],
                    shader, transform);
  }

  void unload() {
    if (depth_shader.id != 0) raylib::UnloadShader(depth_shader);
    if (target.id != 0) {
      raylib::rlUnloadFramebuffer(target.id);
      raylib::rlUnloadTexture(target.texture.id);
      raylib::rlUnloadTexture(target.depth.id);
    }
    target = {};
    depth_shader = {};
    open = has_rendered = false;
  }

  // A framebuffer whose depth is a texture. raylib's LoadRenderTexture
  // makes its depth a renderbuffer, which nothing can sample.
  bool load_resources() {
    config.size = std::max(config.size, 16);
    const int size = config.size;
    raylib::rlDrawRenderBatchActive();
    target.id = raylib::rlLoadFramebuffer();
    // The colour attachment goes unread. It stays because a depth-only
    // framebuffer needs raw GL calls to say so.
    target.texture = {raylib::rlLoadTexture(
                          nullptr, size, size,
                          raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8, 1),
                      size, size, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    target.depth = {raylib::rlLoadTextureDepth(size, size, false), size, size,
                    1, 19};
    raylib::rlFramebufferAttach(target.id, target.texture.id,
                                raylib::RL_ATTACHMENT_COLOR_CHANNEL0,
                                raylib::RL_ATTACHMENT_TEXTURE2D, 0);
    raylib::rlFramebufferAttach(target.id, target.depth.id,
                                raylib::RL_ATTACHMENT_DEPTH,
                                raylib::RL_ATTACHMENT_TEXTURE2D, 0);
    if (!raylib::rlFramebufferComplete(target.id)) {
      log_error("ShadowMap: the driver refused a {}x{} depth framebuffer", size,
                size);
      unload();
      return false;
    }
    // Point sampling: the PCF in the shader is the filter, and filtering
    // depth values first would average a roof with the sky behind it.
    raylib::SetTextureFilter(target.depth, raylib::TEXTURE_FILTER_POINT);
    raylib::SetTextureWrap(target.depth, raylib::TEXTURE_WRAP_CLAMP);
    // Creating a framebuffer binds it. Put the caller's target back, the
    // way load_render_texture does, or a map loaded mid-frame takes the
    // rest of that frame with it.
    if (detail_lowlevel::active_framebuffer_id() != 0)
      raylib::rlEnableFramebuffer(detail_lowlevel::active_framebuffer_id());
    else
      raylib::rlDisableFramebuffer();
    return true;
  }

private:
  ShaderType depth_shader{};
  double saved_near = 0.01;
  double saved_far = 1000.0;
  bool saved_culling = true;
  std::optional<std::array<int, 4>> saved_scissor;
  bool open = false;
  bool has_rendered = false;
};

// An eager map with the card-friendly settings: full strength, no normal
// offset (a baked surface isn't the mesh, so pushing it along its normal
// moves it off itself), and a bias that grows at grazing angles. The
// default-constructed map keeps the softer model settings.
inline ShadowMap load_shadow_map(int size = 1024, float bias = 0.002f) {
  ShadowMap map{ShadowMapConfig{.size = size > 0 ? size : 1024,
                                .bias = bias,
                                .normal_offset = 0.f,
                                .strength = 1.f,
                                .pcf_radius = 1.f,
                                .slope_scale = 3.f}};
  (void)map.load_resources();
  return map;
}

inline void unload_shadow_map(ShadowMap &map) { map.unload(); }
inline void begin_shadow_map(ShadowMap &map, const ShadowView &view) {
  (void)map.begin(view);
}
inline void end_shadow_map(ShadowMap &map) { map.end(); }

// The uniforms a receiving shader needs. The map itself goes on the
// material (set_model_shadow_map, house_of_cards::apply_shadow_map).
inline bool apply_shadow_map(ShaderType shader, const ShadowMap &map) {
  return map.apply_to(shader);
}

inline void set_model_shadow_map(ModelType &model, const ShadowMap &map) {
  for (int i = 0; i < model.materialCount; i++)
    model.materials[i].maps[raylib::MATERIAL_MAP_OCCLUSION].texture =
        map.target.depth;
}

// DEFAULT_LIGHTING with its sun term shadowed and ambient and fog left
// alone, so apply_lighting() feeds it exactly as before.
inline ShaderType load_shadow_lit_shader() {
  return load_lit_shader({.shadow_map = true});
}

// One DrawMeshInstanced per mesh instead of one DrawModelEx per copy. The
// model's materials are used with their shader swapped for `shader`, without
// modifying the model. model.transform is not applied by the draw itself;
// raylib bakes glTF node transforms into the meshes, so it is identity for
// loaded files, and model_transform_ex() below folds it in when it is not.
//
// VAO guarantee: every instance attribute this enables (the four matrix
// columns and the tint) is disabled and its divisor reset before returning,
// so instanced and plain draws of the same mesh may be mixed in one frame
// in any order. instance_batcher_test pins that with pixels, not trust.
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
//
// Handedness, guaranteed: this is raylib's DrawModelEx(pos, {0,1,0}, yaw_deg,
// scale) composition -- MatrixMultiply(MatrixMultiply(MatrixScale,
// MatrixRotateY), MatrixTranslate) in raymath's storage -- for a model whose
// own transform is identity. A positive yaw turns the model's +X toward -Z,
// exactly as the plain draw does. instance_batcher_test checks 1000 random
// matrices against raymath and the batched frame against draw_model pixels.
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

// DrawModelEx's full matrix, for an arbitrary axis and for a model whose own
// transform is not identity: the parameter matrix above, composed after
// model.transform the way raylib composes them. This is the spelling to use
// when replacing a DrawModelEx call site that was not a plain Y yaw.
inline MatrixType model_transform_ex(const ModelType &model, Vector3Type pos,
                                     Vector3Type axis, float angle_deg,
                                     Vector3Type scale) {
  const MatrixType params = matrix_multiply(
      matrix_multiply(matrix_scale(scale.x, scale.y, scale.z),
                      matrix_rotate(axis, angle_deg * DEG2RAD)),
      matrix_translate(pos.x, pos.y, pos.z));
  return matrix_multiply(model.transform, params);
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

  // The named spelling of flush(): the batcher lazily loads and owns the
  // default instancing shader, so a consumer writes no static, loaded flag,
  // or never-unload block. unload_default_instancing_shader() (or the
  // destructor) frees it.
  void flush_default() { flush(); }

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
// A 3D pass that cannot forget its instances. Construct it where begin_3d
// went, add copies (and draw whatever plain geometry the pass needs), and
// the destructor flushes the batcher with its own shader before end_3d --
// inside this pass, with this camera, so a second pass (a minimap, a shadow
// view) gets its own scope and its own copies instead of the first pass's
// leftovers. flush_now() is the explicit form for a pass that must draw
// something over the instances; it is idempotent, and copies added after it
// still flush at scope exit.
struct ScopedInstancePass {
  ScopedInstancePass(Camera3D &cam, InstanceBatcher &batcher)
      : batcher(batcher) {
    begin_3d(cam);
  }
  ~ScopedInstancePass() {
    batcher.flush_default();
    end_3d();
  }
  ScopedInstancePass(const ScopedInstancePass &) = delete;
  ScopedInstancePass &operator=(const ScopedInstancePass &) = delete;
  void flush_now() { batcher.flush_default(); }

 private:
  InstanceBatcher &batcher;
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

inline ShaderStub load_lit_shader(LitShaderOptions) {
  warn_once(0, "@notimplemented load_lit_shader on this backend (models "
               "are raylib-only); returning an empty shader");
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
  void flush_default() {}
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

// The nearest surface a ray meets, and which mesh wore it.
struct ModelRayHit {
  RayCollisionType collision;
  int mesh = -1;

  [[nodiscard]] bool hit() const { return collision.hit; }
};

// Nearest hit across every mesh of a model. cartographer wrote this loop six
// times (collidables, the character controller, swimming, flag planting, a
// lens flare and a survey beam), each copy remembering to skip meshes whose
// CPU vertices had been dropped, or not.
//
// `transform` is the copy's whole matrix, the same one InstanceBatcher::add
// takes, and model.transform is not applied on top, so the ray tests the
// copy the instanced draw puts on screen. Triangles are double-sided, as
// raylib's mesh test has them, so a ray starting inside a closed model hits
// its far wall from within and the normal there points outward, away from
// the ray. Check the sign of the normal when only entries count. There is no
// acceleration structure here, so the cost is every
// triangle of every mesh; broad-phase against model_bounds first when a scene
// has more than a handful of candidates.
inline ModelRayHit raycast_model(RayType ray, const ModelType &model,
                                 MatrixType transform) {
  ModelRayHit best;
#ifdef AFTER_HOURS_USE_RAYLIB
  raylib::Ray native{{ray.position.x, ray.position.y, ray.position.z},
                     {ray.direction.x, ray.direction.y, ray.direction.z}};
  for (int i = 0; i < model.meshCount; i++) {
    if (model.meshes[i].vertices == nullptr) continue;
    raylib::RayCollision hit =
        raylib::GetRayCollisionMesh(native, model.meshes[i], transform);
    if (!hit.hit || (best.hit() && hit.distance >= best.collision.distance))
      continue;
    best.collision = {true, hit.distance,
                      {hit.point.x, hit.point.y, hit.point.z},
                      {hit.normal.x, hit.normal.y, hit.normal.z}};
    best.mesh = i;
  }
#else
  (void)ray;
  (void)model;
  (void)transform;
  warn_once(0, "@notimplemented raycast_model on this backend (models are "
               "raylib-only); nothing is hit");
#endif
  return best;
}

SINGLETON_FWD(ModelLibrary)
struct ModelLibrary {
  SINGLETON(ModelLibrary)

  // False, with nothing stored, when the file does not load or the name is
  // loaded or queued. Library::load would store the empty model and report
  // success. A queued name refuses rather than loading out of turn: its
  // queue entry carries the shader, fallback and budget somebody chose for
  // it, and a plain load() knows none of those. load_now() is the escape
  // hatch that keeps them.
  bool load(const char *filename, const char *name) {
    if (impl.contains(name) || state(name) == ModelState::PENDING) {
      log_warn("ModelLibrary: '{}' is already loaded or queued, ignoring {}",
               name, filename);
      return false;
    }
    ModelType model = load_model(filename);
    if (!is_model_loaded(model)) {
      log_error("ModelLibrary: failed to load '{}' from {}", name, filename);
      unload_model(model);
      return false;
    }
    (void)impl.add(name, model);
    remember(name, filename, std::nullopt, "");
    generation_count++;
    return true;
  }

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

  // --- one queue for everything that isn't loaded yet ---
  //
  // Three PRs built this three times, which is why the spellings below
  // overlap. There's one registry and one queue underneath, so a model
  // queued under any of them can be pinned, prioritised, given a stand-in
  // and evicted without the others losing track of it.
  //
  //   models.load_deferred("tree.glb", "tree", lit_shader);
  //   models.register_lazy("tree.glb", "tree", "tree_low");
  //   models.pump({.ms = 4.0});        // once a frame, on the render thread
  //   models.pin("tree");              // a level needs it
  //   models.release("tree");          // ...and then it doesn't
  //   models.tick(dt);                 // evicts after the grace period
  //
  // The work is staged on the calling thread, deliberately. Raylib's
  // LoadModel decodes and uploads to GL in one call and there's no
  // from-memory entry point, so a jobs::Pool could only read bytes that
  // then get read again. Instead a pump measures what each slice really
  // cost and stops at the budget. Textures aren't shared here, because
  // LoadModel owns that and the TextureRegistry never sees its bytes.

  // The order is load-bearing: WM indexes a name table with it. The other
  // spellings are the names the lazy PRs used, kept as aliases rather than
  // as a second enum that could disagree.
  enum struct ModelState {
    UNKNOWN = 0,
    PENDING = 1,  // queued, waiting its turn
    RESIDENT = 2, // loaded, and get() will answer
    FAILED = 3,   // its turn came and the file didn't load
    EVICTED = 4,  // released, grace ran out, path still known
    Unknown = UNKNOWN,
    Pending = PENDING,
    Registered = PENDING,
    Loaded = RESIDENT,
    Failed = FAILED,
  };
  using State = ModelState;

  struct PumpBudget {
    double ms = 4.0;
    size_t bytes = std::numeric_limits<size_t>::max();
    int max_models = std::numeric_limits<int>::max();
  };

  struct PumpResult {
    int loaded = 0;
    int failed = 0;
    size_t remaining = 0;
    size_t bytes = 0;
    double elapsed_ms = 0.0;
  };

  float release_grace_seconds = 5.f;

  // Queues a model, reading its size and glTF header bounds right away so a
  // pending model can still be placed and budgeted by bytes.
  bool load_deferred(const char *filename, const char *name) {
    return enqueue(filename, name, std::nullopt, "", true);
  }
  bool load_deferred(const char *filename, const char *name,
                     graphics::ShaderType shader) {
    return enqueue(filename, name, std::optional(shader), "", true);
  }

  // Remembers a path without touching the file, for models the first frame
  // doesn't need. `fallback` names another model, loaded or itself queued,
  // and chains are followed, so a low model can stand in for a high one
  // while cards stand in for the low. False when the name is loaded or
  // already queued; a failed or evicted name may register again.
  bool register_lazy(const char *filename, const char *name,
                     const char *fallback = nullptr) {
    if (!enqueue(filename, name, std::nullopt, fallback ? fallback : "",
                 false))
      return false;
    if (std::find(registered.begin(), registered.end(), name) ==
        registered.end())
      registered.push_back(name);
    return true;
  }

  // Progress always happens: a queue whose first file alone busts the
  // budget loads that one file, or it would wait forever. Later files
  // only start while every budget still has room.
  PumpResult pump(PumpBudget budget) {
    const auto start = std::chrono::steady_clock::now();
    const auto elapsed = [&] {
      return std::chrono::duration<double, std::milli>(
                 std::chrono::steady_clock::now() - start)
          .count();
    };
    PumpResult result;
    while (!queue.empty()) {
      const int done = result.loaded + result.failed;
      const size_t next_bytes = bytes_of(queue.front());
      if (done > 0 &&
          (elapsed() >= budget.ms || done >= budget.max_models ||
           result.bytes + next_bytes > budget.bytes))
        break;
      if (done == 0 && budget.max_models <= 0) break;
      const std::string name = queue.front();
      queue.pop_front();
      result.bytes += next_bytes;
      (finish(name) ? result.loaded : result.failed)++;
    }
    result.remaining = queue.size();
    result.elapsed_ms = elapsed();
    return result;
  }

  PumpResult pump(double budget_ms) { return pump(PumpBudget{.ms = budget_ms}); }

  // The same queue under a plain time budget, returning how many left it,
  // loaded or failed. A single model cannot be split, so one always loads
  // even on a budget of zero.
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
    const double start = now_ms();
    size_t attempted = 0;
    do {
      const std::string name = queue.front();
      queue.pop_front();
      (void)finish(name);
      attempted++;
    } while (!queue.empty() && now_ms() - start < budget_ms);
    return attempted;
  }

  // Moves a queued name to the front, which is what a streaming system
  // wants when the player turns toward something still pending.
  bool request(const std::string &name) {
    const auto it = std::find(queue.begin(), queue.end(), name);
    if (it == queue.end()) return false;
    std::rotate(queue.begin(), it, it + 1);
    return true;
  }

  // Loads one known model right now, budget or not, keeping the shader it
  // was queued with: the escape hatch for a cutscene, a screenshot, or
  // physics that needs the real mesh. A failed name doesn't retry itself.
  bool load_now(const std::string &name) {
    if (impl.contains(name)) return true;
    const auto it = known.find(name);
    if (it == known.end() || it->second.failed) return false;
    std::erase(queue, name);
    return finish(name);
  }

  // Pinning a pending model just marks it wanted. Pinning an evicted one
  // queues it again from where it came from, shader and fallback included.
  // False when the name was never loaded or queued.
  bool pin(const std::string &name) {
    auto it = known.find(name);
    if (it == known.end()) return false;
    it->second.pins++;
    it->second.grace_left.reset();
    if (state(name) == ModelState::EVICTED) queue.push_back(name);
    return true;
  }

  bool release(const std::string &name) {
    auto it = known.find(name);
    if (it == known.end()) return false;
    it->second.pins = std::max(0, it->second.pins - 1);
    if (it->second.pins == 0 && impl.contains(name))
      it->second.grace_left = release_grace_seconds;
    return true;
  }

  // Advances release graces and evicts whatever ran out, returning how
  // many models went. A pin inside the grace cancels it, which is the
  // whole point: walking back into a valley shouldn't reload its trees.
  int tick(float dt) {
    int evicted = 0;
    for (auto &[name, entry] : known) {
      if (!entry.grace_left || entry.pins > 0) continue;
      *entry.grace_left -= dt;
      if (*entry.grace_left > 0.f) continue;
      entry.grace_left.reset();
      evicted += impl.erase(name) ? 1 : 0;
    }
    // A cached pointer just went stale, which is what the counter is for.
    if (evicted) generation_count++;
    return evicted;
  }

  [[nodiscard]] ModelState state(const std::string &name) const {
    if (impl.contains(name)) return ModelState::RESIDENT;
    if (std::find(queue.begin(), queue.end(), name) != queue.end())
      return ModelState::PENDING;
    const auto it = known.find(name);
    if (it == known.end()) return ModelState::UNKNOWN;
    return it->second.failed ? ModelState::FAILED : ModelState::EVICTED;
  }
  [[nodiscard]] ModelState load_state(const std::string &name) const {
    return state(name);
  }

  [[nodiscard]] size_t pending_count() const { return queue.size(); }
  [[nodiscard]] size_t pending_lazy() const { return queue.size(); }

  // Models named through register_lazy(), which is the set a loading screen
  // counts. Deferred loads aren't in it: they're a level asking for its own
  // models, not the game's furniture registering at startup.
  [[nodiscard]] size_t registered_count() const { return registered.size(); }
  [[nodiscard]] float load_progress() const {
    if (registered.empty()) return 1.f;
    size_t done = 0;
    for (const std::string &name : registered)
      done += state(name) != ModelState::PENDING;
    return static_cast<float>(done) / static_cast<float>(registered.size());
  }

  // One registered model, for a loading screen that must keep drawing.
  // False when they're all done (failures count as done).
  bool load_next_registered() {
    for (const std::string &name : registered) {
      if (state(name) != ModelState::PENDING) continue;
      (void)load_now(name);
      return true;
    }
    return false;
  }

  [[nodiscard]] int pins(const std::string &name) const {
    const auto it = known.find(name);
    return it == known.end() ? 0 : it->second.pins;
  }

  // The loaded model, or nullptr. get() is still the loud version.
  [[nodiscard]] const ModelType *try_get(const std::string &name) const {
    return impl.contains(name) ? &impl.get(name) : nullptr;
  }

  // What to draw for this name right now: the model when it's resident,
  // otherwise the first loaded fallback down its chain, otherwise nullptr.
  // A failed or evicted model keeps its fallback, so a bad path degrades a
  // scene instead of emptying it.
  [[nodiscard]] const ModelType *
  get_or_fallback(const std::string &name) const {
    std::vector<std::string> seen;
    std::string current = name;
    while (!current.empty()) {
      if (const ModelType *model = try_get(current)) return model;
      if (std::find(seen.begin(), seen.end(), current) != seen.end())
        return nullptr; // fallbacks in a circle stand in for nothing
      seen.push_back(current);
      const auto it = known.find(current);
      if (it == known.end()) return nullptr;
      current = it->second.fallback;
    }
    return nullptr;
  }

  // The model, loading it if this is the first ask. A missing file or an
  // unknown name is the fallback cube and one log line, never an empty model
  // that draws nothing and leaves a hole nobody can see in a screenshot. A
  // failure is remembered, since retrying a missing file every frame is a
  // disk hit per draw. It deliberately doesn't take the named fallback
  // get_or_fallback() would: this caller asked for the real thing now, and
  // magenta is how it finds out the real thing isn't there.
  ModelType &get_and_load_if_needed(const std::string &name) {
    if (impl.contains(name)) return impl.get(name);
    if (!known.contains(name)) {
      log_warn("ModelLibrary: no model named '{}', drawing the fallback", name);
      return fallback_model();
    }
    return load_now(name) ? impl.get(name) : fallback_model();
  }

  // Magenta, unit-sized, and impossible to mistake for art.
  ModelType &fallback_model() {
    if (!fallback_cube) {
#ifdef AFTER_HOURS_USE_RAYLIB
      ModelType cube = load_model_from_mesh(raylib::GenMeshCube(1.f, 1.f, 1.f));
      if (cube.materialCount > 0)
        cube.materials[0].maps[raylib::MATERIAL_MAP_DIFFUSE].color =
            raylib::Color{235, 60, 200, 255};
      fallback_cube = cube;
#else
      warn_once(0, "@notimplemented fallback model on this backend (models "
                   "are raylib-only); returning an empty model");
      fallback_cube = ModelType{};
#endif
    }
    return *fallback_cube;
  }

  // Header bounds for a glTF or GLB, whether or not the model is resident.
  // Other formats answer nothing rather than a made-up box. Node transforms
  // in the file aren't applied, so a model whose parts carry large
  // translations understates itself here and corrects itself when it loads.
  [[nodiscard]] std::optional<Bounds>
  header_bounds(const std::string &name) const {
    const auto it = known.find(name);
    if (it == known.end()) return std::nullopt;
    ensure_bounds(it->second);
    return it->second.bounds;
  }

  // Bounds before the model exists, so a scene can space copies and size a
  // stand-in while the file streams. A resident model answers from its
  // meshes; anything else answers from its header.
  std::optional<Bounds> bounds(const std::string &name) {
    if (impl.contains(name)) return model_bounds(impl.get(name));
    return header_bounds(name);
  }

  // Bumps whenever a model arrives, one is evicted, or everything unloads.
  // A consumer that resolved get_or_fallback() into a pointer keeps the
  // generation beside it and re-resolves when it moves.
  [[nodiscard]] std::uint64_t generation() const { return generation_count; }

  // Library::unload_all frees the models but keeps the entries; clearing them
  // means a later get() fails loudly instead of handing back freed GPU data.
  void unload_all() {
    impl.unload_all();
    impl.storage.clear();
    impl.reset_handles();
    queue.clear();
    known.clear();
    registered.clear();
    if (fallback_cube) {
      unload_model(*fallback_cube);
      fallback_cube.reset();
    }
    generation_count++;
  }

private:
  struct ModelLibraryImpl : Library<ModelType> {
    ModelType convert_filename_to_object(const char *,
                                         const char *filename) override {
      return load_model(filename);
    }
    void unload(ModelType model) override { unload_model(model); }
  } impl;

  struct Known {
    std::string filename;
    std::string fallback;
    std::optional<graphics::ShaderType> shader;
    std::optional<size_t> bytes;
    mutable std::optional<Bounds> bounds;
    mutable bool bounds_tried = false;
    std::optional<float> grace_left;
    int pins = 0;
    bool failed = false;
  };

  std::deque<std::string> queue;      // pending names, in load order
  std::vector<std::string> registered; // register_lazy names, in that order
  std::unordered_map<std::string, Known> known;
  std::optional<ModelType> fallback_cube;
  std::uint64_t generation_count = 0;

  static void ensure_bounds(const Known &entry) {
    if (entry.bounds_tried) return;
    entry.bounds_tried = true;
    if (auto parsed = gltf_bounds_from_file(entry.filename.c_str()))
      entry.bounds = Bounds{{parsed->min[0], parsed->min[1], parsed->min[2]},
                            {parsed->max[0], parsed->max[1], parsed->max[2]}};
  }

  size_t bytes_of(const std::string &name) {
    Known &entry = known[name];
    if (!entry.bytes) {
      std::error_code ec;
      const auto size = std::filesystem::file_size(entry.filename, ec);
      entry.bytes = ec ? 0 : static_cast<size_t>(size);
    }
    return *entry.bytes;
  }

  // A new path for a name forgets what the old file promised, but not who
  // pinned it.
  void remember(const std::string &name, const std::string &filename,
                std::optional<graphics::ShaderType> shader,
                const std::string &fallback, bool eager = false) {
    Known &entry = known[name];
    entry.filename = filename;
    entry.fallback = fallback;
    entry.shader = shader;
    entry.bytes.reset();
    entry.bounds.reset();
    entry.bounds_tried = false;
    entry.failed = false;
    if (eager) {
      (void)bytes_of(name);
      ensure_bounds(entry);
    }
  }

  bool enqueue(const char *filename, const char *name,
               std::optional<graphics::ShaderType> shader,
               const std::string &fallback, bool eager) {
    if (impl.contains(name) || state(name) == ModelState::PENDING) {
      log_warn("ModelLibrary: '{}' is already {}, ignoring {}", name,
               impl.contains(name) ? "loaded" : "queued", filename);
      return false;
    }
    remember(name, filename, shader, fallback, eager);
    queue.push_back(name);
    return true;
  }

  // The name is already out of the queue by the time this runs. Failure
  // keeps the record, fallback and bounds included.
  bool finish(const std::string &name) {
    Known &entry = known[name];
    ModelType model = load_model(entry.filename.c_str());
    if (!is_model_loaded(model)) {
      log_error("ModelLibrary: deferred load of '{}' from {} failed", name,
                entry.filename);
      unload_model(model);
      entry.failed = true;
      return false;
    }
    if (entry.shader) set_model_shader(model, *entry.shader);
    (void)impl.add(name.c_str(), model);
    entry.failed = false;
    generation_count++;
    return true;
  }
};

// The name the lazy PR gave the state enum.
using ModelLoadState = ModelLibrary::ModelState;

} // namespace afterhours

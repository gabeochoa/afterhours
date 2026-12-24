#pragma once

// One directional shadow map on raylib, beside blob shadows rather than
// instead of them. The map frames an orthographic light camera around the
// bounds you hand it, casters draw into a depth texture, and a lit shader
// reads that texture back through the SHADOW_MAP_GLSL chunk.
//
//   ShadowMap shadows;
//   shadows.render(light_direction, scene_bounds, [&] {
//     shadows.draw_caster(ground_mesh, ground_material, identity);
//     shadows.draw_caster(house, model_transform(pos, yaw, scale));
//     draw_everything_else();  // callback draws write depth too
//   });
//   // In the lit pass:
//   apply_lighting(shader, lighting, camera.position);
//   shadows.draw_receiver(ground_mesh, ground_material, shader, identity);
//
// Instanced batches and heightfields have no special entry point here, and
// they don't need one: the caller runs its own draw callback inside
// render() for the depth pass and again in the lit pass. Any draw writes
// depth whatever shader it wears, and an instanced or heightfield shader
// that should receive shadows includes SHADOW_MAP_GLSL and multiplies its
// sun term by ah_shadow_factor(). apply_to() feeds that shader its
// uniforms; binding the depth texture into its material stays the caller's
// job on that path, because only the caller knows the material.
//
// Other backends don't declare any of this. There's no stub to call.

#include <algorithm>
#include <format>
#include <string>

#include "../drawing_helpers_3d.h"
#include "../logging.h"
#include "math3d.h"
#include "models.h"

namespace afterhours {

#ifdef AFTER_HOURS_USE_RAYLIB

inline constexpr const char *SHADOW_MAP_GLSL = R"(
uniform sampler2D ahShadowMap;
uniform mat4 ahLightMatrix;
uniform vec4 ahShadowParams; // texel, normal offset, bias, enabled
uniform vec2 ahShadowStyle;  // strength, PCF radius in texels
float ah_shadow_factor(vec3 world_pos, vec3 world_normal) {
  if (ahShadowParams.w < 0.5) return 1.0;
  vec4 clip = ahLightMatrix * vec4(world_pos + world_normal * ahShadowParams.y, 1.0);
  vec3 p = clip.xyz / clip.w * 0.5 + 0.5;
  if (p.x < 0.0 || p.x > 1.0 || p.y < 0.0 || p.y > 1.0 || p.z < 0.0 || p.z > 1.0)
    return 1.0;
  float shaded = 0.0;
  for (int y = -1; y <= 1; y++)
    for (int x = -1; x <= 1; x++) {
      float depth = texture(ahShadowMap,
          p.xy + vec2(float(x), float(y)) * ahShadowParams.x * ahShadowStyle.y).r;
      shaded += depth < p.z - ahShadowParams.z ? 1.0 : 0.0;
    }
  return 1.0 - shaded / 9.0 * ahShadowStyle.x;
}
)";

struct ShadowMapConfig {
  int size = 1024;
  float bias = 0.0015f;        // in depth units, across the light's range
  float normal_offset = 0.04f; // world units along the receiver's normal
  float strength = 0.8f;
  float pcf_radius = 1.f; // texels; 0 makes the 3x3 PCF read one texel
};

class ShadowMap {
public:
  explicit ShadowMap(ShadowMapConfig config = {}) : config(config) {}
  ShadowMap(const ShadowMap &) = delete;
  ShadowMap &operator=(const ShadowMap &) = delete;

  ~ShadowMap() {
    if (depth_shader.id != 0) raylib::UnloadShader(depth_shader);
    if (target.id != 0) raylib::UnloadRenderTexture(target);
  }

  [[nodiscard]] bool rendered() const { return has_rendered; }
  [[nodiscard]] Camera3D light_camera() const { return camera; }
  [[nodiscard]] MatrixType light_matrix() const { return view_projection; }
  [[nodiscard]] TextureType depth_texture() const { return target.depth; }

  // Frames the light camera on bounds and opens the depth pass. False
  // means nothing opened: a zero direction, empty bounds, a framebuffer
  // the driver refused, or a pass that's already open.
  bool begin(Vector3Type light_direction, Bounds bounds) {
    if (open) {
      log_error("ShadowMap::begin called while a pass is open");
      return false;
    }
    const Vector3Type direction = vector3_normalize(light_direction);
    const float radius = bounds.radius();
    if (vector3_length(direction) == 0.f || radius <= 0.f) {
      log_error("ShadowMap::begin needs a real direction and non-empty bounds");
      return false;
    }
    if (target.id == 0 && !load_resources()) return false;

    const Vector3Type center = bounds.center();
    // Any up that isn't parallel to the light will do; ortho has no roll
    // the receiver can notice, as long as the matrix matches the render.
    Vector3Type right = vector3_cross_product(direction, {0.f, 1.f, 0.f});
    if (vector3_length(right) < 1e-4f)
      right = vector3_cross_product(direction, {1.f, 0.f, 0.f});
    right = vector3_normalize(right);
    const float distance = radius + 1.f;
    camera = {vector3_subtract(center, vector3_scale(direction, distance)),
              center, vector3_cross_product(right, direction), radius * 2.f,
              camera::ORTHOGRAPHIC};

    previous_near = raylib::rlGetCullDistanceNear();
    previous_far = raylib::rlGetCullDistanceFar();
    raylib::rlSetClipPlanes(0.1, distance + radius + 1.0);
    raylib::BeginTextureMode(target);
    raylib::ClearBackground(Color{255, 255, 255, 255});
    raylib::BeginMode3D(camera);
    view_projection = matrix_multiply(raylib::rlGetMatrixModelview(),
                                      raylib::rlGetMatrixProjection());
    raylib::rlDisableBackfaceCulling();
    open = true;
    return true;
  }

  void end() {
    if (!open) return;
    raylib::rlDrawRenderBatchActive();
    raylib::rlEnableBackfaceCulling();
    raylib::EndMode3D();
    raylib::EndTextureMode();
    raylib::rlSetClipPlanes(previous_near, previous_far);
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

  void draw_caster(MeshType &mesh, const MaterialType &material,
                   MatrixType transform) {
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
  // raylib's BRDF material slot at the shadow sampler. That's the slot
  // draw_receiver fills with the depth texture, and the slot a caller's
  // own instanced or heightfield material should fill too.
  bool apply_to(ShaderType shader) const {
    const int map = raylib::GetShaderLocation(shader, "ahShadowMap");
    if (map < 0 || !shader.locs) return false;
    shader.locs[raylib::SHADER_LOC_MAP_BRDF] = map;
    raylib::SetShaderValueMatrix(
        shader, raylib::GetShaderLocation(shader, "ahLightMatrix"),
        view_projection);
    const float params[4] = {
        1.f / static_cast<float>(std::max(config.size, 1)),
        config.normal_offset, config.bias, has_rendered ? 1.f : 0.f};
    raylib::SetShaderValue(shader,
                           raylib::GetShaderLocation(shader, "ahShadowParams"),
                           params, raylib::SHADER_UNIFORM_VEC4);
    const float style[2] = {std::clamp(config.strength, 0.f, 1.f),
                            std::max(config.pcf_radius, 0.f)};
    raylib::SetShaderValue(shader,
                           raylib::GetShaderLocation(shader, "ahShadowStyle"),
                           style, raylib::SHADER_UNIFORM_VEC2);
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
      lit.maps[raylib::MATERIAL_MAP_BRDF].texture = target.depth;
    raylib::DrawMesh(mesh, lit, transform);
  }

  void draw_receiver(const ModelType &model, ShaderType shader,
                     MatrixType transform) {
    for (int i = 0; i < model.meshCount; i++)
      draw_receiver(model.meshes[i], model.materials[model.meshMaterial[i]],
                    shader, transform);
  }

private:
  bool load_resources() {
    const int size = std::max(config.size, 16);
    config.size = size;
    target.id = raylib::rlLoadFramebuffer();
    // The colour attachment goes unread. It stays because a depth-only
    // framebuffer needs raw GL calls to say so, and this header shouldn't
    // drag a platform GL header in for one texture.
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
      log_error("ShadowMap: the driver refused a {}x{} depth framebuffer",
                size, size);
      raylib::UnloadRenderTexture(target);
      target = {};
      return false;
    }
    raylib::SetTextureFilter(target.depth, raylib::TEXTURE_FILTER_POINT);
    raylib::SetTextureWrap(target.depth, raylib::TEXTURE_WRAP_CLAMP);

    const char *vertex = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
uniform mat4 mvp;
out vec2 fragTexCoord;
void main() {
  fragTexCoord = vertexTexCoord;
  gl_Position = mvp * vec4(vertexPosition, 1.0);
})";
    const char *fragment = R"(#version 330
in vec2 fragTexCoord;
uniform sampler2D texture0;
out vec4 finalColor;
void main() {
  if (texture(texture0, fragTexCoord).a < 0.1) discard;
  finalColor = vec4(vec3(gl_FragCoord.z), 1.0);
})";
    depth_shader = graphics::load_shader_from_memory_named(
        "afterhours.shadow_depth", vertex, fragment);
    return graphics::is_shader_valid(depth_shader);
  }

  ShadowMapConfig config;
  raylib::RenderTexture2D target{};
  ShaderType depth_shader{};
  Camera3D camera{};
  MatrixType view_projection{};
  double previous_near = 0.01;
  double previous_far = 1000.0;
  bool open = false;
  bool has_rendered = false;
};

// load_lit_shader's lighting with the sun term shadowed and ambient and
// fog left alone, so apply_lighting() feeds it exactly as before. Games
// with their own lighting function take SHADOW_MAP_GLSL instead.
inline ShaderType load_shadow_lit_shader() {
  const std::string lighting = std::format("{}{}", SHADOW_MAP_GLSL, R"(
uniform vec3 lightDir;
uniform vec3 lightColor;
uniform vec3 ambientColor;
uniform vec3 fogColor;
uniform float fogNear;
uniform float fogFar;
vec3 lighting(vec3 albedo, vec3 world_pos, vec3 world_normal) {
  float diffuse = max(dot(world_normal, -normalize(lightDir)), 0.0);
  float sun = diffuse * ah_shadow_factor(world_pos, world_normal);
  vec3 lit = albedo * (ambientColor + lightColor * sun);
  if (fogFar <= fogNear) return lit;
  float fog = clamp((distance(world_pos, camPos) - fogNear) / (fogFar - fogNear),
                    0.0, 1.0);
  return mix(lit, fogColor, fog);
}
)");
  return load_lit_shader(lighting.c_str());
}

#endif // AFTER_HOURS_USE_RAYLIB

} // namespace afterhours

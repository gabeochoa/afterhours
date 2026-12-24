#pragma once

// house_of_cards — replace 3D models with impostor cards.
//
// Fully based on Thomas R Murphy's Imposter Cards for Blender:
//   https://superhivemarket.com/products/imposter-cards-nacho-time
//   "Imposter Syndrome", Blender Conference 2026:
//   https://www.youtube.com/watch?v=qBPuZ-1StZc
//   https://conference.blender.org/2026/presentations/4266/
// The octahedral layout follows Ryan Brucks' octahedral impostors.
//
// A model is rendered from grid x grid directions spread over the sphere
// into one atlas: colour with alpha, plus depth along each view. At runtime
// each copy is one quad facing the camera. Per pixel, the shader casts the
// eye ray into the three baked views nearest the camera direction, refines
// the hit with their depth, and blends.
//
// The add-on's six axis-aligned views were tried as well. Scored against the
// real model they lost on every example (silhouette overlap 0.65-0.94 against
// 0.88-0.97), and their views sit up to 55 degrees off the camera, which
// needs a depth march at about 4x the per-pixel cost to avoid squashing.
//
// Bake offline with tools/house_of_cards (or bake() at load time), then:
//   house_of_cards::Cards cards;
//   house_of_cards::load("tree", cards);  // tree.cards, .png, _depth.png
//   ShaderType shader = house_of_cards::load_shader();
//   house_of_cards::draw_instanced(cards, shader, transforms, n, camera);
//
// A scene of many different models wants pack_atlas() instead: every bake
// goes into one texture set and draw_atlas() spends one instanced call on
// all of them, where draw_instanced() spends one call per model. That is the
// difference that matters on macOS OpenGL, where a call costs far more than
// the quads in it. The packed instance format is documented on Atlas below,
// so nobody has to fork the card shader to get it.
//
// Unlit, like raylib's default shader: nothing is baked for normals, so cards
// do not respond to scene lighting. raylib only, desktop GL (GLSL 330).

// TODO(backend-agnostic): the whole plugin is raylib calls and GLSL 330.
// Route baking and drawing through backend APIs so sokol/Metal get cards too.
#ifdef AFTER_HOURS_USE_RAYLIB

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <format>
#include <cstring>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "../capture.h"
#include "../developer.h"
#include "../drawing_helpers_3d.h"
#include "../logging.h"
#include "eye_position.h"
#include "math3d.h"
#include "models.h"

namespace afterhours::house_of_cards {

struct Meta {
  int grid = 16; // views per side
  int tile = 64; // pixels per view
  float radius = 0.f;
  raylib::Vector3 center{};

  [[nodiscard]] int views() const { return grid * grid; }
};

// CPU side of a bake: what the tool writes and upload() turns into Cards.
struct Baked {
  Meta meta;
  raylib::Image color{}; // RGBA8; alpha is coverage
  // Grayscale: height of the nearest surface along each view. 0.5 is the
  // plane through the centre, 0 and 1 the bounding sphere.
  raylib::Image depth{};
  // RGB: the surface normal in the model's own space, as n * 0.5 + 0.5. Only
  // read by a lit shader.
  raylib::Image normal{};
};

struct Cards {
  Meta meta;
  raylib::Texture2D color{};
  raylib::Texture2D depth{};
  raylib::Texture2D normal{};
  raylib::Mesh quad{};
  raylib::Material material{};
};

namespace detail {
using V3 = raylib::Vector3;
inline V3 add(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 sub(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 mul(V3 a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float length(V3 a) { return std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z); }
inline V3 normalize(V3 a) { return mul(a, 1.f / length(a)); }
inline float sign(float v) { return v >= 0.f ? 1.f : -1.f; }

// Full-sphere octahedral map, Y up. Must match octa_decode in the shader.
inline V3 octa_decode(float u, float v) {
  float x = u * 2.f - 1.f, z = v * 2.f - 1.f;
  float y = 1.f - std::fabs(x) - std::fabs(z);
  if (y < 0.f) {
    float ox = x;
    x = (1.f - std::fabs(z)) * sign(x);
    z = (1.f - std::fabs(ox)) * sign(z);
  }
  return normalize({x, y, z});
}

// Direction from the centre toward the camera that baked view k.
inline V3 view_dir(const Meta &meta, int k) {
  float last = static_cast<float>(meta.grid - 1);
  return octa_decode(static_cast<float>(k % meta.grid) / last,
                     static_cast<float>(k / meta.grid) / last);
}

// Must match up_for in the shader: the view's up vector, off Y at the poles.
inline V3 up_for(V3 d) {
  return std::fabs(d.y) > 0.999f ? V3{0, 0, 1} : V3{0, 1, 0};
}

// Bilinear filtering pulls in the colour of transparent texels at the
// silhouette, which is black after the clear. Spread edge colour (and the
// matching depth and normal) outward so those texels hold something
// plausible; alpha stays 0. Texels out of reach get each extra's fallback.
struct Extra {
  raylib::Image *image;
  raylib::Color fallback;
};
inline void dilate(raylib::Image &color, std::initializer_list<Extra> extras,
                   int passes) {
  int w = color.width, h = color.height;
  auto *c = static_cast<raylib::Color *>(color.data);
  std::vector<unsigned char> filled(static_cast<size_t>(w * h));
  for (int i = 0; i < w * h; i++) {
    filled[static_cast<size_t>(i)] = c[i].a > 127;
    c[i].a = filled[static_cast<size_t>(i)] ? 255 : 0;
  }
  // Average the filled 8-neighbours of texel i into it, in `img`.
  auto spread = [&](raylib::Color *img, int x, int y, bool keep_alpha) {
    int r = 0, g = 0, b = 0, n = 0;
    for (int dy = -1; dy <= 1; dy++)
      for (int dx = -1; dx <= 1; dx++) {
        int nx = x + dx, ny = y + dy;
        if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue;
        int j = ny * w + nx;
        if (!filled[static_cast<size_t>(j)]) continue;
        r += img[j].r, g += img[j].g, b += img[j].b, n++;
      }
    if (n == 0) return false;
    raylib::Color &t = img[y * w + x];
    t.r = static_cast<unsigned char>(r / n);
    t.g = static_cast<unsigned char>(g / n);
    t.b = static_cast<unsigned char>(b / n);
    if (!keep_alpha) t.a = 255;
    return true;
  };
  for (int pass = 0; pass < passes; pass++) {
    std::vector<unsigned char> next = filled;
    for (int y = 0; y < h; y++)
      for (int x = 0; x < w; x++) {
        int i = y * w + x;
        if (filled[static_cast<size_t>(i)] || !spread(c, x, y, true)) continue;
        for (const Extra &e : extras)
          spread(static_cast<raylib::Color *>(e.image->data), x, y, false);
        next[static_cast<size_t>(i)] = 1;
      }
    filled.swap(next);
  }
  for (const Extra &e : extras) {
    auto *px = static_cast<raylib::Color *>(e.image->data);
    for (int i = 0; i < w * h; i++)
      if (!filled[static_cast<size_t>(i)]) px[i] = e.fallback;
  }
}

inline void blit(raylib::Image &dst, const raylib::Image &src, int ox,
                 int oy) {
  auto *s = static_cast<const raylib::Color *>(src.data);
  auto *t = static_cast<raylib::Color *>(dst.data);
  for (int y = 0; y < src.height; y++)
    std::memcpy(&t[(oy + y) * dst.width + ox], &s[y * src.width],
                sizeof(raylib::Color) * static_cast<size_t>(src.width));
}

inline raylib::Image read_target(const raylib::RenderTexture2D &rt) {
  raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
  raylib::ImageFlipVertical(&img); // render textures are bottom-up
  raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
  return img;
}

inline const char *DEPTH_VS = R"(#version 330
in vec3 vertexPosition;
uniform mat4 mvp;
uniform mat4 matModel;
out vec3 worldPos;
void main() {
  worldPos = (matModel * vec4(vertexPosition, 1.0)).xyz;
  gl_Position = mvp * vec4(vertexPosition, 1.0);
})";

inline const char *DEPTH_FS = R"(#version 330
in vec3 worldPos;
uniform vec3 center;
uniform vec3 viewDir;
uniform float radius;
out vec4 finalColor;
void main() {
  float h = dot(worldPos - center, viewDir) / (2.0 * radius) + 0.5;
  finalColor = vec4(h, h, h, 1.0);
})";

inline const char *NORMAL_VS = R"(#version 330
in vec3 vertexPosition;
in vec3 vertexNormal;
uniform mat4 mvp;
uniform mat4 matNormal;
out vec3 normal;
void main() {
  normal = mat3(matNormal) * vertexNormal;
  gl_Position = mvp * vec4(vertexPosition, 1.0);
})";

inline const char *NORMAL_FS = R"(#version 330
in vec3 normal;
out vec4 finalColor;
void main() { finalColor = vec4(normalize(normal) * 0.5 + 0.5, 1.0); })";

inline const char *CARD_VS = R"(
in vec3 vertexPosition;
in mat4 instanceTransform;
uniform mat4 mvp;
uniform vec3 camPos;
#ifndef ATLAS
uniform vec3 center;
uniform float radius;
#endif
out vec3 fragPos;
flat out vec3 fragCam;
flat out mat4 fragModel;    // for lighting: model space to world
flat out mat3 fragNormalMat;
#ifdef ATLAS
uniform int atlasCols;
flat out vec2 fragCell;
flat out float fragRadius;
#endif

vec3 up_for(vec3 d) { return abs(d.y) > 0.999 ? vec3(0, 0, 1) : vec3(0, 1, 0); }

void main() {
  mat4 model = instanceTransform;
#ifdef ATLAS
  // See Atlas in house_of_cards.h: the spare row carries cell and radius,
  // and the bake centre is already folded into the matrix, so the card is
  // centred on the origin here.
  float cell = instanceTransform[0][3];
  float radius = instanceTransform[1][3];
  vec3 center = vec3(0.0);
  model[0][3] = 0.0;
  model[1][3] = 0.0;
  model[2][3] = 0.0;
  model[3][3] = 1.0;
  fragCell = vec2(mod(cell, float(atlasCols)), floor(cell / float(atlasCols)));
  fragRadius = radius;
#endif
  fragModel = model;
  fragNormalMat = transpose(inverse(mat3(model)));
  // Everything below is in the model's own space, where the bake happened.
  vec3 cam = (inverse(model) * vec4(camPos, 1.0)).xyz;
  vec3 to = cam - center;
  float dist = length(to);
  vec3 d = to / dist;
  vec3 r = normalize(cross(up_for(d), d));
  vec3 u = cross(d, r);
  // The quad sits in the plane through the centre, grown to cover the
  // bounding sphere's silhouette from this distance.
  float half_size = radius * dist /
                    sqrt(max(dist * dist - radius * radius, 0.01 * radius * radius));
  // GenMeshPlane lies in XZ facing +Y; x -> r, z -> -u keeps it facing us.
  vec3 p = center + (vertexPosition.x * r - vertexPosition.z * u) * half_size;
  fragPos = p;
  fragCam = cam;
  gl_Position = mvp * model * vec4(p, 1.0);
})";

// load_shader assembles: "#version 330", "#define LIT" when lit, CARD_FS_HEAD,
// the game's lighting function when lit, then CARD_FS_BODY.
inline const char *CARD_FS_HEAD = R"(
in vec3 fragPos;
flat in vec3 fragCam;
flat in mat4 fragModel;
flat in mat3 fragNormalMat;
uniform sampler2D texture0; // colour atlas
uniform sampler2D depthTex;
uniform sampler2D normalTex;
uniform vec3 camPos;
uniform vec4 colDiffuse;
#ifdef ATLAS
flat in vec2 fragCell;
flat in float fragRadius;
uniform int atlasCols;
uniform int atlasRows;
// Set from the instance at the top of main, so the body below reads the
// same two names in both modes.
vec3 center;
float radius;
#else
uniform vec3 center;
uniform float radius;
#endif
uniform int grid;
uniform int tile;
uniform int steps;
out vec4 finalColor;

// Where a view texel lives. Clamping inside the view is what stops bilinear
// filtering bleeding in the neighbouring view, or the neighbouring model.
vec2 card_uv(vec2 origin, vec2 uv, float ht) {
  vec2 view = origin + clamp(uv, ht, 1.0 - ht);
#ifdef ATLAS
  return (fragCell * float(grid) + view) /
         vec2(float(atlasCols * grid), float(atlasRows * grid));
#else
  return view / float(grid);
#endif
}
)";

inline const char *CARD_FS_BODY = R"(
vec3 up_for(vec3 d) { return abs(d.y) > 0.999 ? vec3(0, 0, 1) : vec3(0, 1, 0); }
vec2 sgn(vec2 v) { return vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0); }

vec3 octa_decode(vec2 uv) {
  vec2 p = uv * 2.0 - 1.0;
  vec3 n = vec3(p.x, 1.0 - abs(p.x) - abs(p.y), p.y);
  if (n.y < 0.0) n.xz = (1.0 - abs(n.zx)) * sgn(n.xz);
  return normalize(n);
}

vec2 octa_encode(vec3 d) {
  d /= abs(d.x) + abs(d.y) + abs(d.z);
  vec2 p = d.xz;
  if (d.y < 0.0) p = (1.0 - abs(d.zx)) * sgn(d.xz);
  return p * 0.5 + 0.5;
}

vec3 view_dir(int k) {
  return octa_decode(vec2(k % grid, k / grid) / float(grid - 1));
}

// Premultiplied colour of the eye ray as baked view k saw it, and where it
// hit (model space) and the normal there. The nearest views are close to the
// camera direction, so a few fixed-point steps converge: intersect the ray
// with the plane at height h along dk, move h to the baked depth there, and
// go again.
vec4 sample_view(int k, vec3 O, vec3 D, out vec3 hit, out vec3 n) {
  hit = vec3(0.0);
  n = vec3(0.0);
  vec3 dk = view_dir(k);
  vec3 rk = normalize(cross(up_for(dk), dk));
  vec3 uk = cross(dk, rk);
  vec2 origin = vec2(k % grid, k / grid);
  float ht = 0.5 / float(tile);
  float denom = dot(D, dk);
  if (abs(denom) < 1e-4) return vec4(0.0);
  float h = 0.0;
  vec2 uv = vec2(0.0);
  vec3 X = vec3(0.0);
  for (int s = 0; s <= steps; s++) {
    float t = (h - dot(O - center, dk)) / denom;
    X = O + t * D - center;
    uv = vec2(0.5 + dot(X, rk) / (2.0 * radius), 0.5 - dot(X, uk) / (2.0 * radius));
    if (s == steps) break;
    vec2 a = card_uv(origin, uv, ht);
    h = (texture(depthTex, a).r - 0.5) * 2.0 * radius;
  }
  if (any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)))) return vec4(0.0);
  vec2 a = card_uv(origin, uv, ht);
  vec4 c = texture(texture0, a);
#ifdef LIT
  hit = center + X;
  n = texture(normalTex, a).rgb * 2.0 - 1.0;
#endif
  return vec4(c.rgb * c.a, c.a);
}

void main() {
#ifdef ATLAS
  center = vec3(0.0);
  radius = fragRadius;
#endif
  vec3 O = fragCam;
  vec3 D = normalize(fragPos - fragCam);
  vec3 v = normalize(fragCam - center);
  // The camera direction lands in one cell of the view grid; blend the
  // three corners of the triangle it falls in.
  vec2 g = octa_encode(v) * float(grid - 1);
  vec2 cell = min(floor(g), vec2(grid - 2));
  vec2 f = g - cell;
  int i = int(cell.x), j = int(cell.y);
  int k0, k1, k2;
  vec3 w;
  if (f.x + f.y < 1.0) {
    k0 = j * grid + i; k1 = j * grid + i + 1; k2 = (j + 1) * grid + i;
    w = vec3(1.0 - f.x - f.y, f.x, f.y);
  } else {
    k0 = (j + 1) * grid + i + 1; k1 = (j + 1) * grid + i; k2 = j * grid + i + 1;
    w = vec3(f.x + f.y - 1.0, 1.0 - f.x, 1.0 - f.y);
  }
  vec3 h0, h1, h2, n0, n1, n2;
  vec4 c0 = sample_view(k0, O, D, h0, n0);
  vec4 c1 = sample_view(k1, O, D, h1, n1);
  vec4 c2 = sample_view(k2, O, D, h2, n2);
  vec4 c = w.x * c0 + w.y * c1 + w.z * c2;
  if (c.a < 0.5) discard;
  vec3 albedo = (c.rgb / c.a) * colDiffuse.rgb;
#ifdef LIT
  // Blend hit points and normals the way the colours were, then light.
  vec3 hit = (w.x * c0.a * h0 + w.y * c1.a * h1 + w.z * c2.a * h2) / c.a;
  vec3 n = w.x * c0.a * n0 + w.y * c1.a * n1 + w.z * c2.a * n2;
  vec3 world_pos = (fragModel * vec4(hit, 1.0)).xyz;
  vec3 world_normal = normalize(fragNormalMat * n);
  finalColor = vec4(lighting(albedo, world_pos, world_normal), 1.0);
#else
  finalColor = vec4(albedo, 1.0);
#endif
})";
} // namespace detail

// Renders `model` from every view. Needs a GL context (an open window,
// hidden is fine). Drawn unlit with raylib's default shader. The default,
// 16x16 views of 64px (a 1024px atlas), beat 8x8 views of 128px (same memory)
// on silhouette overlap for the example models, since fewer views ghost more
// between them. tools/house_of_cards compare measures it.
inline Baked bake(const ModelType &model, int grid = 16, int tile = 64) {
  using namespace detail;
  Baked out;
  out.meta.grid = grid < 2 ? 2 : grid;
  out.meta.tile = tile;
  raylib::BoundingBox bb = raylib::GetModelBoundingBox(model);
  out.meta.center = mul(add(bb.min, bb.max), 0.5f);
  out.meta.radius = length(sub(bb.max, bb.min)) * 0.5f;
  if (out.meta.radius <= 0.f) out.meta.radius = 1.f;
  const Meta &m = out.meta;

  out.color = raylib::GenImageColor(m.grid * tile, m.grid * tile,
                                    {0, 0, 0, 0});
  out.depth = raylib::GenImageColor(m.grid * tile, m.grid * tile,
                                    {128, 128, 128, 255});
  out.normal = raylib::GenImageColor(m.grid * tile, m.grid * tile,
                                     {128, 255, 128, 255});

  raylib::RenderTexture2D rt = raylib::LoadRenderTexture(tile, tile);
  raylib::Shader depth_shader = graphics::load_shader_from_memory_named(
      "afterhours.house_of_cards_depth", DEPTH_VS, DEPTH_FS);
  raylib::Shader normal_shader = graphics::load_shader_from_memory_named(
      "afterhours.house_of_cards_normal", NORMAL_VS, NORMAL_FS);
  int loc_center = raylib::GetShaderLocation(depth_shader, "center");
  int loc_dir = raylib::GetShaderLocation(depth_shader, "viewDir");
  int loc_radius = raylib::GetShaderLocation(depth_shader, "radius");
  raylib::SetShaderValue(depth_shader, loc_center, &m.center,
                         raylib::SHADER_UNIFORM_VEC3);
  raylib::SetShaderValue(depth_shader, loc_radius, &m.radius,
                         raylib::SHADER_UNIFORM_FLOAT);
  std::vector<raylib::Shader> saved(static_cast<size_t>(model.materialCount));

  for (int k = 0; k < m.views(); k++) {
    V3 d = view_dir(m, k);
    raylib::Camera3D cam{};
    cam.position = add(m.center, mul(d, m.radius * 3.f));
    cam.target = m.center;
    cam.up = up_for(d);
    cam.fovy = m.radius * 2.f; // orthographic: height of the view in units
    cam.projection = raylib::CAMERA_ORTHOGRAPHIC;

    // One pass: the model drawn with `shader` (or its own materials) into
    // rt, read back upright.
    auto pass = [&](const raylib::Shader *shader) {
      if (shader)
        for (int i = 0; i < model.materialCount; i++) {
          saved[static_cast<size_t>(i)] = model.materials[i].shader;
          model.materials[i].shader = *shader;
        }
      raylib::BeginTextureMode(rt);
      raylib::ClearBackground({0, 0, 0, 0});
      raylib::BeginMode3D(cam);
      raylib::DrawModel(model, {0, 0, 0}, 1.f, raylib::WHITE);
      raylib::EndMode3D();
      raylib::EndTextureMode();
      if (shader)
        for (int i = 0; i < model.materialCount; i++)
          model.materials[i].shader = saved[static_cast<size_t>(i)];
      return read_target(rt);
    };
    raylib::Image color = pass(nullptr);
    raylib::SetShaderValue(depth_shader, loc_dir, &d,
                           raylib::SHADER_UNIFORM_VEC3);
    raylib::Image depth = pass(&depth_shader);
    raylib::Image normal = pass(&normal_shader);

    dilate(color,
           {{&depth, {128, 128, 128, 255}}, {&normal, {128, 255, 128, 255}}},
           tile / 8);
    int ox = (k % m.grid) * tile, oy = (k / m.grid) * tile;
    blit(out.color, color, ox, oy);
    blit(out.depth, depth, ox, oy);
    blit(out.normal, normal, ox, oy);
    raylib::UnloadImage(color);
    raylib::UnloadImage(depth);
    raylib::UnloadImage(normal);
  }

  raylib::UnloadShader(depth_shader);
  raylib::UnloadShader(normal_shader);
  raylib::UnloadRenderTexture(rt);
  raylib::ImageFormat(&out.depth, raylib::PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
  raylib::ImageFormat(&out.normal, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8);
  return out;
}

inline void unload(Baked &baked) {
  raylib::UnloadImage(baked.color);
  raylib::UnloadImage(baked.depth);
  raylib::UnloadImage(baked.normal);
  baked = {};
}

// Writes <prefix>.png, <prefix>_depth.png, <prefix>_normal.png and
// <prefix>.cards.
inline bool save(const Baked &baked, const std::string &prefix) {
  const Meta &m = baked.meta;
  if (!raylib::ExportImage(baked.color, (prefix + ".png").c_str()) ||
      !raylib::ExportImage(baked.depth, (prefix + "_depth.png").c_str()) ||
      !raylib::ExportImage(baked.normal, (prefix + "_normal.png").c_str()))
    return false;
  FILE *f = std::fopen((prefix + ".cards").c_str(), "w");
  if (!f) return false;
  std::fprintf(f, "grid %d\ntile %d\nradius %f\ncenter %f %f %f\n", m.grid,
               m.tile, static_cast<double>(m.radius),
               static_cast<double>(m.center.x),
               static_cast<double>(m.center.y),
               static_cast<double>(m.center.z));
  std::fclose(f);
  return true;
}

namespace detail {
inline void finish(raylib::Texture2D color, raylib::Texture2D depth,
                   raylib::Texture2D normal, raylib::Mesh &quad,
                   raylib::Material &material) {
  for (raylib::Texture2D t : {color, depth, normal}) {
    raylib::SetTextureFilter(t, raylib::TEXTURE_FILTER_BILINEAR);
    raylib::SetTextureWrap(t, raylib::TEXTURE_WRAP_CLAMP);
  }
  quad = raylib::GenMeshPlane(2.f, 2.f, 1, 1);
  material = raylib::LoadMaterialDefault();
  material.maps[raylib::MATERIAL_MAP_DIFFUSE].texture = color;
  material.maps[raylib::MATERIAL_MAP_HEIGHT].texture = depth;
  material.maps[raylib::MATERIAL_MAP_NORMAL].texture = normal;
}

inline void finish(Cards &cards) {
  finish(cards.color, cards.depth, cards.normal, cards.quad, cards.material);
}

// One record per instanced call, so capture::calls() can answer "how many
// draws did the cards cost" without a profiler. Costs a branch when capture
// is off, which is the shipping case.
inline void record_draw(const char *op, int count) {
  if (!capture::enabled()) return;
  const std::string text = std::format("instances={}", count);
  capture::record(op, {}, {}, text.c_str());
}

inline bool read_meta(const std::string &prefix, Meta &meta) {
  FILE *f = std::fopen((prefix + ".cards").c_str(), "r");
  if (!f) {
    log_error("house_of_cards: cannot open {}.cards", prefix);
    return false;
  }
  const int n = std::fscanf(f, "grid %d tile %d radius %f center %f %f %f",
                            &meta.grid, &meta.tile, &meta.radius,
                            &meta.center.x, &meta.center.y, &meta.center.z);
  std::fclose(f);
  if (n != 6 || meta.grid < 2 || meta.tile <= 0 || meta.radius <= 0.f) {
    log_error("house_of_cards: {}.cards does not parse", prefix);
    return false;
  }
  return true;
}
} // namespace detail

inline Cards upload(const Baked &baked) {
  Cards cards;
  cards.meta = baked.meta;
  cards.color = raylib::LoadTextureFromImage(baked.color);
  cards.depth = raylib::LoadTextureFromImage(baked.depth);
  cards.normal = raylib::LoadTextureFromImage(baked.normal);
  detail::finish(cards);
  return cards;
}

// Reads what save() wrote. False, with `out` untouched, if any part is
// missing or the .cards file does not parse.
inline bool load(const std::string &prefix, Cards &out) {
  Cards cards;
  if (!detail::read_meta(prefix, cards.meta)) return false;
  cards.color = raylib::LoadTexture((prefix + ".png").c_str());
  cards.depth = raylib::LoadTexture((prefix + "_depth.png").c_str());
  cards.normal = raylib::LoadTexture((prefix + "_normal.png").c_str());
  if (cards.color.id == 0 || cards.depth.id == 0 || cards.normal.id == 0) {
    log_error("house_of_cards: missing {}.png, _depth.png or _normal.png",
              prefix);
    raylib::UnloadTexture(cards.color);
    raylib::UnloadTexture(cards.depth);
    raylib::UnloadTexture(cards.normal);
    return false;
  }
  detail::finish(cards);
  out = cards;
  return true;
}

inline void unload(Cards &cards) {
  raylib::UnloadTexture(cards.color);
  raylib::UnloadTexture(cards.depth);
  raylib::UnloadTexture(cards.normal);
  raylib::UnloadMesh(cards.quad);
  // UnloadMaterial would unload the atlas textures a second time.
  raylib::MemFree(cards.material.maps);
  cards = {};
}

// Reads what save() wrote, on the CPU. This is the half pack_atlas() needs:
// load() goes straight to GPU textures, and an atlas can't be built from
// those without reading them all back. False, with `out` untouched, if any
// part is missing or the images don't match the .cards file.
inline bool load_baked(const std::string &prefix, Baked &out) {
  Baked baked;
  if (!detail::read_meta(prefix, baked.meta)) return false;
  baked.color = raylib::LoadImage((prefix + ".png").c_str());
  baked.depth = raylib::LoadImage((prefix + "_depth.png").c_str());
  baked.normal = raylib::LoadImage((prefix + "_normal.png").c_str());
  const int side = baked.meta.grid * baked.meta.tile;
  const auto fits = [side](const raylib::Image &img) {
    return img.data && img.width == side && img.height == side;
  };
  if (!fits(baked.color) || !fits(baked.depth) || !fits(baked.normal)) {
    log_error("house_of_cards: {} needs three {}x{} images", prefix, side,
              side);
    unload(baked);
    return false;
  }
  raylib::ImageFormat(&baked.color,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
  raylib::ImageFormat(&baked.depth, raylib::PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
  raylib::ImageFormat(&baked.normal, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8);
  out = baked;
  return true;
}

// Many bakes in one texture set, in a regular grid of cells. Cell i is the
// i-th bake pack_atlas() was given, row-major, and cells past the end stay
// transparent. Regular rather than shelf-packed (impostor_atlas::pack)
// because the shader finds a model with arithmetic, not a lookup table.
//
// The forked-shader contract, now upstream so games don't keep a copy. An
// atlas instance is one mat4 whose spare bottom row is not part of the
// transform:
//
//   m0..m2, m4..m6, m8..m10, m12..m14   the model transform, with the bake
//                                        centre folded in:
//                                        matrix_multiply(matrix_translate(center), t)
//   m3                                   cell index, as a float
//   m7                                   bounding radius (Meta::radius)
//   m11                                  0 here; reserved for per-card flags
//   m15                                  1
//
// GLSL sees those as instanceTransform[0][3], [1][3] and [2][3]. The vertex
// shader strips them back out before it touches the matrix, which is the
// whole reason the card can billboard around the origin instead of around a
// uniform centre that only one model can own. atlas_transform() writes this
// for you; write it by hand only if you're filling an instance buffer in a
// loop that can't afford the call, and then keep m11 at 0.
struct Atlas {
  int grid = 0;
  int tile = 0;
  int columns = 0;
  int rows = 0;
  std::vector<Meta> cells; // one per bake, in the order they were packed
  raylib::Texture2D color{};
  raylib::Texture2D depth{};
  raylib::Texture2D normal{};
  raylib::Mesh quad{};
  raylib::Material material{};

  [[nodiscard]] int cell_count() const {
    return static_cast<int>(cells.size());
  }
};

// Packs every bake into `out`, uploading one colour, depth and normal
// texture. Bakes must all share a grid and tile size, which they do when one
// bake run produced them; anything else fails rather than resampling a bake
// behind your back. `columns` 0 picks something close to square. False, with
// `out` untouched, on an empty list, a mismatch, or an atlas past what
// desktop GL will hold. The bakes are yours to unload either way.
inline bool pack_atlas(std::span<const Baked> baked, Atlas &out,
                       int columns = 0) {
  if (baked.empty()) {
    log_error("house_of_cards: pack_atlas needs at least one bake");
    return false;
  }
  const Meta &first = baked.front().meta;
  const int side = first.grid * first.tile;
  for (const Baked &b : baked) {
    const auto fits = [side](const raylib::Image &img, int format) {
      return img.data && img.width == side && img.height == side &&
             img.format == format;
    };
    if (b.meta.grid != first.grid || b.meta.tile != first.tile ||
        b.meta.radius <= 0.f ||
        !fits(b.color, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8) ||
        !fits(b.depth, raylib::PIXELFORMAT_UNCOMPRESSED_GRAYSCALE) ||
        !fits(b.normal, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8)) {
      log_error("house_of_cards: every bake in an atlas needs grid {}, tile "
                "{} and the formats bake()/load_baked() produce",
                first.grid, first.tile);
      return false;
    }
  }
  const int count = static_cast<int>(baked.size());
  // 16384 is the floor desktop GL guarantees, and a 1024px bake reaches it
  // at 256 models. Say so instead of uploading a texture that comes back
  // incomplete.
  constexpr int MAX_SIDE = 16384;
  if (columns <= 0) {
    columns = static_cast<int>(std::ceil(std::sqrt(count)));
    columns = std::min(columns, std::max(1, MAX_SIDE / side));
  }
  const int rows = (count + columns - 1) / columns;
  if (columns * side > MAX_SIDE || rows * side > MAX_SIDE) {
    log_error("house_of_cards: {} bakes of {}px would need a {}x{} atlas, "
              "past the {}px GL floor; bake smaller or use two atlases",
              count, side, columns * side, rows * side, MAX_SIDE);
    return false;
  }

  raylib::Image color =
      raylib::GenImageColor(columns * side, rows * side, {0, 0, 0, 0});
  raylib::Image depth =
      raylib::GenImageColor(columns * side, rows * side, {128, 128, 128, 255});
  raylib::Image normal =
      raylib::GenImageColor(columns * side, rows * side, {128, 255, 128, 255});
  raylib::ImageFormat(&depth, raylib::PIXELFORMAT_UNCOMPRESSED_GRAYSCALE);
  raylib::ImageFormat(&normal, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8);
  const auto blit_bytes = [](raylib::Image &dst, const raylib::Image &src,
                             int ox, int oy, int bytes_per_pixel) {
    const auto *from = static_cast<const unsigned char *>(src.data);
    auto *to = static_cast<unsigned char *>(dst.data);
    const int row = src.width * bytes_per_pixel;
    for (int y = 0; y < src.height; y++)
      std::memcpy(&to[((oy + y) * dst.width + ox) * bytes_per_pixel],
                  &from[y * row], static_cast<size_t>(row));
  };
  for (int i = 0; i < count; i++) {
    const Baked &b = baked[static_cast<size_t>(i)];
    const int ox = (i % columns) * side, oy = (i / columns) * side;
    blit_bytes(color, b.color, ox, oy, 4);
    blit_bytes(depth, b.depth, ox, oy, 1);
    blit_bytes(normal, b.normal, ox, oy, 3);
  }

  Atlas atlas;
  atlas.grid = first.grid;
  atlas.tile = first.tile;
  atlas.columns = columns;
  atlas.rows = rows;
  for (const Baked &b : baked) atlas.cells.push_back(b.meta);
  atlas.color = raylib::LoadTextureFromImage(color);
  atlas.depth = raylib::LoadTextureFromImage(depth);
  atlas.normal = raylib::LoadTextureFromImage(normal);
  raylib::UnloadImage(color);
  raylib::UnloadImage(depth);
  raylib::UnloadImage(normal);
  if (atlas.color.id == 0 || atlas.depth.id == 0 || atlas.normal.id == 0) {
    log_error("house_of_cards: atlas textures did not upload");
    raylib::UnloadTexture(atlas.color);
    raylib::UnloadTexture(atlas.depth);
    raylib::UnloadTexture(atlas.normal);
    return false;
  }
  detail::finish(atlas.color, atlas.depth, atlas.normal, atlas.quad,
                 atlas.material);
  out = std::move(atlas);
  return true;
}

inline void unload(Atlas &atlas) {
  raylib::UnloadTexture(atlas.color);
  raylib::UnloadTexture(atlas.depth);
  raylib::UnloadTexture(atlas.normal);
  raylib::UnloadMesh(atlas.quad);
  raylib::MemFree(atlas.material.maps);
  atlas = {};
}

// One instance for draw_atlas(): `transform` places the model exactly as it
// would for draw_instanced(), and this folds in the bake centre, cell and
// radius the contract on Atlas describes. Nothing for a cell the atlas
// doesn't hold.
inline std::optional<MatrixType> atlas_transform(const Atlas &atlas, int cell,
                                                 MatrixType transform) {
  if (cell < 0 || cell >= atlas.cell_count()) return std::nullopt;
  const Meta &m = atlas.cells[static_cast<size_t>(cell)];
  MatrixType out = matrix_multiply(
      matrix_translate(m.center.x, m.center.y, m.center.z), transform);
  out.m3 = static_cast<float>(cell);
  out.m7 = m.radius;
  out.m11 = 0.f;
  out.m15 = 1.f;
  return out;
}

// Shared by every Cards; the caller unloads it with raylib::UnloadShader.
// With `lighting` (a GLSL lighting function, see DEFAULT_LIGHTING in
// models.h) cards are lit like real models drawn with load_lit_shader; call
// apply_lighting, or set the function's own uniforms, before drawing.
// Without it they are unlit, like raylib's default shader.
namespace detail {
inline ShaderType load_card_shader(const char *lighting, bool atlas) {
  const std::string defines = std::string("#version 330\n") +
                              (atlas ? "#define ATLAS\n" : "");
  const std::string vs = defines + CARD_VS;
  std::string fs = defines + (lighting ? "#define LIT\n" : "") + CARD_FS_HEAD +
                   (lighting ? lighting : "") + CARD_FS_BODY;
  ShaderType shader = graphics::load_shader_from_memory_named(
      atlas ? "afterhours.house_of_cards_atlas" : "afterhours.house_of_cards",
      vs.c_str(), fs.c_str());
  // raylib 5.5 looks the instance attribute up under MATRIX_MODEL; 5.6 moves
  // it to SHADER_LOC_VERTEX_INSTANCE_TX. A compile failure comes back with
  // no location table at all, so a bad lighting snippet used to crash here
  // rather than report itself.
  if (shader.locs) {
    shader.locs[raylib::SHADER_LOC_MATRIX_MODEL] =
        raylib::GetShaderLocationAttrib(shader, "instanceTransform");
    shader.locs[raylib::SHADER_LOC_MAP_HEIGHT] =
        raylib::GetShaderLocation(shader, "depthTex");
    shader.locs[raylib::SHADER_LOC_MAP_NORMAL] =
        raylib::GetShaderLocation(shader, "normalTex");
  }
  // A failed link falls back to raylib's default shader, which has no
  // depthTex, and every card would draw as a flat square.
  if (!graphics::is_shader_valid(shader))
    log_error("house_of_cards: card shader failed to compile");
  return shader;
}
} // namespace detail

inline ShaderType load_shader(const char *lighting = nullptr) {
  return detail::load_card_shader(lighting, false);
}

// The same shader reading its cell, centre and radius from the instance
// instead of from uniforms. `lighting` means what it means on load_shader();
// the hit point and normal come back in world space either way.
inline ShaderType load_atlas_shader(const char *lighting = nullptr) {
  return detail::load_card_shader(lighting, true);
}

// One instanced draw for every copy. `transforms` place the model as they
// would for draw_model_instanced. parallax_steps is how many times each view
// refines the hit with its depth; 0 treats the views as flat cards.
inline void draw_instanced(Cards &cards, ShaderType shader,
                           const MatrixType *transforms, int count,
                           const Camera3D &camera,
                           int parallax_steps = 2) {
  if (count <= 0) return;
  const Meta &m = cards.meta;
  auto set = [&](const char *name, const void *value, int type) {
    raylib::SetShaderValue(shader, raylib::GetShaderLocation(shader, name),
                           value, type);
  };
  set("camPos", &camera.position, raylib::SHADER_UNIFORM_VEC3);
  set("center", &m.center, raylib::SHADER_UNIFORM_VEC3);
  set("radius", &m.radius, raylib::SHADER_UNIFORM_FLOAT);
  set("grid", &m.grid, raylib::SHADER_UNIFORM_INT);
  set("tile", &m.tile, raylib::SHADER_UNIFORM_INT);
  set("steps", &parallax_steps, raylib::SHADER_UNIFORM_INT);
  cards.material.shader = shader;
  detail::record_draw("house_of_cards", count);
  raylib::DrawMeshInstanced(cards.quad, cards.material, transforms, count);
}

// Every model in the atlas, in one instanced call. `instances` are what
// atlas_transform() returned, in any mix of cells, so a street of forty
// different buildings costs the call one building used to. raylib only,
// like the rest of this plugin, and the instance buffer is still raylib's:
// DrawMeshInstanced creates and frees one per call, which is now once a
// frame rather than once a model.
inline void draw_atlas(Atlas &atlas, ShaderType shader,
                       const MatrixType *instances, int count,
                       const Camera3D &camera, int parallax_steps = 2) {
  if (count <= 0 || atlas.cell_count() == 0) return;
  auto set = [&](const char *name, const void *value, int type) {
    raylib::SetShaderValue(shader, raylib::GetShaderLocation(shader, name),
                           value, type);
  };
  set("camPos", &camera.position, raylib::SHADER_UNIFORM_VEC3);
  set("grid", &atlas.grid, raylib::SHADER_UNIFORM_INT);
  set("tile", &atlas.tile, raylib::SHADER_UNIFORM_INT);
  set("steps", &parallax_steps, raylib::SHADER_UNIFORM_INT);
  set("atlasCols", &atlas.columns, raylib::SHADER_UNIFORM_INT);
  set("atlasRows", &atlas.rows, raylib::SHADER_UNIFORM_INT);
  atlas.material.shader = shader;
  detail::record_draw("house_of_cards_atlas", count);
  raylib::DrawMeshInstanced(atlas.quad, atlas.material, instances, count);
}

// Eye-position-only form, as on draw_instanced().
inline void draw_atlas(Atlas &atlas, ShaderType shader,
                       const MatrixType *instances, int count,
                       int parallax_steps = 2) {
  Camera3D camera{};
  camera.position = eye_position::get();
  draw_atlas(atlas, shader, instances, count, camera, parallax_steps);
}

// Eye-position-only form: draw_instanced reads nothing else from the camera,
// so a default Camera3D carrying eye_position::get() is the whole camera.
inline void draw_instanced(Cards &cards, ShaderType shader,
                           const MatrixType *transforms, int count,
                           int parallax_steps = 2) {
  Camera3D camera{};
  camera.position = eye_position::get();
  draw_instanced(cards, shader, transforms, count, camera, parallax_steps);
}

} // namespace afterhours::house_of_cards

#endif

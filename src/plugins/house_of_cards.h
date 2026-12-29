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
// Normals are baked too, so a lit shader lights cards with the same
// function as real models, and cards can cast into a ShadowMap (models.h)
// and receive from one. raylib only, desktop GL (GLSL 330).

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
#include "blob_shadow.h"
#include "eye_position.h"
#include "math3d.h"
#include "models.h"

// Two GL enables rlgl doesn't expose. Declared rather than included: the
// platform GL header is a different file on every system this builds on,
// and these two symbols are in whatever GL library raylib linked.
extern "C" {
void glEnable(unsigned int);
void glDisable(unsigned int);
unsigned char glIsEnabled(unsigned int);
}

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

// The GLSL lives in src/plugins/shaders/house_of_cards_*.glsl and arrives
// through the generated header, so a game still ships nothing at runtime.
// load_shader assembles the card fragment shader from parts: "#version
// 330", "#define ATLAS" for a packed atlas, "#define LIT" when lit,
// CARD_FS_HEAD, the game's lighting function when lit, then CARD_FS_BODY.
// The vertex shader splits the same way around the caller's offset snippet.
inline const char *DEPTH_VS = shaders::HOUSE_OF_CARDS_DEPTH_VS;
inline const char *DEPTH_FS = shaders::HOUSE_OF_CARDS_DEPTH_FS;
inline const char *NORMAL_VS = shaders::HOUSE_OF_CARDS_NORMAL_VS;
inline const char *NORMAL_FS = shaders::HOUSE_OF_CARDS_NORMAL_FS;
inline const char *CARD_VS_HEAD = shaders::HOUSE_OF_CARDS_CARD_VS_HEAD;
inline const char *CARD_VS_BODY = shaders::HOUSE_OF_CARDS_CARD_VS_BODY;
inline const char *CARD_VS_NO_OFFSET = shaders::HOUSE_OF_CARDS_NO_OFFSET;
inline const char *CARD_FS_HEAD = shaders::HOUSE_OF_CARDS_CARD_FS_HEAD;
inline const char *CARD_FS_BODY = shaders::HOUSE_OF_CARDS_CARD_FS_BODY;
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

  raylib::RenderTexture2D rt = load_render_texture(tile, tile);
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
      SuspendedScissor scissor;
      if (begin_texture_mode(rt)) {
        raylib::ClearBackground({0, 0, 0, 0});
        begin_3d(cam);
        raylib::DrawModel(model, {0, 0, 0}, 1.f, raylib::WHITE);
        end_3d();
        end_texture_mode();
      }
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
  // Rows, so a vertex-offset hook can bend a card rather than only shear
  // it. The ray each pixel casts doesn't care how the window is divided.
  quad = raylib::GenMeshPlane(2.f, 2.f, 1, 8);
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

// One card, and whether it takes part in shadows. Both flags are off unless
// you ask, because a card past 60 m doesn't need either.
//
// The flags aren't blob-specific. draw_instanced() with Shadows puts a
// caster's blob on the ground and darkens receivers inside the blobs you
// pass; draw_shadow_casters() takes only the casters into a real shadow
// map. Receiving from a shadow map stays a shader option rather than a
// per-card flag, and it has to: a plain transform array carries zeros in
// the spare row, so gating on the bit would silently unshadow every grove
// that never heard of Instance. The receiving bit rides in m11 either way,
// which is the slot the atlas format had reserved for it.
struct Instance {
  MatrixType transform{};
  bool casts_shadow = false;
  bool receives_shadow = false;
};

// What blob shadows need beyond the cards themselves.
struct Shadows {
  float ground_y = 0.f;
  BlobShadowConfig blob{};
  // Blobs receiving cards can sit in, from cards or from anything else that
  // calls compute_blob_shadow(). The nearest 16 aren't picked for you; hand
  // over the ones near the camera.
  std::span<const BlobShadow> blobs{};
  float receive_height = 4.f; // world units up a card before a blob fades out
};

namespace detail {
inline MatrixType flagged(MatrixType transform, bool casts, bool receives) {
  transform.m11 = (casts ? 1.f : 0.f) + (receives ? 2.f : 0.f);
  return transform;
}
inline BlobShadow card_blob(Vector3Type centre, float radius,
                            const MatrixType &m, float ground_y,
                            const BlobShadowConfig &config) {
  const float scale = std::sqrt(m.m0 * m.m0 + m.m1 * m.m1 + m.m2 * m.m2);
  // The base, not the centre: a tree whose centre is three metres up still
  // stands on the ground, and compute_blob_shadow reads height as lift.
  return compute_blob_shadow(
      {centre.x, centre.y - radius * scale, centre.z}, radius * scale * 0.8f,
      ground_y, config);
}
} // namespace detail

// Ground blobs for the casting instances, sized from the bake's bounding
// radius and the instance's own scale. Foliage past the blob config's max
// height fades like any other blob, so a flying card won't drag one along.
inline std::vector<BlobShadow> blob_shadows(const Cards &cards,
                                            std::span<const Instance> instances,
                                            float ground_y,
                                            const BlobShadowConfig &config = {}) {
  std::vector<BlobShadow> out;
  for (const Instance &instance : instances) {
    if (!instance.casts_shadow) continue;
    out.push_back(detail::card_blob(
        vector3_transform(cards.meta.center, instance.transform),
        cards.meta.radius, instance.transform, ground_y, config));
  }
  return out;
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
//   m11                                  shadow flags: 1 casts, 2 receives
//   m15                                  1
//
// GLSL sees those as instanceTransform[0][3], [1][3] and [2][3]. The vertex
// shader strips them back out before it touches the matrix, which is the
// whole reason the card can billboard around the origin instead of around a
// uniform centre that only one model can own. atlas_transform() writes this
// for you; write it by hand only if you're filling an instance buffer in a
// loop that can't afford the call.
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
                                                 MatrixType transform,
                                                 bool casts_shadow = false,
                                                 bool receives_shadow = false) {
  if (cell < 0 || cell >= atlas.cell_count()) return std::nullopt;
  const Meta &m = atlas.cells[static_cast<size_t>(cell)];
  MatrixType out = matrix_multiply(
      matrix_translate(m.center.x, m.center.y, m.center.z), transform);
  out.m3 = static_cast<float>(cell);
  out.m7 = m.radius;
  out = detail::flagged(out, casts_shadow, receives_shadow);
  out.m15 = 1.f;
  return out;
}

// Ground blobs for the atlas instances whose flags say they cast. The
// matrix already carries the bake centre and radius, so this needs no
// second list of cells.
inline std::vector<BlobShadow>
blob_shadows(const Atlas &, std::span<const MatrixType> instances,
             float ground_y, const BlobShadowConfig &config = {}) {
  std::vector<BlobShadow> out;
  for (const MatrixType &m : instances) {
    if (static_cast<int>(m.m11) % 2 == 0) continue;
    out.push_back(detail::card_blob({m.m12, m.m13, m.m14}, m.m7, m, ground_y,
                                    config));
  }
  return out;
}

// The vertex-offset hook. A snippet defines
//
//   vec3 card_vertex_offset(vec3 p, float height_weight, vec3 world_center,
//                           vec3 right, vec3 up)
//
// and returns how far to move that vertex, in the model's own space. `p` is
// the vertex where the bake put it, `height_weight` runs 0 at the bottom of
// the bounding sphere to 1 at the top, and `right`/`up` are the card's own
// axes, so an offset along `right` always reads as sideways on screen. An
// atlas card is centred on the origin in that space and a plain one isn't,
// which only matters to a snippet that reads `p` absolutely. Declare your
// own uniforms in the snippet and set them before drawing, exactly as a
// lighting function does. Pass SWAY for wind, or nothing for still cards.
inline const char *SWAY = shaders::HOUSE_OF_CARDS_SWAY;

struct Sway {
  float time = 0.f;      // seconds; yours to advance, so pausing is your call
  float strength = 1.f;  // 0 is calm, or reduced motion
  float amplitude = 0.1f; // model units at the crown, so scale carries it
  float phase = 0.f;      // added to every card's own phase
};

inline void apply_sway(ShaderType shader, const Sway &sway) {
  const auto set = [&](const char *name, float value) {
    const int loc = raylib::GetShaderLocation(shader, name);
    if (loc != -1)
      raylib::SetShaderValue(shader, loc, &value, raylib::SHADER_UNIFORM_FLOAT);
  };
  set("ahSwayTime", sway.time);
  set("ahSwayStrength", sway.strength);
  set("ahSwayAmplitude", sway.amplitude);
  set("ahSwayPhase", sway.phase);
}

// Shared by every Cards; the caller unloads it with raylib::UnloadShader.
// With `lighting` (a GLSL lighting function, see DEFAULT_LIGHTING in
// models.h) cards are lit like real models drawn with load_lit_shader; call
// apply_lighting, or set the function's own uniforms, before drawing.
// Without it they are unlit, like raylib's default shader.
struct ShaderOptions {
  const char *lighting = nullptr;
  // Receive a ShadowMap. Needs lighting: there is no direct light to
  // shadow without one, so asking for this alone gets you an unlit shader
  // and a log line rather than a silently darkened albedo.
  bool shadow_map = false;
  // Edges through the multisample mask instead of an alpha test. It only
  // does anything when the target is actually multisampled and the draw
  // asks for it too (DrawOptions::alpha_to_coverage); into a single-sample
  // target the coverage is one bit wide and the edge is the alpha test's.
  bool alpha_to_coverage = false;
  bool depth_only = false; // load_shadow_caster_shader's, not a caller's
  bool atlas = false;      // load_atlas_shader's; cell and radius per instance
  const char *vertex_offset = nullptr; // SWAY, or a snippet of your own
};

inline ShaderType load_shader(ShaderOptions options) {
  const char *lighting = options.depth_only ? nullptr : options.lighting;
  if (options.shadow_map && !lighting)
    log_error("house_of_cards: shadow_map without lighting shades nothing; "
              "pass DEFAULT_LIGHTING or your own");
  const std::string defines = std::string("#version 330\n") +
                              (options.atlas ? "#define ATLAS\n" : "");
  const std::string vs = defines + detail::CARD_VS_HEAD +
                         (options.vertex_offset ? options.vertex_offset
                                                : detail::CARD_VS_NO_OFFSET) +
                         detail::CARD_VS_BODY;
  std::string fs =
      defines + (lighting ? "#define LIT\n" : "") +
      (options.depth_only ? "#define AH_CARD_DEPTH_ONLY\n" : "") +
      (options.alpha_to_coverage && !options.depth_only
           ? "#define AH_CARD_ALPHA_TO_COVERAGE\n"
           : "") +
      detail::CARD_FS_HEAD + shaders::LOD_DITHER +
      (options.shadow_map && lighting
           ? std::string("#define AH_SHADOW_MAP\n") + shaders::SHADOW_MAP
           : std::string()) +
      (lighting ? lighting : "") + detail::CARD_FS_BODY;
  ShaderType shader = graphics::load_shader_from_memory_named(
      options.atlas ? "afterhours.house_of_cards_atlas"
                    : "afterhours.house_of_cards",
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
    shader.locs[raylib::SHADER_LOC_MAP_OCCLUSION] =
        raylib::GetShaderLocation(shader, "ahShadowTex");
  }
  // A failed link falls back to raylib's default shader, which has no
  // depthTex, and every card would draw as a flat square.
  if (!graphics::is_shader_valid(shader))
    log_error("house_of_cards: card shader failed to compile");
  return shader;
}
inline ShaderType load_shader(const char *lighting = nullptr,
                              const char *vertex_offset = nullptr) {
  return load_shader(
      ShaderOptions{.lighting = lighting, .vertex_offset = vertex_offset});
}

// The caster half: the card shader's own reconstruction, writing the baked
// surface's depth instead of its colour. Draw it inside begin_shadow_map.
inline ShaderType
load_shadow_caster_shader(const char *vertex_offset = nullptr) {
  return load_shader(
      ShaderOptions{.depth_only = true, .vertex_offset = vertex_offset});
}

// A receiving card shader's uniforms, and the map on the cards' material.
inline void apply_shadow_map(Cards &cards, ShaderType shader,
                             const ShadowMap &map) {
  afterhours::apply_shadow_map(shader, map);
  cards.material.maps[raylib::MATERIAL_MAP_OCCLUSION].texture =
      map.target.depth;
}

struct DrawOptions {
  int parallax_steps = 2;
  // GL_SAMPLE_ALPHA_TO_COVERAGE for this draw, with blending off: the mask
  // is already the edge, and blending it again would square it. Previous
  // state goes back afterwards. Pair it with a shader compiled with
  // ShaderOptions::alpha_to_coverage, or the alpha it reads is the alpha
  // test's 1.0 and nothing changes.
  bool alpha_to_coverage = false;
  // Blobs receiving cards can sit in. Every draw uploads the count, empty
  // included: a shader keeps its uniforms, so a plain draw after a
  // shadowed one would otherwise inherit its blobs.
  std::span<const BlobShadow> blobs{};
  float receive_height = 4.f;
  // A LOD swap in progress (lod_chain.h). With dither Off, alpha blends the
  // whole card; with In or Out it is the swap's t, and the shader keeps only
  // this half's share of the pixels.
  float alpha = 1.f;
  LodDither dither = LodDither::Off;
};

namespace detail {
// One instanced quad draw, with the coverage state put back afterwards.
inline void draw_cards(raylib::Mesh &quad, raylib::Material &material,
                       ShaderType shader, const MatrixType *transforms,
                       int count, DrawOptions options, const char *op) {
  const auto set = [&](const char *name, const void *value, int type) {
    raylib::SetShaderValue(shader, raylib::GetShaderLocation(shader, name),
                           value, type);
  };
  // Always set, never inherited: a swap that ran last frame must not leave
  // this frame's plain cards dithered or faded, and lodAlpha defaults to 0
  // in a fresh program.
  set("lodAlpha", &options.alpha, raylib::SHADER_UNIFORM_FLOAT);
  (void)set_lod_dither(shader, options.dither);
  const int blob_count =
      std::min(static_cast<int>(options.blobs.size()), 16);
  set("ahBlobCount", &blob_count, raylib::SHADER_UNIFORM_INT);
  set("ahBlobReceiveHeight", &options.receive_height,
      raylib::SHADER_UNIFORM_FLOAT);
  for (int i = 0; i < blob_count; i++) {
    const BlobShadow &b = options.blobs[static_cast<size_t>(i)];
    const float centre[4] = {b.center.x, b.center.y, b.center.z, b.alpha};
    const float radii[2] = {b.radius_x, b.radius_z};
    set(std::format("ahBlobShadow[{}]", i).c_str(), centre,
        raylib::SHADER_UNIFORM_VEC4);
    set(std::format("ahBlobRadii[{}]", i).c_str(), radii,
        raylib::SHADER_UNIFORM_VEC2);
  }
  material.shader = shader;
  constexpr unsigned int ALPHA_TO_COVERAGE = 0x809E, BLEND = 0x0BE2;
  const bool had_coverage = glIsEnabled(ALPHA_TO_COVERAGE) != 0;
  const bool had_blend = glIsEnabled(BLEND) != 0;
  if (options.alpha_to_coverage) {
    glEnable(ALPHA_TO_COVERAGE);
    glDisable(BLEND);
  }
  record_draw(op, count);
  raylib::DrawMeshInstanced(quad, material, transforms, count);
  if (options.alpha_to_coverage) {
    if (!had_coverage) glDisable(ALPHA_TO_COVERAGE);
    if (had_blend) glEnable(BLEND);
  }
}
inline bool caster_ready(ShaderType caster, const ShadowMap &map) {
  const int vp = raylib::GetShaderLocation(caster, "ahLightVP");
  if (vp == -1) {
    log_error("house_of_cards: that shader isn't a shadow caster; use "
              "load_shadow_caster_shader() or its atlas form");
    return false;
  }
  raylib::SetShaderValueMatrix(caster, vp, map.light_vp);
  return true;
}
} // namespace detail

// The same shader reading its cell, centre and radius from the instance
// instead of from uniforms. Lighting, shadow receiving and coverage edges
// mean what they mean on load_shader(), so an atlas doesn't give those up.
inline ShaderType load_atlas_shader(ShaderOptions options) {
  options.atlas = true;
  return load_shader(options);
}
inline ShaderType load_atlas_shader(const char *lighting = nullptr,
                                    const char *vertex_offset = nullptr) {
  return load_atlas_shader(
      ShaderOptions{.lighting = lighting, .vertex_offset = vertex_offset});
}
inline ShaderType
load_atlas_shadow_caster_shader(const char *vertex_offset = nullptr) {
  return load_shader(ShaderOptions{
      .depth_only = true, .atlas = true, .vertex_offset = vertex_offset});
}
inline void apply_shadow_map(Atlas &atlas, ShaderType shader,
                             const ShadowMap &map) {
  afterhours::apply_shadow_map(shader, map);
  atlas.material.maps[raylib::MATERIAL_MAP_OCCLUSION].texture =
      map.target.depth;
}

// One instanced draw for every copy. `transforms` place the model as they
// would for draw_model_instanced. parallax_steps is how many times each view
// refines the hit with its depth; 0 treats the views as flat cards.
inline void draw_instanced(Cards &cards, ShaderType shader,
                           const MatrixType *transforms, int count,
                           const Camera3D &camera, DrawOptions options) {
  const int parallax_steps = options.parallax_steps;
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
  detail::draw_cards(cards.quad, cards.material, shader, transforms, count,
                     options, "house_of_cards");
}
inline void draw_instanced(Cards &cards, ShaderType shader,
                           const MatrixType *transforms, int count,
                           const Camera3D &camera, int parallax_steps = 2) {
  draw_instanced(cards, shader, transforms, count, camera,
                 DrawOptions{.parallax_steps = parallax_steps});
}

// The same draw for instances that carry shadow flags. Casting cards put a
// blob on the ground first, so call this after the ground and the blobs land
// under the cards; receiving cards darken inside `shadows.blobs`. A card
// that does both isn't darkened by its own blob unless you pass that blob in.
inline void draw_instanced(Cards &cards, ShaderType shader,
                           std::span<const Instance> instances,
                           const Camera3D &camera, const Shadows &shadows = {},
                           int parallax_steps = 2) {
  if (instances.empty()) return;
  for (const BlobShadow &blob :
       blob_shadows(cards, instances, shadows.ground_y, shadows.blob))
    draw_blob_shadow(blob, shadows.blob);
  std::vector<MatrixType> transforms;
  transforms.reserve(instances.size());
  for (const Instance &instance : instances)
    transforms.push_back(detail::flagged(instance.transform,
                                         instance.casts_shadow,
                                         instance.receives_shadow));
  draw_instanced(cards, shader, transforms.data(),
                 static_cast<int>(transforms.size()), camera,
                 DrawOptions{.parallax_steps = parallax_steps,
                             .blobs = shadows.blobs,
                             .receive_height = shadows.receive_height});
}

// Cards into an open shadow pass. The camera is the map's, which is the
// whole point: the quad turns to face the light and the baked views nearest
// the light are the ones that answer. Fewer parallax steps is a fair trade
// here if the map is small, since nobody sees this surface directly.
inline void draw_shadow_casters(Cards &cards, ShaderType caster,
                                const MatrixType *transforms, int count,
                                const ShadowMap &map,
                                int parallax_steps = 2) {
  if (!map.valid() || count <= 0 || !detail::caster_ready(caster, map))
    return;
  draw_instanced(cards, caster, transforms, count, map.camera, parallax_steps);
}

// Only the instances whose flag says they cast. The transform-array form
// above draws everything it's handed, because that caller already chose.
inline void draw_shadow_casters(Cards &cards, ShaderType caster,
                                std::span<const Instance> instances,
                                const ShadowMap &map,
                                int parallax_steps = 2) {
  std::vector<MatrixType> casters;
  for (const Instance &instance : instances)
    if (instance.casts_shadow) casters.push_back(instance.transform);
  draw_shadow_casters(cards, caster, casters.data(),
                      static_cast<int>(casters.size()), map, parallax_steps);
}

// Every model in the atlas, in one instanced call. `instances` are what
// atlas_transform() returned, in any mix of cells, so a street of forty
// different buildings costs the call one building used to. raylib only,
// like the rest of this plugin, and the instance buffer is still raylib's:
// DrawMeshInstanced creates and frees one per call, which is now once a
// frame rather than once a model.
inline void draw_atlas(Atlas &atlas, ShaderType shader,
                       const MatrixType *instances, int count,
                       const Camera3D &camera, DrawOptions options) {
  if (count <= 0 || atlas.cell_count() == 0) return;
  const int parallax_steps = options.parallax_steps;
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
  detail::draw_cards(atlas.quad, atlas.material, shader, instances, count,
                     options, "house_of_cards_atlas");
}
inline void draw_atlas(Atlas &atlas, ShaderType shader,
                       const MatrixType *instances, int count,
                       const Camera3D &camera, int parallax_steps = 2) {
  draw_atlas(atlas, shader, instances, count, camera,
             DrawOptions{.parallax_steps = parallax_steps});
}

// The whole atlas into an open shadow pass, in the one call it costs to
// draw it lit.
inline void draw_atlas_shadow_casters(Atlas &atlas, ShaderType caster,
                                      const MatrixType *instances, int count,
                                      const ShadowMap &map,
                                      int parallax_steps = 2) {
  if (!map.valid() || count <= 0 || !detail::caster_ready(caster, map))
    return;
  draw_atlas(atlas, caster, instances, count, map.camera, parallax_steps);
}

// Atlas blobs on the ground first, then the atlas, with receivers
// darkening inside `shadows.blobs`.
inline void draw_atlas(Atlas &atlas, ShaderType shader,
                       std::span<const MatrixType> instances,
                       const Camera3D &camera, const Shadows &shadows,
                       int parallax_steps = 2) {
  if (instances.empty()) return;
  for (const BlobShadow &blob :
       blob_shadows(atlas, instances, shadows.ground_y, shadows.blob))
    draw_blob_shadow(blob, shadows.blob);
  draw_atlas(atlas, shader, instances.data(),
             static_cast<int>(instances.size()), camera,
             DrawOptions{.parallax_steps = parallax_steps,
                         .blobs = shadows.blobs,
                         .receive_height = shadows.receive_height});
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

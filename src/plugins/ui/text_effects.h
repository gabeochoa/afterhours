#pragma once

// The one draw behind TextEffects, shared by RenderImm and RenderBatched.
//
// A line with an effect is rasterised once into an alpha mask, straight from
// the glyphs the backend would have drawn: raylib's glyph images, or the
// quads fontstash hands back from its atlas. Every layer comes from that one
// mask. The shadow blurs it with a separable Gaussian, the gradient colours
// it per pixel, the chromatic pair tints it twice, and the squeeze is the
// width of the quad they all land in. Doing it this way rather than with a
// shader per backend is what keeps the two looking the same, and it's the
// same trick text_stroke.h already uses for outlines.
//
// Lines are cached, because rasterising and blurring display type every
// frame would cost more than the rest of the UI. Tints and offsets aren't
// part of a cached texture, so a hover colour or a moving shadow doesn't
// rebuild anything.
//
// The recording backends have no glyphs and no GPU, so they don't pretend.
// They record one call per layer with the measured box that layer paints,
// and docs/text-effects.md says plainly that no blur happened.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../../capture.h"
#include "../../drawing_helpers.h"
#include "../../warn_once.h"
#include "text_stroke.h"
#include "theme.h"

namespace afterhours::ui::text_effect {

// Separable Gaussian over alpha, padded by `pad` pixels on every side.
// Outside the source is transparent, so a glyph at the edge fades out
// instead of smearing its edge pixel across the padding.
inline std::vector<unsigned char>
blur_alpha(const std::vector<unsigned char> &alpha, int width, int height,
           float sigma_px, int pad) {
  if (width <= 0 || height <= 0 || pad < 0 ||
      alpha.size() != static_cast<size_t>(width) * height)
    return {};
  const int out_w = width + 2 * pad;
  const int out_h = height + 2 * pad;
  if (!(sigma_px > 0.f) || !std::isfinite(sigma_px)) {
    std::vector<unsigned char> out(static_cast<size_t>(out_w) * out_h, 0);
    for (int y = 0; y < height; ++y)
      std::copy_n(alpha.data() + static_cast<size_t>(y) * width, width,
                  out.data() + static_cast<size_t>(y + pad) * out_w + pad);
    return out;
  }
  // Three box blurs, which is a Gaussian to within a percent and costs the
  // same at every sigma. The direct kernel this replaced was O(sigma) a
  // pixel: 450ms for one 800x160 line at sigma 20 in an unoptimized build,
  // which is exactly what dragging a blur slider felt like.
  std::vector<float> buf(static_cast<size_t>(out_w) * out_h, 0.f);
  for (int y = 0; y < height; ++y)
    for (int x = 0; x < width; ++x)
      buf[static_cast<size_t>(y + pad) * out_w + x + pad] =
          alpha[static_cast<size_t>(y) * width + x];
  // Box widths whose three passes land on this sigma (Kovesi's sizes).
  const float ideal = std::sqrt(12.f * sigma_px * sigma_px / 3.f + 1.f);
  int low = std::max(1, static_cast<int>(ideal));
  if (low % 2 == 0) low--;
  const int high = low + 2;
  const int lows = std::clamp(
      static_cast<int>(std::lround(
          (12.f * sigma_px * sigma_px - 3.f * low * low - 12.f * low - 3.f) /
          (-4.f * low - 4.f))),
      0, 3);
  std::vector<float> tmp(buf.size());
  const auto pass = [&](bool horizontal, int radius) {
    const int main_len = horizontal ? out_w : out_h;
    const int other = horizontal ? out_h : out_w;
    const float inv = 1.f / static_cast<float>(2 * radius + 1);
    for (int o = 0; o < other; ++o) {
      const auto at = [&](int i) -> float & {
        return horizontal ? buf[static_cast<size_t>(o) * out_w + i]
                          : buf[static_cast<size_t>(i) * out_w + o];
      };
      const auto put = [&](int i, float v) {
        (horizontal ? tmp[static_cast<size_t>(o) * out_w + i]
                    : tmp[static_cast<size_t>(i) * out_w + o]) = v;
      };
      float sum = 0.f;
      for (int i = -radius; i <= radius; ++i)
        if (i >= 0 && i < main_len) sum += at(i);
      for (int i = 0; i < main_len; ++i) {
        put(i, sum * inv);
        if (i - radius >= 0) sum -= at(i - radius);
        if (i + radius + 1 < main_len) sum += at(i + radius + 1);
      }
    }
    buf.swap(tmp);
  };
  for (int i = 0; i < 3; ++i) {
    const int radius = ((i < lows ? low : high) - 1) / 2;
    if (radius > 0) {
      pass(true, radius);
      pass(false, radius);
    }
  }
  std::vector<unsigned char> out(buf.size());
  for (size_t i = 0; i < buf.size(); ++i)
    out[i] = static_cast<unsigned char>(
        std::clamp(std::lround(buf[i]), 0L, 255L));
  return out;
}

namespace detail {

inline void record_layer(const char *op, RectangleType rect, Color color,
                         const std::string &text) {
  capture::record(op, rect, color, text.c_str());
#ifdef AFTER_HOURS_USE_PSX
  psx::budget::add_primitives(text.size());
#endif
}

// What a layer paints, from the measured box alone. The recording backends
// have no ink to bound, and a caller asserting on placement wants the box
// measurement promised rather than a glyph box nobody measured.
struct LineBox {
  Vector2Type position;
  float advance = 0.f;
  float line_height = 0.f;
  float scale_x = 1.f;

  RectangleType rect(float pad_x = 0.f, float pad_y = 0.f, float dx = 0.f,
                     float dy = 0.f) const {
    return RectangleType{position.x + dx - pad_x * scale_x,
                         position.y + dy - pad_y,
                         (advance + 2.f * pad_x) * scale_x,
                         line_height + 2.f * pad_y};
  }
};

inline int record_effect_layers(const LineBox &box, const std::string &text,
                                Color color,
                                const std::optional<TextStroke> &stroke,
                                const TextEffects &effects) {
  int layers = 0;
  if (effects.has_shadow()) {
    const TextShadow &s = *effects.shadow;
    const float spread = 3.f * s.blur_sigma();
    record_layer(s.blur_sigma() > 0.f ? "text_shadow_blur" : "text_shadow",
                 box.rect(spread, spread, s.offset_x, s.offset_y), s.color,
                 text);
    ++layers;
  }
  if (effects.has_chromatic()) {
    const TextChromatic &c = *effects.chromatic;
    record_layer("text_chromatic", box.rect(0.f, 0.f, -c.offset_x, -c.offset_y),
                 c.first, text);
    record_layer("text_chromatic", box.rect(0.f, 0.f, c.offset_x, c.offset_y),
                 c.second, text);
    layers += 2;
  }
  if (stroke.has_value() && stroke->has_stroke()) {
    record_layer("text_stroke",
                 box.rect(stroke->thickness, stroke->thickness),
                 stroke->color, text);
    ++layers;
  }
  if (effects.has_gradient())
    record_layer(effects.gradient->horizontal ? "text_gradient_h"
                                               : "text_gradient_v",
                 box.rect(), effects.gradient->from, text);
  else
    record_layer("text", box.rect(), color, text);
  return layers + 1;
}

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)

// One glyph's alpha and the logical rect the backend would draw it in,
// relative to the line's draw origin.
struct Placement {
  std::vector<unsigned char> alpha;
  int width = 0;
  int height = 0;
  float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
};

// What makes two rasters of the same line the same raster, without
// collecting any glyphs to find out.
struct FontIdentity {
  const void *a = nullptr;
  std::uint64_t b = 0;
  std::uint64_t c = 0;
  float raster_scale = 1.f;
  bool operator==(const FontIdentity &) const = default;
};

struct Collected {
  std::vector<Placement> glyphs;
  FontIdentity id;
};

#ifdef AFTER_HOURS_USE_RAYLIB
inline std::optional<FontIdentity> identity_for(Font font) {
  if (!font.glyphs || !font.recs || font.glyphCount <= 0 || font.baseSize <= 0)
    return std::nullopt;
  // A fallback face loaded later can change what this line draws.
  return FontIdentity{font.glyphs, font_key(font),
                      glyph_warn_generation() * 1315423911ull +
                          fallback_faces().size(),
                      font_display_scale()};
}

inline std::optional<Collected> collect_glyphs(Font font,
                                               const std::string &text,
                                               float size, float spacing) {
  const auto id = identity_for(font);
  if (!id)
    return std::nullopt;
  Collected out;
  out.id = *id;
  warn_on_missing_glyphs(font, text.c_str());
  std::string shown;
  const char *visible = drawable_text(font, text.c_str(), shown);
  std::vector<FaceRun> runs = fallback_runs(font, visible);
  if (runs.empty())
    runs.push_back(FaceRun{font, visible});

  // Replicates DrawTextEx per run, including where draw_text_ex starts the
  // next face, so an effected line sits exactly where a plain one would.
  float run_x = 0.f;
  for (const FaceRun &run : runs) {
    const Font face = run.face;
    if (!face.glyphs || !face.recs || face.glyphCount <= 0 ||
        face.baseSize <= 0)
      return std::nullopt;
    const float scale = size / static_cast<float>(face.baseSize);
    float x = run_x;
    for (size_t i = 0; i < run.text.size();) {
      int consumed = 0;
      const int codepoint =
          raylib::GetCodepointNext(run.text.c_str() + i, &consumed);
      i += static_cast<size_t>(std::max(1, consumed));
      if (codepoint == '\n' || codepoint == '\r')
        continue;
      const int index = raylib::GetGlyphIndex(face, codepoint);
      if (index < 0 || index >= face.glyphCount)
        return std::nullopt;
      const auto &glyph = face.glyphs[index];
      const auto &rec = face.recs[index];
      if (codepoint != ' ') {
        if (!glyph.image.data || glyph.image.width <= 0 ||
            glyph.image.height <= 0)
          return std::nullopt;
        Placement p;
        p.width = glyph.image.width;
        p.height = glyph.image.height;
        p.alpha.assign(static_cast<size_t>(p.width) * p.height, 0);
        auto *colors = raylib::LoadImageColors(glyph.image);
        if (!colors)
          return std::nullopt;
        for (int px = 0; px < p.width * p.height; ++px)
          p.alpha[static_cast<size_t>(px)] =
              glyph.image.format == raylib::PIXELFORMAT_UNCOMPRESSED_GRAYSCALE
                  ? colors[px].r
                  : colors[px].a;
        raylib::UnloadImageColors(colors);
        p.x = x + glyph.offsetX * scale;
        p.y = glyph.offsetY * scale;
        p.w = rec.width * scale;
        p.h = rec.height * scale;
        if (p.w > 0.f && p.h > 0.f)
          out.glyphs.push_back(std::move(p));
      }
      x += (glyph.advanceX == 0 ? rec.width
                                : static_cast<float>(glyph.advanceX)) *
               scale +
           spacing;
    }
    run_x += (font_is_usable(face)
                  ? raylib::MeasureTextEx(face, run.text.c_str(), size, spacing)
                  : measure_text_from_advances(face, run.text.c_str(), size,
                                               spacing))
                 .x +
             spacing;
  }
  return out;
}
#else
inline std::optional<FontIdentity> identity_for(Font font) {
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  const int fid =
      font.id != FONS_INVALID ? font.id : graphics::metal_detail::g_active_font;
  if (!ctx || fid == FONS_INVALID)
    return std::nullopt;
  // The same DPI the plain draw rasterises at, so an effected line is as
  // crisp as the text around it.
  const float dpi = graphics::metal_detail::dpi_scale();
  const float used = dpi > 1.01f ? dpi : 1.f;
  return FontIdentity{ctx, static_cast<std::uint64_t>(fid + 1),
                      static_cast<std::uint64_t>(used * 1024.f), used};
}

inline std::optional<Collected> collect_glyphs(Font font,
                                               const std::string &text,
                                               float size, float spacing) {
  const auto id = identity_for(font);
  if (!id)
    return std::nullopt;
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  const int fid =
      font.id != FONS_INVALID ? font.id : graphics::metal_detail::g_active_font;
  const float used = id->raster_scale;
  Collected out;
  out.id = *id;
  std::string shown;
  const char *visible = drawable_text(fid, text.c_str(), shown);
  fonsPushState(ctx);
  fonsSetFont(ctx, fid);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  fonsSetSize(ctx, size * used);
  fonsSetSpacing(ctx, (spacing - 1.f) * used);
  fonsSetBlur(ctx, 0.f);
  FONStextIter iter{};
  const bool started = fonsTextIterInit(ctx, &iter, 0, 0, visible, nullptr);
  FONSquad quad{};
  bool complete = started;
  while (complete && fonsTextIterNext(ctx, &iter, &quad)) {
    if (iter.prevGlyphIndex < 0)
      continue; // nothing drew for this codepoint, as in the plain path
    int atlas_w = 0, atlas_h = 0;
    const auto *atlas = fonsGetTextureData(ctx, &atlas_w, &atlas_h);
    const int sx = static_cast<int>(std::lround(quad.s0 * atlas_w));
    const int sy = static_cast<int>(std::lround(quad.t0 * atlas_h));
    const int w = static_cast<int>(std::lround(quad.x1 - quad.x0));
    const int h = static_cast<int>(std::lround(quad.y1 - quad.y0));
    if (!atlas || w <= 0 || h <= 0)
      continue;
    if (sx < 0 || sy < 0 || sx + w > atlas_w || sy + h > atlas_h) {
      complete = false;
      break;
    }
    Placement p;
    p.width = w;
    p.height = h;
    p.alpha.resize(static_cast<size_t>(w) * h);
    for (int y = 0; y < h; ++y)
      std::copy_n(atlas + static_cast<size_t>(sy + y) * atlas_w + sx, w,
                  p.alpha.data() + static_cast<size_t>(y) * w);
    p.x = quad.x0 / used;
    p.y = quad.y0 / used;
    p.w = (quad.x1 - quad.x0) / used;
    p.h = (quad.y1 - quad.y0) / used;
    out.glyphs.push_back(std::move(p));
  }
  fonsPopState(ctx);
  if (!complete)
    return std::nullopt;
  return out;
}
#endif

// The line's alpha, covering the measured box and any ink past it. The
// measured box is in there on purpose: it makes the gradient's stops and
// the quad's placement answers about measurement, not about which letters
// happen to have ascenders.
struct Raster {
  std::vector<unsigned char> alpha;
  int width = 0;
  int height = 0;
  float scale = 1.f; // texture pixels per logical pixel
  float left = 0.f;  // logical, relative to the draw origin
  float top = 0.f;
  float advance = 0.f;
  float line_height = 0.f;
};

inline float sample_alpha(const Placement &p, float u, float v) {
  const float fx = std::clamp(u * p.width - 0.5f, 0.f, p.width - 1.f);
  const float fy = std::clamp(v * p.height - 0.5f, 0.f, p.height - 1.f);
  const int x0 = static_cast<int>(fx), y0 = static_cast<int>(fy);
  const int x1 = std::min(x0 + 1, p.width - 1);
  const int y1 = std::min(y0 + 1, p.height - 1);
  const float tx = fx - x0, ty = fy - y0;
  const auto at = [&](int x, int y) {
    return static_cast<float>(p.alpha[static_cast<size_t>(y) * p.width + x]);
  };
  return (at(x0, y0) * (1 - tx) + at(x1, y0) * tx) * (1 - ty) +
         (at(x0, y1) * (1 - tx) + at(x1, y1) * tx) * ty;
}

inline std::optional<Raster> rasterise(const Collected &collected,
                                       float advance, float line_height) {
  if (!(advance > 0.f) || !(line_height > 0.f))
    return std::nullopt;
  float left = 0.f, top = 0.f, right = advance, bottom = line_height;
  for (const Placement &p : collected.glyphs) {
    left = std::min(left, p.x);
    top = std::min(top, p.y);
    right = std::max(right, p.x + p.w);
    bottom = std::max(bottom, p.y + p.h);
  }
  const float logical_w = right - left, logical_h = bottom - top;
  if (!(logical_w > 0.f) || !(logical_h > 0.f) || !std::isfinite(logical_w) ||
      !std::isfinite(logical_h))
    return std::nullopt;
  // A very long line gets a coarser raster rather than no effect. Display
  // type is nowhere near either cap; a pasted paragraph might be.
  float scale = std::max(1.f, collected.id.raster_scale);
  scale = std::min(scale, 8192.f / std::max(logical_w, logical_h));
  scale = std::min(scale,
                   std::sqrt(4.f * 1024 * 1024 / (logical_w * logical_h)));
  if (!(scale > 0.f))
    return std::nullopt;
  Raster out;
  out.scale = scale;
  out.left = std::floor(left * scale) / scale;
  out.top = std::floor(top * scale) / scale;
  out.width = std::max(1, static_cast<int>(std::ceil((right - out.left) * scale)));
  out.height =
      std::max(1, static_cast<int>(std::ceil((bottom - out.top) * scale)));
  out.advance = advance;
  out.line_height = line_height;
  out.alpha.assign(static_cast<size_t>(out.width) * out.height, 0);
  for (const Placement &p : collected.glyphs) {
    const int x0 = std::max(
        0, static_cast<int>(std::floor((p.x - out.left) * scale)));
    const int y0 =
        std::max(0, static_cast<int>(std::floor((p.y - out.top) * scale)));
    const int x1 = std::min(
        out.width, static_cast<int>(std::ceil((p.x + p.w - out.left) * scale)));
    const int y1 = std::min(
        out.height,
        static_cast<int>(std::ceil((p.y + p.h - out.top) * scale)));
    for (int y = y0; y < y1; ++y)
      for (int x = x0; x < x1; ++x) {
        const float lx = out.left + (x + 0.5f) / scale;
        const float ly = out.top + (y + 0.5f) / scale;
        const float u = (lx - p.x) / p.w, v = (ly - p.y) / p.h;
        if (u < 0.f || u > 1.f || v < 0.f || v > 1.f)
          continue;
        // Alpha over, which is what the GPU would do with overlapping
        // glyphs in one colour.
        auto &dst = out.alpha[static_cast<size_t>(y) * out.width + x];
        const float src = sample_alpha(p, u, v) / 255.f;
        dst = static_cast<unsigned char>(
            std::lround(255.f * (1.f - (1.f - dst / 255.f) * (1.f - src))));
      }
  }
  return out;
}

// One uploaded layer and where it paints, in logical pixels relative to the
// line's origin.
struct Layer {
  TextureType texture{};
  float left = 0.f, top = 0.f, width = 0.f, height = 0.f;
  size_t bytes = 0;
  bool valid() const {
#ifdef AFTER_HOURS_USE_RAYLIB
    return texture.id != 0;
#else
    return texture.img_id != 0;
#endif
  }
};

inline std::optional<Layer> upload(const std::vector<unsigned char> &rgba,
                                   int width, int height, float left,
                                   float top, float scale) {
  if (width <= 0 || height <= 0 ||
      rgba.size() != static_cast<size_t>(width) * height * 4)
    return std::nullopt;
  if (!text_raster::detail::claim(1))
    return std::nullopt;
  Layer out;
  out.left = left;
  out.top = top;
  out.width = width / scale;
  out.height = height / scale;
  out.bytes = rgba.size();
#ifdef AFTER_HOURS_USE_RAYLIB
  raylib::Image image{};
  image.data = const_cast<unsigned char *>(rgba.data());
  image.width = width;
  image.height = height;
  image.mipmaps = 1;
  image.format = raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8;
  out.texture = raylib::LoadTextureFromImage(image);
  if (out.texture.id != 0)
    raylib::SetTextureFilter(out.texture, raylib::TEXTURE_FILTER_BILINEAR);
#else
  out.texture =
      metal_texture_detail::load_texture_from_pixels(rgba.data(), width, height);
#endif
  if (!out.valid()) {
    text_raster::detail::release(1);
    return std::nullopt;
  }
  return out;
}

inline std::vector<unsigned char>
white_rgba(const std::vector<unsigned char> &alpha) {
  std::vector<unsigned char> rgba(alpha.size() * 4, 255);
  for (size_t i = 0; i < alpha.size(); ++i)
    rgba[i * 4 + 3] = alpha[i];
  return rgba;
}

struct Entry {
  FontIdentity id;
  std::string text;
  float size = 0.f;
  float spacing = 0.f;
  Raster raster;
  std::optional<Layer> mask;
  std::optional<Layer> blurred;
  float blurred_sigma = -1.f;
  std::optional<Layer> gradient;
  std::optional<TextGradient> gradient_of;
  std::optional<Layer> outlined;
  float outlined_thickness = -1.f;

  size_t bytes() const {
    size_t out = raster.alpha.size();
    for (const auto *layer : {&mask, &blurred, &gradient, &outlined})
      if (*layer)
        out += (*layer)->bytes;
    return out;
  }
};

inline std::deque<std::unique_ptr<Entry>> &cache() {
  static std::deque<std::unique_ptr<Entry>> entries;
  return entries;
}

// Textures let go of mid-frame. Something may still be queued against them,
// so they wait for the next render pass rather than dying under a draw.
inline std::vector<TextureType> &retired() {
  static std::vector<TextureType> textures;
  return textures;
}

inline void retire(std::optional<Layer> &layer) {
  if (layer && layer->valid()) {
    retired().push_back(layer->texture);
    text_raster::detail::retire_one();
  }
  layer.reset();
}

inline void release_retired() {
  for (TextureType &texture : retired())
    unload_texture(texture);
  text_raster::detail::release_retired(retired().size());
  retired().clear();
}

inline void trim_cache() {
  auto &entries = cache();
  size_t bytes = 0;
  for (const auto &e : entries)
    bytes += e->bytes();
  while (entries.size() > 1 &&
         (entries.size() > 64 || bytes > 32 * 1024 * 1024)) {
    bytes -= entries.front()->bytes();
    retire(entries.front()->mask);
    retire(entries.front()->blurred);
    retire(entries.front()->gradient);
    retire(entries.front()->outlined);
    entries.pop_front();
  }
}

inline Entry *find_entry(Font font, const std::string &text, float size,
                         float spacing) {
  const auto id = identity_for(font);
  if (!id)
    return nullptr;
  auto &entries = cache();
  for (size_t i = 0; i < entries.size(); ++i) {
    Entry &e = *entries[i];
    if (!(e.id == *id) || e.text != text || e.size != size ||
        e.spacing != spacing)
      continue;
    auto found = std::move(entries[i]);
    entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(i));
    entries.push_back(std::move(found));
    return entries.back().get();
  }
  return nullptr;
}

inline Entry *entry_for(Font font, const std::string &text, float size,
                        float spacing, float advance, float line_height) {
  if (Entry *found = find_entry(font, text, size, spacing))
    return found;
  const auto id = identity_for(font);
  if (!id)
    return nullptr;
  auto &entries = cache();
  const auto collected = collect_glyphs(font, text, size, spacing);
  if (!collected)
    return nullptr;
  auto raster = rasterise(*collected, advance, line_height);
  if (!raster)
    return nullptr;
  auto entry = std::make_unique<Entry>();
  entry->id = *id;
  entry->text = text;
  entry->size = size;
  entry->spacing = spacing;
  entry->raster = std::move(*raster);
  entries.push_back(std::move(entry));
  trim_cache();
  return entries.back().get();
}

inline const Layer *mask_layer(Entry &e) {
  if (!e.mask)
    e.mask = upload(white_rgba(e.raster.alpha), e.raster.width,
                    e.raster.height, e.raster.left, e.raster.top,
                    e.raster.scale);
  return e.mask ? &*e.mask : nullptr;
}

inline const Layer *blurred_layer(Entry &e, float sigma) {
  if (e.blurred && e.blurred_sigma == sigma)
    return &*e.blurred;
  retire(e.blurred);
  // A blur has no detail above its own sigma, so it doesn't need the
  // raster's resolution. Blurring a quarter-size mask and letting the GPU
  // stretch it back is the difference between a slider that tracks the
  // pointer and one that stalls on every stop.
  const int factor = std::clamp(static_cast<int>(sigma * e.raster.scale / 3.f), 1, 8);
  const int w = std::max(1, (e.raster.width + factor - 1) / factor);
  const int h = std::max(1, (e.raster.height + factor - 1) / factor);
  std::vector<unsigned char> small(static_cast<size_t>(w) * h, 0);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      int sum = 0, n = 0;
      for (int dy = 0; dy < factor && y * factor + dy < e.raster.height; ++dy)
        for (int dx = 0; dx < factor && x * factor + dx < e.raster.width; ++dx) {
          sum += e.raster.alpha[static_cast<size_t>(y * factor + dy) * e.raster.width + x * factor + dx];
          n++;
        }
      small[static_cast<size_t>(y) * w + x] = static_cast<unsigned char>(n ? sum / n : 0);
    }
  const float sigma_px = sigma * e.raster.scale / static_cast<float>(factor);
  const int pad = std::max(1, static_cast<int>(std::ceil(3.f * sigma_px)));
  const auto alpha = blur_alpha(small, w, h, sigma_px, pad);
  if (alpha.empty())
    return nullptr;
  const float scale = e.raster.scale / static_cast<float>(factor);
  e.blurred = upload(white_rgba(alpha), w + 2 * pad, h + 2 * pad,
                     e.raster.left - pad / scale, e.raster.top - pad / scale,
                     scale);
  e.blurred_sigma = sigma;
  return e.blurred ? &*e.blurred : nullptr;
}

inline const Layer *outlined_layer(Entry &e, float thickness) {
  if (e.outlined && e.outlined_thickness == thickness)
    return &*e.outlined;
  retire(e.outlined);
  const float radius = std::clamp(thickness, 0.f, 64.f) * e.raster.scale;
  const int pad = static_cast<int>(std::ceil(radius)) + 2;
  const int w = e.raster.width + 2 * pad, h = e.raster.height + 2 * pad;
  std::vector<unsigned char> padded(static_cast<size_t>(w) * h, 0);
  for (int y = 0; y < e.raster.height; ++y)
    std::copy_n(e.raster.alpha.data() + static_cast<size_t>(y) * e.raster.width,
                e.raster.width, padded.data() + static_cast<size_t>(y + pad) * w + pad);
  const auto alpha = text_stroke::dilate_alpha(padded, w, h, radius);
  if (alpha.empty())
    return nullptr;
  e.outlined = upload(white_rgba(alpha), w, h,
                      e.raster.left - pad / e.raster.scale,
                      e.raster.top - pad / e.raster.scale, e.raster.scale);
  e.outlined_thickness = thickness;
  return e.outlined ? &*e.outlined : nullptr;
}

inline bool same_gradient(const TextGradient &a, const TextGradient &b) {
  const auto same = [](Color x, Color y) {
    return x.r == y.r && x.g == y.g && x.b == y.b && x.a == y.a;
  };
  return a.horizontal == b.horizontal && same(a.from, b.from) &&
         same(a.to, b.to);
}

inline const Layer *gradient_layer(Entry &e, const TextGradient &gradient) {
  if (e.gradient && e.gradient_of && same_gradient(*e.gradient_of, gradient))
    return &*e.gradient;
  retire(e.gradient);
  const Raster &r = e.raster;
  std::vector<unsigned char> rgba(r.alpha.size() * 4, 0);
  for (int y = 0; y < r.height; ++y)
    for (int x = 0; x < r.width; ++x) {
      const size_t i = static_cast<size_t>(y) * r.width + x;
      if (r.alpha[i] == 0)
        continue;
      // Logical position inside the measured box, clamped by at(), so ink
      // hanging past the advance keeps the end colour instead of wrapping.
      const float t = gradient.horizontal
                          ? (r.left + (x + 0.5f) / r.scale) / r.advance
                          : (r.top + (y + 0.5f) / r.scale) / r.line_height;
      const Color c = gradient.at(t);
      rgba[i * 4] = c.r;
      rgba[i * 4 + 1] = c.g;
      rgba[i * 4 + 2] = c.b;
      rgba[i * 4 + 3] = static_cast<unsigned char>(
          std::lround(r.alpha[i] * c.a / 255.f));
    }
  e.gradient = upload(rgba, r.width, r.height, r.left, r.top, r.scale);
  e.gradient_of = gradient;
  return e.gradient ? &*e.gradient : nullptr;
}

inline void draw_layer(const Layer &layer, const LineBox &box, float dx,
                       float dy, Color tint, float rotation, float center_x,
                       float center_y) {
  const RectangleType dest{box.position.x + dx + layer.left * box.scale_x,
                           box.position.y + dy + layer.top,
                           layer.width * box.scale_x, layer.height};
  const RectangleType src{0.f, 0.f, static_cast<float>(layer.texture.width),
                          static_cast<float>(layer.texture.height)};
#ifdef AFTER_HOURS_USE_RAYLIB
  if (std::abs(rotation) >= 0.001f) {
    // Raylib rotates text through the draw itself, so the layers do too.
    draw_texture_pro(layer.texture, src,
                     RectangleType{center_x, center_y, dest.width, dest.height},
                     Vector2Type{center_x - dest.x, center_y - dest.y},
                     rotation, tint, raylib::TEXTURE_FILTER_BILINEAR);
    return;
  }
  draw_texture_pro(layer.texture, src, dest, Vector2Type{0.f, 0.f}, 0.f, tint,
                   raylib::TEXTURE_FILTER_BILINEAR);
#else
  // Sokol's plain text ignores the rotation argument and takes the matrix
  // the immediate renderer pushed instead. Matching that is the point:
  // applying it here as well would turn an effected label twice.
  (void)rotation;
  (void)center_x;
  (void)center_y;
  draw_texture_pro(layer.texture, src, dest, Vector2Type{0.f, 0.f}, 0.f, tint);
#endif
}

struct RasterResult {
  std::optional<int> layers;
  bool allowance_refused = false;
};

// Handles this line would have to claim: every layer it needs that its
// entry does not already hold at the right settings. A replacement
// counts, because the old layer is retired, not freed, until next pass.
inline size_t missing_handles(const Entry *e,
                              const std::optional<TextStroke> &stroke,
                              const TextEffects &effects) {
  size_t missing = 0;
  if (!e || !e->mask)
    missing++;
  if (effects.has_shadow() && effects.shadow->blur_sigma() > 0.f &&
      (!e || !e->blurred ||
       e->blurred_sigma != effects.shadow->blur_sigma()))
    missing++;
  if (stroke.has_value() && stroke->has_stroke() &&
      (!e || !e->outlined || e->outlined_thickness != stroke->thickness))
    missing++;
  if (effects.has_gradient() &&
      (!e || !e->gradient || !e->gradient_of ||
       !same_gradient(*e->gradient_of, *effects.gradient)))
    missing++;
  return missing;
}

inline RasterResult
draw_raster_layers(Font font, const LineBox &box, const std::string &text,
                   float size, float spacing, Color color,
                   const std::optional<TextStroke> &stroke,
                   const TextEffects &effects, float rotation,
                   float center_x, float center_y) {
  // Asked before rasterising anything: a line past the allowance must
  // cost a lookup, not a blur it then throws away every frame.
  Entry *e = find_entry(font, text, size, spacing);
  const size_t missing = missing_handles(e, stroke, effects);
  if (!text_raster::detail::can_claim(missing)) {
    text_raster::detail::note_refused(missing);
    return {std::nullopt, true};
  }
  if (!e)
    e = entry_for(font, text, size, spacing, box.advance, box.line_height);
  if (!e)
    return {};
  // Build everything before painting any of it, so a failed upload falls
  // back to plain copies instead of leaving half an effect on screen.
  const Layer *mask = mask_layer(*e);
  const Layer *shadow_layer = nullptr;
  const Layer *outline = nullptr;
  const Layer *fill = mask;
  if (!mask)
    return {};
  if (effects.has_shadow()) {
    shadow_layer = effects.shadow->blur_sigma() > 0.f
                       ? blurred_layer(*e, effects.shadow->blur_sigma())
                       : mask;
    if (!shadow_layer)
      return {};
  }
  if (stroke.has_value() && stroke->has_stroke()) {
    outline = outlined_layer(*e, stroke->thickness);
    if (!outline)
      return {};
  }
  if (effects.has_gradient()) {
    fill = gradient_layer(*e, *effects.gradient);
    if (!fill)
      return {};
  }
  int layers = record_effect_layers(box, text, color, stroke, effects);
  if (shadow_layer)
    draw_layer(*shadow_layer, box, effects.shadow->offset_x,
               effects.shadow->offset_y, effects.shadow->color, rotation,
               center_x, center_y);
  if (effects.has_chromatic()) {
    const TextChromatic &c = *effects.chromatic;
    draw_layer(*mask, box, -c.offset_x, -c.offset_y, c.first, rotation,
               center_x, center_y);
    draw_layer(*mask, box, c.offset_x, c.offset_y, c.second, rotation,
               center_x, center_y);
  }
  if (outline)
    draw_layer(*outline, box, 0.f, 0.f, stroke->color, rotation, center_x,
               center_y);
  draw_layer(*fill, box, 0.f, 0.f,
             effects.has_gradient() ? Color{255, 255, 255, 255} : color,
             rotation, center_x, center_y);
  trim_cache(); // the layers just built count against the budget too
  return {layers, false};
}

#endif // raylib or sokol

// Plain copies, in layer order. This is the ordinary path when nothing
// needs a raster, and the honest fallback when a face has no glyph images
// to rasterise: the label still appears, unsqueezed and unblurred, rather
// than vanishing because a decoration couldn't be built.
inline int draw_plain_layers(Font font, Vector2Type position,
                             const std::string &text, float size,
                             float spacing, Color color,
                             const std::optional<TextStroke> &stroke,
                             const TextEffects &effects, float rotation,
                             float center_x, float center_y) {
  int layers = 0;
  const auto copy = [&](float dx, float dy, Color tint) {
    draw_text_ex(font, text.c_str(), {position.x + dx, position.y + dy}, size,
                 spacing, tint, rotation, center_x, center_y);
    ++layers;
  };
  if (effects.has_shadow())
    copy(effects.shadow->offset_x, effects.shadow->offset_y,
         effects.shadow->color);
  if (effects.has_chromatic()) {
    copy(-effects.chromatic->offset_x, -effects.chromatic->offset_y,
         effects.chromatic->first);
    copy(effects.chromatic->offset_x, effects.chromatic->offset_y,
         effects.chromatic->second);
  }
  if (stroke.has_value() && stroke->has_stroke()) {
    text_stroke::draw(font, text, position, size, spacing, stroke->thickness,
                      stroke->color, rotation, center_x, center_y);
    ++layers;
  }
  copy(0.f, 0.f, effects.has_gradient() ? effects.gradient->at(0.5f) : color);
  return layers;
}

} // namespace detail

// Retired textures go away here, at the start of a render pass.
inline void begin_frame() {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  detail::release_retired();
  // Both renderers already call this, and the stroke cache's own
  // begin_frame had no caller in the tree: every stroked line a process
  // ever evicted kept its handles for the life of the process.
  text_stroke::begin_frame();
#endif
}

inline void clear_cache() {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  for (auto &e : detail::cache()) {
    detail::retire(e->mask);
    detail::retire(e->blurred);
    detail::retire(e->gradient);
    detail::retire(e->outlined);
  }
  detail::cache().clear();
  detail::release_retired();
#endif
}

// Draws one line and everything behind it, and says how many layers it
// painted. Both renderers call this with the position their own layout
// chose, which is what keeps placement in one place and paint in another.
inline int draw_layers(Font font, const std::string &text, Vector2Type position,
                       float size, float spacing, Color color,
                       const std::optional<TextStroke> &stroke,
                       const TextEffects &effects, float rotation = 0.f,
                       float center_x = 0.f, float center_y = 0.f) {
  if (text.empty() || !(size > 0.f) || !std::isfinite(size))
    return 0;
  if (!effects.needs_raster())
    return detail::draw_plain_layers(font, position, text, size, spacing,
                                     color, stroke, effects, rotation,
                                     center_x, center_y);
  const Vector2Type measured = measure_text(font, text.c_str(), size, spacing);
  const detail::LineBox box{position, measured.x,
                            measured.y > 0.f ? measured.y : size,
                            effects.scale_x()};
  if (!(box.advance > 0.f))
    return detail::draw_plain_layers(font, position, text, size, spacing,
                                     color, stroke, effects, rotation,
                                     center_x, center_y);
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  const auto raster = detail::draw_raster_layers(
      font, box, text, size, spacing, color, stroke, effects, rotation,
      center_x, center_y);
  if (raster.layers)
    return *raster.layers;
  if (raster.allowance_refused) {
    warn_once(1, "the text raster handle allowance is spent, so further "
                 "effected lines draw as plain copies; "
                 "text_raster::handle_stats() says how much is held and "
                 "set_handle_allowance() moves the line");
  } else {
    warn_once(0, "text effects need glyph images to rasterise, and this face "
                 "has none, so the label draws as plain copies: no blur, no "
                 "gradient and no squeeze");
  }
  return detail::draw_plain_layers(font, position, text, size, spacing, color,
                                   stroke, effects, rotation, center_x,
                                   center_y);
#else
  (void)rotation;
  (void)center_x;
  (void)center_y;
  return detail::record_effect_layers(box, text, color, stroke, effects);
#endif
}

} // namespace afterhours::ui::text_effect

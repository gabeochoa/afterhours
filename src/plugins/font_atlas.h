#pragma once

// Glyph-level font data and codepoint utilities, backend-agnostic:
// load_font_data rasterizes glyphs to CPU images (raylib LoadFontData /
// fontstash atlas blits), gen_image_font_atlas packs them, and the
// codepoint helpers decode UTF-8 without a backend.

#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "../developer.h"
#include "../image.h"
#include "../logging.h"

namespace afterhours {

struct GlyphData {
  std::uint32_t codepoint = 0;
  int offset_x = 0;
  int offset_y = 0;
  int advance_x = 0;
  Image image; // alpha in all channels (white glyph, coverage in alpha)
};

// Decode one UTF-8 codepoint; bytes_processed gets its length (1 on
// invalid input, yielding U+FFFD).
inline int get_codepoint(const char *text, int *bytes_processed) {
  if (!text || !*text) {
    if (bytes_processed)
      *bytes_processed = 0;
    return 0;
  }
  const auto *p = reinterpret_cast<const unsigned char *>(text);
  int len = 1;
  std::uint32_t cp = 0xFFFD;
  if (p[0] < 0x80) {
    cp = p[0];
  } else if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) {
    cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
    len = 2;
  } else if ((p[0] & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 &&
             (p[2] & 0xC0) == 0x80) {
    cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
    len = 3;
  } else if ((p[0] & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 &&
             (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) {
    cp = ((p[0] & 0x07) << 18) | ((p[1] & 0x3F) << 12) |
         ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
    len = 4;
  }
  if (len > 1) {
    const std::uint32_t minimum = len == 2 ? 0x80 : len == 3 ? 0x800 : 0x10000;
    if (cp < minimum || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
      cp = 0xFFFD;
      len = 1;
    }
  }
  if (bytes_processed)
    *bytes_processed = len;
  return static_cast<int>(cp);
}

inline std::vector<int> load_codepoints(const char *text) {
  std::vector<int> out;
  if (!text)
    return out;
  while (*text) {
    int bytes = 0;
    out.push_back(get_codepoint(text, &bytes));
    text += bytes > 0 ? bytes : 1;
  }
  return out;
}

inline std::string codepoint_to_utf8(int codepoint) {
  std::string out;
  const std::uint32_t cp = static_cast<std::uint32_t>(codepoint);
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
  return out;
}

// Index of the glyph for `codepoint` in the font, or -1 when missing.
// The value is backend-opaque (raylib glyph array index; sokol reports
// the codepoint itself when present).
inline int get_glyph_index(Font font, int codepoint) {
#ifdef AFTER_HOURS_USE_RAYLIB
  return raylib::GetGlyphIndex(font, codepoint);
#elif defined(AFTER_HOURS_SOKOL)
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx)
    return -1;
  const int fid = (font.id != FONS_INVALID)
                      ? font.id
                      : graphics::metal_detail::g_active_font;
  if (fid == FONS_INVALID)
    return -1;
  fonsSetFont(ctx, fid);
  fonsSetSize(ctx, 32.f);
  const std::string text = codepoint_to_utf8(codepoint);
  std::string shown;
  FONStextIter iter;
  FONSquad quad{};
  if (fonsTextIterInit(ctx, &iter, 0, 0, drawable_text(fid, text.c_str(), shown),
                       nullptr) &&
      fonsTextIterNext(ctx, &iter, &quad))
    return codepoint;
  return -1;
#else
  (void)font;
  (void)codepoint;
  return -1;
#endif
}

// Rasterize `codepoints` from TTF/OTF bytes at font_size pixels.
inline std::vector<GlyphData> load_font_data(std::span<const std::uint8_t> ttf,
                                             int font_size,
                                             std::span<const int> codepoints) {
  std::vector<GlyphData> out;
  if (ttf.empty() || font_size <= 0 || codepoints.empty())
    return out;
#ifdef AFTER_HOURS_USE_RAYLIB
  const int count = static_cast<int>(codepoints.size());
#if RAYLIB_VERSION_MAJOR >= 6
  int loaded_count = 0;
  raylib::GlyphInfo *glyphs = raylib::LoadFontData(
      ttf.data(), static_cast<int>(ttf.size()), font_size, codepoints.data(),
      count, raylib::FONT_DEFAULT, &loaded_count);
  const int glyph_count = loaded_count > 0 ? loaded_count : count;
#else
  raylib::GlyphInfo *glyphs = raylib::LoadFontData(
      ttf.data(), static_cast<int>(ttf.size()), font_size,
      const_cast<int *>(codepoints.data()), count, raylib::FONT_DEFAULT);
  const int glyph_count = count;
#endif
  if (!glyphs)
    return out;
  for (int i = 0; i < glyph_count; i++) {
    GlyphData g;
    g.codepoint = static_cast<std::uint32_t>(glyphs[i].value);
    g.offset_x = glyphs[i].offsetX;
    g.offset_y = glyphs[i].offsetY;
    g.advance_x = glyphs[i].advanceX;
    const raylib::Image img = glyphs[i].image;
    if (img.data && img.width > 0 && img.height > 0) {
      g.image.width = img.width;
      g.image.height = img.height;
      g.image.rgba.resize(static_cast<size_t>(img.width) * img.height * 4);
      const auto *src = static_cast<const std::uint8_t *>(img.data);
      for (int p = 0; p < img.width * img.height; p++) {
        g.image.rgba[p * 4] = 255;
        g.image.rgba[p * 4 + 1] = 255;
        g.image.rgba[p * 4 + 2] = 255;
        g.image.rgba[p * 4 + 3] = src[p];
      }
    }
    out.push_back(std::move(g));
  }
  raylib::UnloadFontData(glyphs, glyph_count);
  return out;
#elif defined(AFTER_HOURS_SOKOL)
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx)
    return out;
  static std::vector<std::uint8_t> kept;
  kept.assign(ttf.begin(), ttf.end());
  const int fid = fonsAddFontMem(ctx, "load_font_data", kept.data(),
                                 static_cast<int>(kept.size()), 0);
  if (fid == FONS_INVALID)
    return out;
  fonsSetFont(ctx, fid);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  fonsSetSize(ctx, static_cast<float>(font_size));
  int atlas_w = 0, atlas_h = 0;
  for (int cp : codepoints) {
    const std::string text = codepoint_to_utf8(cp);
    std::string shown;
    FONStextIter iter;
    FONSquad quad{};
    GlyphData g;
    g.codepoint = static_cast<std::uint32_t>(cp);
    if (fonsTextIterInit(ctx, &iter, 0, 0,
                         drawable_text(fid, text.c_str(), shown), nullptr) &&
        fonsTextIterNext(ctx, &iter, &quad)) {
      g.advance_x = static_cast<int>(std::round(
          fonsTextAdvance(ctx, text.c_str(), nullptr)));
      g.offset_x = static_cast<int>(std::floor(quad.x0));
      g.offset_y = static_cast<int>(std::floor(quad.y0));
      const unsigned char *atlas = fonsGetTextureData(ctx, &atlas_w, &atlas_h);
      const int w = std::max(1, static_cast<int>(std::ceil(quad.x1 - quad.x0)));
      const int h = std::max(1, static_cast<int>(std::ceil(quad.y1 - quad.y0)));
      if (atlas) {
        g.image.width = w;
        g.image.height = h;
        g.image.rgba.assign(static_cast<size_t>(w) * h * 4, 0);
        for (int y = 0; y < h; y++)
          for (int x = 0; x < w; x++) {
            const float u = quad.s0 + (quad.s1 - quad.s0) * (x + 0.5f) / w;
            const float v = quad.t0 + (quad.t1 - quad.t0) * (y + 0.5f) / h;
            const int ax = std::clamp(static_cast<int>(u * atlas_w), 0,
                                      atlas_w - 1);
            const int ay = std::clamp(static_cast<int>(v * atlas_h), 0,
                                      atlas_h - 1);
            std::uint8_t *dst =
                g.image.rgba.data() +
                (static_cast<size_t>(y) * w + static_cast<size_t>(x)) * 4;
            dst[0] = dst[1] = dst[2] = 255;
            dst[3] = atlas[static_cast<size_t>(ay) * atlas_w + ax];
          }
      }
    }
    out.push_back(std::move(g));
  }
  return out;
#else
  log_error("@notimplemented load_font_data on this backend");
  return out;
#endif
}

// Pack glyphs into one atlas image (shelf packing, raylib pack method 0).
// recs_out receives each glyph's rect in atlas space, in input order.
inline std::optional<Image>
gen_image_font_atlas(const std::vector<GlyphData> &glyphs,
                     std::vector<RectangleType> &recs_out, int font_size,
                     int padding) {
  recs_out.clear();
  if (glyphs.empty() || font_size <= 0)
    return std::nullopt;
  int total_area = 0;
  int max_w = 0;
  for (const auto &g : glyphs) {
    total_area += (g.image.width + padding) * (g.image.height + padding);
    max_w = std::max(max_w, g.image.width + padding);
  }
  int atlas_w = 64;
  while (atlas_w * atlas_w < total_area || atlas_w < max_w)
    atlas_w *= 2;
  std::vector<RectangleType> recs(glyphs.size());
  int x = padding, y = padding, row_h = 0;
  for (size_t i = 0; i < glyphs.size(); i++) {
    const int w = glyphs[i].image.width;
    const int h = glyphs[i].image.height;
    if (x + w + padding > atlas_w) {
      x = padding;
      y += row_h + padding;
      row_h = 0;
    }
    recs[i] = RectangleType{static_cast<float>(x), static_cast<float>(y),
                            static_cast<float>(w), static_cast<float>(h)};
    x += w + padding;
    row_h = std::max(row_h, h);
  }
  const int atlas_h = y + row_h + padding;
  auto atlas = make_image(atlas_w, atlas_h, Color{0, 0, 0, 0});
  if (!atlas)
    return std::nullopt;
  for (size_t i = 0; i < glyphs.size(); i++) {
    const auto &g = glyphs[i];
    for (int gy = 0; gy < g.image.height; gy++)
      for (int gx = 0; gx < g.image.width; gx++)
        if (auto p = try_pixel(g.image, gx, gy))
          draw_pixel(*atlas, static_cast<int>(recs[i].x) + gx,
                     static_cast<int>(recs[i].y) + gy, *p);
  }
  recs_out = recs;
  return atlas;
}

} // namespace afterhours

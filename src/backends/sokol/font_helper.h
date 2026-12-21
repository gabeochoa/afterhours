
#pragma once

#include "../../color_glyph.h"
#include "../../font_coverage.h"
#include "../../measure_memo.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "../../developer.h"
#include "metal_state.h"

namespace afterhours::graphics::metal_detail {
inline void ensure_sokol_gl_and_fonts();
}

namespace afterhours {

// Font is an int (fontstash font ID). We wrap it so the type is distinct.
struct Font {
  int id = FONS_INVALID;
};

inline void mesh_font_fallbacks(FONScontext *ctx, int new_id);

inline float font_display_scale() {
  const float dpi = graphics::metal_detail::dpi_scale();
  return dpi > 1.f ? dpi : 1.f;
}

inline int display_scaled_size(int nominal) {
  const float scaled =
      std::round(static_cast<float>(nominal) * font_display_scale());
  return scaled >= 1.f ? static_cast<int>(scaled) : 1;
}

inline std::string fontstash_name(const char *name) {
  char key[24];
  std::snprintf(key, sizeof(key), "ah:%016zx",
                std::hash<std::string>{}(name));
  return key;
}

inline void mesh_font_fallbacks(FONScontext *ctx, int new_id);
inline const char *drawable_text(int font_id, const char *text,
                                 std::string &storage);

// One stretch of a string the outline faces draw, or one colour cluster.
// Defined at the bottom of this header, where coverage is answerable.
struct TextRun {
  std::string text;
  const color_glyph::Glyph *glyph = nullptr;
  float em_px = 0.f; // device pixels asked for; the raster may be a
                     // whole pixel either way (Glyph::raster_em)
};
inline std::vector<TextRun> colour_runs(int font_id, const char *content,
                                        float em_device_px);
// The em a font size means, in the same pixels the size was given in.
inline float font_em_px(int font_id, float size) {
  const auto &known = graphics::metal_detail::g_font_size_per_point;
  const auto it = known.find(font_id);
  // A face added to fontstash behind this header's back recorded
  // nothing. 1.2 is the middle of the faces in tree, and being a few
  // percent out on an emoji nobody measured is better than a box.
  return size / (it != known.end() ? it->second : 1.2f);
}
inline Font register_loaded_font(FONScontext *ctx, int id,
                                 font_coverage::Ranges *ranges,
                                 std::optional<float> size_per_point = {}) {
  if (ranges)
    graphics::metal_detail::g_font_coverage[id] = std::move(*ranges);
  if (size_per_point && *size_per_point > 0.f)
    graphics::metal_detail::g_font_size_per_point[id] = *size_per_point;
  // Font ids belong to one fontstash context; a new context resets
  // tracking, since ids from a dead context are meaningless in a new
  // one. Production never recreates the context; tests do.
  if (ctx != graphics::metal_detail::g_font_fallback_ctx) {
    graphics::metal_detail::g_font_fallback_ctx = ctx;
    graphics::metal_detail::g_font_fallback_pairs.clear();
    graphics::metal_detail::g_font_ids.clear();
    graphics::metal_detail::g_active_font = FONS_INVALID;
  }
  // Track loaded fonts and set the first one as active default
  auto &md = graphics::metal_detail::g_font_ids;
  if (std::find(md.begin(), md.end(), id) == md.end())
    md.push_back(id);
  if (graphics::metal_detail::g_active_font == FONS_INVALID) {
    graphics::metal_detail::g_active_font = id;
  }
  mesh_font_fallbacks(ctx, id);
  return Font{id};
}

inline Font load_font_from_memory(const unsigned char *data, int size,
                                  const char *name, int = 0) {
#ifdef AFTERHOURS_FONT_HELPER_HAS_ENSURE
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
#endif
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx) {
    log_warn("fontstash context not ready yet (load_font_from_memory)");
    return Font{FONS_INVALID};
  }
  if (!data || size <= 0 || !name) {
    log_error("load_font_from_memory: no data for '{}'", name ? name : "");
    return Font{FONS_INVALID};
  }
  const std::string key = fontstash_name(name);
  const int existing = fonsGetFontByName(ctx, key.c_str());
  if (existing != FONS_INVALID) {
    font_coverage::Ranges ranges;
    const bool has_cmap =
        font_coverage::parse_cmap(data, static_cast<size_t>(size), ranges);
    return register_loaded_font(
        ctx, existing, has_cmap ? &ranges : nullptr,
        font_coverage::font_size_per_point(data, static_cast<size_t>(size)));
  }
  font_coverage::Ranges ranges;
  const bool has_cmap =
      font_coverage::parse_cmap(data, static_cast<size_t>(size), ranges);
  auto *copy = static_cast<unsigned char *>(std::malloc(static_cast<size_t>(size)));
  if (!copy) {
    log_error("load_font_from_memory: out of memory for '{}'", name);
    return Font{FONS_INVALID};
  }
  std::memcpy(copy, data, static_cast<size_t>(size));
  const int id = fonsAddFontMem(ctx, key.c_str(), copy, size, 1);
  if (id == FONS_INVALID) {
    log_warn("Failed to load font from memory: {}", name);
    return Font{FONS_INVALID};
  }
  return register_loaded_font(
      ctx, id, has_cmap ? &ranges : nullptr,
      font_coverage::font_size_per_point(data, static_cast<size_t>(size)));
}

inline Font load_font_from_file(const char *file, int = 0) {
#ifdef AFTERHOURS_FONT_HELPER_HAS_ENSURE
  graphics::metal_detail::ensure_sokol_gl_and_fonts();
#endif
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx) {
    log_warn("fontstash context not ready yet (load_font_from_file)");
    return Font{FONS_INVALID};
  }
  if (!file) {
    log_warn("Failed to load font: no path");
    return Font{FONS_INVALID};
  }
  const int existing = fonsGetFontByName(ctx, fontstash_name(file).c_str());
  if (existing != FONS_INVALID) {
    font_coverage::Ranges ranges;
    const bool has_cmap = font_coverage::parse_file(file, ranges);
    return register_loaded_font(ctx, existing, has_cmap ? &ranges : nullptr,
                                font_coverage::font_size_per_point(file));
  }
  std::vector<unsigned char> bytes;
  if (!font_coverage::read_file(file, bytes)) {
    log_warn("Failed to load font: {}", file);
    return Font{FONS_INVALID};
  }
  return load_font_from_memory(bytes.data(), static_cast<int>(bytes.size()),
                               file);
}

// Fallback chain: every loaded face falls back to every other loaded
// face, in load order, so a glyph missing from one face draws from the
// first loaded face that has it instead of vanishing. Load order is the
// priority: to prefer a symbols face as the fallback, load it first.
// Measurement follows the drawn glyph: fonsTextAdvance resolves through
// the same chain, so drawn and measured widths agree.
// Pairs are registered once via the pair set: fontstash appends without
// dedupe, so a reload would otherwise eat the 20-slot list with repeats.
// This must not read fontstash structs: FONScontext is an incomplete
// type in translation units without FONTSTASH_IMPLEMENTATION.
inline void mesh_font_fallbacks(FONScontext *ctx, int new_id) {
  if (!ctx)
    return;
  auto &pairs = graphics::metal_detail::g_font_fallback_pairs;
  const auto &md = graphics::metal_detail::g_font_ids;
  const int count = static_cast<int>(md.size());
  for (int i = 0; i < count; i++) {
    const int other = md[i];
    if (other == new_id)
      continue;
    if (pairs.insert({new_id, other}).second)
      fonsAddFallbackFont(ctx, new_id, other);
    if (pairs.insert({other, new_id}).second)
      fonsAddFallbackFont(ctx, other, new_id);
  }
}

// Grow the atlas when fontstash reports it full. fontstash retries the
// failed glyph after the error callback, so a successful expansion
// makes the glyph draw instead of vanishing. Doubling caps at 4096: a
// 4096x4096 R8 atlas is 16 MB, and a glyph that still cannot fit is
// fragmentation, not capacity (resetting would drop every cached glyph
// and corrupt in-flight quads, so it is not the recovery).
inline constexpr int kFontAtlasMaxSize = 4096;

inline bool expand_font_atlas(FONScontext *ctx) {
  if (!ctx)
    return false;
  int w = 0, h = 0;
  fonsGetAtlasSize(ctx, &w, &h);
  if (w <= 0 || h <= 0 || (w >= kFontAtlasMaxSize && h >= kFontAtlasMaxSize))
    return false;
  const int nw = std::min(w * 2, kFontAtlasMaxSize);
  const int nh = std::min(h * 2, kFontAtlasMaxSize);
  if (!fonsExpandAtlas(ctx, nw, nh))
    return false;
  log_info("font atlas expanded to {}x{}; glyphs that did not fit now draw",
           nw, nh);
  return true;
}

#ifndef AFTERHOURS_FONT_ATLAS_SIZE
#define AFTERHOURS_FONT_ATLAS_SIZE 2048
#endif
inline constexpr int kFontAtlasInitialSize = AFTERHOURS_FONT_ATLAS_SIZE;

// R8 atlas, so width*height is the GPU byte count.
inline std::size_t font_atlas_bytes(FONScontext *ctx) {
  if (!ctx)
    return 0;
  int w = 0, h = 0;
  fonsGetAtlasSize(ctx, &w, &h);
  return (w > 0 && h > 0) ? static_cast<std::size_t>(w) *
                                static_cast<std::size_t>(h)
                          : 0;
}

// Rebuild at the initial size, dropping every cached glyph; live glyphs
// re-rasterize on next use. Call only at a frame boundary, before any
// measure/draw that frame, or already-emitted quads keep stale UVs.
inline bool shrink_font_atlas(FONScontext *ctx) {
  if (!ctx)
    return false;
  int w = 0, h = 0;
  fonsGetAtlasSize(ctx, &w, &h);
  if (w <= kFontAtlasInitialSize && h <= kFontAtlasInitialSize)
    return false;
  if (!fonsResetAtlas(ctx, kFontAtlasInitialSize, kFontAtlasInitialSize))
    return false;
  log_info("font atlas shrunk to {}x{}; cached glyphs will re-rasterize",
           kFontAtlasInitialSize, kFontAtlasInitialSize);
  return true;
}

inline bool shrink_font_atlas() {
  return shrink_font_atlas(graphics::metal_detail::g_fons_ctx);
}

inline std::size_t font_atlas_bytes() {
  return font_atlas_bytes(graphics::metal_detail::g_fons_ctx);
}

inline Font load_font_ex(const char *file, int size,
                         std::span<const int>) {
  return load_font_from_file(file, size);
}
inline Font load_font_at_display_size(const char *file, int = 32) {
  return load_font_from_file(file);
}

inline Font load_font_from_file_with_codepoints(const char *file, int *, int,
                                                int = 0) {
  // fontstash loads full TTF; codepoint filtering not needed
  return load_font_from_file(file);
}

inline int *remove_duplicate_codepoints(int *, int,
                                        int *codepointsResultCount) {
  if (codepointsResultCount)
    *codepointsResultCount = 0;
  return nullptr;
}

inline bool font_same_face(const Font a, const Font b) { return a.id == b.id; }

inline void unload_font(Font &font) {
  const int id = font.id;
  font = Font{};
  if (id == FONS_INVALID)
    return;
  auto &md = graphics::metal_detail::g_font_ids;
  md.erase(std::remove(md.begin(), md.end(), id), md.end());
  graphics::metal_detail::g_font_coverage.erase(id);
  graphics::metal_detail::g_font_size_per_point.erase(id);
  auto &pairs = graphics::metal_detail::g_font_fallback_pairs;
  std::erase_if(pairs, [id](const std::pair<int, int> &p) {
    return p.first == id || p.second == id;
  });
  if (graphics::metal_detail::g_active_font == id)
    graphics::metal_detail::g_active_font =
        md.empty() ? FONS_INVALID : md.front();
  measure_memo::invalidate();
}

inline Font load_font_for_string(const std::string &,
                                 const std::string &font_file, int = 96) {
  return load_font_from_file(font_file.c_str());
}

inline void prewarm_text(const Font font, const char *text,
                         const float size) {
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx || !text || !std::isfinite(size) || size <= 0.f)
    return;
  int fid = (font.id != FONS_INVALID) ? font.id
                                      : graphics::metal_detail::g_active_font;
  if (fid == FONS_INVALID)
    return;
  const float dpi = graphics::metal_detail::dpi_scale();
  // Atlasing the colour clusters is the same favour: the first frame a
  // message is on screen should not be the one that rasterises it.
  (void)colour_runs(fid, text, font_em_px(fid, size * dpi));
  std::string shown;
  text = drawable_text(fid, text, shown);
  fonsSetFont(ctx, fid);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  fonsSetSize(ctx, dpi > 1.01f ? size * dpi : size);
  FONStextIter iter;
  FONSquad quad{};
  if (fonsTextIterInit(ctx, &iter, 0, 0, text, nullptr))
    while (fonsTextIterNext(ctx, &iter, &quad)) {
    }
}

// Advance width, same as measure_text.

inline Vector2Type measure_text(const Font font, const char *text,
                                const float size, const float spacing) {
  if (!std::isfinite(size) || size <= 0.f)
    return Vector2Type{0, 0};
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx)
    return Vector2Type{0, 0};
  int fid = (font.id != FONS_INVALID) ? font.id
                                      : graphics::metal_detail::g_active_font;
  if (fid == FONS_INVALID)
    return Vector2Type{0, 0};
  // dpi is part of the answer, so it is part of the key.
  const float dpi_now = graphics::metal_detail::dpi_scale();
  // The colour face is part of the answer too: installing one turns a
  // replacement glyph's advance into an emoji's.
  const std::uint64_t font_id =
      (static_cast<std::uint64_t>(fid) << 32) ^
      static_cast<std::uint64_t>(dpi_now * 1024.f) ^
      (color_glyph::generation() * 0x9E3779B97F4A7C15ull);
  const auto key = measure_memo::key_for(text ? text : "", size, spacing,
                                          font_id);
  Vector2Type cached{};
  if (measure_memo::lookup(key, cached))
    return cached;
  fonsSetFont(ctx, fid);
  // Measure at DPI-scaled size (matching draw_text_ex) and convert back.
  float dpi = graphics::metal_detail::dpi_scale();
  fonsSetSize(ctx, size * dpi);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  // Only excess over raylib's 1px gap counts; negatives tighten, dpi-scaled.
  fonsSetSpacing(ctx, (spacing - 1.f) * dpi);
  // Advance, not the ink box: ink drops the side bearings, so text sized from
  // it comes up short and clips.
  std::string shown;
  float w = 0.f;
  const std::vector<TextRun> runs =
      colour_runs(fid, text, font_em_px(fid, size * dpi));
  if (runs.empty()) {
    w = fonsTextAdvance(ctx, drawable_text(fid, text, shown), nullptr) / dpi;
  } else {
    // The same runs, in the same order, that the draw walks: an outline
    // run at fontstash's advance and a cluster at the colour face's,
    // plus the spacing fontstash would have put after one glyph. Caret,
    // selection and wrap all read this number, so they agree with the
    // pixels by construction rather than by a second implementation.
    for (const TextRun &run : runs) {
      if (run.glyph)
        w += run.glyph->advance * (run.em_px / run.glyph->raster_em) / dpi +
             (spacing - 1.f);
      else
        w += fonsTextAdvance(ctx, run.text.c_str(), nullptr) / dpi;
    }
  }
  float ascender, descender, lineh;
  fonsVertMetrics(ctx, &ascender, &descender, &lineh);
  const Vector2Type measured{w, lineh / dpi};
  measure_memo::store(key, measured);
  return measured;
}

inline Vector2Type measure_text_utf8(const Font font, const char *text,
                                     const float size, const float spacing) {
  return measure_text(font, text, size, spacing);
}

inline float monospace_cell_advance(const Font font, const float size) {
  if (!std::isfinite(size) || size <= 0.f)
    return 0.f;
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx)
    return 0.f;
  const int fid = (font.id != FONS_INVALID)
                      ? font.id
                      : graphics::metal_detail::g_active_font;
  if (fid == FONS_INVALID)
    return 0.f;
  fonsSetFont(ctx, fid);
  const float dpi = graphics::metal_detail::dpi_scale();
  fonsSetSize(ctx, size * dpi);
  fonsSetAlign(ctx, FONS_ALIGN_LEFT | FONS_ALIGN_TOP);
  return fonsTextAdvance(ctx, "0", nullptr) / dpi;
}

inline float text_ascent(const Font font, const float size) {
  if (!std::isfinite(size) || size <= 0.f)
    return 0.f;
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx)
    return size * 0.8f;
  const int fid = (font.id != FONS_INVALID)
                      ? font.id
                      : graphics::metal_detail::g_active_font;
  if (fid == FONS_INVALID)
    return size * 0.8f;
  fonsSetFont(ctx, fid);
  const float dpi = graphics::metal_detail::dpi_scale();
  fonsSetSize(ctx, size * dpi);
  float ascender = 0.f, descender = 0.f, lineh = 0.f;
  fonsVertMetrics(ctx, &ascender, &descender, &lineh);
  return ascender / dpi;
}

inline float get_first_glyph_bearing(const Font, const char *) { return 0.0f; }

inline bool is_font_loaded(const Font &font) { return font.id != FONS_INVALID; }

inline std::vector<int> glyph_packing_failures(const Font &) { return {}; }

// Whether the face can draw a codepoint, from the cmap recorded at load.
// A font with no recorded cmap (added to fontstash directly, not through
// load_font_from_file) reports true: unknown is not missing.
inline bool font_has_glyph(const Font font, int codepoint) {
  if (codepoint < 0)
    return false;
  auto *ctx = graphics::metal_detail::g_fons_ctx;
  if (!ctx)
    return false;
  const int fid = (font.id != FONS_INVALID)
                      ? font.id
                      : graphics::metal_detail::g_active_font;
  if (fid == FONS_INVALID)
    return false;
  const auto it = graphics::metal_detail::g_font_coverage.find(fid);
  if (it == graphics::metal_detail::g_font_coverage.end())
    return true;
  return font_coverage::covers(it->second,
                               static_cast<uint32_t>(codepoint));
}

inline const char *drawable_text(int font_id, const char *text,
                                 std::string &storage) {
  const auto covered = [&](uint32_t cp) {
    const int c = static_cast<int>(cp);
    if (font_has_glyph(Font{font_id}, c))
      return true;
    for (const int other_id : graphics::metal_detail::g_font_ids)
      if (font_has_glyph(Font{other_id}, c))
        return true;
    return false;
  };
  return font_coverage::visible_text(text, covered, storage) ? storage.c_str()
                                                             : text;
}


// The colour clusters in a string, resolved against the provider, with
// the text between them already through drawable_text. Empty when there
// is nothing colour in it -- no provider, plain ASCII, emoji the
// provider refused -- which is the caller's signal to take the path it
// always took, one fontstash call and no runs at all.
//
// A colour cluster wins over a loaded face that happens to cover its
// base. U+FE0F is the author asking for emoji presentation and a
// default-emoji codepoint says the same thing by itself; a symbols face
// with a monochrome star in it should not overrule either. Text
// presentation (U+FE0E, or no selector on a text default) never reaches
// here, so the faces keep everything that is theirs.
inline std::vector<TextRun> colour_runs(int font_id, const char *content,
                                        float em_device_px) {
  if (!content || !color_glyph::has_provider() ||
      !color_glyph::may_contain(content))
    return {};
  const std::string_view text(content);
  std::vector<TextRun> runs;
  std::string pending;
  bool any_colour = false;
  const auto flush = [&] {
    if (pending.empty())
      return;
    std::string shown;
    runs.push_back(
        {drawable_text(font_id, pending.c_str(), shown), nullptr, 0.f});
    pending.clear();
  };
  for (const color_glyph::Segment &seg : color_glyph::segment(text)) {
    const std::string_view piece = text.substr(seg.begin, seg.end - seg.begin);
    const color_glyph::Glyph *glyph =
        seg.colour ? color_glyph::glyph_for(piece, em_device_px) : nullptr;
    if (!glyph) {
      pending += piece;
      continue;
    }
    flush();
    any_colour = true;
    runs.push_back({"", glyph, em_device_px});
  }
  if (!any_colour)
    return {};
  flush();
  return runs;
}

namespace graphics::metal_detail {

// The RGBA pages on the GPU, one texture per CPU page in color_glyph.h.
// Here rather than in the drawing helpers because the flush has to happen
// where fontstash's does -- at the end of a pass, before sokol_gl draws
// the quads that name these UVs -- and the backend owns that moment.
struct ColorAtlasPage {
  sg_image image{};
  sg_view view{};
  std::uint32_t updated_frame = ~0u;
};

inline std::vector<ColorAtlasPage> &color_atlas_gpu_pages() {
  static std::vector<ColorAtlasPage> pages;
  return pages;
}
inline std::uint64_t &color_atlas_gpu_generation() {
  static std::uint64_t generation = 0;
  return generation;
}
inline sg_sampler &color_atlas_gpu_sampler() {
  static sg_sampler sampler{};
  return sampler;
}

// Drops the textures and keeps the pixels, so a shutdown and a second
// init in one process re-uploads rather than re-rasterising, and no
// handle outlives sg_shutdown.
inline void color_atlas_release_gpu() {
  if (sg_isvalid()) {
    for (ColorAtlasPage &page : color_atlas_gpu_pages()) {
      if (page.view.id)
        sg_destroy_view(page.view);
      if (page.image.id)
        sg_destroy_image(page.image);
    }
    if (color_atlas_gpu_sampler().id)
      sg_destroy_sampler(color_atlas_gpu_sampler());
  }
  color_atlas_gpu_pages().clear();
  color_atlas_gpu_sampler() = {};
  for (color_glyph::Page &page : color_glyph::pages())
    page.dirty = true;
}

inline void color_atlas_sync_generation() {
  if (color_atlas_gpu_generation() == color_glyph::generation())
    return;
  color_atlas_release_gpu();
  color_atlas_gpu_generation() = color_glyph::generation();
}

// The texture a page draws from, made on first use. Its pixels may not
// be up yet: flush_color_glyph_atlas puts them there before the pass
// draws, exactly as sfons_flush does for the R8 atlas.
inline sg_view color_atlas_view(int page) {
  color_atlas_sync_generation();
  auto &gpu = color_atlas_gpu_pages();
  if (!sg_isvalid() || page < 0 ||
      page >= static_cast<int>(color_glyph::pages().size()))
    return {};
  if (static_cast<int>(gpu.size()) <= page)
    gpu.resize(static_cast<std::size_t>(page) + 1);
  ColorAtlasPage &entry = gpu[static_cast<std::size_t>(page)];
  if (entry.view.id)
    return entry.view;
  sg_image_desc desc{};
  desc.usage.dynamic_update = true;
  desc.width = color_glyph::kPageSize;
  desc.height = color_glyph::kPageSize;
  desc.pixel_format = SG_PIXELFORMAT_RGBA8;
  // No mips: a glyph is rasterised at the size it draws at, and a mip
  // chain rebuilt over a 1024 page for one new emoji is the cost the
  // atlas exists to avoid.
  desc.num_mipmaps = 1;
  desc.label = "color-glyph-atlas";
  entry.image = sg_make_image(&desc);
  if (sg_query_image_state(entry.image) != SG_RESOURCESTATE_VALID) {
    log_error("colour glyph atlas: sg_make_image failed; emoji will not "
              "draw this run");
    sg_destroy_image(entry.image);
    entry.image = {};
    return {};
  }
  sg_view_desc view_desc{};
  view_desc.texture.image = entry.image;
  view_desc.label = "color-glyph-atlas-view";
  entry.view = sg_make_view(&view_desc);
  return entry.view;
}

inline sg_sampler color_atlas_sampler() {
  sg_sampler &sampler = color_atlas_gpu_sampler();
  if (!sampler.id && sg_isvalid()) {
    sg_sampler_desc desc{};
    desc.min_filter = SG_FILTER_LINEAR;
    desc.mag_filter = SG_FILTER_LINEAR;
    desc.wrap_u = SG_WRAP_CLAMP_TO_EDGE;
    desc.wrap_v = SG_WRAP_CLAMP_TO_EDGE;
    desc.label = "color-glyph-atlas-sampler";
    sampler = sg_make_sampler(&desc);
  }
  return sampler;
}

// Uploads the pages that gained a glyph. Sokol allows one update per
// image per frame, so a second pass in the same frame that atlased a new
// cluster leaves the page dirty and the glyph appears next frame rather
// than tripping the validation fontstash's flush would. Measurement
// atlases as it goes, so in practice the glyph is already there before
// the first pass that draws it.
inline void flush_color_glyph_atlas() {
  color_atlas_sync_generation();
  if (!sg_isvalid())
    return;
  auto &pages = color_glyph::pages();
  for (std::size_t i = 0; i < pages.size(); i++) {
    if (!pages[i].dirty || !color_atlas_view(static_cast<int>(i)).id)
      continue;
    ColorAtlasPage &entry = color_atlas_gpu_pages()[i];
    if (entry.updated_frame == g_frame_index)
      continue;
    sg_image_data data{};
    data.mip_levels[0].ptr = pages[i].rgba.data();
    data.mip_levels[0].size = pages[i].rgba.size();
    sg_update_image(entry.image, &data);
    entry.updated_frame = g_frame_index;
    pages[i].dirty = false;
  }
}

} // namespace graphics::metal_detail

} // namespace afterhours

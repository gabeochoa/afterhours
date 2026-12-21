
#pragma once

#include <cmath>
#include <cstdlib>
#include <functional>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "../../developer.h"
#include "../../font_coverage.h"
#include "../../warn_once.h"

namespace afterhours {

using Font = FontType;

inline float font_display_scale() { return 1.f; }

inline int display_scaled_size(int nominal) { return nominal; }

namespace none_font_detail {

// What a load left behind. This backend rasterises nothing, so coverage is
// the whole of it -- but coverage is a question a headless run really asks,
// and answering false for every face made a rule that was right headed read
// as "nothing is covered" here, with nothing saying the backend could not
// answer. false is also the honest answer for a glyph a face lacks.
//
// Keyed the way sokol keys fontstash, by path for a file and by name for
// memory, so loading the same face twice is the same face and unloading one
// name in a FontManager knows whether another still holds it. Ids are never
// reused: a stale handle must not come back as somebody else's face.
struct Record {
  std::string key;
  // Unset where the cmap could not be read -- a collection, a format
  // font_coverage does not parse. Unknown is not missing.
  std::optional<font_coverage::Ranges> coverage;
};

inline std::map<int, Record> &records() {
  static std::map<int, Record> loaded;
  return loaded;
}
inline int &next_id() {
  static int id = 1;
  return id;
}

// Enough of a face to say a load happened. Without it a missing asset that
// came back as an error page, or a truncated download, would report loaded
// headless and fail only where somebody was looking at a window.
inline bool looks_like_a_face(const unsigned char *data, std::size_t size) {
  if (!data || size < 12)
    return false;
  const std::uint32_t magic = font_coverage::u32(data);
  return magic == 0x00010000u || magic == 0x4F54544Fu /* OTTO */ ||
         magic == 0x74727565u /* true */ || magic == 0x74797031u /* typ1 */ ||
         magic == 0x74746366u /* ttcf */;
}

inline Font record_load(std::string key, const unsigned char *data,
                        std::size_t size, const char *what) {
  for (const auto &[id, held] : records())
    if (held.key == key)
      return Font{id};
  if (!looks_like_a_face(data, size)) {
    log_warn("Failed to load font: {}", what ? what : "");
    return Font{};
  }
  font_coverage::Ranges ranges;
  Record record;
  record.key = std::move(key);
  if (font_coverage::parse_cmap(data, size, ranges))
    record.coverage = std::move(ranges);
  const int id = next_id()++;
  records().emplace(id, std::move(record));
  return Font{id};
}

inline Font load_file(const char *file) {
  if (!file || !*file) {
    log_warn("Failed to load font: no path");
    return Font{};
  }
  // Before reading it, so loading a face a screen already holds costs a
  // lookup rather than the file again every frame.
  const std::string key = std::string("file:") + file;
  for (const auto &[id, held] : records())
    if (held.key == key)
      return Font{id};
  std::vector<unsigned char> bytes;
  if (!font_coverage::read_file(file, bytes)) {
    log_warn("Failed to load font: {}", file);
    return Font{};
  }
  return record_load(key, bytes.data(), bytes.size(), file);
}

} // namespace none_font_detail

inline Font load_font_from_file(const char *file, int = 0) {
  return none_font_detail::load_file(file);
}

inline Font load_font_at_display_size(const char *file, int = 32) {
  return none_font_detail::load_file(file);
}

// The codepoints a caller asks an atlas for do not change what the face
// covers, and there is no atlas here to pack them into.
inline Font load_font_from_file_with_codepoints(const char *file, int *, int,
                                                int = 0) {
  return none_font_detail::load_file(file);
}

inline Font load_font_from_memory(const unsigned char *data, int size,
                                  const char *name, int = 0) {
  if (!data || size <= 0) {
    log_warn("load_font_from_memory: no data for '{}'", name ? name : "");
    return Font{};
  }
  // An unnamed face has nothing to be the same as.
  const std::string key =
      name && *name
          ? std::string("memory:") + name
          : "memory:#" + std::to_string(none_font_detail::next_id());
  return none_font_detail::record_load(key, data,
                                       static_cast<std::size_t>(size), name);
}

inline int *remove_duplicate_codepoints(int *, int,
                                        int *codepointsResultCount) {
  if (codepointsResultCount)
    *codepointsResultCount = 0;
  return nullptr;
}

inline bool font_same_face(const Font a, const Font b) { return a.id == b.id; }

inline void unload_font(Font &font) {
  none_font_detail::records().erase(font.id);
  font = Font();
}

inline Font load_font_for_string(const std::string &,
                                 const std::string &font_file, int = 96) {
  return none_font_detail::load_file(font_file.c_str());
}
// Text measurement seam.
//
// AutoLayout has its own hook (set_measure_text_fn on the layout object) but
// the renderer calls this free function directly, so it needs its own.
using MeasureTextFn =
    std::function<Vector2Type(const char *, float /*size*/, float /*spacing*/)>;

inline MeasureTextFn &measure_text_fn() {
  static MeasureTextFn fn;
  return fn;
}

inline void set_measure_text_fn(MeasureTextFn fn) {
  measure_text_fn() = std::move(fn);
}

inline Vector2Type measure_text(const Font, const char *text, const float size,
                                const float spacing) {
  if (measure_text_fn())
    return measure_text_fn()(text ? text : "", size, spacing);
  warn_once(0, "no backend to measure text, so it is estimated at 0.5x its "
               "height per byte, the same estimate raylib uses headless. "
               "Install set_measure_text_fn() for real widths.");
  const size_t len = text ? std::strlen(text) : 0;
  return Vector2Type{static_cast<float>(len) * size * 0.5f, size};
}

inline Vector2Type measure_text_utf8(const Font f, const char *text,
                                     const float size, const float spacing) {
  return measure_text(f, text, size, spacing);
}

inline float monospace_cell_advance(const Font font, const float size) {
  if (!std::isfinite(size) || size <= 0.f)
    return 0.f;
  return measure_text(font, "0", size, 1.f).x;
}

inline float text_ascent(const Font, const float size) {
  return size > 0.f ? size * 0.8f : 0.f;
}

inline float get_first_glyph_bearing(const Font, const char *) { return 0.0f; }
inline bool is_font_loaded(const Font &font) {
  return none_font_detail::records().contains(font.id);
}
inline std::vector<int> glyph_packing_failures(const Font &) { return {}; }

// Whether the face can draw a codepoint, from the cmap recorded at load --
// the same answer sokol gives, including the reason for it: a face with no
// recorded cmap reports true, because unknown is not missing. No font at
// all is false, since nothing there can draw anything.
inline bool font_has_glyph(const Font font, int codepoint) {
  if (codepoint < 0)
    return false;
  const auto &loaded = none_font_detail::records();
  const auto it = loaded.find(font.id);
  if (it == loaded.end())
    return false;
  if (!it->second.coverage)
    return true;
  return font_coverage::covers(*it->second.coverage,
                               static_cast<std::uint32_t>(codepoint));
}

} // namespace afterhours

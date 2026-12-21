#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace afterhours::font_coverage {

// The codepoints a typeface actually covers, as merged ranges, parsed from
// its cmap table. Backends record this at load because neither raylib nor
// fontstash can answer it afterwards: raylib's glyph array gains a
// placeholder entry for every requested codepoint, covered or not, and
// fontstash keeps its cmap behind implementation-only structs.
using Ranges = std::vector<std::pair<uint32_t, uint32_t>>;

inline uint16_t u16(const unsigned char *p) {
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}
inline uint32_t u32(const unsigned char *p) {
  return (static_cast<uint32_t>(u16(p)) << 16) | u16(p + 2);
}

// Covered ranges out of one cmap subtable (format 4 or 12); false when the
// format is neither. Format 4 coverage is per codepoint: a segment whose
// glyph ids land on 0 does not cover, whatever its range says.
inline bool parse_subtable(const unsigned char *d, size_t n, size_t off,
                           Ranges &out) {
  if (off + 2 > n)
    return false;
  const uint16_t format = u16(d + off);
  if (format == 12) {
    if (off + 16 > n)
      return false;
    const uint32_t groups = u32(d + off + 12);
    if (off + 16 + static_cast<size_t>(groups) * 12 > n)
      return false;
    for (uint32_t g = 0; g < groups; g++) {
      const unsigned char *p = d + off + 16 + static_cast<size_t>(g) * 12;
      if (u32(p + 8) != 0)
        out.emplace_back(u32(p), u32(p + 4));
    }
    return true;
  }
  if (format == 4) {
    if (off + 14 > n)
      return false;
    const size_t seg_count = u16(d + off + 6) / 2;
    const size_t end_off = off + 14;
    const size_t start_off = end_off + 2 * seg_count + 2;
    const size_t delta_off = start_off + 2 * seg_count;
    const size_t range_off = delta_off + 2 * seg_count;
    if (range_off + 2 * seg_count > n)
      return false;
    for (size_t s = 0; s < seg_count; s++) {
      const uint32_t first = u16(d + start_off + 2 * s);
      const uint32_t last = u16(d + end_off + 2 * s);
      if (first == 0xFFFF)
        continue;
      const int16_t delta = static_cast<int16_t>(u16(d + delta_off + 2 * s));
      const uint16_t range_offset = u16(d + range_off + 2 * s);
      for (uint32_t cp = first; cp <= last; cp++) {
        uint32_t glyph = 0;
        if (range_offset == 0) {
          glyph = (cp + delta) & 0xFFFF;
        } else {
          const size_t glyph_off =
              range_off + 2 * s + range_offset + 2 * (cp - first);
          if (glyph_off + 2 <= n)
            glyph = u16(d + glyph_off);
          if (glyph != 0)
            glyph = (glyph + delta) & 0xFFFF;
        }
        if (glyph == 0)
          continue;
        if (!out.empty() && out.back().second + 1 == cp)
          out.back().second = cp;
        else
          out.emplace_back(cp, cp);
      }
    }
    return true;
  }
  return false;
}

inline const unsigned char *find_table(const unsigned char *d, size_t n,
                                       const char *tag, size_t len) {
  if (!d || n < 12)
    return nullptr;
  const uint16_t tables = u16(d + 4);
  for (uint16_t i = 0;
       i < tables && 12 + static_cast<size_t>(i) * 16 + 16 <= n; i++) {
    const unsigned char *rec = d + 12 + static_cast<size_t>(i) * 16;
    if (std::memcmp(rec, tag, 4) != 0)
      continue;
    const size_t off = u32(rec + 8);
    return off + len <= n ? d + off : nullptr;
  }
  return nullptr;
}

inline bool parse_cmap(const unsigned char *d, size_t n, Ranges &out) {
  const unsigned char *cmap = find_table(d, n, "cmap", 4);
  if (!cmap)
    return false;
  const size_t cmap_off = static_cast<size_t>(cmap - d);
  const uint16_t subtables = u16(d + cmap_off + 2);
  bool parsed = false;
  for (uint16_t i = 0;
       i < subtables && cmap_off + 4 + static_cast<size_t>(i) * 8 + 8 <= n;
       i++) {
    const unsigned char *rec = d + cmap_off + 4 + static_cast<size_t>(i) * 8;
    Ranges sub;
    if (parse_subtable(d, n, cmap_off + u32(rec + 4), sub)) {
      out.insert(out.end(), sub.begin(), sub.end());
      parsed = true;
    }
  }
  if (!parsed)
    return false;
  std::sort(out.begin(), out.end());
  Ranges merged;
  for (const auto &r : out) {
    if (!merged.empty() && r.first <= merged.back().second + 1)
      merged.back().second = std::max(merged.back().second, r.second);
    else
      merged.push_back(r);
  }
  out = std::move(merged);
  return true;
}

inline bool read_file(const char *file, std::vector<unsigned char> &bytes) {
  if (!file)
    return false;
  std::ifstream in(file, std::ios::binary | std::ios::ate);
  if (!in)
    return false;
  const std::streamsize size = in.tellg();
  if (size <= 0)
    return false;
  bytes.resize(static_cast<size_t>(size));
  in.seekg(0);
  return static_cast<bool>(
      in.read(reinterpret_cast<char *>(bytes.data()), size));
}

inline bool parse_file(const char *file, Ranges &out) {
  std::vector<unsigned char> bytes;
  return read_file(file, bytes) && parse_cmap(bytes.data(), bytes.size(), out);
}

inline std::optional<float> font_size_per_point(const unsigned char *d,
                                                size_t n) {
  const unsigned char *head = find_table(d, n, "head", 20);
  const unsigned char *hhea = find_table(d, n, "hhea", 8);
  if (!head || !hhea)
    return std::nullopt;
  const float units_per_em = u16(head + 18);
  const float ascent = static_cast<int16_t>(u16(hhea + 4));
  const float descent = static_cast<int16_t>(u16(hhea + 6));
  if (units_per_em <= 0.f || ascent - descent <= 0.f)
    return std::nullopt;
  return (ascent - descent) / units_per_em;
}

inline std::optional<float> font_size_per_point(const char *file) {
  std::vector<unsigned char> bytes;
  if (!read_file(file, bytes))
    return std::nullopt;
  return font_size_per_point(bytes.data(), bytes.size());
}

inline bool covers(const Ranges &ranges, uint32_t cp) {
  size_t lo = 0, hi = ranges.size();
  while (lo < hi) {
    const size_t mid = (lo + hi) / 2;
    if (cp < ranges[mid].first)
      hi = mid;
    else if (cp > ranges[mid].second)
      lo = mid + 1;
    else
      return true;
  }
  return false;
}

inline bool is_invisible_modifier(uint32_t cp) {
  return (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x2060 && cp <= 0x2064) ||
         (cp >= 0xFE00 && cp <= 0xFE0F) || cp == 0xFEFF || cp == 0x20E3 ||
         (cp >= 0x1F3FB && cp <= 0x1F3FF) || (cp >= 0xE0000 && cp <= 0xE0FFF);
}

inline uint32_t decode_utf8(const unsigned char *s, size_t &len) {
  len = 0;
  uint32_t cp = s[0];
  size_t need = 0;
  if (cp < 0x80)
    need = 1;
  else if ((cp & 0xE0) == 0xC0)
    cp &= 0x1F, need = 2;
  else if ((cp & 0xF0) == 0xE0)
    cp &= 0x0F, need = 3;
  else if ((cp & 0xF8) == 0xF0)
    cp &= 0x07, need = 4;
  else
    return 0;
  for (size_t k = 1; k < need; k++) {
    if ((s[k] & 0xC0) != 0x80)
      return 0;
    cp = (cp << 6) | (s[k] & 0x3F);
  }
  len = need;
  return cp;
}

// `missing` is called with each codepoint this pass had to stand in for --
// the ones a reader sees a replacement glyph for, not every uncovered
// codepoint. A skin-tone modifier, a zero-width joiner's tail and the second
// half of a flag are all dropped on purpose, so warning about them would
// teach people to ignore the warning. It rides this walk rather than
// decoding the string again, since the draw path runs it every frame.
template <typename Covered, typename Missing>
inline bool visible_text(const char *text, Covered &&covered,
                         std::string &out, Missing &&missing) {
  if (!text)
    return false;
  size_t i = 0;
  while (text[i] && static_cast<unsigned char>(text[i]) < 0x80)
    i++;
  if (!text[i])
    return false;
  const auto *s = reinterpret_cast<const unsigned char *>(text);
  std::string res(text, i);
  const char *replacement = covered(0xFFFDu) ? "\xEF\xBF\xBD" : "?";
  bool changed = false, joining = false, half_flag = false;
  while (s[i]) {
    size_t len = 0;
    const uint32_t cp = decode_utf8(s + i, len);
    if (len == 0) {
      res += text[i++];
      joining = false;
      continue;
    }
    const char *start = text + i;
    i += len;
    const bool have = cp < 0x80 || covered(cp);
    if (cp == 0x200D) {
      joining = true;
      if (have)
        res.append(start, len);
      else
        changed = true;
      continue;
    }
    if (have) {
      res.append(start, len);
      joining = half_flag = false;
      continue;
    }
    changed = true;
    if (is_invisible_modifier(cp))
      continue;
    if (joining) {
      joining = false;
      continue;
    }
    if (cp >= 0x1F1E6 && cp <= 0x1F1FF) {
      half_flag = !half_flag;
      if (!half_flag)
        continue;
    } else {
      half_flag = false;
    }
    res += replacement;
    missing(cp);
  }
  if (!changed)
    return false;
  out = std::move(res);
  return true;
}

template <typename Covered>
inline bool visible_text(const char *text, Covered &&covered,
                         std::string &out) {
  return visible_text(text, covered, out, [](uint32_t) {});
}

} // namespace afterhours::font_coverage

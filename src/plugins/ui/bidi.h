#pragma once
// Implicit UAX #9 per laid-out line; wrapping first decides rows logically.
// A neutral on a soft break therefore takes line, not paragraph, context.
// No N0 bracket pairs, isolates, or explicit embeddings/overrides; controls
// ride the preceding cluster so logical offsets don't lose them.

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "arabic_shaping.h"
#include "text_units.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {
namespace bidi {

enum struct Class { L, R, AL, EN, ES, ET, AN, CS, NSM, BN, B, S, WS, ON };

// Partial UAX #9 table for drawable scripts; other letters default L.
inline Class class_of(uint32_t cp) {
  const auto in = [cp](uint32_t a, uint32_t b) { return cp >= a && cp <= b; };
  if (cp < 0x80) {
    if (in('A', 'Z') || in('a', 'z'))
      return Class::L;
    if (in('0', '9'))
      return Class::EN;
    if (cp == ' ')
      return Class::WS;
    if (cp == '\t' || cp == 0x0B)
      return Class::S;
    if (cp == '\n' || cp == '\r')
      return Class::B;
    if (cp == 0x0C)
      return Class::WS;
    if (in(0x1C, 0x1E))
      return Class::B;
    if (cp == 0x1F)
      return Class::S;
    if (cp < 0x20 || cp == 0x7F)
      return Class::BN;
    if (cp == '#' || cp == '$' || cp == '%')
      return Class::ET;
    if (cp == '+' || cp == '-')
      return Class::ES;
    if (cp == ',' || cp == '.' || cp == '/' || cp == ':')
      return Class::CS;
    return Class::ON;
  }
  if (cp <= 0x00FF) {
    if (cp == 0x85)
      return Class::B;
    if (cp < 0xA0 || cp == 0xAD)
      return Class::BN;
    if (cp == 0xA0)
      return Class::CS;
    if (in(0xA2, 0xA5) || cp == 0xB0 || cp == 0xB1)
      return Class::ET;
    if (cp == 0xB2 || cp == 0xB3 || cp == 0xB9)
      return Class::EN;
    if (cp == 0xAA || cp == 0xB5 || cp == 0xBA || in(0xC0, 0xD6) ||
        in(0xD8, 0xF6) || in(0xF8, 0xFF))
      return Class::L;
    return Class::ON;
  }
  // Marks first: several sit inside strong blocks.
  if (in(0x0300, 0x036F) || in(0x0483, 0x0489) || in(0x0591, 0x05BD) ||
      cp == 0x05BF || in(0x05C1, 0x05C2) || in(0x05C4, 0x05C5) ||
      cp == 0x05C7 || in(0x0610, 0x061A) || in(0x064B, 0x065F) ||
      cp == 0x0670 || in(0x06D6, 0x06DC) || in(0x06DF, 0x06E4) ||
      in(0x06E7, 0x06E8) || in(0x06EA, 0x06ED) || cp == 0x0711 ||
      in(0x0730, 0x074A) || in(0x07A6, 0x07B0) || in(0x07EB, 0x07F3) ||
      cp == 0x07FD || in(0x0816, 0x0819) || in(0x081B, 0x0823) ||
      in(0x0825, 0x0827) || in(0x0829, 0x082D) || in(0x0859, 0x085B) ||
      in(0x0897, 0x089F) || in(0x08CA, 0x08E1) || in(0x08E3, 0x0902) ||
      in(0x1AB0, 0x1AFF) || in(0x1DC0, 0x1DFF) || in(0x20D0, 0x20F0) ||
      in(0x302A, 0x302D) || in(0x3099, 0x309A) || in(0xFB1E, 0xFB1E) ||
      in(0xFE00, 0xFE0F) || in(0xFE20, 0xFE2F) || in(0xE0100, 0xE01EF))
    return Class::NSM;
  if (in(0x0590, 0x05FF))
    return Class::R;
  if (in(0xFB1D, 0xFB4F))
    return cp == 0xFB29 ? Class::ES : Class::R;
  if (in(0x0600, 0x08FF) || in(0xFB50, 0xFDFF) || in(0xFE70, 0xFEFC)) {
    if (in(0x0600, 0x0605) || in(0x0660, 0x0669) || in(0x066B, 0x066C) ||
        cp == 0x06DD || in(0x0890, 0x0891) || cp == 0x08E2)
      return Class::AN;
    if (in(0x06F0, 0x06F9))
      return Class::EN;
    if (in(0x0609, 0x060A) || cp == 0x066A)
      return Class::ET;
    if (cp == 0x060C)
      return Class::CS;
    if (in(0x0606, 0x0607) || in(0x060E, 0x060F) || cp == 0x06DE ||
        cp == 0x06E9 || in(0x07F6, 0x07F9) || in(0xFD3E, 0xFD4F) ||
        cp == 0xFDCF || in(0xFDFD, 0xFDFF))
      return Class::ON;
    if (in(0x07C0, 0x07FF) || in(0x0800, 0x085F))
      return Class::R;
    return Class::AL;
  }
  if (in(0x2000, 0x200A) || cp == 0x2028 || cp == 0x205F || cp == 0x3000 ||
      cp == 0x1680)
    return Class::WS;
  if (cp == 0x2029)
    return Class::B;
  if (cp == 0x200E)
    return Class::L; // left-to-right mark, a strong character in its own right
  if (cp == 0x200F)
    return Class::R;
  if (in(0x200B, 0x200D) || in(0x202A, 0x202E) || in(0x2060, 0x206F) ||
      cp == 0xFEFF || cp == 0x180E)
    return Class::BN; // explicit controls and isolates, not interpreted
  if (cp == 0x202F || cp == 0x2044)
    return Class::CS;
  if (in(0x2030, 0x2034) || in(0x20A0, 0x20C0))
    return Class::ET;
  if (cp == 0x2212 || in(0x207A, 0x207B) || in(0x208A, 0x208B))
    return Class::ES;
  if (cp == 0x2070 || in(0x2074, 0x2079) || in(0x2080, 0x2089))
    return Class::EN;
  if (in(0xFF01, 0xFF5E))
    return class_of(cp - 0xFF01 + '!');
  if (in(0xFFE0, 0xFFE1) || in(0xFFE5, 0xFFE6))
    return Class::ET;
  if (in(0x2000, 0x2BFF) || in(0x3001, 0x303F) || in(0xFE10, 0xFE6F) ||
      in(0xFF00, 0xFF65) || in(0xFFE8, 0xFFFD) || in(0x1F000, 0x1FAFF) ||
      cp == 0x00D7 || cp == 0x00F7)
    return Class::ON;
  return Class::L;
}

inline bool is_strong(Class c) {
  return c == Class::L || c == Class::R || c == Class::AL;
}

// UAX #9 P2/P3; caller override wins.
inline TextDirection paragraph_direction(std::string_view paragraph,
                                         TextDirection override_ = TextDirection::Auto) {
  if (override_ != TextDirection::Auto)
    return override_;
  for (size_t i = 0; i < paragraph.size();) {
    const Class c = class_of(arabic_detail::decode_one(paragraph, i).cp);
    if (c == Class::L)
      return TextDirection::LeftToRight;
    if (c == Class::R || c == Class::AL)
      return TextDirection::RightToLeft;
  }
  return TextDirection::LeftToRight;
}

// Direction comes from the paragraph, even if a row starts with a path.
inline std::pair<size_t, size_t> paragraph_range(std::string_view text,
                                                 size_t pos) {
  pos = std::min(pos, text.size());
  size_t begin = pos;
  while (begin > 0 && text[begin - 1] != '\n')
    begin--;
  size_t end = pos;
  while (end < text.size() && text[end] != '\n')
    end++;
  return {begin, end};
}

inline TextDirection direction_at(std::string_view text, size_t pos,
                                  TextDirection override_ = TextDirection::Auto) {
  if (override_ != TextDirection::Auto)
    return override_;
  const auto [begin, end] = paragraph_range(text, pos);
  return paragraph_direction(text.substr(begin, end - begin));
}

// LTR keeps old slicing; Arabic-Indic digits alone do not qualify.
inline bool needs_ordering(std::string_view text, TextDirection direction) {
  if (direction == TextDirection::RightToLeft)
    return true;
  bool any_high = false;
  for (unsigned char c : text)
    any_high |= c >= 0x80;
  if (!any_high)
    return false;
  for (size_t i = 0; i < text.size();) {
    const Class c = class_of(arabic_detail::decode_one(text, i).cp);
    if (c == Class::R || c == Class::AL)
      return true;
  }
  return false;
}

struct Cluster {
  std::string text; // what draws: shaped, and mirrored if it had to be
  size_t logical_begin = 0;
  size_t logical_end = 0;
  int level = 0;
  size_t style = 0; // index into the runs the caller handed in
  bool object = false;

  [[nodiscard]] bool right_to_left() const { return (level & 1) != 0; }
};

struct Line {
  TextDirection direction = TextDirection::LeftToRight;
  size_t logical_begin = 0;
  size_t logical_end = 0;
  std::vector<Cluster> clusters; // visual order

  [[nodiscard]] std::string visual_text() const {
    std::string out;
    for (const Cluster &c : clusters)
      out += c.text;
    return out;
  }
  [[nodiscard]] bool empty() const { return clusters.empty(); }
};

// Inline objects are U+FFFC (ON), so neutrals decide their side.
struct SourceRun {
  std::string_view text;
  size_t logical_begin = 0;
  size_t style = 0;
  bool object = false;
};

namespace detail {

struct Item {
  uint32_t cp = 0;
  std::vector<uint32_t> trailing; // marks, controls, the rest of a grapheme
  size_t begin = 0;
  size_t end = 0;
  size_t style = 0;
  bool object = false;
  Class original = Class::ON;
  int level = 0;
  std::string raw; // objects only: the source spelling, drawn as a box
};

inline uint32_t mirror(uint32_t cp) {
  static constexpr std::pair<uint32_t, uint32_t> pairs[] = {
      {'(', ')'}, {'[', ']'}, {'{', '}'}, {'<', '>'}, {0x00AB, 0x00BB},
      {0x2039, 0x203A}, {0x3008, 0x3009}, {0x300A, 0x300B},
      {0x300C, 0x300D}, {0x300E, 0x300F}, {0x3010, 0x3011},
      {0x3014, 0x3015}, {0x3016, 0x3017}, {0x3018, 0x3019},
      {0x301A, 0x301B}, {0xFE59, 0xFE5A}, {0xFE5B, 0xFE5C},
      {0xFE5D, 0xFE5E}, {0xFF62, 0xFF63}, {0x27E8, 0x27E9},
      {0x27EA, 0x27EB}, {0x27EC, 0x27ED}, {0x27EE, 0x27EF},
      {0x2983, 0x2984}, {0x2985, 0x2986}, {0x2987, 0x2988},
      {0x2989, 0x298A}, {0x298B, 0x298C}, {0x298D, 0x298E},
      {0x298F, 0x2990}, {0x2991, 0x2992}, {0x2993, 0x2994},
      {0x2995, 0x2996}, {0x2997, 0x2998}, {0x0F3A, 0x0F3B},
      {0x0F3C, 0x0F3D}, {0x169B, 0x169C}, {0x2045, 0x2046},
      {0x2E22, 0x2E23}, {0x2E24, 0x2E25}, {0x2E26, 0x2E27},
      {0x2E28, 0x2E29},
  };
  for (const auto &[a, b] : pairs) {
    if (cp == a)
      return b;
    if (cp == b)
      return a;
  }
  return cp;
}

inline std::vector<Item> items_for(const std::vector<SourceRun> &runs) {
  std::vector<Item> items;
  for (const SourceRun &run : runs) {
    if (run.text.empty())
      continue;
    if (run.object) {
      items.push_back({0xFFFC, {}, run.logical_begin,
                       run.logical_begin + run.text.size(), run.style, true,
                       Class::ON, 0, std::string(run.text)});
      continue;
    }
    // Graphemes, so a click cannot land inside a flag or pointed letter.
    for (size_t i = 0; i < run.text.size();) {
      const size_t end = next_grapheme_end(run.text, i);
      const auto cps = arabic_detail::decode_with_offsets(
          run.text.substr(i, end - i), run.logical_begin + i);
      i = end;
      if (cps.empty())
        continue;
      Item item;
      item.cp = cps[0].cp;
      for (size_t k = 1; k < cps.size(); ++k)
        item.trailing.push_back(cps[k].cp);
      item.begin = cps[0].begin;
      item.end = cps.back().end;
      item.style = run.style;
      item.original = class_of(item.cp);
      // Joiner/non-joiner stay visible to the shaper.
      const bool rides =
          (item.original == Class::NSM || item.original == Class::BN) &&
          item.cp != 0x200C && item.cp != 0x200D && !items.empty() &&
          !items.back().object && items.back().style == run.style;
      if (rides) {
        items.back().trailing.push_back(item.cp);
        for (uint32_t t : item.trailing)
          items.back().trailing.push_back(t);
        items.back().end = item.end;
        continue;
      }
      items.push_back(std::move(item));
    }
  }
  return items;
}

inline void resolve_levels(std::vector<Item> &items, bool rtl) {
  const int base = rtl ? 1 : 0;
  const Class sos = rtl ? Class::R : Class::L;
  std::vector<size_t> active;
  for (size_t i = 0; i < items.size(); ++i)
    if (items[i].original != Class::BN)
      active.push_back(i);
  std::vector<Class> type;
  type.reserve(active.size());
  for (size_t i : active)
    type.push_back(items[i].original);
  const size_t n = type.size();

  // W1.
  for (size_t i = 0; i < n; ++i)
    if (type[i] == Class::NSM)
      type[i] = i == 0 ? sos : type[i - 1];
  const auto strong_before = [&](size_t i) {
    while (i > 0) {
      i--;
      if (is_strong(type[i]))
        return type[i];
    }
    return sos;
  };
  // W2, then W3 (AL becomes R below).
  for (size_t i = 0; i < n; ++i)
    if (type[i] == Class::EN && strong_before(i) == Class::AL)
      type[i] = Class::AN;
  for (Class &c : type)
    if (c == Class::AL)
      c = Class::R;
  // W4, from a snapshot so "1,,2" is not one number.
  {
    const std::vector<Class> before = type;
    for (size_t i = 1; i + 1 < n; ++i) {
      if (before[i] == Class::CS && before[i - 1] == before[i + 1] &&
          (before[i - 1] == Class::EN || before[i - 1] == Class::AN))
        type[i] = before[i - 1];
      else if (before[i] == Class::ES && before[i - 1] == Class::EN &&
               before[i + 1] == Class::EN)
        type[i] = Class::EN;
    }
  }
  // W5.
  for (size_t i = 0; i < n;) {
    if (type[i] != Class::ET) {
      i++;
      continue;
    }
    size_t j = i;
    while (j < n && type[j] == Class::ET)
      j++;
    if ((i > 0 && type[i - 1] == Class::EN) ||
        (j < n && type[j] == Class::EN))
      for (size_t k = i; k < j; ++k)
        type[k] = Class::EN;
    i = j;
  }
  // W6, W7.
  for (Class &c : type)
    if (c == Class::ET || c == Class::ES || c == Class::CS)
      c = Class::ON;
  for (size_t i = 0; i < n; ++i)
    if (type[i] == Class::EN && strong_before(i) == Class::L)
      type[i] = Class::L;

  // N1/N2; numbers count as R here.
  const auto neutral = [](Class c) {
    return c == Class::ON || c == Class::WS || c == Class::S || c == Class::B;
  };
  const auto direction_of = [](Class c) {
    return c == Class::EN || c == Class::AN ? Class::R : c;
  };
  for (size_t i = 0; i < n;) {
    if (!neutral(type[i])) {
      i++;
      continue;
    }
    size_t j = i;
    while (j < n && neutral(type[j]))
      j++;
    const Class before = i == 0 ? sos : direction_of(type[i - 1]);
    const Class after = j >= n ? sos : direction_of(type[j]);
    const Class settled =
        before == after && (before == Class::L || before == Class::R) ? before
                                                                       : sos;
    for (size_t k = i; k < j; ++k)
      type[k] = settled;
    i = j;
  }

  // I1/I2.
  for (size_t k = 0; k < n; ++k) {
    int level = base;
    if (!rtl) {
      if (type[k] == Class::R)
        level += 1;
      else if (type[k] == Class::AN || type[k] == Class::EN)
        level += 2;
    } else if (type[k] == Class::L || type[k] == Class::EN ||
               type[k] == Class::AN) {
      level += 1;
    }
    items[active[k]].level = level;
  }
  int carried = base;
  for (Item &item : items) {
    if (item.original == Class::BN)
      item.level = carried;
    else
      carried = item.level;
  }

  // L1: separators and trailing whitespace return to base level.
  for (size_t i = 0; i < items.size(); ++i) {
    if (items[i].original == Class::S || items[i].original == Class::B)
      items[i].level = base;
    if (items[i].original != Class::WS)
      continue;
    size_t j = i;
    while (j < items.size() && (items[j].original == Class::WS ||
                                items[j].original == Class::BN))
      j++;
    if (j >= items.size() || items[j].original == Class::S ||
        items[j].original == Class::B)
      for (size_t k = i; k < j; ++k)
        items[k].level = base;
    i = j > i ? j - 1 : i;
  }
}

} // namespace detail

// Direction should already be resolved against the paragraph.
inline Line order_source_runs(const std::vector<SourceRun> &runs,
                              TextDirection direction = TextDirection::Auto) {
  Line line;
  if (runs.empty())
    return line;
  line.logical_begin = runs.front().logical_begin;
  line.logical_end = runs.back().logical_begin + runs.back().text.size();
  if (direction == TextDirection::Auto) {
    std::string joined;
    for (const SourceRun &r : runs)
      joined += r.text;
    direction = paragraph_direction(joined);
  }
  line.direction = direction;
  std::vector<detail::Item> items = detail::items_for(runs);
  detail::resolve_levels(items, direction == TextDirection::RightToLeft);

  // Shape within a style; colour/weight boundaries break joining.
  for (size_t i = 0; i < items.size();) {
    if (items[i].object) {
      line.clusters.push_back({items[i].raw, items[i].begin, items[i].end,
                               items[i].level, items[i].style, true});
      i++;
      continue;
    }
    size_t j = i;
    std::vector<uint32_t> bases;
    while (j < items.size() && !items[j].object &&
           items[j].style == items[i].style) {
      bases.push_back(items[j].cp);
      j++;
    }
    for (const auto &shaped : arabic_detail::shape_bases(bases)) {
      const detail::Item &first = items[i + shaped.index];
      const detail::Item &last = items[i + shaped.index + shaped.consumed - 1];
      Cluster cluster;
      cluster.logical_begin = first.begin;
      cluster.logical_end = last.end;
      cluster.level = first.level;
      cluster.style = first.style;
      // L4 mirroring, base codepoint only.
      arabic_detail::encode(cluster.text, cluster.right_to_left() &&
                                                  shaped.consumed == 1
                                              ? detail::mirror(shaped.cp)
                                              : shaped.cp);
      for (size_t k = 0; k < shaped.consumed; ++k)
        for (uint32_t t : items[i + shaped.index + k].trailing)
          arabic_detail::encode(cluster.text, t);
      line.clusters.push_back(std::move(cluster));
    }
    i = j;
  }

  // L2; no odd level means bare numbers do not reverse.
  int highest = 0;
  int lowest_odd = 1 << 20;
  for (const Cluster &c : line.clusters) {
    highest = std::max(highest, c.level);
    if (c.right_to_left())
      lowest_odd = std::min(lowest_odd, c.level);
  }
  for (int level = highest; level >= lowest_odd; level--) {
    for (size_t i = 0; i < line.clusters.size();) {
      if (line.clusters[i].level < level) {
        i++;
        continue;
      }
      size_t j = i;
      while (j < line.clusters.size() && line.clusters[j].level >= level)
        j++;
      std::reverse(line.clusters.begin() + static_cast<long>(i),
                   line.clusters.begin() + static_cast<long>(j));
      i = j;
    }
  }
  return line;
}

inline Line order_line(std::string_view logical, size_t logical_begin = 0,
                       TextDirection direction = TextDirection::Auto) {
  if (logical.empty()) {
    Line line;
    line.direction = direction == TextDirection::Auto
                         ? TextDirection::LeftToRight
                         : direction;
    line.logical_begin = line.logical_end = logical_begin;
    return line;
  }
  return order_source_runs({{logical, logical_begin, 0, false}}, direction);
}

// Unwrapped text only; wrapping callers must order their rows.
inline std::string visual_text(std::string_view text,
                               TextDirection override_ = TextDirection::Auto) {
  std::string out;
  size_t begin = 0;
  while (begin <= text.size()) {
    const size_t nl = text.find('\n', begin);
    const size_t end = nl == std::string_view::npos ? text.size() : nl;
    const std::string_view paragraph = text.substr(begin, end - begin);
    const TextDirection direction = paragraph_direction(paragraph, override_);
    out += needs_ordering(paragraph, direction)
               ? order_line(paragraph, begin, direction).visual_text()
               : shape_arabic_logical(paragraph);
    if (nl == std::string_view::npos)
      break;
    out += '\n';
    begin = nl + 1;
  }
  return out;
}

inline std::vector<TextSpan> visual_spans(const Line &line,
                                          const std::vector<TextSpan> &styles,
                                          std::string_view joined) {
  std::vector<TextSpan> out;
  for (const Cluster &cluster : line.clusters) {
    // Only logical neighbours can merge, or the range would claim other text.
    const bool merges = !out.empty() && !cluster.object &&
                        !out.back().object &&
                        out.back().bidi_level == cluster.level &&
                        out.back().paragraph_direction == line.direction &&
                        cluster.style < styles.size() &&
                        out.back().color.r == styles[cluster.style].color.r &&
                        out.back().color.g == styles[cluster.style].color.g &&
                        out.back().color.b == styles[cluster.style].color.b &&
                        out.back().color.a == styles[cluster.style].color.a &&
                        out.back().weight == styles[cluster.style].weight &&
                        (cluster.logical_begin == out.back().logical_end ||
                         cluster.logical_end == out.back().logical_begin);
    if (merges) {
      TextSpan &run = out.back();
      run.text += cluster.text;
      run.logical_begin = std::min(run.logical_begin, cluster.logical_begin);
      run.logical_end = std::max(run.logical_end, cluster.logical_end);
      continue;
    }
    TextSpan run = cluster.style < styles.size() ? styles[cluster.style]
                                                 : TextSpan{};
    run.text = cluster.text;
    run.logical_begin = cluster.logical_begin;
    run.logical_end = cluster.logical_end;
    run.logical_text.clear();
    run.bidi_level = cluster.level;
    run.paragraph_direction = line.direction;
    if (!cluster.object)
      run.object.reset();
    out.push_back(std::move(run));
  }
  for (TextSpan &run : out) {
    if (run.logical_end <= joined.size() &&
        run.logical_begin <= run.logical_end) {
      const std::string logical(joined.substr(
          run.logical_begin, run.logical_end - run.logical_begin));
      if (logical != run.text)
        run.logical_text = logical;
    }
  }
  return out;
}

// Prefix edges, not summed widths: backends charge spacing at joins.
template <typename MeasureFn>
inline std::vector<float> cluster_edges(const Line &line, MeasureFn &&measure) {
  std::vector<float> edges;
  edges.reserve(line.clusters.size() + 1);
  edges.push_back(0.f);
  std::string prefix;
  for (const Cluster &c : line.clusters) {
    prefix += c.text;
    edges.push_back(measure(prefix));
  }
  return edges;
}


// Cluster and hit half decide; an RTL left edge is its logical end.
template <typename MeasureFn>
inline size_t offset_at_x(const Line &line, float x, MeasureFn &&measure) {
  if (line.clusters.empty())
    return line.logical_begin;
  const std::vector<float> edges = cluster_edges(line, measure);
  size_t i = line.clusters.size() - 1;
  for (size_t k = 0; k < line.clusters.size(); ++k)
    if (x < edges[k + 1] || k + 1 == line.clusters.size()) {
      i = k;
      break;
    }
  const Cluster &c = line.clusters[i];
  const bool left_half = x <= (edges[i] + edges[i + 1]) * 0.5f;
  if (c.right_to_left())
    return left_half ? c.logical_end : c.logical_begin;
  return left_half ? c.logical_begin : c.logical_end;
}

// No caret affinity: use the cluster starting at, or containing, offset.
template <typename MeasureFn>
inline float caret_x(const Line &line, size_t offset, MeasureFn &&measure) {
  if (line.clusters.empty())
    return 0.f;
  offset = std::clamp(offset, line.logical_begin, line.logical_end);
  const std::vector<float> edges = cluster_edges(line, measure);
  for (size_t i = 0; i < line.clusters.size(); ++i) {
    const Cluster &c = line.clusters[i];
    if (offset >= c.logical_begin && offset < c.logical_end)
      return c.right_to_left() ? edges[i + 1] : edges[i];
  }
  for (size_t i = 0; i < line.clusters.size(); ++i) {
    const Cluster &c = line.clusters[i];
    if (offset == c.logical_end)
      return c.right_to_left() ? edges[i] : edges[i + 1];
  }
  return line.direction == TextDirection::RightToLeft ? edges.front()
                                                       : edges.back();
}

// One logical range can cover several disjoint visual bands.
template <typename MeasureFn>
inline std::vector<RectangleType>
selection_rects(const Line &line, size_t begin, size_t end, Vector2Type origin,
                float line_height, MeasureFn &&measure) {
  std::vector<RectangleType> rects;
  if (begin >= end || line.clusters.empty())
    return rects;
  const std::vector<float> edges = cluster_edges(line, measure);
  for (size_t i = 0; i < line.clusters.size();) {
    const Cluster &c = line.clusters[i];
    if (c.logical_end <= begin || c.logical_begin >= end) {
      i++;
      continue;
    }
    size_t j = i + 1;
    while (j < line.clusters.size() &&
           line.clusters[j].logical_end > begin &&
           line.clusters[j].logical_begin < end)
      j++;
    rects.push_back(RectangleType{origin.x + edges[i], origin.y,
                                  edges[j] - edges[i], line_height});
    i = j;
  }
  return rects;
}

} // namespace bidi

// Pure Arabic keeps its old result; do not use this before wrapping.
inline std::string shape_arabic(std::string_view text) {
  return bidi::visual_text(text);
}

inline std::vector<TextSpan> shape_spans(const std::vector<TextSpan> &spans,
                                         TextDirection override_ = TextDirection::Auto) {
  std::string joined;
  for (const auto &s : spans)
    joined += s.text;
  std::vector<TextSpan> out;
  size_t begin = 0;
  while (begin <= joined.size()) {
    const size_t nl = joined.find('\n', begin);
    const size_t end = nl == std::string::npos ? joined.size() : nl;
    const std::string_view paragraph =
        std::string_view(joined).substr(begin, end - begin);
    const TextDirection direction = bidi::paragraph_direction(paragraph, override_);
    std::vector<bidi::SourceRun> runs;
    size_t pos = 0;
    for (size_t i = 0; i < spans.size(); ++i) {
      const size_t span_end = pos + spans[i].text.size();
      const size_t from = std::max(pos, begin);
      const size_t to = std::min(span_end, end);
      if (from < to)
        runs.push_back({std::string_view(joined).substr(from, to - from), from,
                        i, spans[i].object.has_value()});
      pos = span_end;
    }
    if (!runs.empty()) {
      if (bidi::needs_ordering(paragraph, direction)) {
        auto visual = bidi::visual_spans(
            bidi::order_source_runs(runs, direction), spans, joined);
        out.insert(out.end(), std::make_move_iterator(visual.begin()),
                   std::make_move_iterator(visual.end()));
      } else {
        for (const auto &run : runs) {
          TextSpan span = spans[run.style];
          span.text = run.object ? std::string(run.text)
                                 : shape_arabic_logical(run.text);
          span.logical_begin = run.logical_begin;
          span.logical_end = run.logical_begin + run.text.size();
          span.logical_text =
              span.text == run.text ? std::string{} : std::string(run.text);
          span.bidi_level = 0;
          span.paragraph_direction = direction;
          out.push_back(std::move(span));
        }
      }
    }
    if (nl == std::string::npos)
      break;
    TextSpan break_span = spans.empty() ? TextSpan{} : spans.back();
    break_span.text = "\n";
    break_span.object.reset();
    break_span.logical_begin = nl;
    break_span.logical_end = nl + 1;
    break_span.logical_text.clear();
    break_span.bidi_level = 0;
    break_span.paragraph_direction = direction;
    out.push_back(std::move(break_span));
    begin = nl + 1;
  }
  return out;
}

} // namespace ui
} // namespace afterhours

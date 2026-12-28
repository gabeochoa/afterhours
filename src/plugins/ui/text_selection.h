#pragma once

#include <list>
#include <type_traits>
#include <unordered_map>

#include "text_units.h"

// Text selection geometry, with no graphics backend.
//
// Everything here works off `measure`, a callable from string to pixel width,
// rather than a Font. That keeps the header buildable under any backend --
// including the recording one used by the tests, where text_input's own caret
// and selection code cannot go, since that code needs a FontManager the test
// harness has no way to construct.
//
// Offsets are byte offsets into the JOINED text of the wrapped lines: the
// lines concatenated with '\n' between them, which is what joined_text()
// returns. For content whose line breaks are all hard ('\n' in the source, as
// in a diff) that is byte-identical to the source text. Soft wrapping inserts
// breaks the source did not have -- see the note on joined_text.

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../ecs.h"
#include "../../measure_memo.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {

// Byte length of the UTF-8 character starting at `pos`. Lives here rather than
// in text_input/utils.h so that selection geometry does not have to depend on
// the editing module; text_input pulls it back in with a using-declaration.
inline size_t utf8_char_length(const std::string &str, size_t pos) {
  if (pos >= str.size())
    return 0;
  unsigned char c = static_cast<unsigned char>(str[pos]);
  if ((c & 0x80) == 0)
    return 1; // ASCII
  if ((c & 0xE0) == 0xC0)
    return 2; // 2-byte
  if ((c & 0xF0) == 0xE0)
    return 3; // 3-byte (CJK)
  if ((c & 0xF8) == 0xF0)
    return 4; // 4-byte (emoji)
  return 1;
}

namespace detail {

// One visual line, as coloured runs.
using TextRunLine = std::vector<TextSpan>;

// A measure may take the whole run -- face, weight and slant -- or, as every
// caller before families did, only its weight. Both spellings keep working;
// the run one is what lets a mono stretch be measured in the mono face.
template <typename MeasureFn>
inline float measure_run(MeasureFn &measure, const std::string &text,
                         const TextSpan &run) {
  if constexpr (std::is_invocable_v<MeasureFn &, const std::string &,
                                     const TextSpan &>)
    return measure(text, run);
  else
    return measure(text, run.weight);
}
inline bool same_face(const TextSpan &a, const TextSpan &b) {
  return a.weight == b.weight && a.face == b.face && a.italic == b.italic;
}

// Greedy word-wrap over styled runs. Over-wide words break between graphemes;
// '\n' is a hard break, so '\n\n' leaves a blank line.
//
// `measure(text, weight)` returns the pixel width of `text` in that weight.
// It is called on the largest same-weight stretch of a candidate line rather
// than per word -- measure_text spaces BETWEEN characters, so summing pieces
// loses one spacing per join and drifts further off with every piece. A line
// of uniform weight is therefore still measured in a single call, exactly as
// before weights existed; only a genuine weight boundary costs a join.
//
// The single wrapping primitive is wrap_ranges, over source byte offsets;
// this and wrap_text_to_width both slice its ranges, so plain and styled break
// identically by construction.
struct WrappedLine {
  size_t begin = 0;
  size_t end = 0;
  float width = 0.f;
};

// Wrapped runs and where each line came from. The ranges are the half a
// caller mapping bytes back to the screen cannot do without: a soft break
// consumes the whitespace it broke at, so the lines alone do not add up to
// the source and every app that needed the mapping was reconstructing it
// with ordered substring searches.
struct WrappedRuns {
  std::vector<TextRunLine> lines;
  std::vector<WrappedLine> ranges;
};

namespace wrap_memo {

// LRU on content + width, same shape as measure_memo. The draw path otherwise
// re-wraps unchanged text every frame, which hanabi measured as their biggest
// allocation site.
constexpr std::size_t kMaxEntries = 512;

struct Entry {
  std::uint64_t key;
  std::uint64_t generation = 0;
  WrappedRuns wrapped;
};

inline std::list<Entry> &lru() {
  static std::list<Entry> l;
  return l;
}
inline std::unordered_map<std::uint64_t, std::list<Entry>::iterator> &index() {
  static std::unordered_map<std::uint64_t, std::list<Entry>::iterator> m;
  return m;
}
inline std::uint64_t &hits() {
  static std::uint64_t n = 0;
  return n;
}
inline std::uint64_t &misses() {
  static std::uint64_t n = 0;
  return n;
}

// Everything the wrap depends on is in the key: the runs, the width, the
// face, the size, the spacing and the squeeze. Omitting the size served one
// size's line breaks to every other size of the same text, and a squeeze
// changes the breaks in exactly the same way.
inline std::uint64_t hash_wrap_question(float max_width, float font_size,
                                        float spacing,
                                        const std::string &font_name,
                                        float horizontal_scale,
                                        std::uint64_t h,
                                        bool tabular_numbers = false) {
  const auto mix = [&h](std::uint64_t v) {
    h ^= v;
    h *= 1099511628211ull;
  };
  for (unsigned char c : font_name)
    mix(c);
  mix(static_cast<std::uint64_t>(max_width * 64.f));
  mix(static_cast<std::uint64_t>(font_size * 64.f));
  // Signed: em tracking can tighten past zero, and a negative spacing
  // cast straight to unsigned isn't a key, it's undefined territory.
  mix(static_cast<std::uint64_t>(static_cast<std::int64_t>(spacing * 64.f)));
  mix(static_cast<std::uint64_t>(horizontal_scale * 4096.f));
  mix(tabular_numbers ? 0x7ab1ull : 0x9a1ull); // digits widen, breaks move
  return h;
}

inline std::uint64_t hash_wrap_run(std::string_view text, colors::FontWeight weight,
                                   Color color, const InlineObject *object,
                                   std::uint64_t h, std::string_view face = {},
                                   bool italic = false) {
  const auto mix = [&h](std::uint64_t v) {
    h ^= v;
    h *= 1099511628211ull;
  };
  for (unsigned char c : text)
    mix(c);
  mix(0xff); // run boundary, so ["ab"]["c"] and ["a"]["bc"] differ
  mix(static_cast<std::uint64_t>(weight));
  for (unsigned char c : face)
    mix(c);
  mix(italic ? 0x17a11cull : 0ull);
  mix(color.r | (color.g << 8) | (color.b << 16) | (color.a << 24));
  if (object) {
    for (unsigned char c : object->key) mix(c);
    mix(static_cast<std::uint64_t>(object->width_em * 4096.f));
  }
  return h;
}

inline std::uint64_t key_for(const std::vector<TextSpan> &runs,
                             float max_width, float font_size, float spacing,
                             const std::string &font_name,
                             float horizontal_scale = 1.f,
                             bool tabular_numbers = false) {
  std::uint64_t h = 1469598103934665603ull;
  for (const auto &r : runs)
    h = hash_wrap_run(r.text, r.weight, r.color,
                      r.object ? &*r.object : nullptr, h, r.face, r.italic);
  return hash_wrap_question(max_width, font_size, spacing, font_name,
                            horizontal_scale, h, tabular_numbers);
}

// A plain label is the one-run case, and this is that key without first
// copying the whole label into a span to ask. The render path asks every
// frame, so the copy would cost more than the memo saves.
inline std::uint64_t key_for_text(std::string_view text, Color color,
                                  float max_width, float font_size,
                                  float spacing, const std::string &font_name,
                                  float horizontal_scale = 1.f,
                                  bool tabular_numbers = false) {
  const std::uint64_t h = hash_wrap_run(
      text, colors::FontWeight::Regular, color, nullptr,
      1469598103934665603ull);
  return hash_wrap_question(max_width, font_size, spacing, font_name,
                            horizontal_scale, h, tabular_numbers);
}

inline const WrappedRuns *lookup(std::uint64_t key) {
  auto &idx = index();
  const auto it = idx.find(key);
  if (it == idx.end()) {
    misses()++;
    return nullptr;
  }
  if (it->second->generation != measure_memo::generation()) {
    lru().erase(it->second);
    idx.erase(it);
    misses()++;
    return nullptr;
  }
  lru().splice(lru().begin(), lru(), it->second);
  hits()++;
  return &it->second->wrapped;
}

inline const WrappedRuns &store(std::uint64_t key, WrappedRuns wrapped) {
  auto &idx = index();
  const auto dup = idx.find(key);
  if (dup != idx.end()) {
    lru().erase(dup->second);
    idx.erase(dup);
  }
  while (idx.size() >= kMaxEntries) {
    idx.erase(lru().back().key);
    lru().pop_back();
  }
  lru().push_front({key, measure_memo::generation(), std::move(wrapped)});
  idx[key] = lru().begin();
  return lru().front().wrapped;
}

inline void clear() {
  lru().clear();
  index().clear();
}

} // namespace wrap_memo

// A place a line may end, and where the next one starts. They differ when
// the break consumes something: the spaces it broke on, or a zero-width
// space, which has done its job by being broken at.
struct BreakOpportunity {
  size_t line_end;
  size_t next_begin;
};

// Break opportunities inside one source line, in order.
//
// Spaces are the familiar one, and they now include the ideographic space
// and the rest of Zs rather than only ' '. U+200B is how Thai text carries
// its own breaks, since Thai doesn't use spaces and this library doesn't
// carry a dictionary. A hyphen or slash breaks after itself. CJK breaks
// between characters, with the prohibitions in unicode_text.h keeping
// closing punctuation and small kana off the start of a line and opening
// punctuation off the end of one. NBSP holds its neighbours together.
inline std::vector<BreakOpportunity>
break_opportunities(std::string_view text, size_t begin, size_t end) {
  std::vector<UnitSpan> graphemes;
  split_graphemes(text.substr(begin, end - begin), graphemes);
  for (UnitSpan &g : graphemes) {
    g.begin += begin;
    g.end += begin;
  }
  const auto cp_of = [&](size_t i) {
    return unicode::codepoint_at(text, graphemes[i].begin);
  };
  std::vector<BreakOpportunity> out;
  for (size_t i = 0; i < graphemes.size();) {
    const uint32_t cp = cp_of(i);
    if (unicode::is_breakable_space(cp)) {
      size_t j = i;
      while (j < graphemes.size() && unicode::is_breakable_space(cp_of(j)))
        ++j;
      if (graphemes[i].begin > begin)
        out.push_back({graphemes[i].begin,
                       j < graphemes.size() ? graphemes[j].begin : end});
      i = j;
      continue;
    }
    if (cp == 0x200B) { // zero-width space
      if (graphemes[i].begin > begin)
        out.push_back({graphemes[i].begin, graphemes[i].end});
      ++i;
      continue;
    }
    if (i + 1 < graphemes.size()) {
      const uint32_t next = cp_of(i + 1);
      if (!unicode::is_breakable_space(next) && next != 0x200B &&
          unicode::may_break_between(cp, next))
        out.push_back({graphemes[i].end, graphemes[i + 1].begin});
    }
    ++i;
  }
  return out;
}

template <typename MeasureRangeFn>
static inline std::vector<WrappedLine>
wrap_ranges(const std::string &text, float max_width,
            MeasureRangeFn &&measure_range) {
  std::vector<WrappedLine> lines;
  size_t source_begin = 0;
  while (true) {
    const size_t nl = text.find('\n', source_begin);
    const size_t source_end = nl == std::string::npos ? text.size() : nl;
    if (measure_range(source_begin, source_end) <= max_width) {
      lines.push_back({source_begin, source_end});
    } else {
      const std::vector<BreakOpportunity> breaks =
          break_opportunities(text, source_begin, source_end);
      size_t begin = source_begin;
      while (begin < source_end) {
        if (measure_range(begin, source_end) <= max_width) {
          lines.push_back({begin, source_end});
          break;
        }
        // The furthest real break that fits. Width only grows as the line
        // does, so this is a binary search rather than a measure per word.
        size_t first = 0;
        while (first < breaks.size() &&
               (breaks[first].line_end <= begin ||
                breaks[first].next_begin <= begin))
          ++first;
        size_t lo = first, hi = breaks.size();
        while (lo < hi) {
          const size_t mid = lo + (hi - lo + 1) / 2;
          if (measure_range(begin, breaks[mid - 1].line_end) <= max_width)
            lo = mid;
          else
            hi = mid - 1;
        }
        if (lo > first) {
          lines.push_back({begin, breaks[lo - 1].line_end});
          begin = breaks[lo - 1].next_begin;
          continue;
        }
        // Nothing real fits: one very long word, Thai without zero-width
        // spaces, or a box narrower than a glyph. Break between graphemes
        // so the text still makes progress, and never inside one.
        std::vector<UnitSpan> graphemes;
        split_graphemes(
            std::string_view(text).substr(begin, source_end - begin),
            graphemes);
        if (graphemes.empty())
          break;
        size_t glo = 1, ghi = graphemes.size();
        while (glo < ghi) {
          const size_t mid = glo + (ghi - glo + 1) / 2;
          if (measure_range(begin, begin + graphemes[mid - 1].end) <=
              max_width)
            glo = mid;
          else
            ghi = mid - 1;
        }
        const size_t line_end = begin + graphemes[glo - 1].end;
        lines.push_back({begin, line_end});
        const bool only_spaces =
            std::string_view(text).substr(begin, line_end - begin).find_first_not_of(" \t") ==
            std::string_view::npos;
        begin = line_end;
        // Spaces at the emergency break are still separators, not
        // indentation for the line after them -- unless spaces are all
        // this line had, in which case eating the rest loses source bytes.
        while (!only_spaces && begin < source_end &&
               unicode::is_breakable_space(
                   unicode::codepoint_at(text, begin)))
          begin += unicode::decode(text, begin).length;
      }
      if (lines.empty() || lines.back().end < source_begin)
        lines.push_back({source_begin, source_end});
    }
    if (nl == std::string::npos)
      return lines;
    source_begin = nl + 1;
  }
}

struct JoinedRuns {
  const std::vector<TextSpan> &runs;
  std::string text;
  std::vector<size_t> run_ends;
  float em_px = 0.f; // font size, so an inline box can be measured

  explicit JoinedRuns(const std::vector<TextSpan> &source, float em = 0.f)
      : runs(source), em_px(em) {
    run_ends.reserve(runs.size());
    for (const auto &run : runs) {
      text += run.text;
      run_ends.push_back(text.size());
    }
  }

  [[nodiscard]] size_t run_at(size_t pos) const {
    return static_cast<size_t>(
        std::upper_bound(run_ends.begin(), run_ends.end(), pos) -
        run_ends.begin());
  }

  [[nodiscard]] colors::FontWeight weight_at(size_t pos) const {
    return runs[std::min(run_at(pos), runs.size() - 1)].weight;
  }

  template <typename MeasureFn>
  float measure_range(size_t begin, size_t end, MeasureFn &&measure) const {
    float total = 0.f;
    size_t seg = begin;
    for (size_t r = run_at(begin); seg < end; r++) {
      const size_t stop = std::min(end, run_ends[r]);
      // An inline object is one box. A range that touches any of it pays
      // for all of it, so wrapping can never keep half a watermelon.
      if (runs[r].object) {
        total += runs[r].object->width_em * em_px;
        seg = stop;
        continue;
      }
      const TextSpan &stretch = runs[run_at(seg)];
      if (stop > seg &&
          (stop == end || runs[run_at(stop)].object ||
           !same_face(runs[run_at(stop)], stretch))) {
        total += measure_run(measure, text.substr(seg, stop - seg), stretch);
        seg = stop;
      }
    }
    return total;
  }

  [[nodiscard]] std::vector<TextSpan> slice(size_t begin, size_t end,
                                            bool merge_same_style) const {
    const auto same_style = [](const TextSpan &a, const TextSpan &b) {
      return a.color.r == b.color.r && a.color.g == b.color.g &&
             a.color.b == b.color.b && a.color.a == b.color.a &&
             same_face(a, b);
    };
    std::vector<TextSpan> out;
    for (size_t pos = begin, r = run_at(begin); pos < end; r++) {
      const size_t stop = std::min(end, run_ends[r]);
      if (stop == pos)
        continue;
      TextSpan part = runs[r];
      part.text = text.substr(pos, stop - pos);
      if (merge_same_style && !part.object && !out.empty() &&
          !out.back().object && same_style(out.back(), part))
        out.back().text += part.text;
      else
        out.push_back(std::move(part));
      pos = stop;
    }
    return out;
  }
};

template <typename MeasureFn>
static inline WrappedRuns
wrap_runs_to_width_ex(const std::vector<TextSpan> &runs, float max_width,
                      MeasureFn &&measure, float em_px = 0.f) {
  const JoinedRuns joined(runs, em_px);
  const auto measure_range = [&](size_t begin, size_t end) {
    return joined.measure_range(begin, end, measure);
  };
  WrappedRuns out;
  out.ranges = wrap_ranges(joined.text, max_width, measure_range);
  out.lines.reserve(out.ranges.size());
  for (const WrappedLine &range : out.ranges)
    out.lines.push_back(joined.slice(range.begin, range.end, true));
  return out;
}

template <typename MeasureFn>
static inline std::vector<TextRunLine>
wrap_runs_to_width(const std::vector<TextSpan> &runs, float max_width,
                   MeasureFn &&measure, float em_px = 0.f) {
  return wrap_runs_to_width_ex(runs, max_width, measure, em_px).lines;
}

// Ellipsised runs, plus how many source bytes survived. The tail is not
// source text, and a caller painting a byte range has to know where the
// real bytes stop or the band runs on under the dots.
struct EllipsizedRuns {
  std::vector<TextSpan> runs;
  size_t keep = 0;
  bool truncated = false;
};

template <typename MeasureFn>
static inline EllipsizedRuns
ellipsize_runs_ex(const std::vector<TextSpan> &runs, float max_width,
                  MeasureFn &&measure, float em_px = 0.f) {
  const JoinedRuns joined(runs, em_px);
  if (runs.empty() || max_width <= 0.f ||
      joined.measure_range(0, joined.text.size(), measure) <= max_width)
    return {runs, joined.text.size(), false};
  const size_t keep = fit_text_prefix(
      joined.text, max_width, [&](const std::string &s) {
        return joined.measure_range(0, s.size(), measure) +
               measure_run(measure, "...",
                           runs[std::min(joined.run_at(s.size()),
                                         runs.size() - 1)]);
      });
  const auto dots = [&] {
    TextSpan span = runs.front();
    span.text = "...";
    span.object.reset();
    return span;
  };
  if (keep == 0)
    return {{dots()}, 0, true};
  std::vector<TextSpan> out = joined.slice(0, keep, false);
  if (out.back().object)
    out.push_back(dots());
  else
    out.back().text += "...";
  return {std::move(out), keep, true};
}

template <typename MeasureFn>
static inline std::vector<TextSpan>
ellipsize_runs(const std::vector<TextSpan> &runs, float max_width,
               MeasureFn &&measure, float em_px = 0.f) {
  return ellipsize_runs_ex(runs, max_width, measure, em_px).runs;
}

// Where each run of a laid-out line starts, and how wide the line is.
// Measured on the JOINED text the way wrap_runs_to_width measures it --
// maximal same-weight stretches, one call each -- because backend
// measurement charges between characters: summing per-run widths loses a
// spacing at every colour boundary and a monospace block's columns drift
// further with every run. Within a stretch a run starts at the stretch's
// own prefix measurement, so a run's offset is where its byte range sits
// in the measurement of the whole line.
template <typename MeasureFn>
static inline std::vector<float>
text_run_offsets(const TextRunLine &line, MeasureFn &&measure,
                 float &total_width, float em_px = 0.f) {
  std::vector<float> offsets(line.size(), 0.f);
  float stretch_x = 0.f;
  for (size_t i = 0; i < line.size();) {
    if (line[i].object) {
      offsets[i] = stretch_x;
      stretch_x += line[i].object->width_em * em_px;
      i++;
      continue;
    }
    size_t j = i;
    std::string joined;
    while (j < line.size() && !line[j].object &&
           same_face(line[j], line[i])) {
      joined += line[j].text;
      j++;
    }
    size_t prefix = 0;
    for (size_t k = i; k < j; k++) {
      offsets[k] = stretch_x + (prefix == 0 ? 0.f : measure_run(measure, joined.substr(0, prefix), line[i]));
      prefix += line[k].text.size();
    }
    stretch_x += measure_run(measure, joined, line[i]);
    i = j;
  }
  total_width = stretch_x;
  return offsets;
}

template <typename MeasureFn>
static inline std::vector<std::string>
wrap_text_to_width(const std::string &text, float max_width,
                   MeasureFn &&measure) {
  if (text.empty() || max_width <= 0.f)
    return {text};
  std::vector<std::string> lines;
  for (const WrappedLine &line :
       wrap_ranges(text, max_width, [&](size_t begin, size_t end) {
         return measure(text.substr(begin, end - begin));
       }))
    lines.push_back(text.substr(line.begin, line.end - line.begin));
  return lines;
}

template <typename MeasureFn>
static inline std::vector<WrappedLine>
wrap_lines(const std::string &text, float max_width, MeasureFn &&measure) {
  std::vector<WrappedLine> lines =
      max_width <= 0.f
          ? std::vector<WrappedLine>{{0, text.size()}}
          : wrap_ranges(text, max_width, [&](size_t begin, size_t end) {
              return measure(text.substr(begin, end - begin));
            });
  for (WrappedLine &line : lines)
    if (line.end > line.begin)
      line.width = measure(text.substr(line.begin, line.end - line.begin));
  return lines;
}

// Wrap-aware text measurement: the pixel width/height and line count of `text`
// laid out within `max_width` (wrap_text_to_width already honors hard newlines).
// The reusable answer to "how tall is this wrapped paragraph?" so apps stop
// hand-rolling height estimates. `measure2d(str)` returns the {w,h} of a line.
struct WrappedTextMetrics {
  float width = 0.f;  // widest resulting line
  float height = 0.f; // line_count * single-line height
  int line_count = 0;
};
template <typename Measure2DFn>
static inline WrappedTextMetrics
measure_wrapped(const std::string &text, float max_width,
                Measure2DFn &&measure2d) {
  std::vector<std::string> lines = wrap_text_to_width(
      text, max_width, [&](const std::string &s) { return measure2d(s).x; });
  WrappedTextMetrics m;
  m.line_count = static_cast<int>(lines.size());
  // Line height from a representative non-empty line (blank lines still occupy
  // one line of height); fall back to the whole-text measure.
  float line_h = 0.f;
  for (const auto &l : lines) {
    Vector2Type ls = measure2d(l);
    m.width = std::max(m.width, ls.x);
    if (!l.empty())
      line_h = std::max(line_h, ls.y);
  }
  if (line_h <= 0.f)
    line_h = measure2d(text).y;
  m.height = line_h * static_cast<float>(m.line_count);
  return m;
}

// The same metrics for runs, so a box sized by its text grows for the
// watermelon in it.
template <typename MeasureFn>
static inline WrappedTextMetrics
measure_wrapped_runs(const std::vector<TextSpan> &runs, float max_width,
                     MeasureFn &&measure, float em_px, float line_h) {
  WrappedTextMetrics m;
  const auto lines = wrap_runs_to_width(runs, max_width, measure, em_px);
  m.line_count = static_cast<int>(lines.size());
  for (const auto &line : lines) {
    float w = 0.f;
    text_run_offsets(line, measure, w, em_px);
    m.width = std::max(m.width, w);
  }
  m.height = line_h * static_cast<float>(std::max(1, m.line_count));
  return m;
}

} // namespace detail

namespace text_selection {

// An ordered byte range. start <= end always; use Selection below for the
// anchor/cursor pair that can be dragged in either direction.
struct Range {
  size_t start = 0;
  size_t end = 0;

  [[nodiscard]] bool empty() const { return start >= end; }
  [[nodiscard]] size_t length() const { return empty() ? 0 : end - start; }
};

// Anchor is where the drag began, cursor is where it is now, so a selection
// dragged right-to-left is anchor > cursor. Order only at the point of use.
struct Selection {
  size_t anchor = 0;
  size_t cursor = 0;

  [[nodiscard]] bool has_selection() const { return anchor != cursor; }
  [[nodiscard]] Range range() const {
    return Range{std::min(anchor, cursor), std::max(anchor, cursor)};
  }
  void collapse_to(size_t pos) { anchor = cursor = pos; }
  void set_cursor(size_t pos, bool extend) {
    cursor = pos;
    if (!extend)
      anchor = pos;
  }
  void select_all(size_t length) {
    anchor = 0;
    cursor = length;
  }
};

enum class WordPolicy { Prose, Identifier, Path };

inline bool is_word_char(char c, WordPolicy policy = WordPolicy::Prose) {
  const auto u = static_cast<unsigned char>(c);
  if (u >= 0x80)
    return true;
  switch (policy) {
  case WordPolicy::Prose:
    return !std::isspace(u) && !std::ispunct(u);
  case WordPolicy::Identifier:
    return std::isalnum(u) || c == '_';
  case WordPolicy::Path:
    return !std::isspace(u);
  }
  return false;
}

// Word motion reads the shared segments in text_units.h. The old version
// walked bytes and called every non-ASCII one a word character, so a
// Chinese sentence was a single word, ideographic punctuation joined
// whatever it touched, and a caret could stop inside a grapheme.
namespace detail_sel_words {
inline std::vector<WordSegment> segments(std::string_view text,
                                         WordPolicy policy) {
  return split_word_segments(text, policy == WordPolicy::Identifier,
                             policy == WordPolicy::Path);
}
} // namespace detail_sel_words

inline size_t find_word_start(std::string_view text, size_t pos,
                              WordPolicy policy = WordPolicy::Prose) {
  pos = std::min(pos, text.size());
  size_t start = 0;
  for (const WordSegment &seg : detail_sel_words::segments(text, policy)) {
    if (seg.begin >= pos)
      break;
    if (seg.word)
      start = seg.begin;
  }
  return start;
}

inline size_t find_word_end(std::string_view text, size_t pos,
                            WordPolicy policy = WordPolicy::Prose) {
  pos = std::min(pos, text.size());
  for (const WordSegment &seg : detail_sel_words::segments(text, policy))
    if (seg.word && seg.end > pos)
      return seg.end;
  return text.size();
}

inline std::pair<size_t, size_t>
select_word_at(std::string_view text, size_t pos,
               WordPolicy policy = WordPolicy::Prose) {
  if (text.empty())
    return {0, 0};
  pos = std::min(pos, text.size() - 1);
  for (const WordSegment &seg : detail_sel_words::segments(text, policy)) {
    if (pos < seg.begin || pos >= seg.end)
      continue;
    if (seg.word)
      return {seg.begin, seg.end};
    // A click on a separator selects that grapheme, never a byte of it
    // and never the whole run of spaces around it.
    size_t at = seg.begin;
    while (at < seg.end && next_grapheme_end(text, at) <= pos)
      at = next_grapheme_end(text, at);
    return {at, std::min(next_grapheme_end(text, at), seg.end)};
  }
  return {text.size(), text.size()};
}

// The text of a wrapped line, runs concatenated.
inline std::string line_text(const detail::TextRunLine &line) {
  std::string out;
  for (const auto &run : line)
    out += run.text;
  return out;
}

// The full text these lines represent, lines joined by '\n'. All offsets in
// this header index into this string.
//
// For hard-broken content this reproduces the source exactly. Soft wrapping
// does not round-trip: the wrap consumes the space it broke at, so a soft
// break becomes '\n' here where the source had ' '. A caller that needs the
// original bytes back should either wrap at a width nothing reaches (pass a
// huge max_width, leaving only hard breaks) or keep its own mapping.
inline std::string joined_text(const std::vector<detail::TextRunLine> &lines) {
  std::string out;
  for (size_t i = 0; i < lines.size(); i++) {
    if (i)
      out += '\n';
    out += line_text(lines[i]);
  }
  return out;
}

// Byte offset of the first character of each line, into joined_text().
inline std::vector<size_t>
line_start_offsets(const std::vector<detail::TextRunLine> &lines) {
  std::vector<size_t> starts;
  starts.reserve(lines.size());
  size_t off = 0;
  for (size_t i = 0; i < lines.size(); i++) {
    starts.push_back(off);
    off += line_text(lines[i]).size() + 1; // +1 for the '\n'
  }
  return starts;
}

namespace detail_sel {
// Byte offset within `text` whose left edge is nearest `x`. Walks UTF-8
// characters so a multi-byte glyph is never split.
template <typename MeasureFn>
inline size_t offset_nearest_x(const std::string &text, float x,
                               MeasureFn &&measure) {
  size_t best = 0;
  float best_dist = std::abs(x);
  for (size_t i = 0; i < text.size();) {
    const size_t next = next_grapheme_end(text, i);
    const float w = measure(text.substr(0, next));
    const float dist = std::abs(x - w);
    if (dist < best_dist) {
      best_dist = dist;
      best = next;
    }
    i = next;
  }
  return best;
}
} // namespace detail_sel

namespace detail_sel {
// Width of a line's first `upto` bytes. A run-aware measure (text, span)
// measures each stretch in its own face; a plain one keeps the old answer.
template <typename MeasureFn>
inline float line_prefix_width(const detail::TextRunLine &line, size_t upto,
                               MeasureFn &measure) {
  if constexpr (std::is_invocable_v<MeasureFn &, const std::string &,
                                     const TextSpan &>) {
    float total = 0.f;
    size_t at = 0;
    for (const auto &run : line) {
      if (at >= upto)
        break;
      const size_t take = std::min(run.text.size(), upto - at);
      if (take)
        total += measure(run.text.substr(0, take), run);
      at += run.text.size();
    }
    return total;
  } else {
    return measure(line_text(line).substr(0, upto));
  }
}
} // namespace detail_sel

// Which byte a point lands on. `local` is relative to the text block's top
// left. Above the first line clamps to 0; below the last clamps to the end,
// which is what a drag that runs off the bottom should do.
template <typename MeasureFn>
inline size_t byte_offset_at(const std::vector<detail::TextRunLine> &lines,
                             Vector2Type local, float line_height,
                             MeasureFn &&measure) {
  if (lines.empty() || line_height <= 0.f)
    return 0;

  const auto starts = line_start_offsets(lines);
  int row = static_cast<int>(local.y / line_height);
  row = std::clamp(row, 0, static_cast<int>(lines.size()) - 1);

  const auto &line = lines[static_cast<size_t>(row)];
  const std::string text = line_text(line);
  const size_t within = detail_sel::offset_nearest_x(
      text, local.x, [&](const std::string &prefix) {
        return detail_sel::line_prefix_width(line, prefix.size(), measure);
      });
  return starts[static_cast<size_t>(row)] + within;
}

// One rect per line the range covers. A range inside a single line yields one
// rect; a range spanning three yields three, with the first and last partial.
// `origin` is the block's top left.
template <typename MeasureFn>
inline std::vector<RectangleType>
selection_rects(const std::vector<detail::TextRunLine> &lines, Range range,
                Vector2Type origin, float line_height, MeasureFn &&measure) {
  std::vector<RectangleType> rects;
  if (range.empty() || lines.empty())
    return rects;

  const auto starts = line_start_offsets(lines);
  for (size_t row = 0; row < lines.size(); row++) {
    const std::string text = line_text(lines[row]);
    const size_t line_start = starts[row];
    const size_t line_end = line_start + text.size();

    // Skip lines entirely before or after the range. The '\n' itself is not
    // drawn, so a range covering it contributes nothing on its own.
    if (line_end <= range.start || line_start >= range.end)
      continue;

    const size_t from = range.start > line_start ? range.start - line_start : 0;
    const size_t to =
        range.end < line_end ? range.end - line_start : text.size();
    if (to <= from)
      continue;

    const float x0 = detail_sel::line_prefix_width(lines[row], from, measure);
    const float x1 = detail_sel::line_prefix_width(lines[row], to, measure);
    rects.push_back(RectangleType{origin.x + x0,
                                  origin.y + line_height *
                                                 static_cast<float>(row),
                                  x1 - x0, line_height});
  }
  return rects;
}

// The selected text, for the clipboard.
inline std::string substring(const std::vector<detail::TextRunLine> &lines,
                             Range range) {
  if (range.empty())
    return "";
  const std::string all = joined_text(lines);
  if (range.start >= all.size())
    return "";
  return all.substr(range.start, std::min(range.length(),
                                          all.size() - range.start));
}

inline constexpr float kMultiClickTime = 0.4f;
inline constexpr size_t kMultiClickDist = 3;

struct ClickStreak {
  float last_time = -1.f;
  size_t last_pos = 0;
  int count = 0;
};

inline int register_click(ClickStreak &streak, float now, size_t pos) {
  const size_t dist = pos > streak.last_pos ? pos - streak.last_pos
                                            : streak.last_pos - pos;
  if (streak.last_time >= 0.f && (now - streak.last_time) < kMultiClickTime &&
      dist <= kMultiClickDist)
    streak.count++;
  else
    streak.count = 1;
  streak.last_time = now;
  streak.last_pos = pos;
  return streak.count;
}

inline Range word_range_at(const std::string &text, size_t pos) {
  // One answer for double-click everywhere; a second byte-walking copy
  // here is exactly how the label and the field disagreed about Japanese.
  const auto [start, end] = select_word_at(text, pos);
  return Range{start, end};
}

inline Range line_range_at(const std::string &text, size_t pos) {
  pos = std::min(pos, text.size());
  size_t start = pos;
  while (start > 0 && text[start - 1] != '\n')
    start--;
  size_t end = pos;
  while (end < text.size() && text[end] != '\n')
    end++;
  return Range{start, end};
}

} // namespace text_selection
} // namespace ui
} // namespace afterhours

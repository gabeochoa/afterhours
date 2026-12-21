#pragma once

#include <list>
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
namespace wrap_memo {

// LRU on content + width, same shape as measure_memo. The draw path otherwise
// re-wraps unchanged text every frame, which hanabi measured as their biggest
// allocation site.
constexpr std::size_t kMaxEntries = 512;

struct Entry {
  std::uint64_t key;
  std::uint64_t generation = 0;
  std::vector<TextRunLine> lines;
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
std::uint64_t key_for(const std::vector<TextSpan> &runs,
                             float max_width, float font_size, float spacing,
                             const std::string &font_name,
                             float horizontal_scale = 1.f);

const std::vector<TextRunLine> *lookup(std::uint64_t key);

const std::vector<TextRunLine> &store(std::uint64_t key,
                                             std::vector<TextRunLine> lines);

void clear();

} // namespace wrap_memo

struct WrappedLine {
  size_t begin = 0;
  size_t end = 0;
  float width = 0.f;
};

// Borrowed measures, so the algorithms below exist once. Layout and the two
// renderers each build their own lambda out of a different font, cache and
// squeeze, and a template body was a fresh copy of the wrap for every one.
// Measuring a candidate line is a font lookup, so the indirect call this
// adds is not the expensive part of it.
using MeasureRef = FunctionRef<float(const std::string &)>;
using WeightedMeasureRef =
    FunctionRef<float(const std::string &, colors::FontWeight)>;
using RangeMeasureRef = FunctionRef<float(size_t, size_t)>;
using Measure2DRef = FunctionRef<Vector2Type(const std::string &)>;

std::vector<WrappedLine>
wrap_ranges_core(const std::string &text, float max_width,
                 RangeMeasureRef measure_range);

template <typename MeasureRangeFn>
static inline std::vector<WrappedLine>
wrap_ranges(const std::string &text, float max_width,
            MeasureRangeFn &&measure_range) {
  return wrap_ranges_core(text, max_width, measure_range);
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

  float measure_range_core(size_t begin, size_t end,
                           WeightedMeasureRef measure) const {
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
      const colors::FontWeight weight = runs[run_at(seg)].weight;
      if (stop > seg &&
          (stop == end || runs[run_at(stop)].object ||
           runs[run_at(stop)].weight != weight)) {
        total += measure(text.substr(seg, stop - seg), weight);
        seg = stop;
      }
    }
    return total;
  }

  template <typename MeasureFn>
  float measure_range(size_t begin, size_t end, MeasureFn &&measure) const {
    return measure_range_core(begin, end, measure);
  }

  [[nodiscard]] std::vector<TextSpan> slice(size_t begin, size_t end,
                                            bool merge_same_style) const {
    const auto same_style = [](const TextSpan &a, const TextSpan &b) {
      return a.color.r == b.color.r && a.color.g == b.color.g &&
             a.color.b == b.color.b && a.color.a == b.color.a &&
             a.weight == b.weight;
    };
    std::vector<TextSpan> out;
    for (size_t pos = begin, r = run_at(begin); pos < end; r++) {
      const size_t stop = std::min(end, run_ends[r]);
      if (stop == pos)
        continue;
      TextSpan part{text.substr(pos, stop - pos), runs[r].color,
                    runs[r].weight, runs[r].object};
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

std::vector<TextRunLine>
wrap_runs_to_width_core(const std::vector<TextSpan> &runs, float max_width,
                        WeightedMeasureRef measure, float em_px);

template <typename MeasureFn>
static inline std::vector<TextRunLine>
wrap_runs_to_width(const std::vector<TextSpan> &runs, float max_width,
                   MeasureFn &&measure, float em_px = 0.f) {
  return wrap_runs_to_width_core(runs, max_width, measure, em_px);
}

std::vector<TextSpan>
ellipsize_runs_core(const std::vector<TextSpan> &runs, float max_width,
                    WeightedMeasureRef measure, float em_px);

template <typename MeasureFn>
static inline std::vector<TextSpan>
ellipsize_runs(const std::vector<TextSpan> &runs, float max_width,
               MeasureFn &&measure, float em_px = 0.f) {
  return ellipsize_runs_core(runs, max_width, measure, em_px);
}

// Where each run of a laid-out line starts, and how wide the line is.
// Measured on the JOINED text the way wrap_runs_to_width measures it --
// maximal same-weight stretches, one call each -- because backend
// measurement charges between characters: summing per-run widths loses a
// spacing at every colour boundary and a monospace block's columns drift
// further with every run. Within a stretch a run starts at the stretch's
// own prefix measurement, so a run's offset is where its byte range sits
// in the measurement of the whole line.
std::vector<float>
text_run_offsets_core(const TextRunLine &line, WeightedMeasureRef measure,
                      float &total_width, float em_px);

template <typename MeasureFn>
static inline std::vector<float>
text_run_offsets(const TextRunLine &line, MeasureFn &&measure,
                 float &total_width, float em_px = 0.f) {
  return text_run_offsets_core(line, measure, total_width, em_px);
}

std::vector<std::string>
wrap_text_to_width_core(const std::string &text, float max_width,
                        MeasureRef measure);

template <typename MeasureFn>
static inline std::vector<std::string>
wrap_text_to_width(const std::string &text, float max_width,
                   MeasureFn &&measure) {
  return wrap_text_to_width_core(text, max_width, measure);
}

std::vector<WrappedLine> wrap_lines_core(const std::string &text,
                                                float max_width,
                                                MeasureRef measure);

template <typename MeasureFn>
static inline std::vector<WrappedLine>
wrap_lines(const std::string &text, float max_width, MeasureFn &&measure) {
  return wrap_lines_core(text, max_width, measure);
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
WrappedTextMetrics measure_wrapped_core(const std::string &text,
                                               float max_width,
                                               Measure2DRef measure2d);

template <typename Measure2DFn>
static inline WrappedTextMetrics
measure_wrapped(const std::string &text, float max_width,
                Measure2DFn &&measure2d) {
  return measure_wrapped_core(text, max_width, measure2d);
}

// The same metrics for runs, so a box sized by its text grows for the
// watermelon in it.
WrappedTextMetrics
measure_wrapped_runs_core(const std::vector<TextSpan> &runs, float max_width,
                          WeightedMeasureRef measure, float em_px,
                          float line_h);

template <typename MeasureFn>
static inline WrappedTextMetrics
measure_wrapped_runs(const std::vector<TextSpan> &runs, float max_width,
                     MeasureFn &&measure, float em_px, float line_h) {
  return measure_wrapped_runs_core(runs, max_width, measure, em_px, line_h);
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

bool is_word_char(char c, WordPolicy policy = WordPolicy::Prose);

size_t find_word_start(std::string_view text, size_t pos,
                              WordPolicy policy = WordPolicy::Prose);

size_t find_word_end(std::string_view text, size_t pos,
                            WordPolicy policy = WordPolicy::Prose);

std::pair<size_t, size_t>
select_word_at(std::string_view text, size_t pos,
               WordPolicy policy = WordPolicy::Prose);

// The text of a wrapped line, runs concatenated.
std::string line_text(const detail::TextRunLine &line);

// The full text these lines represent, lines joined by '\n'. All offsets in
// this header index into this string.
//
// For hard-broken content this reproduces the source exactly. Soft wrapping
// does not round-trip: the wrap consumes the space it broke at, so a soft
// break becomes '\n' here where the source had ' '. A caller that needs the
// original bytes back should either wrap at a width nothing reaches (pass a
// huge max_width, leaving only hard breaks) or keep its own mapping.
std::string joined_text(const std::vector<detail::TextRunLine> &lines);

// Byte offset of the first character of each line, into joined_text().
std::vector<size_t>
line_start_offsets(const std::vector<detail::TextRunLine> &lines);

namespace detail_sel {
// Byte offset within `text` whose left edge is nearest `x`. Walks UTF-8
// characters so a multi-byte glyph is never split.
size_t offset_nearest_x_core(const std::string &text, float x,
                                    detail::MeasureRef measure);

template <typename MeasureFn>
inline size_t offset_nearest_x(const std::string &text, float x,
                               MeasureFn &&measure) {
  return offset_nearest_x_core(text, x, measure);
}
} // namespace detail_sel

// Which byte a point lands on. `local` is relative to the text block's top
// left. Above the first line clamps to 0; below the last clamps to the end,
// which is what a drag that runs off the bottom should do.
namespace detail_sel {

size_t byte_offset_at_core(const std::vector<detail::TextRunLine> &lines,
                                  Vector2Type local, float line_height,
                                  detail::MeasureRef measure);

} // namespace detail_sel

template <typename MeasureFn>
inline size_t byte_offset_at(const std::vector<detail::TextRunLine> &lines,
                             Vector2Type local, float line_height,
                             MeasureFn &&measure) {
  return detail_sel::byte_offset_at_core(lines, local, line_height, measure);
}

// One rect per line the range covers. A range inside a single line yields one
// rect; a range spanning three yields three, with the first and last partial.
// `origin` is the block's top left.
namespace detail_sel {

std::vector<RectangleType>
selection_rects_core(const std::vector<detail::TextRunLine> &lines, Range range,
                     Vector2Type origin, float line_height,
                     detail::MeasureRef measure);

} // namespace detail_sel

template <typename MeasureFn>
inline std::vector<RectangleType>
selection_rects(const std::vector<detail::TextRunLine> &lines, Range range,
                Vector2Type origin, float line_height, MeasureFn &&measure) {
  return detail_sel::selection_rects_core(lines, range, origin, line_height,
                                          measure);
}

// The selected text, for the clipboard.
std::string substring(const std::vector<detail::TextRunLine> &lines,
                             Range range);

inline constexpr float kMultiClickTime = 0.4f;
inline constexpr size_t kMultiClickDist = 3;

struct ClickStreak {
  float last_time = -1.f;
  size_t last_pos = 0;
  int count = 0;
};

int register_click(ClickStreak &streak, float now, size_t pos);

namespace detail_sel {
bool is_word_separator(char c);
}

Range word_range_at(const std::string &text, size_t pos);

Range line_range_at(const std::string &text, size_t pos);

} // namespace text_selection
} // namespace ui
} // namespace afterhours

#ifndef AH_COMPILED
#include "text_selection_impl.h"
#endif

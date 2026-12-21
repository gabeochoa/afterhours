#pragma once

#include <bit>
#include <list>
#include <span>
#include <string_view>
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

// Owning key, stored in the memo. Compared field-by-field, so a hash
// collision -- or widths/sizes differing only below 1/64, whose float bits
// differ -- never serves another entry's lines.
struct Key {
  std::vector<TextSpan> runs;
  std::string font_name;
  std::uint32_t max_width_bits = 0;
  std::uint32_t font_size_bits = 0;
  std::uint32_t spacing_bits = 0;
  bool operator==(const Key &) const = default;
};

// Non-owning twin handed out by key_for: the per-frame lookup hashes and
// compares through the view, copying runs/strings only when store()
// materialises the owning Key on a miss.
struct KeyView {
  std::span<const TextSpan> runs;
  std::string_view font_name;
  std::uint32_t max_width_bits = 0;
  std::uint32_t font_size_bits = 0;
  std::uint32_t spacing_bits = 0;
};

inline bool operator==(const KeyView &a, const KeyView &b) {
  return a.runs.size() == b.runs.size() &&
         std::equal(a.runs.begin(), a.runs.end(), b.runs.begin()) &&
         a.font_name == b.font_name &&
         a.max_width_bits == b.max_width_bits &&
         a.font_size_bits == b.font_size_bits &&
         a.spacing_bits == b.spacing_bits;
}
inline bool operator!=(const KeyView &a, const KeyView &b) {
  return !(a == b);
}

inline KeyView view_of(const Key &k) {
  return {k.runs, k.font_name, k.max_width_bits, k.font_size_bits,
          k.spacing_bits};
}

inline bool key_matches(const Key &k, const KeyView &v) {
  return view_of(k) == v;
}

inline Key owning_key(const KeyView &v) {
  return {std::vector<TextSpan>(v.runs.begin(), v.runs.end()),
          std::string(v.font_name), v.max_width_bits, v.font_size_bits,
          v.spacing_bits};
}

inline std::uint64_t hash_key(const KeyView &k) noexcept {
  std::uint64_t h = 1469598103934665603ull;
  const auto mix = [&h](std::uint64_t v) {
    h ^= v;
    h *= 1099511628211ull;
  };
  for (const auto &r : k.runs) {
    mix(r.text.size());
    for (unsigned char c : r.text)
      mix(c);
    mix(static_cast<std::uint64_t>(r.weight));
    mix(static_cast<std::uint64_t>(
        r.color.r | (r.color.g << 8) | (r.color.b << 16) |
        (static_cast<std::uint32_t>(r.color.a) << 24)));
  }
  mix(k.font_name.size());
  for (unsigned char c : k.font_name)
    mix(c);
  mix(k.max_width_bits);
  mix(k.font_size_bits);
  mix(k.spacing_bits);
  return h;
}

struct Entry {
  Key key;
  std::uint64_t hash = 0;
  std::uint64_t generation = 0;
  std::vector<TextRunLine> lines;
};

inline std::list<Entry> &lru() {
  static std::list<Entry> l;
  return l;
}
// Hash -> candidates. Lookup verifies the stored Key against the view
// field-by-field, so the hash only narrows the search.
inline std::unordered_map<std::uint64_t,
                          std::vector<std::list<Entry>::iterator>> &
buckets() {
  static std::unordered_map<std::uint64_t,
                            std::vector<std::list<Entry>::iterator>>
      m;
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

inline void erase_entry(std::list<Entry>::iterator entry) {
  auto &idx = buckets();
  if (auto bucket = idx.find(entry->hash); bucket != idx.end()) {
    auto &candidates = bucket->second;
    candidates.erase(
        std::remove(candidates.begin(), candidates.end(), entry),
        candidates.end());
    if (candidates.empty())
      idx.erase(bucket);
  }
  lru().erase(entry);
}

// Everything the wrap depends on is in the key: the runs, the width, the
// face, the size and the spacing. Omitting the last three served one size's
// line breaks to every other size of the same text. The view borrows
// `runs` and `font_name`, which must outlive the lookup/store call.
inline KeyView key_for(const std::vector<TextSpan> &runs, float max_width,
                       float font_size, float spacing,
                       const std::string &font_name) {
  return {runs,
          font_name,
          std::bit_cast<std::uint32_t>(max_width),
          std::bit_cast<std::uint32_t>(font_size),
          std::bit_cast<std::uint32_t>(spacing)};
}

inline const std::vector<TextRunLine> *lookup(const KeyView &key) {
  auto &idx = buckets();
  const auto bucket = idx.find(hash_key(key));
  if (bucket != idx.end()) {
    std::list<Entry>::iterator found = lru().end();
    for (const auto entry : bucket->second) {
      if (key_matches(entry->key, key)) {
        found = entry;
        break;
      }
    }
    if (found == lru().end()) {
      misses()++;
      return nullptr;
    }
    if (found->generation != measure_memo::generation()) {
      erase_entry(found);
      misses()++;
      return nullptr;
    }
    lru().splice(lru().begin(), lru(), found);
    hits()++;
    return &found->lines;
  }
  misses()++;
  return nullptr;
}

inline const std::vector<TextRunLine> *lookup(const Key &key) {
  return lookup(view_of(key));
}

inline const std::vector<TextRunLine> &store(const KeyView &key,
                                             std::vector<TextRunLine> lines) {
  const std::uint64_t hash = hash_key(key);
  auto &idx = buckets();
  if (auto bucket = idx.find(hash); bucket != idx.end()) {
    std::list<Entry>::iterator dup = lru().end();
    for (const auto entry : bucket->second) {
      if (key_matches(entry->key, key)) {
        dup = entry;
        break;
      }
    }
    if (dup != lru().end())
      erase_entry(dup);
  }
  while (lru().size() >= kMaxEntries)
    erase_entry(std::prev(lru().end()));
  lru().push_front(
      {owning_key(key), hash, measure_memo::generation(), std::move(lines)});
  idx[hash].push_back(lru().begin());
  return lru().front().lines;
}

inline const std::vector<TextRunLine> &store(const Key &key,
                                             std::vector<TextRunLine> lines) {
  return store(view_of(key), std::move(lines));
}

inline void clear() {
  lru().clear();
  buckets().clear();
}

} // namespace wrap_memo

struct WrappedLine {
  size_t begin = 0;
  size_t end = 0;
  float width = 0.f;
};

// The one break rule, reported to `emit` rather than collected, so counting
// the lines and building them cannot disagree.
//
// The break point is found by galloping over word boundaries and bisecting
// the last step, not by measuring the growing prefix at every word: an
// N-word line used to cost N measures on N strings averaging N/2 bytes, and
// the cache saved the font call but not the hashing of every candidate. A
// candidate is still measured whole, never as a delta added to the last
// width -- spacing lives between characters and kerning at the join, so
// summing pieces drifts, and a count that comes out low clips a message.
//
// Galloping assumes prefix width does not shrink as words are added. The
// grapheme bisection below and the resumable chunk wrapper already assume
// it; hanabi checked it at runtime over 75,234 calls with a real font and
// saw no disagreement. A metric that dips mid-line can break a line early
// here where the word-by-word walk would have kept going.
template <typename MeasureRangeFn, typename EmitFn>
static inline void wrap_ranges_into(const std::string &text, float max_width,
                                    MeasureRangeFn &&measure_range,
                                    EmitFn &&emit) {
  std::vector<std::pair<size_t, size_t>> words;
  std::vector<UnitSpan> graphemes;
  size_t source_begin = 0;
  while (true) {
    const size_t nl = text.find('\n', source_begin);
    const size_t source_end = nl == std::string::npos ? text.size() : nl;
    // The whole source line first, so a line that fits costs one probe
    // however many words it has, and a dipping metric cannot break it.
    const float source_width = measure_range(source_begin, source_end);
    if (source_width <= max_width) {
      emit(source_begin, source_end);
    } else {
      words.clear();
      for (size_t i = source_begin; i < source_end;) {
        if (text[i] == ' ') {
          i++;
          continue;
        }
        size_t word_end = i;
        while (word_end < source_end && text[word_end] != ' ')
          word_end++;
        words.emplace_back(i, word_end);
        i = word_end;
      }
      if (words.empty()) {
        // Spaces wider than the column are still one line, as they were.
        emit(source_begin, source_end);
      } else {
        const size_t last = words.size() - 1;
        size_t begin = source_begin;
        size_t first = 0;
        // Words a line probably holds: the whole source line was just
        // measured, so the first guess is arithmetic rather than a search,
        // and each line after it guesses from the line before.
        size_t hint = std::max<size_t>(
            1, static_cast<size_t>(static_cast<float>(words.size()) *
                                   max_width / source_width));
        while (true) {
          if (measure_range(begin, words[first].second) > max_width) {
            const size_t base = begin;
            const size_t word_end = words[first].second;
            split_graphemes(
                std::string_view(text).substr(base, word_end - base),
                graphemes);
            size_t at = 0;
            while (measure_range(base + graphemes[at].begin, word_end) >
                   max_width) {
              size_t lo = at + 1;
              size_t hi = graphemes.size();
              while (lo < hi) {
                const size_t mid = lo + (hi - lo + 1) / 2;
                if (measure_range(base + graphemes[at].begin,
                                  base + graphemes[mid - 1].end) <= max_width)
                  lo = mid;
                else
                  hi = mid - 1;
              }
              if (lo == graphemes.size())
                break;
              emit(base + graphemes[at].begin, base + graphemes[lo - 1].end);
              at = lo;
            }
            begin = base + graphemes[at].begin;
          }

          // The last word that fits beside `begin`, searched out from the
          // guess. Galloping from there rather than bisecting the rest of
          // the paragraph keeps the probes within about twice the line
          // being filled, instead of hashing a candidate most of a
          // paragraph long to learn it does not fit.
          size_t lo = first;
          size_t hi = last;
          bool hi_overflows = false;
          const size_t guess = std::min(last, first + hint - 1);
          if (guess > first) {
            if (measure_range(begin, words[guess].second) <= max_width)
              lo = guess;
            else {
              hi = guess;
              hi_overflows = true;
            }
          }
          for (size_t step = 1; !hi_overflows && lo < last; step *= 2) {
            const size_t candidate = std::min(last, lo + step);
            if (measure_range(begin, words[candidate].second) > max_width) {
              hi = candidate;
              hi_overflows = true;
              break;
            }
            lo = candidate;
          }
          if (hi_overflows) {
            while (hi - lo > 1) {
              const size_t mid = lo + (hi - lo) / 2;
              if (measure_range(begin, words[mid].second) <= max_width)
                lo = mid;
              else
                hi = mid;
            }
          }
          hint = lo - first + 1;
          if (lo == last) {
            // Trailing whitespace has width and stays on the line it ends.
            emit(begin, source_end);
            break;
          }
          emit(begin, words[lo].second);
          first = lo + 1;
          begin = words[first].first;
        }
      }
    }
    if (nl == std::string::npos)
      return;
    source_begin = nl + 1;
  }
}

template <typename MeasureRangeFn>
static inline std::vector<WrappedLine>
wrap_ranges(const std::string &text, float max_width,
            MeasureRangeFn &&measure_range) {
  std::vector<WrappedLine> lines;
  wrap_ranges_into(text, max_width, measure_range,
                   [&](size_t begin, size_t end) {
                     lines.push_back({begin, end});
                   });
  return lines;
}

struct JoinedRuns {
  const std::vector<TextSpan> &runs;
  std::string text;
  std::vector<size_t> run_ends;

  explicit JoinedRuns(const std::vector<TextSpan> &source) : runs(source) {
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
      const colors::FontWeight weight = runs[run_at(seg)].weight;
      if (stop > seg &&
          (stop == end || runs[run_at(stop)].weight != weight)) {
        total += measure(text.substr(seg, stop - seg), weight);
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
             a.weight == b.weight;
    };
    std::vector<TextSpan> out;
    for (size_t pos = begin, r = run_at(begin); pos < end; r++) {
      const size_t stop = std::min(end, run_ends[r]);
      if (stop == pos)
        continue;
      TextSpan part{text.substr(pos, stop - pos), runs[r].color,
                    runs[r].weight};
      if (merge_same_style && !out.empty() && same_style(out.back(), part))
        out.back().text += part.text;
      else
        out.push_back(std::move(part));
      pos = stop;
    }
    return out;
  }
};

template <typename MeasureFn>
static inline std::vector<TextRunLine>
wrap_runs_to_width(const std::vector<TextSpan> &runs, float max_width,
                   MeasureFn &&measure) {
  const JoinedRuns joined(runs);
  const auto measure_range = [&](size_t begin, size_t end) {
    return joined.measure_range(begin, end, measure);
  };
  std::vector<TextRunLine> lines;
  for (const WrappedLine &range :
       wrap_ranges(joined.text, max_width, measure_range)) {
    lines.push_back(joined.slice(range.begin, range.end, true));
  }
  return lines;
}

template <typename MeasureFn>
static inline std::vector<TextSpan>
ellipsize_runs(const std::vector<TextSpan> &runs, float max_width,
               MeasureFn &&measure) {
  if (runs.empty() || max_width <= 0.f)
    return runs;
  const JoinedRuns joined(runs);
  if (joined.measure_range(0, joined.text.size(), measure) <= max_width)
    return runs;
  const size_t keep = fit_text_prefix(
      joined.text, max_width, [&](const std::string &s) {
        return joined.measure_range(0, s.size(), measure) +
               measure("...", joined.weight_at(s.size()));
      });
  if (keep == 0)
    return {TextSpan{"...", runs.front().color, runs.front().weight}};
  std::vector<TextSpan> out = joined.slice(0, keep, false);
  out.back().text += "...";
  return out;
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
                 float &total_width) {
  std::vector<float> offsets(line.size(), 0.f);
  float stretch_x = 0.f;
  for (size_t i = 0; i < line.size();) {
    size_t j = i;
    std::string joined;
    while (j < line.size() && line[j].weight == line[i].weight) {
      joined += line[j].text;
      j++;
    }
    size_t prefix = 0;
    for (size_t k = i; k < j; k++) {
      offsets[k] = stretch_x + (prefix == 0 ? 0.f : measure(joined.substr(0, prefix), line[i].weight));
      prefix += line[k].text.size();
    }
    stretch_x += measure(joined, line[i].weight);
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
  // One scratch buffer for every probe: a candidate is a contiguous range,
  // so naming one never had to allocate.
  std::string probe;
  wrap_ranges_into(
      text, max_width,
      [&](size_t begin, size_t end) {
        probe.assign(text, begin, end - begin);
        return measure(probe);
      },
      [&](size_t begin, size_t end) {
        lines.push_back(text.substr(begin, end - begin));
      });
  return lines;
}

template <typename MeasureFn>
static inline std::vector<WrappedLine>
wrap_lines(const std::string &text, float max_width, MeasureFn &&measure) {
  std::string probe;
  const auto measure_range = [&](size_t begin, size_t end) {
    probe.assign(text, begin, end - begin);
    return measure(probe);
  };
  std::vector<WrappedLine> lines =
      max_width <= 0.f ? std::vector<WrappedLine>{{0, text.size()}}
                       : wrap_ranges(text, max_width, measure_range);
  for (WrappedLine &line : lines)
    if (line.end > line.begin)
      line.width = measure_range(line.begin, line.end);
  return lines;
}

// How many lines, without building any of them.
//
// The same core wrap_text_to_width collects from, so a box sized by this and
// then drawn wrapped cannot disagree by a line -- which an estimate, or a
// second implementation in the app, eventually does. Nothing is allocated
// per word or per line: one scratch probe, and the word boundaries of the
// source line being broken.
template <typename MeasureFn>
static inline std::size_t
wrapped_line_count(const std::string &text, float max_width,
                   MeasureFn &&measure) {
  if (text.empty() || max_width <= 0.f)
    return 1;
  std::string probe;
  std::size_t lines = 0;
  wrap_ranges_into(
      text, max_width,
      [&](size_t begin, size_t end) {
        probe.assign(text, begin, end - begin);
        return measure(probe);
      },
      [&](size_t, size_t) { lines++; });
  return lines;
}

// Resumable chunk wrapping: feed text in pieces, get back exactly the
// lines wrap_lines would produce for the whole text, emitted as soon as
// each line is final rather than at paragraph end.
//
// The state machine mirrors wrap_ranges word by word. A line is final
// once the next complete word no longer fits beside it; an over-wide
// word is grapheme-broken as it grows, holding back its last grapheme
// (a later chunk may extend it -- a combining mark, a ZWJ sequence, the
// LF of a CRLF pair, or the rest of a split UTF-8 sequence). Stored
// bytes stay bounded by the current line plus the current word: the
// spaces between them are a count, not bytes. Speculative breaking
// assumes measure() does not shrink as text grows, which wrap_ranges'
// binary search already assumes. A non-positive width is the one
// exception: wrap_lines answers with a single whole-text line whose
// width needs the whole text, so that mode buffers the stream.
//
// The first call locks max_width for the stream's lifetime; later calls
// with a different width keep wrapping at the locked width (already
// emitted lines cannot be taken back). Make a new state to rewrap at
// another width. wrap_text_chunk locks the font the same way.
struct WrapChunkState {
  bool locked = false;
  bool finished = false;
  std::uint32_t width_bits = 0;
  bool single_line_mode = false;
  // Font lock, set by the wrap_text_chunk layer.
  bool font_locked = false;
  std::string font_name;
  std::uint32_t font_size_bits = 0;
  std::uint32_t spacing_bits = 0;
  // Stream state. base is the global offset of the current line's begin.
  size_t base = 0;
  std::string line_text; // line begin .. last complete word's end
  size_t gap = 0;        // spaces after line_text, before the current word
  std::string word_text; // current, still unterminated word
  bool in_word = false;
  bool line_has_word = false;
  std::string single_line_text; // single_line_mode only

  [[nodiscard]] size_t buffered_bytes() const {
    return line_text.size() + word_text.size() + single_line_text.size();
  }
};

namespace wrap_chunk_detail {

inline std::string spaces(size_t n) { return std::string(n, ' '); }

inline size_t incomplete_utf8_tail(std::string_view s) {
  const size_t window = s.size() < 4 ? s.size() : 4;
  for (size_t i = 0; i < window; i++) {
    const auto c = static_cast<unsigned char>(s[s.size() - 1 - i]);
    if (c < 0x80)
      return 0;
    if ((c & 0xC0) == 0x80)
      continue; // continuation byte; keep looking for its lead
    const size_t expected = (c & 0xE0) == 0xC0   ? 2
                            : (c & 0xF0) == 0xE0 ? 3
                            : (c & 0xF8) == 0xF0 ? 4
                                                 : 0;
    if (expected == 0)
      return 0;
    const size_t present = i + 1;
    return present < expected ? present : 0;
  }
  return 0;
}

template <typename MeasureFn>
inline void emit_line(std::vector<WrappedLine> &out, size_t begin, size_t end,
                      const std::string &text, MeasureFn &&measure) {
  out.push_back({begin, end, end > begin ? measure(text) : 0.f});
}

template <typename MeasureFn>
inline void complete_word(WrapChunkState &state,
                          std::vector<WrappedLine> &out, float max_width,
                          MeasureFn &&measure) {
  const size_t word_start = state.base + state.line_text.size() + state.gap;
  if (state.line_has_word &&
      measure(state.line_text + spaces(state.gap) + state.word_text) >
          max_width) {
    emit_line(out, state.base, state.base + state.line_text.size(),
              state.line_text, measure);
    state.base = word_start;
    state.line_text.clear();
    state.gap = 0;
    state.line_has_word = false;
  }
  if (!state.line_has_word &&
      measure(spaces(state.gap) + state.word_text) > max_width) {
    // Over-wide first word: grapheme-break begin..word_end exactly as
    // wrap_ranges does (leading spaces ride in the first chunk).
    const std::string segment = spaces(state.gap) + state.word_text;
    const size_t segment_begin = state.base;
    std::vector<UnitSpan> graphemes;
    split_graphemes(segment, graphemes);
    size_t first = 0;
    while (measure(segment.substr(graphemes[first].begin)) > max_width) {
      size_t lo = first + 1;
      size_t hi = graphemes.size();
      while (lo < hi) {
        const size_t mid = lo + (hi - lo + 1) / 2;
        if (measure(segment.substr(graphemes[first].begin,
                                   graphemes[mid - 1].end -
                                       graphemes[first].begin)) <= max_width)
          lo = mid;
        else
          hi = mid - 1;
      }
      if (lo == graphemes.size())
        break;
      emit_line(out, segment_begin + graphemes[first].begin,
                segment_begin + graphemes[lo - 1].end,
                segment.substr(graphemes[first].begin,
                               graphemes[lo - 1].end - graphemes[first].begin),
                measure);
      first = lo;
    }
    state.base = segment_begin + graphemes[first].begin;
    state.line_text = segment.substr(graphemes[first].begin);
    state.gap = 0;
    state.line_has_word = true;
  } else {
    state.line_text += spaces(state.gap) + state.word_text;
    state.gap = 0;
    state.line_has_word = true;
  }
  state.word_text.clear();
  state.in_word = false;
}

// The chunk ended mid-word. Emit whatever is final: the current line if
// the partial word already overflows it, then grapheme chunks of the
// word itself beyond its last, still-extendable grapheme.
template <typename MeasureFn>
inline void speculative_break(WrapChunkState &state,
                              std::vector<WrappedLine> &out, float max_width,
                              MeasureFn &&measure) {
  if (state.line_has_word &&
      measure(state.line_text + spaces(state.gap) + state.word_text) >
          max_width) {
    emit_line(out, state.base, state.base + state.line_text.size(),
              state.line_text, measure);
    state.base += state.line_text.size() + state.gap;
    state.line_text.clear();
    state.gap = 0;
    state.line_has_word = false;
  }
  if (state.line_has_word)
    return;
  std::string segment = spaces(state.gap) + state.word_text;
  while (true) {
    std::vector<UnitSpan> graphemes;
    split_graphemes(segment, graphemes);
    if (graphemes.size() < 2)
      break;
    size_t stable_count = graphemes.size() - 1; // hold the last grapheme
    const size_t tail = incomplete_utf8_tail(segment);
    while (stable_count > 0 &&
           graphemes[stable_count - 1].end > segment.size() - tail)
      stable_count--;
    if (stable_count == 0 ||
        measure(segment.substr(0, graphemes[stable_count - 1].end)) <=
            max_width)
      break;
    size_t lo = 0;
    size_t hi = stable_count;
    while (lo < hi) {
      const size_t mid = lo + (hi - lo + 1) / 2;
      if (measure(segment.substr(0, graphemes[mid - 1].end)) <= max_width)
        lo = mid;
      else
        hi = mid - 1;
    }
    const size_t emit_len = lo == 0 ? graphemes[0].end : graphemes[lo - 1].end;
    emit_line(out, state.base, state.base + emit_len,
              segment.substr(0, emit_len), measure);
    state.base += emit_len;
    segment = segment.substr(emit_len);
  }
  state.gap = 0;
  while (state.gap < segment.size() && segment[state.gap] == ' ')
    state.gap++;
  state.word_text = segment.substr(state.gap);
}

template <typename MeasureFn>
inline void end_paragraph(WrapChunkState &state,
                          std::vector<WrappedLine> &out, bool at_eof,
                          MeasureFn &&measure) {
  const size_t para_end =
      state.base + state.line_text.size() + state.gap + state.word_text.size();
  emit_line(out, state.base, para_end,
            state.line_text + spaces(state.gap) + state.word_text, measure);
  state.base = at_eof ? para_end : para_end + 1;
  state.line_text.clear();
  state.gap = 0;
  state.word_text.clear();
  state.in_word = false;
  state.line_has_word = false;
}

inline float lock_width(WrapChunkState &state, float max_width) {
  if (!state.locked) {
    state.locked = true;
    state.width_bits = std::bit_cast<std::uint32_t>(max_width);
    state.single_line_mode = max_width <= 0.f;
  }
  return std::bit_cast<float>(state.width_bits);
}

} // namespace wrap_chunk_detail

template <typename MeasureFn>
static inline std::vector<WrappedLine>
wrap_chunk(WrapChunkState &state, std::string_view chunk, float max_width,
           MeasureFn &&measure) {
  std::vector<WrappedLine> out;
  if (state.finished)
    return out;
  const float width = wrap_chunk_detail::lock_width(state, max_width);
  if (state.single_line_mode) {
    state.single_line_text.append(chunk);
    return out;
  }
  size_t pos = 0;
  while (pos < chunk.size()) {
    if (state.in_word) {
      size_t term = pos;
      while (term < chunk.size() && chunk[term] != ' ' && chunk[term] != '\n')
        term++;
      state.word_text.append(chunk.substr(pos, term - pos));
      if (term == chunk.size()) {
        wrap_chunk_detail::speculative_break(state, out, width, measure);
        pos = term;
        break;
      }
      wrap_chunk_detail::complete_word(state, out, width, measure);
      pos = term + 1;
      if (chunk[term] == ' ')
        state.gap = 1; // the terminating space opens the next gap
      else
        wrap_chunk_detail::end_paragraph(state, out, false, measure);
    } else {
      while (pos < chunk.size() && chunk[pos] == ' ') {
        state.gap++;
        pos++;
      }
      if (pos == chunk.size())
        break;
      if (chunk[pos] == '\n') {
        wrap_chunk_detail::end_paragraph(state, out, false, measure);
        pos++;
      } else {
        state.in_word = true;
      }
    }
  }
  return out;
}

template <typename MeasureFn>
static inline std::vector<WrappedLine>
finish_wrap_chunk(WrapChunkState &state, float max_width,
                  MeasureFn &&measure) {
  std::vector<WrappedLine> out;
  if (state.finished)
    return out;
  wrap_chunk_detail::lock_width(state, max_width);
  state.finished = true;
  if (state.single_line_mode) {
    const size_t total = state.single_line_text.size();
    wrap_chunk_detail::emit_line(out, 0, total, state.single_line_text,
                                  measure);
    state.base = total;
    state.single_line_text.clear();
    return out;
  }
  const float width = std::bit_cast<float>(state.width_bits);
  if (state.in_word)
    wrap_chunk_detail::complete_word(state, out, width, measure);
  wrap_chunk_detail::end_paragraph(state, out, true, measure);
  return out;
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
  WrappedTextMetrics m;
  // Line height from a representative non-empty line (blank lines still occupy
  // one line of height); fall back to the whole-text measure.
  float line_h = 0.f;
  std::string probe;
  const auto note = [&](size_t begin, size_t end) {
    m.line_count++;
    probe.assign(text, begin, end - begin);
    const Vector2Type ls = measure2d(probe);
    m.width = std::max(m.width, ls.x);
    if (end > begin)
      line_h = std::max(line_h, ls.y);
  };
  if (text.empty() || max_width <= 0.f) {
    note(0, text.size());
  } else {
    wrap_ranges_into(
        text, max_width,
        [&](size_t begin, size_t end) {
          probe.assign(text, begin, end - begin);
          return measure2d(probe).x;
        },
        note);
  }
  if (line_h <= 0.f)
    line_h = measure2d(text).y;
  m.height = line_h * static_cast<float>(m.line_count);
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

inline size_t find_word_start(std::string_view text, size_t pos,
                              WordPolicy policy = WordPolicy::Prose) {
  if (pos == 0 || text.empty())
    return 0;
  size_t p = pos;
  while (p > 0 && !is_word_char(text[p - 1], policy))
    --p;
  while (p > 0 && is_word_char(text[p - 1], policy))
    --p;
  return p;
}

inline size_t find_word_end(std::string_view text, size_t pos,
                            WordPolicy policy = WordPolicy::Prose) {
  if (pos >= text.size())
    return text.size();
  size_t p = pos;
  while (p < text.size() && !is_word_char(text[p], policy))
    ++p;
  while (p < text.size() && is_word_char(text[p], policy))
    ++p;
  return p;
}

inline std::pair<size_t, size_t>
select_word_at(std::string_view text, size_t pos,
               WordPolicy policy = WordPolicy::Prose) {
  if (text.empty())
    return {0, 0};
  pos = std::min(pos, text.size() - 1);
  if (!is_word_char(text[pos], policy))
    return {pos, pos + 1};
  size_t start = pos;
  while (start > 0 && is_word_char(text[start - 1], policy))
    --start;
  size_t end = pos;
  while (end < text.size() && is_word_char(text[end], policy))
    ++end;
  return {start, end};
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

  const std::string text = line_text(lines[static_cast<size_t>(row)]);
  const size_t within =
      detail_sel::offset_nearest_x(text, local.x, measure);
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

    const float x0 = measure(text.substr(0, from));
    const float x1 = measure(text.substr(0, to));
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

namespace detail_sel {
inline bool is_word_separator(char c) {
  return std::isspace(static_cast<unsigned char>(c)) ||
         std::ispunct(static_cast<unsigned char>(c));
}
}

inline Range word_range_at(const std::string &text, size_t pos) {
  if (text.empty())
    return Range{0, 0};
  pos = std::min(pos, text.size() - 1);
  if (detail_sel::is_word_separator(text[pos]))
    return Range{pos, pos + 1};
  size_t start = pos;
  while (start > 0 && !detail_sel::is_word_separator(text[start - 1]))
    start--;
  size_t end = pos;
  while (end < text.size() && !detail_sel::is_word_separator(text[end]))
    end++;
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

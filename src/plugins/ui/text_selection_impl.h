#pragma once

// Wrap, ellipsis and selection geometry. Included by text_selection.h in
// header-only mode, and by src/lib/ui_text.cpp in compiled mode.
//
// Lite/46 erased the measure lambdas behind borrowed function references
// so these bodies exist once; this is the archive registration that
// change named as its follow-up, so a screen file parses declarations
// and links the algorithms.

#include "text_selection.h"

namespace afterhours {
namespace ui {
namespace detail {
namespace wrap_memo {

AH_DEF std::uint64_t key_for(const std::vector<TextSpan> &runs,
                             float max_width, float font_size, float spacing,
                             const std::string &font_name,
                             float horizontal_scale) {
  std::uint64_t h = 1469598103934665603ull;
  const auto mix = [&h](std::uint64_t v) {
    h ^= v;
    h *= 1099511628211ull;
  };
  for (const auto &r : runs) {
    for (unsigned char c : r.text)
      mix(c);
    mix(0xff); // run boundary, so ["ab"]["c"] and ["a"]["bc"] differ
    mix(static_cast<std::uint64_t>(r.weight));
    mix(r.color.r | (r.color.g << 8) | (r.color.b << 16) | (r.color.a << 24));
    if (r.object) {
      for (unsigned char c : r.object->key) mix(c);
      mix(static_cast<std::uint64_t>(r.object->width_em * 4096.f));
    }
  }
  for (unsigned char c : font_name)
    mix(c);
  mix(static_cast<std::uint64_t>(max_width * 64.f));
  mix(static_cast<std::uint64_t>(font_size * 64.f));
  mix(static_cast<std::uint64_t>(spacing * 64.f));
  mix(static_cast<std::uint64_t>(horizontal_scale * 4096.f));
  return h;
}

AH_DEF const std::vector<TextRunLine> *lookup(std::uint64_t key) {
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
  return &it->second->lines;
}

AH_DEF const std::vector<TextRunLine> &store(std::uint64_t key,
                                             std::vector<TextRunLine> lines) {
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
  lru().push_front({key, measure_memo::generation(), std::move(lines)});
  idx[key] = lru().begin();
  return lru().front().lines;
}

AH_DEF void clear() {
  lru().clear();
  index().clear();
}

} // namespace wrap_memo

AH_DEF std::vector<WrappedLine>
wrap_ranges_core(const std::string &text, float max_width,
                 RangeMeasureRef measure_range) {
  std::vector<WrappedLine> lines;
  size_t source_begin = 0;
  while (true) {
    const size_t nl = text.find('\n', source_begin);
    const size_t source_end = nl == std::string::npos ? text.size() : nl;
    if (measure_range(source_begin, source_end) <= max_width) {
      lines.push_back({source_begin, source_end});
      if (nl == std::string::npos)
        return lines;
      source_begin = nl + 1;
      continue;
    }
    size_t begin = source_begin;
    size_t end = source_begin;
    size_t i = source_begin;
    while (i < source_end) {
      size_t word = i;
      while (word < source_end && text[word] == ' ')
        word++;
      if (word == source_end)
        break;
      size_t word_end = word;
      while (word_end < source_end && text[word_end] != ' ')
        word_end++;
      if (end > begin && measure_range(begin, word_end) > max_width) {
        lines.push_back({begin, end});
        begin = word;
      }
      if ((end <= begin || begin == word) &&
          measure_range(begin, word_end) > max_width) {
        const size_t base = begin;
        std::vector<UnitSpan> graphemes;
        split_graphemes(std::string_view(text).substr(base, word_end - base),
                        graphemes);
        size_t first = 0;
        while (measure_range(base + graphemes[first].begin, word_end) >
               max_width) {
          size_t lo = first + 1;
          size_t hi = graphemes.size();
          while (lo < hi) {
            const size_t mid = lo + (hi - lo + 1) / 2;
            if (measure_range(base + graphemes[first].begin,
                              base + graphemes[mid - 1].end) <= max_width)
              lo = mid;
            else
              hi = mid - 1;
          }
          if (lo == graphemes.size())
            break;
          lines.push_back({base + graphemes[first].begin,
                           base + graphemes[lo - 1].end});
          first = lo;
        }
        begin = base + graphemes[first].begin;
      }
      end = word_end;
      i = word_end;
    }
    lines.push_back({begin, source_end});
    if (nl == std::string::npos)
      return lines;
    source_begin = nl + 1;
  }
}

AH_DEF std::vector<TextRunLine>
wrap_runs_to_width_core(const std::vector<TextSpan> &runs, float max_width,
                        WeightedMeasureRef measure, float em_px) {
  const JoinedRuns joined(runs, em_px);
  const auto measure_range = [&](size_t begin, size_t end) {
    return joined.measure_range_core(begin, end, measure);
  };
  std::vector<TextRunLine> lines;
  for (const WrappedLine &range :
       wrap_ranges_core(joined.text, max_width, measure_range)) {
    lines.push_back(joined.slice(range.begin, range.end, true));
  }
  return lines;
}

AH_DEF std::vector<TextSpan>
ellipsize_runs_core(const std::vector<TextSpan> &runs, float max_width,
                    WeightedMeasureRef measure, float em_px) {
  if (runs.empty() || max_width <= 0.f)
    return runs;
  const JoinedRuns joined(runs, em_px);
  if (joined.measure_range_core(0, joined.text.size(), measure) <= max_width)
    return runs;
  const size_t keep = text_units_detail::fit_text_prefix_core(
      joined.text, max_width, [&](const std::string &s) {
        return joined.measure_range_core(0, s.size(), measure) +
               measure("...", joined.weight_at(s.size()));
      });
  if (keep == 0)
    return {TextSpan{"...", runs.front().color, runs.front().weight}};
  std::vector<TextSpan> out = joined.slice(0, keep, false);
  if (out.back().object)
    out.push_back(TextSpan{"...", runs.front().color, runs.front().weight});
  else
    out.back().text += "...";
  return out;
}

AH_DEF std::vector<float>
text_run_offsets_core(const TextRunLine &line, WeightedMeasureRef measure,
                      float &total_width, float em_px) {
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
           line[j].weight == line[i].weight) {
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

AH_DEF std::vector<std::string>
wrap_text_to_width_core(const std::string &text, float max_width,
                        MeasureRef measure) {
  if (text.empty() || max_width <= 0.f)
    return {text};
  std::vector<std::string> lines;
  for (const WrappedLine &line :
       wrap_ranges_core(text, max_width, [&](size_t begin, size_t end) {
         return measure(text.substr(begin, end - begin));
       }))
    lines.push_back(text.substr(line.begin, line.end - line.begin));
  return lines;
}

AH_DEF std::vector<WrappedLine> wrap_lines_core(const std::string &text,
                                                float max_width,
                                                MeasureRef measure) {
  std::vector<WrappedLine> lines =
      max_width <= 0.f
          ? std::vector<WrappedLine>{{0, text.size()}}
          : wrap_ranges_core(text, max_width, [&](size_t begin, size_t end) {
              return measure(text.substr(begin, end - begin));
            });
  for (WrappedLine &line : lines)
    if (line.end > line.begin)
      line.width = measure(text.substr(line.begin, line.end - line.begin));
  return lines;
}

AH_DEF WrappedTextMetrics measure_wrapped_core(const std::string &text,
                                               float max_width,
                                               Measure2DRef measure2d) {
  std::vector<std::string> lines = wrap_text_to_width_core(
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

AH_DEF WrappedTextMetrics
measure_wrapped_runs_core(const std::vector<TextSpan> &runs, float max_width,
                          WeightedMeasureRef measure, float em_px,
                          float line_h) {
  WrappedTextMetrics m;
  const auto lines = wrap_runs_to_width_core(runs, max_width, measure, em_px);
  m.line_count = static_cast<int>(lines.size());
  for (const auto &line : lines) {
    float w = 0.f;
    text_run_offsets_core(line, measure, w, em_px);
    m.width = std::max(m.width, w);
  }
  m.height = line_h * static_cast<float>(std::max(1, m.line_count));
  return m;
}

} // namespace detail

namespace text_selection {

AH_DEF bool is_word_char(char c, WordPolicy policy) {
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

AH_DEF size_t find_word_start(std::string_view text, size_t pos,
                              WordPolicy policy) {
  if (pos == 0 || text.empty())
    return 0;
  size_t p = pos;
  while (p > 0 && !is_word_char(text[p - 1], policy))
    --p;
  while (p > 0 && is_word_char(text[p - 1], policy))
    --p;
  return p;
}

AH_DEF size_t find_word_end(std::string_view text, size_t pos,
                            WordPolicy policy) {
  if (pos >= text.size())
    return text.size();
  size_t p = pos;
  while (p < text.size() && !is_word_char(text[p], policy))
    ++p;
  while (p < text.size() && is_word_char(text[p], policy))
    ++p;
  return p;
}

AH_DEF std::pair<size_t, size_t>
select_word_at(std::string_view text, size_t pos,
               WordPolicy policy) {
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

AH_DEF std::string line_text(const detail::TextRunLine &line) {
  std::string out;
  for (const auto &run : line)
    out += run.text;
  return out;
}

AH_DEF std::string joined_text(const std::vector<detail::TextRunLine> &lines) {
  std::string out;
  for (size_t i = 0; i < lines.size(); i++) {
    if (i)
      out += '\n';
    out += line_text(lines[i]);
  }
  return out;
}

AH_DEF std::vector<size_t>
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

AH_DEF size_t offset_nearest_x_core(const std::string &text, float x,
                                    detail::MeasureRef measure) {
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

AH_DEF size_t byte_offset_at_core(const std::vector<detail::TextRunLine> &lines,
                                  Vector2Type local, float line_height,
                                  detail::MeasureRef measure) {
  if (lines.empty() || line_height <= 0.f)
    return 0;

  const auto starts = line_start_offsets(lines);
  int row = static_cast<int>(local.y / line_height);
  row = std::clamp(row, 0, static_cast<int>(lines.size()) - 1);

  const std::string text = line_text(lines[static_cast<size_t>(row)]);
  const size_t within = offset_nearest_x_core(text, local.x, measure);
  return starts[static_cast<size_t>(row)] + within;
}

AH_DEF std::vector<RectangleType>
selection_rects_core(const std::vector<detail::TextRunLine> &lines, Range range,
                     Vector2Type origin, float line_height,
                     detail::MeasureRef measure) {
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

} // namespace detail_sel

AH_DEF std::string substring(const std::vector<detail::TextRunLine> &lines,
                             Range range) {
  if (range.empty())
    return "";
  const std::string all = joined_text(lines);
  if (range.start >= all.size())
    return "";
  return all.substr(range.start, std::min(range.length(),
                                          all.size() - range.start));
}

AH_DEF int register_click(ClickStreak &streak, float now, size_t pos) {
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

AH_DEF bool is_word_separator(char c) {
  return std::isspace(static_cast<unsigned char>(c)) ||
         std::ispunct(static_cast<unsigned char>(c));
}

AH_DEF Range word_range_at(const std::string &text, size_t pos) {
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

AH_DEF Range line_range_at(const std::string &text, size_t pos) {
  pos = std::min(pos, text.size());
  size_t start = pos;
  while (start > 0 && text[start - 1] != '\n')
    start--;
  size_t end = pos;
  while (end < text.size() && text[end] != '\n')
    end++;
  return Range{start, end};
}

} // namespace detail_sel
} // namespace text_selection
} // namespace ui
} // namespace afterhours

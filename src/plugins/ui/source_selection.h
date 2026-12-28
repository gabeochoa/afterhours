#pragma once

#include <algorithm>
#include <cmath>
#include <compare>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stop_token>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../input_system.h"
#include "components.h"
#include "text_selection.h"

namespace afterhours {
namespace ui {
namespace source_selection {

struct Position {
  size_t line = 0;
  size_t byte = 0;
  auto operator<=>(const Position &) const = default;
};

struct Line {
  size_t line = 0;
  std::string text;
  std::string ending;
};

struct ReadResult {
  std::vector<Line> lines;
  std::string error;
};

struct Source {
  std::string identity;
  size_t line_count = 0;
  std::function<ReadResult(size_t first_line, size_t max_lines)> read_lines;
  std::function<bool()> still_valid;
};

inline Source memory_source(std::string identity, std::string text) {
  struct Span {
    size_t begin = 0;
    size_t text_end = 0;
    size_t end = 0;
  };
  auto held = std::make_shared<const std::string>(std::move(text));
  auto spans = std::make_shared<std::vector<Span>>();
  size_t begin = 0;
  while (begin < held->size()) {
    size_t at = begin;
    while (at < held->size() && (*held)[at] != '\n' && (*held)[at] != '\r')
      ++at;
    size_t end = at;
    if (at < held->size()) {
      end = at + 1;
      if ((*held)[at] == '\r' && end < held->size() && (*held)[end] == '\n')
        ++end;
    }
    spans->push_back({begin, at, end});
    begin = end;
  }
  if (spans->empty() || spans->back().end == held->size() &&
                            spans->back().text_end < spans->back().end)
    spans->push_back({held->size(), held->size(), held->size()});

  Source source;
  source.identity = std::move(identity);
  source.line_count = spans->size();
  source.read_lines = [held, spans](size_t first, size_t max_lines) {
    ReadResult out;
    if (first >= spans->size())
      return out;
    const size_t last = std::min(spans->size(), first + max_lines);
    for (size_t line = first; line < last; ++line) {
      const Span &span = (*spans)[line];
      out.lines.push_back(
          {line, held->substr(span.begin, span.text_end - span.begin),
           held->substr(span.text_end, span.end - span.text_end)});
    }
    return out;
  };
  return source;
}

struct Boundary {
  size_t source = 0;
  size_t display = 0;
};

struct Row {
  size_t line = 0;
  size_t byte_begin = 0;
  std::string source_text;
  std::string display_text;
  std::vector<Boundary> boundaries;
  RectangleType rect{};
  float text_x = 0.f;
};

inline Row make_row(size_t line, size_t byte_begin, std::string source_text,
                    RectangleType rect, float text_x, size_t tab_width = 4,
                    size_t starting_column = 0) {
  Row row;
  row.line = line;
  row.byte_begin = byte_begin;
  row.source_text = std::move(source_text);
  row.rect = rect;
  row.text_x = text_x;
  row.boundaries.push_back({0, 0});
  tab_width = std::max<size_t>(1, tab_width);
  size_t column = starting_column;
  for (size_t at = 0; at < row.source_text.size();) {
    const size_t end = next_grapheme_end(row.source_text, at);
    const std::string_view grapheme =
        std::string_view(row.source_text).substr(at, end - at);
    if (grapheme == "\t") {
      const size_t spaces = tab_width - column % tab_width;
      row.display_text.append(spaces, ' ');
      column += spaces;
    } else if (grapheme != "\r") {
      row.display_text.append(grapheme);
      ++column;
    }
    row.boundaries.push_back({end, row.display_text.size()});
    at = end;
  }
  return row;
}

namespace detail {

inline std::string_view display_text(const Row &row) {
  return row.display_text.empty() ? std::string_view(row.source_text)
                                  : std::string_view(row.display_text);
}

inline std::vector<Boundary> boundaries(const Row &row) {
  if (!row.boundaries.empty())
    return row.boundaries;
  std::vector<Boundary> out{{0, 0}};
  for (size_t at = 0; at < row.source_text.size();) {
    at = next_grapheme_end(row.source_text, at);
    out.push_back({at, at});
  }
  return out;
}

inline size_t display_offset(const Row &row, size_t source) {
  const auto points = boundaries(row);
  if (source <= points.front().source)
    return points.front().display;
  for (size_t i = 1; i < points.size(); ++i)
    if (source <= points[i].source)
      return source == points[i].source ? points[i].display
                                        : points[i - 1].display;
  return points.back().display;
}

inline float rect_distance_squared(RectangleType rect, Vector2Type point) {
  const float dx = point.x < rect.x ? rect.x - point.x
                   : point.x > rect.x + rect.width
                       ? point.x - rect.x - rect.width
                       : 0.f;
  const float dy = point.y < rect.y ? rect.y - point.y
                   : point.y > rect.y + rect.height
                       ? point.y - rect.y - rect.height
                       : 0.f;
  return dx * dx + dy * dy;
}

inline size_t grapheme_index(std::string_view text, size_t byte) {
  size_t index = 0;
  for (size_t at = 0; at < std::min(byte, text.size());) {
    at = next_grapheme_end(text, at);
    ++index;
  }
  return index;
}

inline size_t byte_at_grapheme(std::string_view text, size_t index) {
  size_t at = 0;
  for (size_t i = 0; i < index && at < text.size(); ++i)
    at = next_grapheme_end(text, at);
  return at;
}

} // namespace detail

template <typename MeasureFn>
std::optional<Position> position_at(std::span<const Row> rows,
                                    Vector2Type point, MeasureFn &&measure,
                                    bool clamp_to_nearest = false) {
  const Row *chosen = nullptr;
  for (const Row &row : rows)
    if (point.x >= row.rect.x && point.x <= row.rect.x + row.rect.width &&
        point.y >= row.rect.y && point.y <= row.rect.y + row.rect.height) {
      chosen = &row;
      break;
    }
  if (!chosen && clamp_to_nearest && !rows.empty()) {
    chosen = &*std::min_element(rows.begin(), rows.end(),
                                [&](const Row &a, const Row &b) {
                                  return detail::rect_distance_squared(
                                             a.rect, point) <
                                         detail::rect_distance_squared(
                                             b.rect, point);
                                });
  }
  if (!chosen)
    return std::nullopt;

  const std::string_view display = detail::display_text(*chosen);
  const float local = point.x - chosen->text_x;
  Boundary best{0, 0};
  float best_distance = std::abs(local);
  for (const Boundary boundary : detail::boundaries(*chosen)) {
    const float x =
        measure(std::string(display.substr(0, boundary.display)));
    const float distance = std::abs(local - x);
    if (distance < best_distance) {
      best_distance = distance;
      best = boundary;
    }
  }
  return Position{chosen->line, chosen->byte_begin + best.source};
}

struct SelectionRect {
  size_t line = 0;
  RectangleType rect{};
};

template <typename MeasureFn>
std::vector<SelectionRect>
selection_rects(std::span<const Row> rows, Position first, Position last,
                MeasureFn &&measure) {
  if (last < first)
    std::swap(first, last);
  std::vector<SelectionRect> out;
  if (first == last)
    return out;
  for (const Row &row : rows) {
    if (row.line < first.line || row.line > last.line)
      continue;
    const size_t row_end = row.byte_begin + row.source_text.size();
    const size_t begin =
        row.line == first.line ? std::max(row.byte_begin, first.byte)
                               : row.byte_begin;
    const size_t end =
        row.line == last.line ? std::min(row_end, last.byte) : row_end;
    if (end < begin || (end == begin && !row.source_text.empty()))
      continue;
    if (row.line == last.line && last.byte == row.byte_begin &&
        row.source_text.empty())
      continue;
    const std::string_view display = detail::display_text(row);
    const size_t from = detail::display_offset(row, begin - row.byte_begin);
    const size_t to = detail::display_offset(row, end - row.byte_begin);
    const float x0 = measure(std::string(display.substr(0, from)));
    const float x1 = measure(std::string(display.substr(0, to)));
    out.push_back({row.line,
                   RectangleType{row.text_x + x0, row.rect.y,
                                 std::max(4.f, x1 - x0), row.rect.height}});
  }
  return out;
}

enum struct CopyStatus { Ok, Empty, TooLarge, Unavailable, Invalid, Cancelled };

struct CopyResult {
  CopyStatus status = CopyStatus::Empty;
  std::string text;
  std::string error;
  size_t lines_read = 0;
};

enum struct Motion {
  Left,
  Right,
  Up,
  Down,
  WordLeft,
  WordRight,
  LineStart,
  LineEnd,
  DocumentStart,
  DocumentEnd
};

struct Controller {
  Source source;
  Position anchor;
  Position head;
  bool has_caret = false;
  bool dragging = false;
  std::optional<size_t> preferred_grapheme;
  text_selection::WordPolicy word_policy =
      text_selection::WordPolicy::Identifier;
  input::MultiClick clicks;
  size_t copy_limit = size_t{8} << 20;
  size_t read_chunk_lines = 256;
  float edge = 32.f;
  float edge_speed = 600.f;

  void bind(Source next) {
    if (next.identity != source.identity)
      clear();
    source = std::move(next);
  }

  void clear() {
    anchor = head = Position{};
    has_caret = false;
    dragging = false;
    preferred_grapheme.reset();
    clicks.reset();
  }

  [[nodiscard]] bool has_selection() const {
    return has_caret && anchor != head;
  }

  [[nodiscard]] std::pair<Position, Position> range() const {
    return head < anchor ? std::pair{head, anchor}
                         : std::pair{anchor, head};
  }

  void set_caret(Position position, bool extend = false) {
    if (!extend || !has_caret)
      anchor = position;
    head = position;
    has_caret = true;
    preferred_grapheme.reset();
  }

  [[nodiscard]] std::optional<Line> read_line(size_t line) const {
    if (!source.read_lines || line >= source.line_count ||
        (source.still_valid && !source.still_valid()))
      return std::nullopt;
    ReadResult read = source.read_lines(line, 1);
    if (!read.error.empty() || read.lines.size() != 1 ||
        read.lines.front().line != line)
      return std::nullopt;
    return std::move(read.lines.front());
  }

  template <typename MeasureFn>
  bool press(std::span<const Row> rows, Vector2Type point,
             MeasureFn &&measure, float now, bool extend = false) {
    const auto position = position_at(rows, point, measure);
    if (!position)
      return false;
    if (extend && has_caret) {
      head = *position;
      dragging = true;
      clicks.reset();
      return true;
    }
    const int count = clicks.update(true, point, now);
    if (count >= 2) {
      const auto line = read_line(position->line);
      if (!line)
        return false;
      if (count >= 3) {
        anchor = {position->line, 0};
        head = {position->line, line->text.size()};
      } else {
        const auto [begin, end] =
            text_selection::select_word_at(line->text, position->byte,
                                           word_policy);
        anchor = {position->line, begin};
        head = {position->line, end};
      }
      has_caret = true;
      dragging = false;
      return true;
    }
    set_caret(*position);
    dragging = true;
    return true;
  }

  template <typename MeasureFn>
  bool drag(std::span<const Row> rows, Vector2Type point,
            MeasureFn &&measure) {
    if (!dragging)
      return false;
    const auto position = position_at(rows, point, measure, true);
    if (!position)
      return false;
    head = *position;
    has_caret = true;
    return true;
  }

  void release() { dragging = false; }

  bool edge_autoscroll(HasScrollView &scroll, RectangleType viewport,
                       Vector2Type pointer, float dt) const {
    if (!dragging || viewport.height <= edge * 2.f || dt <= 0.f)
      return false;
    const float direction = pointer.y < viewport.y + edge ? -1.f
                            : pointer.y > viewport.y + viewport.height - edge
                                ? 1.f
                                : 0.f;
    if (direction == 0.f)
      return false;
    const float before = scroll.scroll_offset.y;
    scroll.scroll_to({scroll.scroll_offset.x,
                      before + direction * edge_speed *
                                   std::min(dt, .05f)});
    return scroll.scroll_offset.y != before;
  }

  template <typename MeasureFn>
  [[nodiscard]] std::vector<SelectionRect>
  rects(std::span<const Row> rows, MeasureFn &&measure) const {
    if (!has_selection())
      return {};
    const auto [first, last] = range();
    return selection_rects(rows, first, last,
                           std::forward<MeasureFn>(measure));
  }

  bool move(Motion motion, bool extend = false) {
    if (source.line_count == 0)
      return false;
    if (!has_caret)
      set_caret(Position{});
    const auto current = read_line(head.line);
    if (!current)
      return false;
    Position next = head;
    next.byte = std::min(next.byte, current->text.size());
    switch (motion) {
    case Motion::DocumentStart:
      next = Position{};
      break;
    case Motion::DocumentEnd: {
      const auto last = read_line(source.line_count - 1);
      if (!last)
        return false;
      next = {source.line_count - 1, last->text.size()};
      break;
    }
    case Motion::LineStart:
      next.byte = 0;
      break;
    case Motion::LineEnd:
      next.byte = current->text.size();
      break;
    case Motion::Up:
    case Motion::Down: {
      const size_t line =
          motion == Motion::Up
              ? (head.line == 0 ? 0 : head.line - 1)
              : std::min(head.line + 1, source.line_count - 1);
      const auto target = read_line(line);
      if (!target)
        return false;
      if (!preferred_grapheme)
        preferred_grapheme =
            detail::grapheme_index(current->text, next.byte);
      next = {line,
              detail::byte_at_grapheme(target->text, *preferred_grapheme)};
      break;
    }
    case Motion::Left:
    case Motion::WordLeft:
      if (next.byte == 0) {
        if (head.line == 0)
          break;
        const auto previous = read_line(head.line - 1);
        if (!previous)
          return false;
        next = {head.line - 1, previous->text.size()};
      } else if (motion == Motion::Left) {
        next.byte = prev_grapheme_start(current->text, next.byte);
      } else {
        next.byte =
            text_selection::find_word_start(current->text, next.byte,
                                            word_policy);
      }
      break;
    case Motion::Right:
    case Motion::WordRight:
      if (next.byte >= current->text.size()) {
        if (head.line + 1 < source.line_count)
          next = {head.line + 1, 0};
      } else if (motion == Motion::Right) {
        next.byte = next_grapheme_end(current->text, next.byte);
      } else {
        next.byte = text_selection::find_word_end(current->text, next.byte,
                                                  word_policy);
      }
      break;
    }
    const auto preferred = preferred_grapheme;
    set_caret(next, extend);
    if (motion == Motion::Up || motion == Motion::Down)
      preferred_grapheme = preferred;
    return true;
  }

  bool select_all() {
    if (source.line_count == 0)
      return false;
    const auto last = read_line(source.line_count - 1);
    if (!last)
      return false;
    anchor = Position{};
    head = {source.line_count - 1, last->text.size()};
    has_caret = true;
    dragging = false;
    return true;
  }

  [[nodiscard]] CopyResult copy(std::stop_token stop = {}) const {
    CopyResult out;
    if (!has_selection())
      return out;
    if (!source.read_lines || (source.still_valid && !source.still_valid())) {
      out.status = CopyStatus::Unavailable;
      out.error = "selection source is no longer available";
      return out;
    }
    const auto [first, last] = range();
    if (last.line >= source.line_count) {
      out.status = CopyStatus::Invalid;
      out.error = "selection no longer exists in this source";
      return out;
    }

    const auto append = [&](std::string_view value) {
      if (value.size() > copy_limit - std::min(copy_limit, out.text.size()))
        return false;
      out.text.append(value);
      return true;
    };
    size_t at = first.line;
    while (at <= last.line) {
      if (stop.stop_requested()) {
        out.status = CopyStatus::Cancelled;
        out.text.clear();
        out.error = "copy cancelled";
        return out;
      }
      if (source.still_valid && !source.still_valid()) {
        out.status = CopyStatus::Unavailable;
        out.text.clear();
        out.error = "selection source is no longer available";
        return out;
      }
      const size_t wanted =
          std::min(std::max<size_t>(1, read_chunk_lines), last.line - at + 1);
      ReadResult read = source.read_lines(at, wanted);
      if (!read.error.empty() || read.lines.empty()) {
        out.status = CopyStatus::Unavailable;
        out.text.clear();
        out.error = read.error.empty() ? "selection source returned no lines"
                                       : std::move(read.error);
        return out;
      }
      if (read.lines.size() > wanted) {
        out.status = CopyStatus::Invalid;
        out.text.clear();
        out.error = "selection source returned too many lines";
        return out;
      }
      for (const Line &line : read.lines) {
        if (line.line != at) {
          out.status = CopyStatus::Invalid;
          out.text.clear();
          out.error = "selection source returned lines out of order";
          return out;
        }
        const size_t begin = line.line == first.line ? first.byte : 0;
        const size_t end =
            line.line == last.line ? last.byte : line.text.size();
        if (begin > line.text.size() || end > line.text.size() ||
            end < begin || (line.line < last.line && line.ending.empty())) {
          out.status = CopyStatus::Invalid;
          out.text.clear();
          out.error = "selection no longer exists in this source";
          return out;
        }
        if (!append(std::string_view(line.text).substr(begin, end - begin)) ||
            (line.line < last.line && !append(line.ending))) {
          out.status = CopyStatus::TooLarge;
          out.text.clear();
          out.error = "selection exceeds the copy limit";
          return out;
        }
        ++out.lines_read;
        ++at;
      }
    }
    out.status = CopyStatus::Ok;
    return out;
  }
};

} // namespace source_selection
} // namespace ui
} // namespace afterhours

#pragma once


#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <list>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "../../core/hash.h"
#include "../../measure_memo.h"
#include "label_layout.h"

namespace afterhours {
namespace ui {

struct PreparedTextRequest {
  std::string text;
  std::vector<TextSpan> spans;
  float width = 0.f;
  float height = 0.f; // 0: as tall as it needs
  std::string font;   // empty: the manager's active font
  float font_size = 0.f; // 0: auto-fit, as a label does
  colors::FontWeight weight = colors::FontWeight::Regular;
  Color color{255, 255, 255, 255}; // plain text only; spans carry theirs
  TextAlignment alignment = TextAlignment::Left;
  TextOverflow overflow = TextOverflow::Clip;
  std::optional<Vector2Type> inset; // unset: the theme's text inset
  float letter_spacing = 0.f;
  float line_height = 0.f; // 0: the face's own
  TextEffects effects;
};

struct PreparedTextRun {
  TextSpan span;
  std::string text;
  std::string font_name;
  size_t begin = 0; // logical source bytes, not visual neighbours
  size_t end = 0;
  RectangleType rect{};
  Vector2Type glyph{};
  float measured_height = 0.f;
  TextEffects effects;
  [[nodiscard]] bool object() const { return span.object.has_value(); }
};

struct PreparedTextGrapheme {
  size_t begin = 0;
  size_t end = 0;
  float x = 0.f;
  float width = 0.f;
};

struct PreparedTextLine {
  size_t begin = 0;
  size_t end = 0;
  RectangleType rect{};
  std::vector<PreparedTextRun> runs;         // visual order
  std::vector<PreparedTextGrapheme> glyphs; // visual order
  bool drawn = true; // false: the box had no room, so nobody can see it
};

// Rects local to box; runs/glyphs visual order, offsets logical.
struct PreparedText {
  std::string source;
  std::vector<PreparedTextLine> lines;
  RectangleType box{};
  Vector2Type inset{};
  float font_size = 0.f;
  float line_height = 0.f;
  float spacing = 1.f;
  bool text_fits = true;
  bool truncated = false;
  std::uint64_t font_generation = 0;

  [[nodiscard]] bool empty() const { return lines.empty(); }
  [[nodiscard]] bool stale() const {
    return font_generation != measure_memo::generation();
  }
  [[nodiscard]] size_t line_count() const { return lines.size(); }

  [[nodiscard]] float laid_out_height() const {
    return line_height * static_cast<float>(lines.size());
  }
  [[nodiscard]] Vector2Type laid_out_size() const {
    float widest = 0.f;
    for (const PreparedTextLine &line : lines)
      widest = std::max(widest, line.rect.width);
    return {lines.empty() ? 0.f : widest + 2.f * inset.x,
            laid_out_height()};
  }

  [[nodiscard]] std::vector<RectangleType>
  rects_for(size_t begin, size_t end, Vector2Type origin) const {
    std::vector<RectangleType> out;
    if (begin >= end || source.empty())
      return out;
    begin = std::min(begin, source.size());
    end = std::min(end, source.size());
    if (begin >= end)
      return out;
    const float join = std::max(1.f, spacing) + 0.5f;
    for (const PreparedTextLine &line : lines) {
      if (!line.drawn)
        continue;
      std::vector<std::pair<float, float>> stretches;
      for (const PreparedTextGrapheme &g : line.glyphs)
        if (g.end > begin && g.begin < end)
          stretches.push_back({g.x, g.x + g.width});
      std::sort(stretches.begin(), stretches.end());
      for (const auto &[x0, x1] : stretches) {
        if (!out.empty() && out.back().y == origin.y + line.rect.y &&
            x0 - (out.back().x - origin.x + out.back().width) <= join)
          out.back().width =
              std::max(out.back().width, x1 - (out.back().x - origin.x));
        else
          out.push_back({origin.x + x0, origin.y + line.rect.y,
                         std::max(0.f, x1 - x0), line.rect.height});
      }
    }
    return out;
  }
  [[nodiscard]] std::vector<RectangleType> rects_for(size_t begin,
                                                      size_t end) const {
    return rects_for(begin, end, Vector2Type{box.x, box.y});
  }

  [[nodiscard]] size_t byte_offset_at(Vector2Type point) const {
    const PreparedTextLine *chosen = nullptr;
    for (const PreparedTextLine &line : lines) {
      if (!line.drawn)
        continue;
      chosen = &line;
      if (point.y < line.rect.y + line.rect.height)
        break;
    }
    if (!chosen)
      return 0;
    size_t best = chosen->begin;
    float best_dist = 1e30f;
    const auto consider = [&](size_t byte, float x) {
      const float dist = std::abs(point.x - x);
      if (dist < best_dist) {
        best_dist = dist;
        best = byte;
      }
    };
    if (chosen->glyphs.empty())
      consider(chosen->begin, chosen->rect.x);
    for (const PreparedTextGrapheme &g : chosen->glyphs) {
      consider(g.begin, g.x);
      consider(g.end, g.x + g.width);
    }
    return best;
  }
};

namespace detail {

inline PreparedTextRequest normalize_prepared(FontManager &fonts,
                                              PreparedTextRequest req) {
  if (req.font.empty())
    req.font = fonts.active_font;
  if (!req.inset)
    req.inset = default_text_inset();
  return req;
}

inline PreparedText own_label_layout(FontManager &fonts,
                                     const LabelLayout &layout,
                                     RectangleType box, Vector2Type local) {
  PreparedText out;
  out.source = std::string(layout.source);
  out.box = box;
  out.inset = layout.inset;
  out.font_size = layout.font_size;
  out.line_height = layout.line_height;
  out.spacing = layout.spacing;
  out.text_fits = layout.text_fits;
  out.truncated = layout.truncated;
  out.font_generation = measure_memo::generation();
  for (const LaidOutLine &line : layout.lines) {
    PreparedTextLine kept;
    kept.begin = line.begin;
    kept.end = line.end;
    kept.rect = {line.rect.x - local.x, line.rect.y - local.y,
                 line.rect.width, line.rect.height};
    kept.drawn = line.drawn;
    for (const LaidOutRun &run : line.runs) {
      PreparedTextRun own;
      own.span = run.span ? *run.span
                          : TextSpan{std::string(run.text), run.color,
                                     colors::FontWeight::Regular,
                                     std::nullopt};
      own.span.text = std::string(run.text);
      own.span.color = run.color;
      own.text = std::string(run.text);
      own.font_name = run.font_name;
      own.begin = run.begin;
      own.end = run.end;
      own.rect = {run.rect.x - local.x, run.rect.y - local.y, run.rect.width,
                  run.rect.height};
      own.glyph = {run.glyph.x - local.x, run.glyph.y - local.y};
      own.measured_height = run.measured_height;
      own.effects = run.effects;
      const auto x_at = [&](size_t byte) {
        if (own.object())
          return byte <= own.begin ? own.rect.x
                                   : own.rect.x + own.rect.width;
        const std::string prefix =
            own.text.substr(0, std::min(byte, own.end) - own.begin);
        return own.rect.x +
               measure_text(fonts.get_font(own.font_name), prefix.c_str(),
                            out.font_size, out.spacing)
                       .x *
                   layout.horizontal_scale;
      };
      for (size_t i = own.begin; i < own.end;) {
        const size_t next =
            own.object() ? own.end
                         : std::min(own.end, next_grapheme_end(out.source, i));
        const float x0 = x_at(i), x1 = x_at(next);
        kept.glyphs.push_back(
            {i, next, std::min(x0, x1), std::abs(x1 - x0)});
        i = next;
      }
      kept.runs.push_back(std::move(own));
    }
    out.lines.push_back(std::move(kept));
  }
  return out;
}

} // namespace detail

[[nodiscard]] inline PreparedText prepare_text(FontManager &fonts,
                                               PreparedTextRequest request) {
  request = detail::normalize_prepared(fonts, std::move(request));
  if (!(request.width > 0.f) || !std::isfinite(request.width))
    return {};
  const bool as_tall_as_needed = !(request.height > 0.f);
  const float height = as_tall_as_needed ? 1e6f : request.height;
  detail::LabelLayoutRequest req;
  req.text = &request.text;
  req.spans = request.spans.empty() ? nullptr : &request.spans;
  req.rect = {0.f, 0.f, request.width, height};
  req.alignment = request.alignment;
  req.overflow = request.overflow;
  req.inset = *request.inset;
  req.explicit_font_size = request.font_size;
  req.letter_spacing = request.letter_spacing;
  req.line_height_px = request.line_height;
  req.effects = request.effects;
  req.base_font = request.font;
  req.component_weight = request.weight;
  req.plain_color = request.color;
  req.report_overflow = false;
  const detail::LabelLayout layout = detail::layout_label(fonts, req);
  Vector2Type local{0.f, 0.f};
  if (as_tall_as_needed && !layout.lines.empty())
    local.y = layout.lines.front().rect.y;
  PreparedText out = detail::own_label_layout(
      fonts, layout, {0.f, 0.f, request.width, height}, local);
  if (as_tall_as_needed) {
    out.box.height = out.laid_out_height();
    out.text_fits =
        out.laid_out_size().x <= request.width + 0.5f || out.lines.empty();
  }
  return out;
}

[[nodiscard]] inline std::optional<PreparedText>
prepare_label(const Entity &entity, FontManager &fonts, const Theme &theme,
              float screen_height) {
  if (!entity.has<HasLabel>() || !entity.has<UIComponent>() ||
      entity.has<HasCheckboxMark>() || entity.has<HasTextUnitMotion>() ||
      entity.has<HasDragPreview>() || detail::is_hidden_for_render(entity))
    return std::nullopt;
  const UIComponent &cmp = entity.get<UIComponent>();
  if (cmp.computed[Axis::X] <= 0.f || cmp.computed[Axis::Y] <= 0.f)
    return std::nullopt;
  const detail::LabelScreenBox where =
      detail::label_screen_box(entity, cmp, theme.ui_scale);
  if (where.rotation != 0.f || where.draw_rect.width <= 0.f ||
      where.draw_rect.height <= 0.f)
    return std::nullopt;
  const HasLabel &label = entity.get<HasLabel>();
  const Theme &label_theme = detail::theme_for(entity, theme);
  const detail::LabelLayout layout = detail::layout_entity_label(
      entity, fonts, theme, screen_height, where.draw_rect,
      detail::resolve_label_color(label, label_theme), label.effects(),
      false);
  return detail::own_label_layout(fonts, layout, where.draw_rect,
                                  Vector2Type{where.draw_rect.x,
                                              where.draw_rect.y});
}

namespace detail {

struct PreparedKey {
  std::uint64_t hash = 0;
  std::uint64_t check = 0;
  bool operator==(const PreparedKey &) const = default;
};
struct PreparedKeyHash {
  std::size_t operator()(const PreparedKey &k) const {
    return static_cast<std::size_t>(k.hash ^ (k.check << 1));
  }
};

inline PreparedKey prepared_key(const FontManager &fonts,
                                const PreparedTextRequest &r) {
  std::uint64_t h = CORE_HASH_OFFSET_BASIS, c = CORE_HASH_PRIME;
  const auto mix = [&](std::uint64_t v) {
    h ^= v;
    h *= CORE_HASH_PRIME;
    c *= CORE_HASH_OFFSET_BASIS ^ 0x9e3779b97f4a7c15ull;
    c ^= v + 0x9e3779b97f4a7c15ull + (c << 6) + (c >> 2);
  };
  const auto text = [&](std::string_view s) {
    for (unsigned char ch : s)
      mix(ch);
    mix(0xff);
  };
  const auto real = [&](float v) { mix(std::bit_cast<std::uint32_t>(v)); };
  const auto color = [&](Color v) {
    mix(v.r | (v.g << 8) | (v.b << 16) | (static_cast<std::uint64_t>(v.a) << 24));
  };
  mix(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&fonts)));
  text(r.text);
  for (const TextSpan &s : r.spans) {
    text(s.text);
    color(s.color);
    mix(static_cast<std::uint64_t>(s.weight));
    if (s.object) {
      text(s.object->key);
      text(s.object->alt);
      real(s.object->width_em);
    }
  }
  real(r.width);
  real(r.height);
  text(r.font);
  real(r.font_size);
  mix(static_cast<std::uint64_t>(r.weight));
  color(r.color);
  mix(static_cast<std::uint64_t>(r.alignment));
  mix(static_cast<std::uint64_t>(r.overflow));
  real(r.inset ? r.inset->x : 0.f);
  real(r.inset ? r.inset->y : 0.f);
  real(r.letter_spacing);
  real(r.line_height);
  const TextEffects &e = r.effects;
  real(e.horizontal_scale);
  mix(e.shadow ? 1 : 0);
  if (e.shadow) {
    color(e.shadow->color);
    real(e.shadow->offset_x);
    real(e.shadow->offset_y);
    real(e.shadow->blur_radius);
  }
  mix(e.gradient ? 1 : 0);
  if (e.gradient) {
    color(e.gradient->from);
    color(e.gradient->to);
    mix(e.gradient->horizontal ? 1 : 0);
  }
  mix(e.chromatic ? 1 : 0);
  if (e.chromatic) {
    color(e.chromatic->first);
    color(e.chromatic->second);
    real(e.chromatic->offset_x);
    real(e.chromatic->offset_y);
  }
  return {h, c};
}

} // namespace detail

struct PreparedTextCache {
  explicit PreparedTextCache(std::size_t capacity = 256)
      : capacity_(capacity) {}

  // Returned reference ends at eviction.
  const PreparedText &prepare(FontManager &fonts,
                              PreparedTextRequest request) {
    request = detail::normalize_prepared(fonts, std::move(request));
    const detail::PreparedKey key = detail::prepared_key(fonts, request);
    if (auto it = index_.find(key); it != index_.end()) {
      if (!it->second->text.stale()) {
        lru_.splice(lru_.begin(), lru_, it->second);
        hits_++;
        return lru_.front().text;
      }
      lru_.erase(it->second);
      index_.erase(it);
    }
    misses_++;
    PreparedText prepared = prepare_text(fonts, std::move(request));
    if (capacity_ == 0) {
      uncached_ = std::move(prepared);
      return uncached_;
    }
    while (index_.size() >= capacity_) {
      index_.erase(lru_.back().key);
      lru_.pop_back();
    }
    lru_.push_front({key, std::move(prepared)});
    index_[key] = lru_.begin();
    return lru_.front().text;
  }

  [[nodiscard]] std::size_t size() const { return index_.size(); }
  [[nodiscard]] std::uint64_t hits() const { return hits_; }
  [[nodiscard]] std::uint64_t misses() const { return misses_; }
  void clear() {
    lru_.clear();
    index_.clear();
  }

private:
  struct Entry {
    detail::PreparedKey key;
    PreparedText text;
  };
  std::size_t capacity_;
  std::list<Entry> lru_;
  std::unordered_map<detail::PreparedKey, std::list<Entry>::iterator,
                     detail::PreparedKeyHash>
      index_;
  PreparedText uncached_;
  std::uint64_t hits_ = 0, misses_ = 0;
};

} // namespace ui
} // namespace afterhours

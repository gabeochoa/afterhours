#pragma once

// One label layout, shared by both renderers, selection and text_rects().

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

#include "../../ecs.h"
#include "../../font_helper.h"
#include "../../logging.h"
#include "../../warn_once.h"
#include "../window_manager.h"
#include "components.h"
#include "context.h"
#include "fmt/format.h"
#include "text_selection.h"
#include "text_unit_motion.h"
#include "theme.h"

namespace afterhours {
namespace ui {

namespace detail {

static inline RectangleType snap_origin(RectangleType rect,
                                        ScalingMode mode, float ui_scale) {
  const float scale = mode == ScalingMode::Adaptive ? ui_scale : 1.0f;
  if (scale <= 0.f)
    return rect;
  rect.x = std::round(rect.x * scale) / scale;
  rect.y = std::round(rect.y * scale) / scale;
  return rect;
}

static inline RectangleType apply_text_offset(RectangleType rect,
                                              TextAlignment alignment,
                                              float dx, float dy) {
  rect.y += dy;
  if (alignment == TextAlignment::Right) {
    rect.width = std::max(0.f, rect.width + dx);
  } else if (alignment == TextAlignment::Center) {
    rect.x += dx;
  } else {
    rect.x += dx;
    rect.width = std::max(0.f, rect.width - dx);
  }
  return rect;
}

static inline const Theme &theme_for(const Entity &entity,
                                     const Theme &fallback) {
  return entity.has<HasThemeSnapshot>()
             ? entity.get<HasThemeSnapshot>().theme
             : fallback;
}

static inline bool is_hidden_for_render(const Entity &entity) {
  const Entity *current = &entity;
  for (int depth = 0; depth < 64; ++depth) {
    if (current->has<ShouldHide>()) return true;
    if (!current->has<UIComponent>()) return false;
    const auto &cmp = current->get<UIComponent>();
    if (cmp.should_hide) return true;
    if (cmp.parent < 0 || cmp.parent == current->id) return false;
    auto parent = UICollectionHolder::getEntityForID(cmp.parent);
    if (!parent) return false;
    current = &parent.asE();
  }
  return false;
}

} // namespace detail

#ifndef AFTERHOURS_MIN_FONT_SIZE
#define AFTERHOURS_MIN_FONT_SIZE 16.0f
#endif
constexpr float MIN_FONT_SIZE = AFTERHOURS_MIN_FONT_SIZE;
constexpr float DEBUG_FONT_SIZE_THRESHOLD = 8.0f;

#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
constexpr bool SHOW_TEXT_OVERFLOW_DEBUG = true;
#else
constexpr bool SHOW_TEXT_OVERFLOW_DEBUG = false;
#endif

inline constexpr float kTextInset = 5.f;

inline Vector2Type text_inset_for(const RectangleType &rect) {
  if (rect.width <= 0.0f || rect.height <= 0.0f)
    return Vector2Type{0.0f, 0.0f};
  return Vector2Type{std::min(kTextInset, rect.width * 0.4f),
                     std::min(kTextInset, rect.height * 0.4f)};
}

inline void warn_ignored_label_padding(const Entity &entity,
                                      const UIComponent &cmp) {
  if (cmp.padding_is_default || !cmp.children.empty())
    return;
  const float padd = cmp.computed_padd[Axis::X] + cmp.computed_padd[Axis::Y];
  if (padd <= 0.f)
    return;
  static bool warned = false;
  static int suppressed = 0;
  if (warned) {
    suppressed++;
    return;
  }
  warned = true;
  const std::string name = entity.has<UIComponentDebug>()
                               ? entity.get<UIComponentDebug>().name()
                               : std::string();
  log_warn("'{}' sets padding on a label with no children. That does nothing "
           "Use text_inset for text spacing, margin for external spacing, or "
           "padding on a wrapper. Further cases are not repeated.",
           name.empty() ? "<unnamed>" : name);
  (void)suppressed;
}

struct TextPositionResult {
  RectangleType rect;
  bool text_fits; // false if font was clamped to minimum (text won't fit)
};

static inline TextPositionResult
position_text_ex(const ui::FontManager &fm, const std::string &text,
                 RectangleType container, TextAlignment alignment,
                 Vector2Type margin_px, float explicit_font_size = 0.f,
                 float extra_spacing = 0.f,
                 TextOverflow text_overflow = TextOverflow::Clip,
                 bool report_overflow = true,
                 float line_height_px = 0.f,
                 const TextEffects &effects = {}) {
  if (text.empty()) {
    return TextPositionResult{
        .rect =
            RectangleType{
                .x = container.x + margin_px.x,
                .y = container.y + margin_px.y,
                .width = MIN_FONT_SIZE,
                .height = MIN_FONT_SIZE,
            },
        .text_fits = true,
    };
  }

  Font font = fm.get_active_font();

  Vector2Type max_text_size = Vector2Type{
      .x = container.width - 2 * margin_px.x,
      .y = container.height - 2 * margin_px.y,
  };

  if (max_text_size.x <= 0 || max_text_size.y <= 0) {
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
    static std::unordered_map<std::string, int> overflow_frame_count;
    overflow_frame_count[text]++;
    if (overflow_frame_count[text] == 3) {
      log_warn("Container too small for text: container={}x{}, margins={}x{}, "
               "text='{}'",
               container.width, container.height, margin_px.x, margin_px.y,
               text.length() > 20 ? text.substr(0, 20) + "..." : text);
    }
#endif
    return TextPositionResult{
        .rect =
            RectangleType{
                .x = container.x + margin_px.x,
                .y = container.y + margin_px.y,
                .width = MIN_FONT_SIZE,
                .height = MIN_FONT_SIZE,
            },
        .text_fits = false,
    };
  }
  // TODO add some caching here?

  float font_size;
  bool text_fits;

  // Measure the layout that will be drawn, or every wrapped label overflows.
  const bool measures_as_block = text_overflow == TextOverflow::Wrap ||
                                 text.find('\n') != std::string::npos;
  const auto measure_laid_out = [&](float size, bool pinned = false) {
    const auto measured = [&](const std::string &s) {
      Vector2Type v = measure_text(font, s.c_str(), size, 1.f + extra_spacing);
      v.x *= effects.scale_x();
      return v;
    };
    if (!measures_as_block) {
      Vector2Type v = measured(text);
      if (pinned && line_height_px > 0.f)
        v.y = line_height_px;
      return v;
    }
    const auto m = detail::measure_wrapped(text, max_text_size.x, measured);
    return Vector2Type{m.width, pinned && line_height_px > 0.f
                                    ? line_height_px *
                                          static_cast<float>(std::max(1, m.line_count))
                                    : m.height};
  };

  if (explicit_font_size > 0.f) {
    if (const float warn_at =
            imm::ThemeDefaults::get().theme.min_font_size_warn_720p;
        warn_at > 0.f && explicit_font_size < warn_at) {
      warn_once(static_cast<int>(explicit_font_size * 100.f),
                "text asks for {}px, below this app's {}px readability floor",
                explicit_font_size, warn_at);
    }
    font_size = explicit_font_size;
    if (std::getenv("AH_TRACE_LBL") && !text.empty())
      log_warn("LBL '{}' fs={} box={}x{}", text.substr(0, 14), font_size,
               container.width, container.height);
    Vector2Type ts = measure_laid_out(font_size, true);
    // Height uses the whole box; the inset cancels out of the centring.
    text_fits = ts.y <= container.height + 0.5f &&
                (text_overflow == TextOverflow::Ellipsis ||
                 ts.x <= max_text_size.x + 0.5f);
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
    if (!text_fits && report_overflow) {
      // Quantised by layout, or dragging spams and the set grows forever.
      constexpr int kBucket = 25;
      constexpr size_t kMaxLogged = 64;
      static std::unordered_set<std::string> logged_explicit;
      const std::string key =
          fmt::format("{}x{}@{}", (int)container.width / kBucket,
                      (int)container.height / kBucket, (int)font_size);
      if (logged_explicit.size() < kMaxLogged &&
          logged_explicit.insert(key).second) {
        log_warn("Text '{}' at explicit font {} overflows container {}x{} "
                 "(margins {}x{}) - it will be clipped, not downscaled. To "
                 "wrap it use with_text_overflow(TextOverflow::Wrap); "
                 "with_wrap() is flex wrap and will not help",
                 text.length() > 20 ? text.substr(0, 20) + "..." : text,
                 font_size, container.width, container.height, margin_px.x,
                 margin_px.y);
        if (logged_explicit.size() == kMaxLogged)
          log_warn("... further text-overflow warnings suppressed");
      }
    }
#endif
  } else {
    float low = MIN_FONT_SIZE;
    float high = std::min(max_text_size.y, 200.f); // Cap at reasonable max
    font_size = low;

    const bool width_constrained = (text_overflow != TextOverflow::Ellipsis);

    while (high - low > 0.5f) {
      float mid = (low + high) / 2.f;
      Vector2Type ts = measure_laid_out(mid);
      bool fits = ts.y <= max_text_size.y &&
                  (!width_constrained || ts.x <= max_text_size.x);
      if (fits) {
        font_size = mid;
        low = mid;
      } else {
        high = mid;
      }
    }

    // The search only raises from the floor, so measure to test the fit.
    const Vector2Type fitted = measure_laid_out(font_size);
    text_fits = fitted.y <= max_text_size.y &&
                (!width_constrained || fitted.x <= max_text_size.x);
    if (!text_fits) {
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
      static std::unordered_set<std::string> logged_texts;
      if (logged_texts.find(text) == logged_texts.end()) {
        logged_texts.insert(text);
        log_warn("Text '{}' cannot fit in container {}x{} with margins {}x{} "
                 "even at the {} floor - it will be clipped",
                 text.length() > 20 ? text.substr(0, 20) + "..." : text,
                 container.width, container.height, margin_px.x, margin_px.y,
                 MIN_FONT_SIZE);
      }
#endif
    }
  }

  Vector2Type text_size =
      measure_text(font, text.c_str(), font_size, 1.f + extra_spacing);
  text_size.x *= effects.scale_x();

  Vector2Type position;
  switch (alignment) {
  default:
    log_warn("Unknown alignment: {}", static_cast<int>(alignment));
    [[fallthrough]];
  case TextAlignment::None: // None defaults to Left alignment
  case TextAlignment::Left:
    position = Vector2Type{
        // No glyph bearing here; backend text draws already include it.
        .x = container.x + margin_px.x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  case TextAlignment::Center: {
    float centered_offset =
        (container.width - 2 * margin_px.x - text_size.x) / 2;
    float text_x = container.x + margin_px.x + centered_offset;
    text_x = std::max(container.x + margin_px.x, text_x);
    position = Vector2Type{
        .x = text_x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  }
  case TextAlignment::Right:
    position = Vector2Type{
        .x = container.x + container.width - margin_px.x - text_size.x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  }

  return TextPositionResult{
      .rect =
          RectangleType{
              .x = position.x,
              .y = position.y,
              .width = font_size,
              .height = font_size,
          },
      .text_fits = text_fits,
  };
}

static inline RectangleType position_text(const ui::FontManager &fm,
                                          const std::string &text,
                                          RectangleType container,
                                          TextAlignment alignment,
                                          Vector2Type margin_px) {
  return position_text_ex(fm, text, container, alignment, margin_px).rect;
}

// Takes the caller's theme, so colour and geometry can't split across themes.
static inline Vector2Type
resolve_text_inset(const Theme &theme,
                   const std::optional<Vector2Type> &override_ = std::nullopt) {
  const Vector2Type base = override_.value_or(theme.text_inset);
  return Vector2Type{base.x * theme.ui_scale, base.y * theme.ui_scale};
}

namespace detail {

inline float resolved_line_height(const HasLabel &label, const UIComponent &cmp,
                                  float screen_height) {
  if (!label.line_height.has_value())
    return 0.f;
  const auto &theme = imm::ThemeDefaults::get().theme;
  return resolve_font_size(*label.line_height, screen_height,
                           cmp.resolved_scaling_mode, theme.ui_scale,
                           theme.text_scale);
}

inline TextEffects effects_for_part(TextEffects effects, float begin,
                                    float end, float total) {
  if (effects.has_gradient() && total > 0.f)
    effects.gradient = effects.gradient->slice(begin / total, end / total);
  return effects;
}

} // namespace detail

static inline Vector2Type default_text_inset() {
  return resolve_text_inset(imm::ThemeDefaults::get().theme);
}

namespace detail {

// Ellipsis dots extend text past [begin,end); they belong to no source byte.
struct LaidOutRun {
  const TextSpan *span = nullptr;
  std::string_view text;
  Color color{};
  std::string font_name;
  size_t begin = 0;
  size_t end = 0;
  RectangleType rect{};
  Vector2Type glyph{};
  float measured_height = 0.f;
  TextEffects effects;

  [[nodiscard]] bool object() const { return span && span->object; }
};

struct LaidOutLine {
  size_t begin = 0;
  size_t end = 0;
  RectangleType rect{};
  std::vector<LaidOutRun> runs;
  bool drawn = true;
};

struct LabelLayoutRequest {
  const std::string *text = nullptr;
  const std::vector<TextSpan> *spans = nullptr;
  RectangleType rect{};
  TextAlignment alignment = TextAlignment::Left;
  TextOverflow overflow = TextOverflow::Clip;
  Vector2Type inset{};
  float explicit_font_size = 0.f;
  float letter_spacing = 0.f;
  float line_height_px = 0.f;
  TextEffects effects;
  std::string base_font;
  colors::FontWeight component_weight = colors::FontWeight::Regular;
  Color plain_color{};
  bool report_overflow = true;
};

// Runs borrow wrap-memo or caller text; use it in the frame that asked.
struct LabelLayout {
  FontManager *fonts = nullptr;
  std::string source_storage;
  bool source_owned = false;
  std::string_view source;
  std::vector<TextSpan> display_storage;
  const WrappedRuns *wrapped = nullptr;
  RectangleType box{};
  Vector2Type inset{};
  float font_size = 0.f;
  float line_height = 0.f;
  float spacing = 1.f;
  float horizontal_scale = 1.f;
  bool block = false;
  bool text_fits = true;
  bool truncated = false;
  Vector2Type origin{};
  std::vector<LaidOutLine> lines;

  LabelLayout() = default;
  LabelLayout(const LabelLayout &) = delete;
  LabelLayout &operator=(const LabelLayout &) = delete;
  LabelLayout(LabelLayout &&other) noexcept
      : fonts(other.fonts),
        source_storage(std::move(other.source_storage)),
        source_owned(other.source_owned), source(other.source),
        display_storage(std::move(other.display_storage)),
        wrapped(other.wrapped), box(other.box), inset(other.inset),
        font_size(other.font_size), line_height(other.line_height),
        spacing(other.spacing), horizontal_scale(other.horizontal_scale),
        block(other.block), text_fits(other.text_fits),
        truncated(other.truncated), origin(other.origin),
        lines(std::move(other.lines)) {
    if (source_owned)
      source = source_storage;
  }
  LabelLayout &operator=(LabelLayout &&) = delete;

  // Measure inside the painted run, or letter spacing drifts at boundaries.
  [[nodiscard]] float x_at(const LaidOutLine &line, size_t byte) const {
    const LaidOutRun *last = nullptr;
    for (const LaidOutRun &run : line.runs) {
      if (run.end <= run.begin)
        continue;
      if (byte <= run.begin && !last)
        return run.rect.x;
      last = &run;
      if (byte > run.end)
        continue;
      if (run.object())
        return byte <= run.begin ? run.rect.x : run.rect.x + run.rect.width;
      const std::string prefix(run.text.substr(0, byte - run.begin));
      return run.rect.x +
             measure_text(fonts->get_font(run.font_name), prefix.c_str(),
                          font_size, spacing)
                     .x *
                 horizontal_scale;
    }
    if (!last)
      return line.rect.x;
    return x_at(line, last->end);
  }

  [[nodiscard]] std::vector<RectangleType> rects_for(size_t begin,
                                                      size_t end) const {
    std::vector<RectangleType> out;
    if (begin >= end || source.empty())
      return out;
    begin = std::min(begin, source.size());
    end = std::min(end, source.size());
    if (begin >= end)
      return out;
    for (size_t i = 0; i < source.size();) {
      const size_t next = next_grapheme_end(source, i);
      if (i < begin && begin < next)
        begin = i;
      if (i < end && end < next)
        end = next;
      i = next;
    }
    for (const LaidOutLine &line : lines) {
      if (!line.drawn)
        continue;
      const size_t from = std::max(begin, line.begin);
      const size_t to = std::min(end, line.end);
      if (from >= to)
        continue;
      const float x0 = x_at(line, from);
      const float x1 = x_at(line, to);
      out.push_back(RectangleType{x0, line.rect.y, std::max(0.f, x1 - x0),
                                  line.rect.height});
    }
    return out;
  }

  [[nodiscard]] size_t byte_offset_at(Vector2Type point) const {
    const LaidOutLine *chosen = nullptr;
    for (const LaidOutLine &line : lines) {
      if (!line.drawn)
        continue;
      chosen = &line;
      if (point.y < line.rect.y + line.rect.height)
        break;
    }
    if (!chosen)
      return 0;
    size_t best = chosen->begin;
    float best_dist = std::abs(point.x - x_at(*chosen, best));
    const auto consider = [&](size_t byte) {
      const float dist = std::abs(point.x - x_at(*chosen, byte));
      if (dist < best_dist) {
        best_dist = dist;
        best = byte;
      }
    };
    for (size_t i = chosen->begin; i < chosen->end;) {
      i = std::min(chosen->end, next_grapheme_end(source, i));
      consider(i);
    }
    return best;
  }
};

static inline LabelLayout layout_label(FontManager &fonts,
                                       const LabelLayoutRequest &req) {
  LabelLayout out;
  out.fonts = &fonts;
  out.box = req.rect;
  out.inset = req.inset;
  out.spacing = 1.f + req.letter_spacing;
  out.horizontal_scale = req.effects.scale_x();

  const bool styled = req.spans && !req.spans->empty();
  size_t spans_bytes = 0;
  if (styled)
    for (const TextSpan &span : *req.spans)
      spans_bytes += span.text.size();
  if (styled && (!req.text || req.text->size() != spans_bytes)) {
    for (const TextSpan &span : *req.spans)
      out.source_storage += span.text;
    out.source_owned = true;
    out.source = out.source_storage;
  } else if (req.text) {
    out.source = *req.text;
  }
  const std::string empty;
  const std::string &source_string =
      out.source_owned ? out.source_storage : (req.text ? *req.text : empty);

  // Resolve weights against the base family, never the active face.
  std::array<std::optional<std::string>, 5> faces;
  const auto font_for = [&](colors::FontWeight span_weight) {
    const colors::FontWeight weight =
        span_weight == colors::FontWeight::Regular ? req.component_weight
                                                   : span_weight;
    const size_t at = static_cast<size_t>(static_cast<int>(weight) / 100 - 3);
    if (!faces[at])
      faces[at] = fonts.resolve_weighted(req.base_font, weight);
    return *faces[at];
  };
  const std::string component_face = font_for(colors::FontWeight::Regular);

  // position_text_ex reads the active face, so borrow and restore it.
  const std::string previous_active = fonts.active_font;
  fonts.active_font = component_face;
  const TextPositionResult positioned = position_text_ex(
      fonts, source_string, req.rect, req.alignment, req.inset,
      req.explicit_font_size, req.letter_spacing, req.overflow,
      req.report_overflow, req.line_height_px, req.effects);
  fonts.active_font = previous_active;
  out.text_fits = positioned.text_fits;
  out.origin = {positioned.rect.x, positioned.rect.y};
  out.font_size = req.explicit_font_size > 0.f ? req.explicit_font_size
                                                : positioned.rect.height;
  if (out.source.empty() || out.font_size < 1.f) {
    out.truncated = !out.source.empty();
    out.line_height = req.line_height_px > 0.f ? req.line_height_px
                                                : out.font_size;
    return out;
  }

  const auto weighted_width = [&](const std::string &text,
                                  colors::FontWeight weight) {
    return measure_text(fonts.get_font(font_for(weight)), text.c_str(),
                        out.font_size, out.spacing)
               .x *
           out.horizontal_scale;
  };
  const float avail_width = req.rect.width - 2.f * req.inset.x;
  const bool hard_breaks = out.source.find('\n') != std::string_view::npos;
  const bool wants_wrap = req.overflow == TextOverflow::Wrap &&
                          req.explicit_font_size > 0.f && avail_width > 0.f;
  // Hard breaks keep their lines; a joined ellipsis could swallow later ones.
  const bool ellipsize = req.overflow == TextOverflow::Ellipsis &&
                         avail_width > 0.f && !hard_breaks;
  size_t keep = out.source.size();
  bool cut = false;

  const std::vector<TextSpan> *display = styled ? req.spans : nullptr;
  if (styled && ellipsize) {
    EllipsizedRuns shown =
        ellipsize_runs_ex(*req.spans, avail_width, weighted_width, out.font_size);
    keep = shown.keep;
    cut = shown.truncated;
    out.display_storage = std::move(shown.runs);
    display = &out.display_storage;
  }

  out.block = styled || hard_breaks || wants_wrap;

  if (out.block) {
    const float wrap_width = wants_wrap ? avail_width : 1e9f;
    // Key every resolved face: the same spans break differently by weight.
    std::string key_font = req.base_font + "|" + component_face;
    if (display)
      for (const TextSpan &span : *display) {
        const std::string face = font_for(span.weight);
        if (key_font.find("|" + face) == std::string::npos)
          key_font += "|" + face;
      }
    const std::uint64_t key =
        display ? wrap_memo::key_for(*display, wrap_width, out.font_size,
                                     out.spacing, key_font,
                                     out.horizontal_scale)
                : wrap_memo::key_for_text(out.source, req.plain_color,
                                          wrap_width, out.font_size,
                                          out.spacing, key_font,
                                          out.horizontal_scale);
    out.wrapped = wrap_memo::lookup(key);
    if (!out.wrapped) {
      if (!display) {
        out.display_storage = {TextSpan{std::string(out.source), req.plain_color}};
        display = &out.display_storage;
      }
      out.wrapped = &wrap_memo::store(
          key, wrap_runs_to_width_ex(*display, wrap_width, weighted_width,
                                     out.font_size));
    }
    if (!styled && !hard_breaks && out.wrapped->lines.size() <= 1) {
      out.block = false;
      out.wrapped = nullptr;
      out.display_storage.clear();
    }
  }

  const auto face_height = [&](const std::string &face) {
    return measure_text(fonts.get_font(face), "Ag", out.font_size, out.spacing)
        .y;
  };
  out.line_height = req.line_height_px > 0.f ? req.line_height_px
                                              : face_height(component_face);
  if (out.line_height <= 0.f)
    out.line_height = out.font_size;

  const auto align_x = [&](float line_width) {
    const float left = req.rect.x + req.inset.x;
    if (req.alignment == TextAlignment::Center)
      return std::max(left, left + (avail_width - line_width) * 0.5f);
    if (req.alignment == TextAlignment::Right)
      return left + avail_width - line_width; // no clamp: keep the right edge
    return left;
  };

  if (!out.block) {
    std::string_view shown = out.source;
    if (ellipsize) {
      std::string text = ellipsize_text(
          out.source, avail_width, [&](const std::string &s) {
            return weighted_width(s, colors::FontWeight::Regular);
          });
      if (text != out.source) {
        cut = true;
        keep = text.size() >= 3 ? text.size() - 3 : 0;
        out.display_storage = {TextSpan{std::move(text), req.plain_color}};
        shown = out.display_storage.front().text;
      }
    }
    const float width =
        measure_text(fonts.get_font(component_face),
                     std::string(shown).c_str(), out.font_size, out.spacing)
                .x *
            out.horizontal_scale;
    const float y = req.rect.y +
                    std::max(0.f, (req.rect.height - out.line_height) * 0.5f);
    LaidOutLine line;
    line.begin = 0;
    line.end = keep;
    line.rect = {align_x(width), y, width, out.line_height};
    LaidOutRun run;
    run.span = out.display_storage.empty() ? nullptr : &out.display_storage.front();
    run.text = shown;
    run.color = req.plain_color;
    run.font_name = component_face;
    run.begin = 0;
    run.end = keep;
    run.rect = line.rect;
    run.measured_height = face_height(component_face);
    run.glyph = {line.rect.x,
                 req.rect.y +
                     (req.rect.height - run.measured_height) * 0.5f};
    run.effects = req.effects;
    line.runs.push_back(std::move(run));
    out.lines.push_back(std::move(line));
    out.truncated = cut || !out.text_fits;
    return out;
  }

  // Pinned rows never shrink; an unpinned styled block may still need to.
  if (req.line_height_px <= 0.f && req.explicit_font_size <= 0.f &&
      out.wrapped->lines.size() > 1 && req.rect.height > 0.f) {
    const float want =
        out.line_height * static_cast<float>(out.wrapped->lines.size());
    if (want > req.rect.height) {
      out.font_size *= req.rect.height / want;
      out.line_height = face_height(component_face);
      if (out.line_height <= 0.f)
        out.line_height = out.font_size;
    }
  }

  const float total =
      out.line_height * static_cast<float>(out.wrapped->lines.size());
  float y = req.rect.y + std::max(0.f, (req.rect.height - total) * 0.5f);
  bool dropped = false;
  for (size_t i = 0; i < out.wrapped->lines.size(); ++i) {
    const TextRunLine &spans = out.wrapped->lines[i];
    const WrappedLine &range = out.wrapped->ranges[i];
    LaidOutLine line;
    line.begin = std::min(range.begin, keep);
    line.end = std::min(range.end, keep);
    line.drawn = y + out.line_height <= req.rect.y + req.rect.height + 0.5f;
    dropped = dropped || !line.drawn;
    float line_width = 0.f;
    const std::vector<float> offsets =
        text_run_offsets(spans, weighted_width, line_width, out.font_size);
    line.rect = {align_x(line_width), y, line_width, out.line_height};
    size_t display_at = range.begin;
    for (size_t j = 0; j < spans.size(); ++j) {
      const TextSpan &span = spans[j];
      const float width =
          span.object ? span.object->width_em * out.font_size
                      : weighted_width(span.text, span.weight);
      LaidOutRun run;
      run.span = &span;
      run.text = span.text;
      run.color = span.color;
      run.font_name = font_for(span.weight);
      run.begin = std::min(display_at, keep);
      run.end = std::min(display_at + span.text.size(), keep);
      run.rect = {line.rect.x + offsets[j], y, width, out.line_height};
      run.measured_height = face_height(run.font_name);
      run.glyph = {run.rect.x,
                   y + (out.line_height - run.measured_height) * 0.5f};
      run.effects =
          effects_for_part(req.effects, offsets[j], offsets[j] + width,
                           line_width);
      line.runs.push_back(std::move(run));
      display_at += span.text.size();
    }
    out.lines.push_back(std::move(line));
    y += out.line_height;
  }
  out.truncated = cut || dropped || !out.text_fits;
  return out;
}

struct LabelScreenBox {
  RectangleType draw_rect{};
  float rotation = 0.f;
  Vector2Type rot_center{};
};

static inline LabelScreenBox label_screen_box(const Entity &entity,
                                              const UIComponent &cmp,
                                              float ui_scale) {
  RectangleType rect =
      snap_origin(cmp.rect(), cmp.resolved_scaling_mode, ui_scale);
  if (entity.has<HasUIModifiers>())
    rect = entity.get<HasUIModifiers>().apply_modifier(rect);
  const WorldTransform world = resolve_world_transform(entity, rect);
  return {world.rect, world.rotation, world.rot_center};
}

static inline LabelLayout layout_entity_label(const Entity &entity,
                                              FontManager &fonts,
                                              const Theme &theme,
                                              float screen_height,
                                              RectangleType draw_rect,
                                              Color plain_color,
                                              const TextEffects &effects,
                                              bool report_overflow) {
  const HasLabel &label = entity.get<HasLabel>();
  const UIComponent &cmp = entity.get<UIComponent>();
  float explicit_fs = 0.f;
  if (cmp.font_size_explicitly_set) {
    const auto &globals = imm::ThemeDefaults::get().theme;
    explicit_fs = resolve_font_size(cmp.font_size, screen_height,
                                    cmp.resolved_scaling_mode, globals.ui_scale,
                                    globals.text_scale);
  }
  LabelLayoutRequest req;
  req.text = &label.label;
  req.spans = label.spans.empty() ? nullptr : &label.spans;
  req.rect = apply_text_offset(draw_rect, label.alignment,
                               label.text_x_offset, label.text_y_offset);
  req.alignment = label.alignment;
  req.overflow = label.text_overflow;
  req.inset = resolve_text_inset(theme_for(entity, theme), label.text_inset);
  req.explicit_font_size = explicit_fs;
  req.letter_spacing = label.letter_spacing;
  req.line_height_px = resolved_line_height(label, cmp, screen_height);
  req.effects = effects;
  req.base_font = cmp.font_name;
  req.component_weight = cmp.font_weight;
  req.plain_color = plain_color;
  req.report_overflow = report_overflow;
  return layout_label(fonts, req);
}

} // namespace detail

/// One screen rect per visual line a byte range touches, from the layout
/// the renderers draw. Offsets index `HasLabel::label`; ask after layout.
/// Ranges clamp, empty or reversed ones answer nothing, and a boundary
/// inside a grapheme takes the whole grapheme. Breaks, ellipsised bytes
/// and dropped lines have no rect. These are layout geometry, not what
/// survived a scissor. Anything the layout doesn't describe -- rotation,
/// unit motion, a checkbox mark, a drag preview, a hidden or unsized
/// widget, tooltips, a text area's whole document -- answers empty.
[[nodiscard]] inline std::vector<RectangleType>
text_rects(const Entity &entity, size_t begin, size_t end, FontManager &fonts,
           const Theme &theme, float screen_height) {
  if (!entity.has<HasLabel>() || !entity.has<UIComponent>() ||
      entity.has<HasCheckboxMark>() || entity.has<HasTextUnitMotion>() ||
      entity.has<HasDragPreview>() || detail::is_hidden_for_render(entity))
    return {};
  const UIComponent &cmp = entity.get<UIComponent>();
  if (cmp.computed[Axis::X] <= 0.f || cmp.computed[Axis::Y] <= 0.f)
    return {};
  const detail::LabelScreenBox where =
      detail::label_screen_box(entity, cmp, theme.ui_scale);
  if (where.rotation != 0.f || where.draw_rect.width <= 0.f ||
      where.draw_rect.height <= 0.f)
    return {};
  const detail::LabelLayout layout = detail::layout_entity_label(
      entity, fonts, theme, screen_height, where.draw_rect, Color{},
      entity.get<HasLabel>().effects(), false);
  return layout.rects_for(begin, end);
}

[[nodiscard]] inline std::vector<RectangleType>
text_rects(const Entity &entity, size_t begin, size_t end) {
  auto *fonts = EntityHelper::get_singleton_cmp<FontManager>();
  if (!fonts)
    return {};
  float screen_height = 720.f;
  if (auto *res = EntityHelper::get_singleton_cmp<
          window_manager::ProvidesCurrentResolution>())
    screen_height = static_cast<float>(res->current_resolution.height);
  const Theme &theme =
      detail::theme_for(entity, imm::ThemeDefaults::get().theme);
  return text_rects(entity, begin, end, *fonts, theme, screen_height);
}

} // namespace ui
} // namespace afterhours

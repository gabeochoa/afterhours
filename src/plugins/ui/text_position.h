#pragma once


#include <algorithm>
#include <cstdlib>
#include <string>
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
#include <unordered_map>
#include <unordered_set>

#include "fmt/format.h"
#endif

#include "../../logging.h"
#include "../../warn_once.h"
#include "text_selection.h"
#include "ui_core_components.h"

namespace afterhours {
namespace ui {

#ifndef AFTERHOURS_MIN_FONT_SIZE
#define AFTERHOURS_MIN_FONT_SIZE 16.0f
#endif
constexpr float MIN_FONT_SIZE = AFTERHOURS_MIN_FONT_SIZE;

// Device pixels; does not scale.
inline constexpr float kTextInset = 5.f;

inline Vector2Type text_inset_for(const RectangleType &rect) {
  if (rect.width <= 0.0f || rect.height <= 0.0f)
    return Vector2Type{0.0f, 0.0f};
  return Vector2Type{std::min(kTextInset, rect.width * 0.4f),
                     std::min(kTextInset, rect.height * 0.4f)};
}

struct TextPositionResult {
  RectangleType rect;
  bool text_fits; // false if clamped to minimum
};

static inline TextPositionResult
position_text_ex(const ui::FontManager &fm, const std::string &text,
                 RectangleType container, TextAlignment alignment,
                 Vector2Type margin_px, float explicit_font_size = 0.f,
                 float extra_spacing = 0.f,
                 TextOverflow text_overflow = TextOverflow::Clip,
                 // False for deliberate clipping/measuring.
                 bool report_overflow = true,
                 // 0 = face's own line height.
                 float line_height_px = 0.f,
                 const TextEffects &effects = {}) {
  // Empty would loop in font sizing.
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
    // First layout frame may be zero-sized.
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

  float font_size;
  bool text_fits;

  // Measure the drawn layout, not one line.
  const bool measures_as_block = text_overflow == TextOverflow::Wrap ||
                                 text.find('\n') != std::string::npos;
  // Auto-fit ignores pinned row height.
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
    // Exact size: report overflow, don't downscale.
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
    // Height vs box, not box less inset; +0.5px.
    text_fits = ts.y <= container.height + 0.5f &&
                (text_overflow == TextOverflow::Ellipsis ||
                 ts.x <= max_text_size.x + 0.5f);
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
    if (!text_fits && report_overflow) {
      // Quantised layout key: drags must not spam/grow.
      constexpr int kBucket = 25;
      constexpr size_t kMaxLogged = 64;
      static std::unordered_set<std::string> logged_explicit;
      const std::string key =
          fmt::format("{}x{}@{}", (int)container.width / kBucket,
                      (int)container.height / kBucket, (int)font_size);
      if (logged_explicit.size() < kMaxLogged &&
          logged_explicit.insert(key).second) {
        // with_wrap() is flex wrap, not this.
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
    float high = std::min(max_text_size.y, 200.f);
    font_size = low;

    // Ellipsis truncates: height only.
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

    // Search only raises; measure instead.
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

  // Glyph height stays the face's own.
  Vector2Type text_size =
      measure_text(font, text.c_str(), font_size, 1.f + extra_spacing);
  text_size.x *= effects.scale_x();

  Vector2Type position;
  switch (alignment) {
  default:
    log_warn("Unknown alignment: {}", static_cast<int>(alignment));
    [[fallthrough]];
  case TextAlignment::None:
  case TextAlignment::Left:
    position = Vector2Type{
        // No bearing: backends already add it.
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

}
}

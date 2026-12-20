#pragma once

// The non-template half of rendering: snap and offset geometry, clip,
// scroll and opacity walks, focus and over-paint submission, text
// positioning and overflow reporting, wrap measurement, label colour,
// text and run drawing, texture placement and the radial glow.
// Included by rendering.h in header-only mode, and by
// src/lib/rendering.cpp in compiled mode. The bodies are the ones that
// were in the header, in the same order, so the text path still inlines
// the helpers it calls on itself at -O2.

#include "rendering.h"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace afterhours::ui::detail {

AH_DEF RectangleType snap_origin(RectangleType rect,
                                        ScalingMode mode, float ui_scale) {
  const float scale = mode == ScalingMode::Adaptive ? ui_scale : 1.0f;
  if (scale <= 0.f)
    return rect;
  rect.x = std::round(rect.x * scale) / scale;
  rect.y = std::round(rect.y * scale) / scale;
  return rect;
}

AH_DEF RectangleType apply_text_offset(RectangleType rect,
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

AH_DEF Color resolve_image_tint(const Entity &entity, float opacity) {
  const Color tint = entity.has<HasImageTint>()
                         ? entity.get<HasImageTint>().color
                         : Color{255, 255, 255, 255};
  return colors::opacity_pct(tint, opacity);
}

AH_DEF std::optional<std::pair<BorderEdge, BorderSide>> border_stroke(
    const Border &border, float roundness, std::bitset<4> corners) {
  if (border.is_uniform() && border.top.style == BorderStyle::Solid)
    return std::pair{BorderEdge::All, border.top};
  if (roundness <= 0.f || corners.none()) return {};
  std::optional<std::pair<BorderEdge, BorderSide>> edge;
  const std::array sides{border.top, border.right, border.bottom, border.left};
  for (size_t i = 0; i < sides.size(); ++i) {
    if (!sides[i].has_border()) continue;
    if (edge || sides[i].style != BorderStyle::Solid) return {};
    edge.emplace(static_cast<BorderEdge>(i), sides[i]);
  }
  return edge;
}

AH_DEF RectangleType fill_rect_for(const Entity &entity,
                                          const RectangleType &draw_rect) {
  if (!entity.has<HasColor>())
    return draw_rect;
  const auto &inset = entity.get<HasColor>().bg_inset;
  if (!inset.has_value())
    return draw_rect;
  const float w = std::max(0.f, draw_rect.width - 2.f * inset->x);
  const float h = std::max(0.f, draw_rect.height - 2.f * inset->y);
  return {draw_rect.x + inset->x, draw_rect.y + inset->y, w, h};
}

AH_DEF bool is_hidden_for_render(const Entity &entity) {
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

AH_DEF float compute_effective_opacity(const Entity &entity) {
  float result = 1.0f;
  EntityID current_id = entity.id;
  int guard = 0;
  while (current_id >= 0 && guard < 64) {
    OptEntity opt_cur = UICollectionHolder::getEntityForID(current_id);
    if (!opt_cur.valid())
      break;
    const Entity &cur = opt_cur.asE();
    if (cur.has<HasOpacity>()) {
      result *= std::clamp(cur.get<HasOpacity>().value, 0.0f, 1.0f);
    }
    if (!cur.has<UIComponent>())
      break;
    EntityID pid = cur.get<UIComponent>().parent;
    if (pid < 0 || pid == current_id)
      break;
    current_id = pid;
    ++guard;
  }
  return std::clamp(result, 0.0f, 1.0f);
}

AH_DEF OptEntity find_clip_ancestor(const Entity &entity) {
  if (!entity.has<UIComponent>())
    return {};

  const UIComponent &cmp = entity.get<UIComponent>();
  EntityID pid = cmp.parent;

  int guard = 0;
  while (pid >= 0 && guard < 64) {
    OptEntity opt_parent = UICollectionHolder::getEntityForID(pid);
    if (!opt_parent.valid()) {
      break;
    }
    Entity &parent = opt_parent.asE();

    if (parent.has_any<HasScrollView, HasClipChildren>()) {
      return opt_parent;
    }
    if (!parent.has<UIComponent>())
      break;
    pid = parent.get<UIComponent>().parent;
    ++guard;
  }
  return {};
}

AH_DEF Vector2Type get_scroll_offset(const Entity &entity) {
  OptEntity scroll_ancestor = find_scroll_view_ancestor(entity);
  if (scroll_ancestor.valid() && scroll_ancestor->has<HasScrollView>()) {
    return scroll_ancestor->get<HasScrollView>().scroll_offset;
  }
  return {0.0f, 0.0f};
}

AH_DEF RectangleType get_scroll_scissor_rect(const Entity &entity) {
  OptEntity scroll_ancestor = find_scroll_view_ancestor(entity);
  if (scroll_ancestor.valid() && scroll_ancestor->has<UIComponent>()) {
    return scroll_ancestor->get<UIComponent>().rect();
  }
  return {0, 0, 0, 0};
}

AH_DEF void update_scroll_view_content_size(Entity &entity) {
  if (!entity.has<HasScrollView>() || !entity.has<UIComponent>()) return;
  auto &scroll = entity.get<HasScrollView>();
  const auto &cmp = entity.get<UIComponent>();
  scroll.content_size = measure_scroll_content(cmp, scroll);
  scroll.clamp_scroll();
}

AH_DEF void draw_focus_paint(const FocusPaint &paint) {
  const auto &ring = paint.ring;
  if (paint.clip) {
    const auto &r = *paint.clip;
    begin_scissor_mode(static_cast<int>(r.x), static_cast<int>(r.y),
                       static_cast<int>(r.width), static_cast<int>(r.height));
  }
  capture::Scope attribute(paint.entity_id, paint.layer);
  push_rotation(paint.rotation_pivot.x, paint.rotation_pivot.y, paint.rotation);
  if (ring.contrast_edges)
    draw_rectangle_rounded_lines(ring.outer_contrast(), ring.roundness_at(ring.thickness),
                                 ring.segments, ring.contrast, ring.corners);
  if (ring.contrast_edges && ring.rect.width > 2.f && ring.rect.height > 2.f)
    draw_rectangle_rounded_lines(ring.inner_contrast(), ring.roundness_at(-1.f),
                                 ring.segments, ring.contrast, ring.corners);
  for (float t = 0; t < ring.thickness; t += 1.f)
    draw_rectangle_rounded_lines(ring.expanded(t), ring.roundness_at(t),
                                 ring.segments, ring.color, ring.corners);
  pop_rotation();
  if (paint.clip) end_scissor_mode();
}

AH_DEF void collect_focus_paint(RenderCommandBuffer &buffer, const FocusPaint &paint) {
  const auto &ring = paint.ring;
  if (paint.clip) {
    const auto &r = *paint.clip;
    buffer.add_scissor_start(static_cast<int>(r.x), static_cast<int>(r.y),
                              static_cast<int>(r.width), static_cast<int>(r.height),
                              paint.layer, paint.entity_id);
  }
  if (ring.contrast_edges)
    buffer.add_rounded_rectangle_outline(ring.outer_contrast(), ring.contrast,
        ring.roundness_at(ring.thickness), ring.segments, ring.corners,
        paint.layer, paint.entity_id, 0.f, paint.rotation,
        paint.rotation_pivot.x, paint.rotation_pivot.y);
  if (ring.contrast_edges && ring.rect.width > 2.f && ring.rect.height > 2.f)
    buffer.add_rounded_rectangle_outline(ring.inner_contrast(), ring.contrast,
        ring.roundness_at(-1.f), ring.segments, ring.corners,
        paint.layer, paint.entity_id, 0.f, paint.rotation,
        paint.rotation_pivot.x, paint.rotation_pivot.y);
  buffer.add_rounded_rectangle_outline(ring.rect, ring.color, ring.roundness,
      ring.segments, ring.corners, paint.layer, paint.entity_id, ring.thickness, paint.rotation,
      paint.rotation_pivot.x, paint.rotation_pivot.y);
  if (paint.clip) buffer.add_scissor_end(paint.layer, paint.entity_id);
}

AH_DEF RectangleType on_draw_rect(const Entity &entity) {
  RectangleType r = entity.get<UIComponent>().rect();
  if (entity.has<HasUIModifiers>())
    r = entity.get<HasUIModifiers>().apply_modifier(r);
  return apply_ancestor_transform(entity, r);
}

AH_DEF WorldTransform on_draw_world(const Entity &entity) {
  RectangleType r = entity.get<UIComponent>().rect();
  if (entity.has<HasUIModifiers>())
    r = entity.get<HasUIModifiers>().apply_modifier(r);
  return resolve_world_transform(entity, r);
}

AH_DEF void draw_over_paint(const OverPaint &paint) {
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  if (!opt.valid() || !opt->template has<HasOnDraw>() ||
      !opt->template get<HasOnDraw>().over)
    return;
  const Entity &entity = opt.asE();
  const auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  const bool clipped = has_clip && !entity.has<HasScrollView>();
  if (clipped)
    begin_scissor_mode(static_cast<int>(clip.x), static_cast<int>(clip.y),
                       static_cast<int>(clip.width), static_cast<int>(clip.height));
  capture::Scope attribute(paint.entity_id, paint.layer);
  const WorldTransform world = on_draw_world(entity);
  push_rotation(world.rot_center.x, world.rot_center.y, world.rotation);
  entity.get<HasOnDraw>().over(world.rect);
  pop_rotation();
  if (clipped) end_scissor_mode();
}

AH_DEF void collect_over_paint(RenderCommandBuffer &buffer, const OverPaint &paint) {
  auto opt = UICollectionHolder::getEntityForID(paint.entity_id);
  if (!opt.valid() || !opt->template has<HasOnDraw>() ||
      !opt->template get<HasOnDraw>().over)
    return;
  const Entity &entity = opt.asE();
  const auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  const bool clipped = has_clip && !entity.has<HasScrollView>();
  if (clipped)
    buffer.add_scissor_start(static_cast<int>(clip.x), static_cast<int>(clip.y),
                             static_cast<int>(clip.width), static_cast<int>(clip.height),
                             paint.layer, paint.entity_id);
  const WorldTransform world = on_draw_world(entity);
  buffer.add_custom(world.rect, &entity.get<HasOnDraw>().over, paint.layer,
                    paint.entity_id, world.rotation, world.rot_center.x,
                    world.rot_center.y);
  if (clipped) buffer.add_scissor_end(paint.layer, paint.entity_id);
}

} // namespace afterhours::ui::detail

namespace afterhours::ui {

AH_DEF int to_cursor_id(CursorType cursor) {
  switch (cursor) {
  case CursorType::Default:
    return 0; // MOUSE_CURSOR_DEFAULT
  case CursorType::Pointer:
    return 4; // MOUSE_CURSOR_POINTING_HAND
  case CursorType::Text:
    return 2; // MOUSE_CURSOR_IBEAM
  case CursorType::ResizeH:
    return 5; // MOUSE_CURSOR_RESIZE_EW
  case CursorType::ResizeV:
    return 6; // MOUSE_CURSOR_RESIZE_NS
  }
  return 0;
}

AH_DEF void warn_ignored_label_padding(const Entity &entity,
                                      const UIComponent &cmp) {
  if (cmp.padding_is_default || !cmp.children.empty())
    return;
  const float padd = cmp.computed_padd[Axis::X] + cmp.computed_padd[Axis::Y];
  if (padd <= 0.f)
    return;
  // Once per run: wm alone has 541 of these.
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

AH_DEF TextPositionResult
position_text_ex(const ui::FontManager &fm, const std::string &text,
                 RectangleType container, TextAlignment alignment,
                 Vector2Type margin_px, float explicit_font_size,
                 float extra_spacing,
                 TextOverflow text_overflow,
                 bool report_overflow,
                 float line_height_px,
                 const TextEffects &effects) {
  // Early return for empty text - prevents infinite loop in font size
  // calculation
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

  // Calculate the maximum text size based on the container size and margins
  Vector2Type max_text_size = Vector2Type{
      .x = container.width - 2 * margin_px.x,
      .y = container.height - 2 * margin_px.y,
  };

  // Check for invalid container (negative or zero usable space)
  if (max_text_size.x <= 0 || max_text_size.y <= 0) {
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
    // Only warn when overflow persists across multiple frames. Elements with
    // percent/absolute sizing may have zero dimensions on their first layout
    // frame before the autolayout pass resolves them.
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

  // "Does it fit" has to be asked of the layout the text will actually be
  // drawn as. A wrapping or hard-broken label measured as one long line is
  // always wider than its box, so every one of them reported as overflowing --
  // which is both wrong and loud, since the warning fires per frame per size
  // and a dragged box is a new size every frame.
  const bool measures_as_block = text_overflow == TextOverflow::Wrap ||
                                 text.find('\n') != std::string::npos;
  // `pinned` is set only where the font size is pinned as well. Auto-fit
  // still sizes the font against the face's own line, because a row height
  // on its own says nothing about how large the glyphs in it should be.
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
    // Exact-size mode: use the requested size directly (never downscale to fit).
    // Text may overflow; report that accurately via text_fits so the overflow
    // debug indicator + warning cover explicitly-sized text too (previously
    // hardcoded true, so an oversized explicit font silently clipped).
    // Report it, do not only resize it silently.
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
    // Height is judged against the box, not the box less the inset. The
    // inset cancels out of the centring below and the label is scissored to
    // its box, so charging it called an exactly-sized box clipped when
    // nothing was going to clip it. Auto-fit still reserves the inset,
    // because there the inset is what the font is being sized to leave.
    // Half a pixel, as the line-drawing loop allows: a pinned 30px row
    // twice over is a 60px box, whatever float rounding says.
    text_fits = ts.y <= container.height + 0.5f &&
                (text_overflow == TextOverflow::Ellipsis ||
                 ts.x <= max_text_size.x + 0.5f);
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
    if (!text_fits && report_overflow) {
      // Keyed on the LAYOUT, not the string. Keying on text meant an editable
      // field logged a fresh line on every keystroke -- and grew this set
      // without bound for the life of the process. The container and font are
      // the actionable part anyway; the string is only there to locate it.
      //
      // Quantised, because a container being *dragged* is a new exact size
      // every frame, which brings back both the per-frame spam and the
      // unbounded set. A resize crosses a 25px bucket rarely enough to stay
      // readable while still reporting each distinct size it settles at. The
      // cap is the backstop for anything that defeats the bucketing.
      constexpr int kBucket = 25;
      constexpr size_t kMaxLogged = 64;
      static std::unordered_set<std::string> logged_explicit;
      const std::string key =
          fmt::format("{}x{}@{}", (int)container.width / kBucket,
                      (int)container.height / kBucket, (int)font_size);
      if (logged_explicit.size() < kMaxLogged &&
          logged_explicit.insert(key).second) {
        // Name the API: with_wrap() is flex wrap and does nothing here, and
        // that is the first thing people reach for.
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
    // Use binary search to find largest font size that fits
    float low = MIN_FONT_SIZE;
    float high = std::min(max_text_size.y, 200.f); // Cap at reasonable max
    font_size = low;

    // When text_overflow is Ellipsis, text will be truncated to fit width,
    // so only constrain font size by height.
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

    // The search starts at the floor and only ever raises, so asking whether
    // font_size landed below it is always false. Measure instead.
    const Vector2Type fitted = measure_laid_out(font_size);
    text_fits = fitted.y <= max_text_size.y &&
                (!width_constrained || fitted.x <= max_text_size.x);
    if (!text_fits) {
#ifdef AFTERHOURS_DEBUG_TEXT_OVERFLOW
      // Only log once per unique text to avoid spamming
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

  // Measure with final font size for accurate positioning. The height
  // stays the face's own even under a pinned row: glyphs centre in the box
  // by where they actually are, while the row says what they occupy.
  Vector2Type text_size =
      measure_text(font, text.c_str(), font_size, 1.f + extra_spacing);
  text_size.x *= effects.scale_x();

  // Calculate the text position based on the alignment and margins
  Vector2Type position;
  switch (alignment) {
  default:
    log_warn("Unknown alignment: {}", static_cast<int>(alignment));
    [[fallthrough]];
  case TextAlignment::None: // None defaults to Left alignment
  case TextAlignment::Left:
    position = Vector2Type{
        // No first-glyph bearing: every backend's text draw already puts
        // the glyph at its own offset inside the advance, so adding it
        // here counted it twice -- and only on raylib, where the other
        // renderer didn't, which moved left-aligned labels by a bearing
        // when an app flipped use_batched.
        .x = container.x + margin_px.x,
        .y = container.y + margin_px.y +
             (container.height - 2 * margin_px.y - text_size.y) / 2,
    };
    break;
  case TextAlignment::Center: {
    // Calculate centered position, but clamp to prevent starting before
    // container left edge
    float centered_offset =
        (container.width - 2 * margin_px.x - text_size.x) / 2;
    float text_x = container.x + margin_px.x + centered_offset;
    // Clamp so text never starts before container left edge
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

} // namespace afterhours::ui
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING

namespace afterhours::ui::detail {

AH_DEF void register_label_for_testing(const Entity &entity,
                                       const std::string &text,
                                       RectangleType bounds,
                                       float screen_width, float screen_height) {
  if (!testing::test_input::detail::test_mode) return;
  // A watermelon should read as one in a dump, not as U+FFFC.
  std::string readable = text;
  if (entity.has<HasLabel>() && has_inline_objects(entity.get<HasLabel>().spans))
    readable = inline_alt_text(entity.get<HasLabel>().spans);
  RectangleType viewport{0.f, 0.f, screen_width, screen_height};
  const auto [has_clip, clip] = compute_intersected_clip_rect(entity);
  if (has_clip) {
    const RectangleType scissor{
        static_cast<float>(static_cast<int>(clip.x)),
        static_cast<float>(static_cast<int>(clip.y)),
        static_cast<float>(static_cast<int>(clip.width)),
        static_cast<float>(static_cast<int>(clip.height))};
    viewport = intersect_rects(viewport, scissor);
  }
  testing::VisibleTextRegistry::instance().register_text_in_clip(
      readable, bounds.x, bounds.y, bounds.width, bounds.height,
      viewport.x, viewport.y, viewport.width, viewport.height);
}

} // namespace afterhours::ui::detail
#endif

namespace afterhours::ui::detail {

AH_DEF Color resolve_label_color(const HasLabel &hasLabel, const Theme &theme) {
  if (hasLabel.explicit_text_color.has_value()) {
    const Color c = hasLabel.explicit_text_color.value();
    return hasLabel.is_disabled ? colors::darken(c, 0.5f) : c;
  }
  if (hasLabel.background_hint.has_value()) {
    const Color c = colors::auto_text_color(hasLabel.background_hint.value(),
                                            theme.font, theme.darkfont);
    return hasLabel.is_disabled ? colors::darken(c, 0.5f) : c;
  }
  return theme.from_usage(Theme::Usage::Font, hasLabel.is_disabled);
}

} // namespace afterhours::ui::detail

namespace afterhours::ui {

AH_DEF WrappedTextMetrics
measure_text_wrapped(TextMeasureCache &cache, std::string_view text,
                     std::string_view font_name, float font_size,
                     float max_width, float spacing,
                     const TextEffects &effects) {
  return detail::measure_wrapped(
      std::string(text), max_width, [&](const std::string &s) {
        Vector2Type v = cache.measure(s, font_name, font_size, spacing);
        v.x *= effects.scale_x();
        return v;
      });
}

} // namespace afterhours::ui

namespace afterhours::ui::detail {

AH_DEF float resolved_line_height(const HasLabel &label, const UIComponent &cmp,
                                  float screen_height) {
  if (!label.line_height.has_value())
    return 0.f;
  const auto &theme = imm::ThemeDefaults::get().theme;
  return resolve_font_size(*label.line_height, screen_height,
                           cmp.resolved_scaling_mode, theme.ui_scale,
                           theme.text_scale);
}

AH_DEF TextEffects effects_with_opacity(const HasLabel &label, float opacity) {
  TextEffects out = label.effects();
  if (opacity < 1.0f) {
    if (out.shadow)
      out.shadow->color = colors::opacity_pct(out.shadow->color, opacity);
    if (out.gradient) {
      out.gradient->from = colors::opacity_pct(out.gradient->from, opacity);
      out.gradient->to = colors::opacity_pct(out.gradient->to, opacity);
    }
    if (out.chromatic) {
      out.chromatic->first = colors::opacity_pct(out.chromatic->first, opacity);
      out.chromatic->second =
          colors::opacity_pct(out.chromatic->second, opacity);
    }
  }
  return out;
}

AH_DEF RectangleType label_clip_rect(RectangleType rect,
                                     const TextEffects &effects,
                                     const std::optional<TextStroke> &stroke) {
  const TextPaintExtent e = effects.paint_extent(stroke);
  if (!e.any())
    return rect;
  return RectangleType{rect.x - e.left, rect.y - e.top,
                       rect.width + e.left + e.right,
                       rect.height + e.top + e.bottom};
}

AH_DEF TextEffects effects_for_part(TextEffects effects, float begin,
                                    float end, float total) {
  if (effects.has_gradient() && total > 0.f)
    effects.gradient = effects.gradient->slice(begin / total, end / total);
  return effects;
}

AH_DEF void draw_text_overflow_debug(RectangleType rect) {
  const Color overlay{255, 50, 50, 60}, border{255, 50, 50, 200};
  const float t = 2.0f;
  draw_rectangle(rect, overlay);
  draw_rectangle(RectangleType{rect.x, rect.y, rect.width, t}, border);
  draw_rectangle(
      RectangleType{rect.x, rect.y + rect.height - t, rect.width, t}, border);
  draw_rectangle(RectangleType{rect.x, rect.y, t, rect.height}, border);
  draw_rectangle(
      RectangleType{rect.x + rect.width - t, rect.y, t, rect.height}, border);
}

} // namespace afterhours::ui::detail

namespace afterhours::ui {

AH_DEF std::optional<ResolvedTextOrigin>
resolved_text_origin(const Entity &entity,
                     const ui::FontManager &fm, const Theme &theme,
                     float screen_height) {
  if (!entity.has<HasLabel>() || !entity.has<UIComponent>())
    return std::nullopt;
  const HasLabel &hasLabel = entity.get<HasLabel>();
  const UIComponent &cmp = entity.get<UIComponent>();
  float explicit_fs = 0.f;
  if (cmp.font_size_explicitly_set) {
    const float uis = imm::ThemeDefaults::get().theme.ui_scale;
    explicit_fs = resolve_to_pixels(cmp.font_size, screen_height,
                                    cmp.resolved_scaling_mode, uis);
  }
  const Vector2Type inset = resolve_text_inset(theme, hasLabel.text_inset);
  RectangleType label_rect = detail::apply_text_offset(
      cmp.rect(), hasLabel.alignment, hasLabel.text_x_offset,
      hasLabel.text_y_offset);
  const TextPositionResult pos = position_text_ex(
      fm, hasLabel.label.c_str(), label_rect, hasLabel.alignment, inset,
      explicit_fs, hasLabel.letter_spacing, hasLabel.text_overflow, false,
      detail::resolved_line_height(hasLabel, cmp, screen_height),
      hasLabel.effects());
  return ResolvedTextOrigin{
      .origin = Vector2Type{pos.rect.x, pos.rect.y},
      .font_size = pos.rect.height,
      .inset = inset,
      .laid_out_rect = cmp.rect(),
      .text_fits = pos.text_fits,
  };
}

AH_DEF bool draw_text_in_rect(
    const ui::FontManager &fm, const std::string &text, RectangleType rect,
    TextAlignment alignment, Color color, bool show_debug_indicator,
    const std::optional<TextStroke> &stroke,
    const std::optional<TextShadow> &shadow,
    float rotation, float rot_center_x, float rot_center_y,
    TextOverflow text_overflow,
    float letter_spacing,
    float explicit_font_size,
    bool report_overflow,
    Vector2Type inset,
    bool register_text,
    float line_height_px, TextEffects effects) {
  if (!effects.shadow.has_value())
    effects.shadow = shadow;
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
  // Register text for E2E testing assertions (only visible-in-viewport text)
  if (register_text && testing::test_input::detail::test_mode) {
    auto *pcr = EntityHelper::get_singleton_cmp<
        window_manager::ProvidesCurrentResolution>();
    float vw = pcr ? static_cast<float>(pcr->width()) : 1280.f;
    float vh = pcr ? static_cast<float>(pcr->height()) : 720.f;
    testing::VisibleTextRegistry::instance().register_text_if_visible(
        text, rect.x, rect.y, rect.width, rect.height, vw, vh);
  }
#endif

  (void)register_text;

  // Multi-line: split into lines and draw each stacked vertically. Two ways in
  // -- a hard '\n', which always breaks, or TextOverflow::Wrap with an explicit
  // font size (soft wrapping is only well-defined at a known size). Each line
  // is drawn with Clip and contains no '\n', so this never re-enters.
  //
  // Hard breaks are handled here rather than left to the backend: raylib's
  // DrawTextEx honours '\n' but sokol and the recording backend do not, so
  // without this the same label renders differently per backend.
  const bool has_hard_break = text.find('\n') != std::string::npos;
  const bool soft_wraps =
      text_overflow == TextOverflow::Wrap && explicit_font_size > 0.f;
  if ((has_hard_break || soft_wraps) && !text.empty() && rect.width > 0.f) {
    Font font = fm.get_active_font();
    float spacing = 1.f + letter_spacing;
    // No pinned size: auto-fit as the single-line path would, then shrink so
    // every line fits rather than just the first.
    float font_size = explicit_font_size;
    std::optional<TextPositionResult> parent;
    if (font_size <= 0.f) {
      parent = position_text_ex(fm, text, rect, alignment, inset,
                                explicit_font_size, letter_spacing,
                                text_overflow, report_overflow,
                                line_height_px, effects);
      font_size = parent->rect.height;
    }
    // Only soft-wrap when asked; otherwise break on '\n' alone.
    float max_width = soft_wraps ? rect.width - 2.f * inset.x : 1e9f;

    auto line_width = [&](const std::string &s) {
      return measure_text(font, s.c_str(), font_size, spacing).x *
             effects.scale_x();
    };

    // Greedy word wrap. Words wider than max_width break between graphemes.
    std::vector<std::string> lines =
        detail::wrap_text_to_width(text, max_width, line_width);

    if (lines.size() > 1) {
      float line_h = line_height_px > 0.f
                         ? line_height_px
                         : measure_text(font, "Ag", font_size, spacing).y;
      // A pinned row height is the caller's row, so the font is not shrunk
      // to fit it; lines past the bottom are dropped by the loop below.
      if (line_height_px <= 0.f && explicit_font_size <= 0.f &&
          rect.height > 0.f) {
        const float want = line_h * static_cast<float>(lines.size());
        if (want > rect.height) {
          font_size *= rect.height / want;
          line_h = measure_text(font, "Ag", font_size, spacing).y;
        }
      }
      float total_h = line_h * static_cast<float>(lines.size());
      // Whether the block fits is this call's question, asked once of the
      // whole block. The per-line calls below get a rect exactly one row
      // tall, so letting them answer it painted an indicator per line --
      // and under a pinned row tighter than the face, every line of a
      // block that fits perfectly well said it didn't.
      if (!parent)
        parent = position_text_ex(fm, text, rect, alignment, inset,
                                  explicit_font_size, letter_spacing,
                                  text_overflow, report_overflow,
                                  line_height_px, effects);
      if (show_debug_indicator && !parent->text_fits)
        detail::draw_text_overflow_debug(rect);
      // Vertically center the block within the rect.
      float y = rect.y + std::max(0.f, (rect.height - total_h) * 0.5f);
      bool truncated = !parent->text_fits;
      for (const auto &ln : lines) {
        // A line that does not fully fit is dropped, not drawn: the
        // own-box clip would otherwise slice it mid-glyph.
        if (y + line_h <= rect.y + rect.height + 0.5f) {
          RectangleType line_rect{rect.x, y, rect.width, line_h};
          draw_text_in_rect(fm, ln, line_rect, alignment, color,
                            /*show_debug_indicator=*/false, stroke, std::nullopt,
                            rotation, rot_center_x, rot_center_y,
                            TextOverflow::Clip, letter_spacing, font_size,
                            /*report_overflow=*/false, inset, false, line_h,
                            effects);
        } else {
          truncated = true;
        }
        y += line_h;
      }
      return truncated;
    }
    // Single line that fits: fall through to normal single-line rendering.
  }

  const TextPositionResult result = position_text_ex(
      fm, text, rect, alignment, inset, explicit_font_size, letter_spacing,
      text_overflow, report_overflow, line_height_px, effects);
  if (show_debug_indicator && !result.text_fits)
    detail::draw_text_overflow_debug(rect);

  // Effectively zero, as in nothing to rasterise. This used to test
  // MIN_FONT_SIZE, so any text below the floor was silently not drawn, and the
  // clamp above was the only thing keeping that from happening.
  if (result.rect.height < 1.f) {
    return !text.empty();
  }

  // Handle text overflow ellipsis truncation
  std::string truncated_text;
  const std::string &render_text = [&]() -> const std::string & {
    if (text_overflow != TextOverflow::Ellipsis || text.empty()) {
      return text;
    }
    Font font = fm.get_active_font();
    float font_size = result.rect.height;
    float spacing = 1.f + letter_spacing;
    float max_width = rect.width - 2.f * inset.x;
    if (max_width <= 0.f)
      return text;

    truncated_text =
        ellipsize_text(text, max_width, [&](const std::string &s) {
          return measure_text(font, s.c_str(), font_size, spacing).x *
                 effects.scale_x();
        });
    return truncated_text;
  }();
  const bool truncated = text_overflow == TextOverflow::Ellipsis
                             ? render_text != text
                             : !result.text_fits;

  const RectangleType sizing = result.rect;
  const float center_x = (rot_center_x != 0.f || rot_center_y != 0.f)
                             ? rot_center_x
                             : rect.x + rect.width / 2.f;
  const float center_y = (rot_center_x != 0.f || rot_center_y != 0.f)
                             ? rot_center_y
                             : rect.y + rect.height / 2.f;
  text_effect::draw_layers(fm.get_active_font(), render_text,
                           {sizing.x, sizing.y}, sizing.height,
                           1.f + letter_spacing, color, stroke, effects,
                           rotation, center_x, center_y);
  return truncated;
}

AH_DEF bool draw_runs_in_rect(
    ui::FontManager &fm, const std::vector<TextSpan> &runs,
    RectangleType rect, TextAlignment alignment,
    bool show_debug_indicator,
    const std::optional<TextStroke> &stroke,
    const std::optional<TextShadow> &shadow,
    float rotation, float rot_center_x, float rot_center_y,
    TextOverflow text_overflow, float letter_spacing,
    float explicit_font_size, const std::string &joined,
    Vector2Type inset,
    bool register_text,
    float line_height_px, TextEffects effects) {
  if (runs.empty() || rect.width <= 0.f)
    return false;
  if (!effects.shadow.has_value())
    effects.shadow = shadow;

  Font font = fm.get_active_font();
  float font_size = explicit_font_size;
  // Asked of the joined text, as the batched path asks it, so both
  // renderers report the same overflow for the same styled label.
  const std::optional<TextPositionResult> parent =
      joined.empty() ? std::nullopt
                     : std::optional<TextPositionResult>(position_text_ex(
                           fm, joined, rect, alignment, inset,
                           explicit_font_size, letter_spacing, text_overflow,
                           true, line_height_px, effects));
  if (font_size <= 0.f)
    font_size = parent ? parent->rect.height : MIN_FONT_SIZE;
  if (show_debug_indicator && parent && !parent->text_fits)
    detail::draw_text_overflow_debug(rect);
  const float spacing = 1.f + letter_spacing;

  // Per-run weight resolves against the ACTIVE font's family. resolve_weighted
  // returns the base name when that variant was never loaded, so an app with
  // no bold face renders regular rather than throwing in get_font.
  const std::string base_font = fm.active_font;
  const auto font_for = [&](colors::FontWeight w) {
    return fm.get_font(fm.resolve_weighted(base_font, w));
  };
  const auto weighted_width = [&](const std::string &s, colors::FontWeight w) {
    return measure_text(font_for(w), s.c_str(), font_size, spacing).x *
           effects.scale_x();
  };

  std::vector<TextSpan> ellipsized;
  const std::vector<TextSpan> *runs_ptr = &runs;
  if (text_overflow == TextOverflow::Ellipsis) {
    const float max_width = rect.width - 2.f * inset.x;
    if (max_width > 0.f) {
      ellipsized = detail::ellipsize_runs(runs, max_width, weighted_width, font_size);
      runs_ptr = &ellipsized;
    }
  }

  // Only wrap when asked and a size is known, matching draw_text_in_rect.
  const bool wants_wrap =
      text_overflow == TextOverflow::Wrap && explicit_font_size > 0.f;
  const float wrap_width = wants_wrap ? (rect.width - 2.f * inset.x) : 1e9f;
  if (wrap_width <= 0.f)
    return false;

  // Memoised: this runs every frame, usually on text that hasn't changed.
  const std::uint64_t wrap_key = detail::wrap_memo::key_for(
      *runs_ptr, wrap_width, font_size, spacing, base_font,
      effects.scale_x());
  const std::vector<detail::TextRunLine> *cached =
      detail::wrap_memo::lookup(wrap_key);
  const std::vector<detail::TextRunLine> &lines =
      cached ? *cached
             : detail::wrap_memo::store(
                   wrap_key,
                   detail::wrap_runs_to_width(*runs_ptr, wrap_width,
                                              weighted_width, font_size));
  float line_h = line_height_px > 0.f
                     ? line_height_px
                     : measure_text(font, "Ag", font_size, spacing).y;
  bool truncated = parent && !parent->text_fits;
  // Auto-fit above sized the font against the joined text, i.e. for a single
  // line. Hard breaks still split it, so shrink to fit every line. A pinned
  // row height is not shrunk: lines past the bottom are dropped below.
  if (line_height_px <= 0.f && explicit_font_size <= 0.f && lines.size() > 1 &&
      rect.height > 0.f) {
    const float want = line_h * static_cast<float>(lines.size());
    if (want > rect.height) {
      font_size *= rect.height / want;
      line_h = measure_text(font, "Ag", font_size, spacing).y;
    }
  }
  const float total_h = line_h * static_cast<float>(lines.size());
  float y = rect.y + std::max(0.f, (rect.height - total_h) * 0.5f);

  for (const auto &line : lines) {
    if (line.empty()) {
      y += line_h; // blank line from a "\n\n"
      continue;
    }
    // A line that does not fully fit is dropped, not drawn: the
    // own-box clip would otherwise slice it mid-glyph.
    if (y + line_h > rect.y + rect.height + 0.5f) {
      truncated = true;
      y += line_h;
      continue;
    }
    float line_w = 0.f;
    const std::vector<float> offsets =
        detail::text_run_offsets(line, weighted_width, line_w, font_size);

    // Mirror position_text_ex's alignment maths so a label lands in the same
    // place whether it is drawn as plain text or as styled runs.
    float x = rect.x + inset.x;
    if (alignment == TextAlignment::Center)
      x = std::max(rect.x + inset.x,
                   rect.x + inset.x + (rect.width - 2.f * inset.x - line_w) / 2.f);
    else if (alignment == TextAlignment::Right)
      x = rect.x + rect.width - inset.x - line_w;

    for (size_t ri = 0; ri < line.size(); ri++) {
      const auto &run = line[ri];
      const float w = run.object ? run.object->width_em * font_size
                                 : weighted_width(run.text, run.weight);
      RectangleType run_rect{x + offsets[ri], y, w, line_h};
      if (run.object) {
        if (const auto tex = inline_object_texture(*run.object))
          // position_texture's convention: dest is the bottom-right,
          // because the origin passed along is the whole size.
          texture_manager::draw_texture_pro(
              tex->texture, tex->source,
              {run_rect.x + w,
               run_rect.y + (line_h + font_size) * 0.5f, w, font_size},
              Vector2Type{w, font_size}, 0.f, run.color);
        continue;
      }
      // draw_text_in_rect draws with the ACTIVE font, so the weight has to be
      // swapped in around the call and put back afterwards.
      const std::string want = fm.resolve_weighted(base_font, run.weight);
      const bool swap = want != fm.active_font;
      if (swap)
        fm.set_active(want);
      // Same as the per-line calls above: a run's rect is sized to that run,
      // so charging it margins would report overflow for every one of them.
      truncated =
          draw_text_in_rect(
              fm, run.text, run_rect, TextAlignment::Left, run.color,
              /*show_debug_indicator=*/false, stroke, std::nullopt, rotation,
              rot_center_x, rot_center_y, TextOverflow::Clip, letter_spacing,
              font_size, false, Vector2Type{0.f, 0.f}, register_text, line_h,
              detail::effects_for_part(effects, offsets[ri],
                                       offsets[ri] + w, line_w)) ||
          truncated;
      if (swap)
        fm.set_active(base_font);
    }
    y += line_h;
  }
  return truncated;
}

AH_DEF Vector2Type
position_texture(texture_manager::Texture, Vector2Type size,
                 RectangleType container,
                 texture_manager::HasTexture::Alignment alignment,
                 Vector2Type margin_px) {
  // Calculate the text position based on the alignment and margins
  Vector2Type position;

  switch (alignment) {
  case texture_manager::HasTexture::Alignment::Left:
    position = Vector2Type{
        .x = container.x + margin_px.x,
        .y = container.y + margin_px.y + size.x,
    };
    break;
  case texture_manager::HasTexture::Alignment::Center:
    position = Vector2Type{
        .x = container.x + margin_px.x + (container.width / 2) + (size.x / 2),
        .y = container.y + margin_px.y + (container.height / 2) + (size.y / 2),
    };
    break;
  case texture_manager::HasTexture::Alignment::Right:
    position = Vector2Type{
        .x = container.x + container.width - margin_px.x + size.x,
        .y = container.y + margin_px.y + size.y,
    };
    break;
  default:
    // Handle unknown alignment (shouldn't happen)
    break;
  }

  return Vector2Type{
      .x = position.x,
      .y = position.y,
  };
}

AH_DEF void
draw_texture_in_rect(texture_manager::Texture texture, RectangleType rect,
                     texture_manager::HasTexture::Alignment alignment,
                     texture_manager::Color tint) {
  float scale = (float)texture.height / rect.height;
  Vector2Type size = {
      (float)texture.width / scale,
      (float)texture.height / scale,
  };

  Vector2Type location = position_texture(texture, size, rect, alignment);

  texture_manager::draw_texture_pro(texture,
                                    RectangleType{
                                        0.0f,
                                        0.0f,
                                        (float)texture.width,
                                        (float)texture.height,
                                    },
                                    RectangleType{
                                        .x = location.x,
                                        .y = location.y,
                                        .width = size.x,
                                        .height = size.y,
                                    },
                                    size, 0.f, tint);
}

AH_DEF void draw_radial_glow(Vector2Type center, float radius_x,
                             float radius_y, Color color, int rings) {
  if (radius_x <= 0.f || radius_y <= 0.f || color.a == 0)
    return;
  rings = std::max(1, rings);
  for (int i = rings; i >= 1; --i) {
    const float frac = static_cast<float>(i) / static_cast<float>(rings);
    const float fall = (1.f - frac) * (1.f - frac);
    Color layer = color;
    layer.a = glow_layer_alpha(color.a, fall, rings);
    draw_ellipse(static_cast<int>(center.x), static_cast<int>(center.y),
                 radius_x * frac, radius_y * frac, layer);
  }
}

} // namespace afterhours::ui

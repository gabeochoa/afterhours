#pragma once

// Windowed list: imm_virtual_list.h header-only, src/lib/ui_virtual_list.cpp compiled.
#include "imm_virtual_list.h"

namespace afterhours {
namespace ui {
namespace imm {
namespace detail {

AH_DEF std::vector<size_t> virtual_keys(size_t count, KeyRef key_of) {
  std::vector<size_t> keys(count);
  for (size_t i = 0; i < count; i++)
    keys[i] = key_of(i);
  return keys;
}

AH_DEF void refresh_virtual_index(HasVirtualListIndex &idx, size_t count,
                                  HeightRef height_of) {
  const size_t old = idx.heights.size();
  if (count != old) {
    idx.heights.resize(count);
    idx.prefix.resize(count + 1);
    if (count > old)
      idx.invalidate(old, count);
  }
  // Clamp at use only: dirty_from may hold the union identity past count.
  const size_t from = std::min(idx.dirty_from, count);
  const size_t to = std::min(idx.dirty_to, count);
  for (size_t i = from; i < to; i++) {
    const float h = height_of(i);
    idx.heights[i] = h > 0.f ? h : 1.f;
  }
  const size_t pfrom = std::min({idx.prefix_from, from, count});
  for (size_t i = pfrom; i < count; i++)
    idx.prefix[i + 1] = idx.prefix[i] + idx.heights[i];
  idx.dirty_from = HasVirtualListIndex::kDirtyEmpty;
  idx.dirty_to = 0;
  idx.prefix_from = count;
}

} // namespace detail

AH_DEF ElementResult virtual_list_impl(UIContextCore &ctx, EntityParent ep_pair,
                                detail::RowMetrics rows,
                                detail::RowRef render_row,
                                ComponentConfig config,
                                const std::vector<size_t> *keys) {
  auto [entity, parent] = deref(ep_pair);
  const size_t count = rows.count;
  if (config.size.is_default)
    config.with_size(ComponentSize{percent(1.0f), percent(1.0f)});
  config.with_overflow(Overflow::Scroll, Axis::Y)
      .with_flex_direction(FlexDirection::Column)
      .with_justify_content(JustifyContent::FlexStart)
      .with_no_wrap();
  init_component(ctx, ep_pair, config, ComponentType::Div);
  auto &cmp = entity.template get<UIComponent>();
  auto &scroll = entity.template get<HasScrollView>();
  scroll.unbuilt_content_size.y = 0.f;
  if (count == 0) {
    scroll.scroll_offset.y = 0.f;
    scroll.scroll_target.y = 0.f;
    scroll.virtual_first = scroll.virtual_last = 0;
    scroll.virtual_visible_first = scroll.virtual_visible_last = 0;
    scroll.virtual_count = 0;
    return {true, entity};
  }
  const auto mode = cmp.resolved_scaling_mode;
  rows.scale = mode == ScalingMode::Adaptive ? ctx.theme.ui_scale : 1.f;
  const float screen_h = detail::measure_screen_dim(Axis::Y);
  rows.gap = config.flex_gap.value > 0.f
      ? resolve_to_pixels(config.flex_gap, screen_h, mode, ctx.theme.ui_scale) : 0.f;
  if (rows.index) {
    rows.index->last_scale = rows.scale;
    rows.index->last_gap = rows.gap;
    // Prepended rows move the scroll now, so the row under the reader stays put.
    if (rows.index->pending_prepend > 0) {
      const float delta =
          rows.offset_of(std::min(rows.index->pending_prepend, count));
      scroll.scroll_offset.y += delta;
      scroll.scroll_target.y += delta;
      scroll.last_eased_offset.y += delta;
      rows.index->pending_prepend = 0;
    }
  }
  float parent_h = 0.f, parent_padding = 0.f;
  if (parent.template has<UIComponent>()) {
    const auto &parent_cmp = parent.template get<UIComponent>();
    parent_h = parent_cmp.computed[Axis::Y];
    parent_padding = parent_cmp.computed_padd[Axis::Y];
    const auto &desired = parent_cmp.desired[Axis::Y];
    if (desired.dim == Dim::Pixels || desired.dim == Dim::ScreenPercent)
      parent_h = resolve_to_pixels(desired, screen_h, parent_cmp.resolved_scaling_mode,
                                   ctx.theme.ui_scale);
  }
  const auto resolve_padding = [&](const Size &size) {
    if (size.dim == Dim::Percent) return size.value * parent_h;
    if (size.dim == Dim::Pixels || size.dim == Dim::ScreenPercent)
      return resolve_to_pixels(size, screen_h, mode, ctx.theme.ui_scale);
    return 0.f;
  };
  const float top_padding = resolve_padding(config.padding.top);
  const float bottom_padding = resolve_padding(config.padding.bottom);

  const long n = static_cast<long>(count);
  const long overscan = static_cast<long>(config.virtual_list_overscan);
  float lo = 0.f, hi = 0.f, view_h_out = 0.f;

  if (entity.template has<HasScrollView>()) {
    auto &sv = entity.template get<HasScrollView>();
    float view_h = 0.f;
    if (config.size.y_axis.dim == Dim::Pixels) {
      view_h = resolve_to_pixels(config.size.y_axis, screen_h, mode, ctx.theme.ui_scale);
    } else if (sv.viewport_size.has_value()) {
      view_h = sv.viewport_size->y;
    } else if (config.size.y_axis.dim == Dim::Percent && parent_h > 0.f) {
      view_h = config.size.y_axis.value * std::max(0.f, parent_h - parent_padding);
    } else {
      view_h = measure_config(config, 0.f, std::max(0.f, parent_h - parent_padding)).size.y;
    }

    // Cover the easing target too, or a fling shows a blank strip for a frame.
    const float max_offset = std::max(0.f, rows.total() + top_padding + bottom_padding - view_h);
    sv.scroll_offset.y = std::clamp(sv.scroll_offset.y, 0.f, max_offset);
    sv.scroll_target.y = std::clamp(sv.scroll_target.y, 0.f, max_offset);
    lo = std::min(sv.scroll_offset.y, sv.scroll_target.y) - top_padding;
    hi = std::max(sv.scroll_offset.y, sv.scroll_target.y) + view_h - top_padding;
    view_h_out = view_h;
    // Bounded, or a scrollbar drag would build every row in between.
    const float max_span = std::max(view_h * 3.f, 1.f);
    if (hi - lo > max_span) {
      const float cur_lo = sv.scroll_offset.y - top_padding;
      const float cur_hi = cur_lo + view_h;
      lo = cur_lo;
      hi = cur_hi;
      const float room = std::max(0.f, max_span - view_h);
      if (sv.scroll_target.y >= sv.scroll_offset.y)
        hi = cur_hi + room;
      else
        lo = cur_lo - room;
    }
  }

  size_t first = 0, last = static_cast<size_t>(std::min<long>(n, 1));
  if (hi > lo) {
    long f = rows.index_at(lo) - overscan;
    long l = rows.index_at(hi) + overscan + 1;
    first = static_cast<size_t>(std::clamp<long>(f, 0, n));
    last = static_cast<size_t>(std::clamp<long>(l, 0, n));
  }
  const size_t window = (last > first) ? (last - first) : 0;
  {
    auto &sv = entity.template get<HasScrollView>();
    sv.virtual_first = first;
    sv.virtual_last = last;
    sv.virtual_count = count;
    sv.virtual_visible_first = sv.virtual_visible_last = 0;
    if (view_h_out > 0.f && count > 0) {
      const float v_raw = sv.scroll_offset.y - top_padding;
      const float v_lo = std::max(0.f, v_raw);
      const float v_hi = v_raw + view_h_out;
      size_t vf = static_cast<size_t>(std::clamp<long>(rows.index_at(v_lo), 0, n));
      while (vf < count && rows.offset_of(vf) + rows.height_of(vf) <= v_lo) vf++;
      size_t vl = static_cast<size_t>(std::clamp<long>(rows.index_at(v_hi), 0, n));
      vl = (vl < count && rows.offset_of(vl) < v_hi) ? vl + 1 : vl;
      sv.virtual_visible_first = vf;
      sv.virtual_visible_last = std::max(vf, std::min(vl, count));
    }
  }

  // Block-rounded capacity: a changing modulus would move every recycled row.
  size_t capacity = window + 4 * static_cast<size_t>(overscan);
  if (entity.template has<HasScrollView>()) {
    auto &sv = entity.template get<HasScrollView>();
    if (sv.viewport_size.has_value()) {
      // Must cover the widest span above, or two items share a row entity.
      const float widest = (3.f * sv.viewport_size->y) / rows.shortest();
      capacity = std::max(capacity, static_cast<size_t>(widest) + 4 * static_cast<size_t>(overscan));
    }
    constexpr size_t BLOCK = 32;
    capacity = ((capacity + BLOCK - 1) / BLOCK) * BLOCK;
    // Only rows below: the leading spacer already counts the rows above.
    sv.unbuilt_content_size.y = last < count
        ? rows.total() - rows.offset_of(last) + rows.gap : 0.f;
  }

  // Spacer, because scroll applies at draw time, not layout time.
  if (first > 0) {
    div(ctx, mk(entity, 0),
        ComponentConfig{}
            .with_size(ComponentSize{
                percent(1.0f),
                pixels((rows.offset_of(first) - rows.gap) / rows.scale)})
            .with_scaling_mode(mode)
            .with_skip_grid_snap()
            .with_transparent_bg()
            .with_debug_name("vlist_skipped_above"));
  }

  HasVirtualListIndex *key_index = nullptr;
  if (keys) {
    key_index = &entity.template addComponentIfMissing<HasVirtualListIndex>();
    std::unordered_set<size_t> live(keys->begin(), keys->end());
    for (auto it = key_index->key_slots.begin(); it != key_index->key_slots.end();)
      it = live.contains(it->first) ? std::next(it) : key_index->key_slots.erase(it);
  }
  for (size_t i = first; i < last; ++i) {
    bool now_a_different_item = false;
    EntityID slot = static_cast<EntityID>(i % capacity);
    size_t item_key = i + 1;
    if (keys) {
      item_key = (*keys)[i] + 1;
      auto [it, inserted] = key_index->key_slots.try_emplace((*keys)[i], key_index->next_key_slot);
      if (inserted) key_index->next_key_slot++;
      slot = it->second;
    }
    auto row = div(ctx, mk_keyed(entity, slot, item_key, &now_a_different_item),
                   ComponentConfig{}
                       .with_size(
                           ComponentSize{percent(1.0f), pixels(rows.height_of(i) / rows.scale)})
                       .with_scaling_mode(mode)
                       .with_skip_grid_snap()
                       .with_transparent_bg()
                       .with_debug_name("vlist_row"));
    // Entity-id state belongs to the old item, so a press can't finish on this one.
    if (now_a_different_item) {
      Entity &re = row.ent();
      if (re.template has<HasClickListener>())
        re.template get<HasClickListener>().down = false;
      if (ctx.is_active(re.id))
        ctx.set_active(ctx.ROOT);
      if (ctx.is_hot(re.id))
        ctx.set_hot(ctx.ROOT);
    }
    render_row(i, row.ent());
  }
  return {true, entity};
}

} // namespace imm
} // namespace ui
} // namespace afterhours

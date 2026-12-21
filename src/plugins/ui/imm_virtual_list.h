#pragma once

// The row, height and key callbacks are borrowed behind function
// references and the context is the core, so the windowing body is one
// body: lite/40 took the action enum out and lite/46 erased the
// callbacks, and this is where the two meet.

#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <fstream>
#include <string>
#include <unordered_set>
#include <utility>

#include "../../config.h"
#include "../../ecs.h"
#include "overlay.h"
#include "../input_system.h"
#include "component_init.h"
#include "components.h"
#include "element_result.h"
#include "measure_config.h"
#include "entity_management.h"
#include "fmt/format.h"
#include "rendering.h"
#include "rounded_corners.h"

#include "imm_primitives.h"

namespace afterhours {

namespace ui {

namespace imm {

namespace detail {
// Row geometry for a windowed list. Uniform rows keep the arithmetic O(1);
// measured rows carry a prefix sum and binary-search it. Every list in a real
// app has differing heights, so hanabi hand-rolled this window three times
// before it lived here.
struct RowMetrics {
  float uniform = 0.f;       // used when prefix is empty
  std::vector<double> prefix; // prefix[i] = height of rows [0, i)
  // Set instead of prefix when the retained index owns the sums.
  const std::vector<double> *borrowed = nullptr;
  HasVirtualListIndex *index = nullptr;
  size_t count = 0;
  float scale = 1.f;
  float gap = 0.f;

  static RowMetrics uniform_rows(size_t n, float h) {
    RowMetrics m;
    m.uniform = h > 0.f ? h : 1.f;
    m.count = n;
    return m;
  }

  [[nodiscard]] bool is_uniform() const {
    return prefix.empty() && !borrowed;
  }
  [[nodiscard]] float height_of(size_t i) const {
    if (is_uniform())
      return uniform * scale;
    const std::vector<double> &p = borrowed ? *borrowed : prefix;
    return static_cast<float>((p[i + 1] - p[i]) * scale);
  }
  // Extent math in double until the final float coordinate, so cumulative
  // sums do not drift at large row counts.
  [[nodiscard]] float offset_of(size_t i) const {
    if (is_uniform())
      return static_cast<float>(static_cast<double>(uniform) *
                                    static_cast<double>(i) * scale +
                                static_cast<double>(i) * gap);
    const std::vector<double> &p = borrowed ? *borrowed : prefix;
    return static_cast<float>(p[i] * scale + static_cast<double>(i) * gap);
  }
  [[nodiscard]] float total() const { return count ? offset_of(count) - gap : 0.f; }
  // Largest index whose offset is <= y, clamped to the list.
  [[nodiscard]] long index_at(float y) const {
    if (y <= 0.f)
      return 0;
    if (y >= total()) return static_cast<long>(count);
    if (is_uniform())
      return static_cast<long>(static_cast<double>(y) /
                               (static_cast<double>(uniform) * scale + gap));
    size_t lo = 0, hi = count;
    while (lo < hi) {
      const size_t mid = lo + (hi - lo) / 2;
      if (offset_of(mid) <= y) lo = mid + 1;
      else hi = mid;
    }
    return static_cast<long>(lo ? lo - 1 : 0);
  }
  // Shortest row, for sizing the recycle pool against the worst case.
  [[nodiscard]] float shortest() const {
    if (is_uniform())
      return uniform * scale;
    float m = 0.f;
    for (size_t i = 0; i < count; i++)
      m = (i == 0) ? height_of(i) : std::min(m, height_of(i));
    return m > 0.f ? m : 1.f;
  }
};

// Borrowed rows. A list in a real app is a lambda over that screen's items,
// so every screen used to get its own copy of the windowing below.
using RowRef = FunctionRef<void(size_t, Entity &)>;
using HeightRef = FunctionRef<float(size_t)>;
using KeyRef = FunctionRef<size_t(size_t)>;

std::vector<size_t> virtual_keys(size_t count, KeyRef key_of);

// Bring the retained index to `count` rows: height_of is asked only for the
// dirty range, then the prefix is re-summed from the first stale entry.
void refresh_virtual_index(HasVirtualListIndex &idx, size_t count,
                                  HeightRef height_of);
} // namespace detail


/// Windowed (virtualized) list. Builds only the rows that are on screen, while
/// the scroll bar still spans the whole list.
///
/// `render_row(index, row_parent)` builds one row's contents; every row is
/// `row_height` in the list's pixels() units, including Adaptive zoom. It builds the
/// thirty you can see.
///
/// ```cpp
/// virtual_list(ctx, mk(parent), items.size(), 26.f,
///   [&](size_t i, Entity &row) {
///     div(ctx, mk(row, 0), ComponentConfig{}.with_label(items[i]));
///   });
/// ```
ElementResult virtual_list_impl(UIContextCore &ctx, EntityParent ep_pair,
                                detail::RowMetrics rows,
                                detail::RowRef render_row,
                                ComponentConfig config = ComponentConfig(),
                                const std::vector<size_t> *keys = nullptr);

template <typename RenderRow>
ElementResult virtual_list_impl(HasUIContext auto &ctx, EntityParent ep_pair,
                                detail::RowMetrics rows, RenderRow &&render_row,
                                ComponentConfig config = ComponentConfig(),
                                const std::vector<size_t> *keys = nullptr) {
  return virtual_list_impl(ctx.core(), ep_pair, std::move(rows),
                           std::forward<RenderRow>(render_row),
                           std::move(config), keys);
}

/// Every row the same height.
template <typename RenderRow>
ElementResult virtual_list(UIContextCore &ctx, EntityParent ep_pair,
                           size_t count, float row_height,
                           RenderRow &&render_row,
                           ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  auto &index = entity.template addComponentIfMissing<HasVirtualListIndex>();
  index.uniform_height = row_height > 0.f ? row_height : 1.f;
  index.pending_prepend = 0;
  index.row_count = count;
  auto rows = detail::RowMetrics::uniform_rows(count, row_height);
  rows.index = &index;
  return virtual_list_impl(ctx, ep_pair, rows,
                           render_row, config);
}

template <typename RenderRow>
ElementResult virtual_list(HasUIContext auto &ctx, EntityParent ep_pair,
                           size_t count, float row_height,
                           RenderRow &&render_row,
                           ComponentConfig config = ComponentConfig()) {
  return virtual_list(ctx.core(), ep_pair, count, row_height,
                      std::forward<RenderRow>(render_row), std::move(config));
}

/// Rows of differing heights, retained: the prefix-height index lives on
/// the list entity (`HasVirtualListIndex`), so `height_of(index)` is asked
/// once per row until that row is invalidated or new. The window is found
/// by binary search over the retained total.
///
/// ```cpp
/// virtual_list(ctx, mk(parent), msgs.size(),
///   [&](size_t i) { return msgs[i].wrapped_height; },
///   [&](size_t i, Entity &row) { ... });
/// ```
template <typename HeightFn, typename RenderRow>
ElementResult virtual_list(UIContextCore &ctx, EntityParent ep_pair,
                           size_t count, HeightFn &&height_of,
                           RenderRow &&render_row,
                           ComponentConfig config = ComponentConfig())
  requires std::invocable<HeightFn, size_t> {
  auto [entity, parent] = deref(ep_pair);
  auto &index = entity.template addComponentIfMissing<HasVirtualListIndex>();
  if (index.uniform_height > 0.f)
    index.invalidate(0, count);
  index.uniform_height = 0.f;
  index.row_count = count;
  detail::refresh_virtual_index(index, count, height_of);
  detail::RowMetrics rows;
  rows.count = count;
  rows.borrowed = &index.prefix;
  rows.index = &index;
  return virtual_list_impl(ctx, ep_pair, rows,
                           render_row, config);
}

template <typename HeightFn, typename RenderRow>
ElementResult virtual_list(HasUIContext auto &ctx, EntityParent ep_pair,
                           size_t count, HeightFn &&height_of,
                           RenderRow &&render_row,
                           ComponentConfig config = ComponentConfig())
  requires std::invocable<HeightFn, size_t>
{
  return virtual_list(ctx.core(), ep_pair, count,
                      std::forward<HeightFn>(height_of),
                      std::forward<RenderRow>(render_row), std::move(config));
}

/// Mark rows [first, last) of a measured virtual_list as changed: the next
/// build re-asks height_of for exactly those rows.
inline void invalidate_virtual_rows(Entity &list, size_t first, size_t last) {
  if (list.template has<HasVirtualListIndex>())
    list.template get<HasVirtualListIndex>().invalidate(first, last);
}

/// Insert `count` new rows at the front of a measured virtual_list (load
/// older, chat style). Call before the next build with the grown count:
/// the build measures the new rows and adds their height to the scroll
/// position in the same pass, so the row under the reader does not move.
inline void prepend_virtual_rows(Entity &list, size_t count) {
  if (count == 0 || !list.template has<HasVirtualListIndex>())
    return;
  auto &idx = list.template get<HasVirtualListIndex>();
  if (idx.uniform_height > 0.f)
    return;
  idx.heights.insert(idx.heights.begin(), count, 0.f);
  idx.prefix.insert(idx.prefix.begin(), count, 0.0);
  // Shift the pending range by the insertion, saturating at the union
  // identity so an empty range stays empty.
  const size_t cap = HasVirtualListIndex::kDirtyEmpty - count;
  idx.dirty_from = std::min(idx.dirty_from, cap) + count;
  idx.dirty_to = std::min(idx.dirty_to, cap) + count;
  idx.invalidate(0, count);
  idx.prefix_from = 0;
  idx.pending_prepend += count;
}

/// Where row `index` starts inside the content, in pixels, as of the last
/// build of a virtual_list (uniform or measured). 0 when the list has no
/// retained index, or `index` is past the last build's count.
[[nodiscard]] inline float virtual_row_offset(const Entity &list,
                                              size_t index) {
  if (!list.template has<HasVirtualListIndex>())
    return 0.f;
  const auto &idx = list.template get<HasVirtualListIndex>();
  if (idx.uniform_height > 0.f) {
    if (index >= idx.row_count)
      return 0.f;
    return (idx.uniform_height * static_cast<float>(index)) * idx.last_scale +
           static_cast<float>(index) * idx.last_gap;
  }
  if (index >= idx.prefix.size())
    return 0.f;
  return static_cast<float>(idx.prefix[index] * idx.last_scale +
                            static_cast<double>(index) * idx.last_gap);
}

template <typename KeyFn, typename RenderRow>
ElementResult virtual_list_keyed(UIContextCore &ctx, EntityParent ep_pair,
                                 size_t count, float row_height, KeyFn &&key_of,
                                 RenderRow &&render_row,
                                 ComponentConfig config = ComponentConfig())
  requires std::invocable<KeyFn, size_t>
{
  // The cast stays in the adapter, so a key may still be an enum or an int.
  const std::vector<size_t> keys = detail::virtual_keys(
      count, [&](size_t i) { return static_cast<size_t>(key_of(i)); });
  return virtual_list_impl(ctx, ep_pair, detail::RowMetrics::uniform_rows(count, row_height),
                           render_row, config, &keys);
}

template <typename KeyFn, typename RenderRow>
ElementResult virtual_list_keyed(HasUIContext auto &ctx, EntityParent ep_pair,
                                 size_t count, float row_height, KeyFn &&key_of,
                                 RenderRow &&render_row,
                                 ComponentConfig config = ComponentConfig())
  requires std::invocable<KeyFn, size_t>
{
  return virtual_list_keyed(
      ctx.core(), ep_pair, count, row_height, std::forward<KeyFn>(key_of),
      std::forward<RenderRow>(render_row), std::move(config));
}

template <typename KeyFn, typename HeightFn, typename RenderRow>
ElementResult virtual_list_keyed(UIContextCore &ctx, EntityParent ep_pair,
                                 size_t count, KeyFn &&key_of,
                                 HeightFn &&height_of, RenderRow &&render_row,
                                 ComponentConfig config = ComponentConfig())
  requires std::invocable<KeyFn, size_t> && std::invocable<HeightFn, size_t> {
  auto [entity, parent] = deref(ep_pair);
  (void)parent;
  auto &index = entity.template addComponentIfMissing<HasVirtualListIndex>();
  detail::refresh_virtual_index(index, count, height_of);
  detail::RowMetrics rows;
  rows.count = count;
  rows.borrowed = &index.prefix;
  rows.index = &index;
  const std::vector<size_t> keys = detail::virtual_keys(
      count, [&](size_t i) { return static_cast<size_t>(key_of(i)); });
  return virtual_list_impl(ctx, ep_pair, rows, render_row, config, &keys);
}

template <typename KeyFn, typename HeightFn, typename RenderRow>
ElementResult virtual_list_keyed(HasUIContext auto &ctx, EntityParent ep_pair,
                                 size_t count, KeyFn &&key_of,
                                 HeightFn &&height_of, RenderRow &&render_row,
                                 ComponentConfig config = ComponentConfig())
  requires std::invocable<KeyFn, size_t> && std::invocable<HeightFn, size_t>
{
  return virtual_list_keyed(
      ctx.core(), ep_pair, count, std::forward<KeyFn>(key_of),
      std::forward<HeightFn>(height_of), std::forward<RenderRow>(render_row),
      std::move(config));
}

struct VirtualListRange {
  size_t first = 0, last = 0;
  size_t visible_first = 0, visible_last = 0;
  size_t count = 0;
  [[nodiscard]] bool near_end(size_t within) const {
    return count > 0 && visible_last + within >= count;
  }
};

[[nodiscard]] inline VirtualListRange virtual_list_range(const Entity &list) {
  if (!list.template has<HasScrollView>()) return {};
  const auto &sv = list.template get<HasScrollView>();
  return {sv.virtual_first, sv.virtual_last, sv.virtual_visible_first,
          sv.virtual_visible_last, sv.virtual_count};
}

/// Total height of a measured virtual_list's rows, in pixels, as of its
/// last build.
[[nodiscard]] inline float virtual_rows_total(const Entity &list) {
  if (!list.template has<HasVirtualListIndex>())
    return 0.f;
  const auto &idx = list.template get<HasVirtualListIndex>();
  if (idx.uniform_height > 0.f) {
    const size_t count = idx.row_count;
    return count
        ? (idx.uniform_height * static_cast<float>(count)) * idx.last_scale +
              static_cast<float>(count - 1) * idx.last_gap
        : 0.f;
  }
  if (idx.prefix.empty())
    return 0.f;
  const size_t count = idx.prefix.size() - 1;
  return static_cast<float>(
      idx.prefix[count] * idx.last_scale +
      static_cast<double>(count ? count - 1 : 0) * idx.last_gap);
}

inline void scroll_to_item(Entity &list, size_t index) {
  if (!list.template has<HasVirtualListIndex>() ||
      !list.template has<HasScrollView>())
    return;
  const auto &idx = list.template get<HasVirtualListIndex>();
  if (idx.row_count == 0)
    return;
  const size_t target = std::min(index, idx.row_count - 1);
  auto &scroll = list.template get<HasScrollView>();
  scroll.scroll_to({scroll.scroll_offset.x, virtual_row_offset(list, target)});
}


} // namespace imm

} // namespace ui

} // namespace afterhours

#ifndef AH_COMPILED
#include "imm_virtual_list_impl.h"
#endif

#pragma once

// The explicit row and column grid. Included by grid.h in header-only
// mode, and by src/lib/ui_grid.cpp in compiled mode.

#include "grid.h"

namespace afterhours {

namespace ui {

namespace imm {

AH_DEF ElementResult grid(UIContextCore &ctx, EntityParent ep_pair,
                          const GridConfig &grid_config,
                          ComponentConfig config) {
  auto [entity, parent] = deref(ep_pair);

  if (grid_config.rows <= 0 || grid_config.cols <= 0)
    return ElementResult{false, entity};

  auto container =
      vstack(ctx, ep_pair,
             ComponentConfig(config).with_gap(grid_config.gap).with_no_wrap());

  auto &state = entity.template addComponentIfMissing<HasGridRows>();
  state.rows.clear();
  state.cols = grid_config.cols;
  state.col_widths = grid_config.col_widths;
  state.cell_border = grid_config.cell_border;
  state.cell_border_color = grid_config.cell_border_color;

  for (int r = 0; r < grid_config.rows; r++) {
    auto row = hstack(
        ctx, mk(container.ent(), r),
        ComponentConfig{}
            .with_size(ComponentSize{percent(1.f), grid_config.row_height})
            .with_gap(grid_config.gap)
            .with_no_wrap()
            // Structural only. Painting here covers whatever the
            // grid sits on and fills the gaps between cells.
            .with_background(Theme::Usage::None)
            .with_debug_name("grid_row"));
    state.rows.push_back(row.ent().id);
  }

  return ElementResult{true, entity};
}

AH_DEF ElementResult grid_cell(UIContextCore &ctx, ElementResult grid_elem,
                               int row, int col, ComponentConfig config,
                               int col_span) {
  Entity &grid_entity = grid_elem.ent();
  if (!grid_entity.template has<HasGridRows>())
    return ElementResult{false, grid_entity};

  auto &state = grid_entity.template get<HasGridRows>();
  if (row < 0 || row >= static_cast<int>(state.rows.size()) || col < 0 ||
      col >= state.cols)
    return ElementResult{false, grid_entity};

  OptEntity row_opt = grid_row(grid_elem, row);
  if (!row_opt.valid())
    return ElementResult{false, grid_entity};

  const ComponentSize size = grid_track(grid_elem, col, col_span);

  ComponentConfig cell = std::move(config);
  cell = cell.with_size(size);
  if (state.cell_border != BorderWeight::None && !cell.has_border())
    cell =
        cell.with_border(state.cell_border_color, border_px(state.cell_border));
  // Square by default. Adjacent rounded cells read as a row of separate pills
  // rather than a table; a caller who wants rounded can still say so.
  if (!cell.roundness.has_value() && !cell.corner_radius.has_value())
    cell = cell.with_roundness(0.f);
  if (cell.debug_name.empty())
    cell = cell.with_debug_name("grid_cell");

  return div(ctx, mk(row_opt.asE(), col), cell);
}

} // namespace imm

} // namespace ui

} // namespace afterhours

#pragma once

// A grid with explicit rows and columns.
//
// Flex gets you a row of things or a column of things. What it does not give
// you is a column that lines up across rows: today that is done by handing
// every cell the same fixed width, which is the thing that keeps breaking at
// other resolutions. Here the column tracks are declared once and every row
// uses them.
//
//   auto tbl = grid(ctx, mk(parent),
//                   GridConfig{}.with_rows(3).with_cols(4)
//                       .with_cell_border(BorderWeight::Thin, line_color));
//   grid_cell(ctx, tbl, r, c, ComponentConfig{}.with_label(text));
// grid_measure_columns measures cells about to be built, for with_col_widths.

#include <vector>

#include "../../developer.h"
#include "component_config.h"
#include "imm_components.h"
#include "measure_config.h"

namespace afterhours {
namespace ui {
namespace imm {

enum struct BorderWeight { None, Thin, Medium, Thick };

inline float border_px(BorderWeight w) {
  switch (w) {
  case BorderWeight::None:
    return 0.f;
  case BorderWeight::Thin:
    return 1.f;
  case BorderWeight::Medium:
    return 2.f;
  case BorderWeight::Thick:
    return 4.f;
  }
  return 0.f;
}

struct GridMeasureOptions {
  // Cap; zero lifts it.
  float max_column_px = 320.f;
  float min_column_px = 24.f;
  float extra_px = 0.f;
  // Borders paint inside box; counting keeps inset clear of line.
  bool count_border = true;
};

struct GridConfig {
  int rows = 0;
  int cols = 0;
  // Empty means equal columns. Otherwise one Size per column, so a table can
  // have a narrow gutter and a wide body without measuring anything.
  std::vector<Size> col_widths;
  Size row_height = pixels(32.f);
  Size gap{};
  BorderWeight cell_border = BorderWeight::None;
  ColorType cell_border_color{};

  GridConfig &with_rows(int r) {
    rows = r;
    return *this;
  }
  GridConfig &with_cols(int c) {
    cols = c;
    return *this;
  }
  GridConfig &with_col_widths(std::vector<Size> w) {
    col_widths = std::move(w);
    return *this;
  }
  GridConfig &with_row_height(Size h) {
    row_height = h;
    return *this;
  }
  GridConfig &with_gap(Size g) {
    gap = g;
    return *this;
  }
  GridConfig &with_cell_border(BorderWeight w, ColorType c) {
    cell_border = w;
    cell_border_color = c;
    return *this;
  }
};

// The row entities, so grid_cell can find the one it belongs in. Also carries
// the track sizes, so a cell does not have to be told its own width.
struct HasGridRows : BaseComponent {
  std::vector<EntityID> rows;
  std::vector<Size> col_widths;
  int cols = 0;
  BorderWeight cell_border = BorderWeight::None;
  ColorType cell_border_color{};
};

inline ElementResult grid(HasUIContext auto &ctx, EntityParent ep_pair,
                          const GridConfig &grid_config,
                          ComponentConfig config = ComponentConfig()) {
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
    auto row = hstack(ctx, mk(container.ent(), r),
                      ComponentConfig{}
                          .with_size(ComponentSize{percent(1.f),
                                                   grid_config.row_height})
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

// The row a cell belongs in, so a caller can put any widget in a grid, not
// just the div grid_cell makes. Minesweeper's cells are buttons.
inline OptEntity grid_row(ElementResult grid_elem, int row) {
  Entity &grid_entity = grid_elem.ent();
  if (!grid_entity.template has<HasGridRows>())
    return {};
  auto &state = grid_entity.template get<HasGridRows>();
  if (row < 0 || row >= static_cast<int>(state.rows.size()))
    return {};
  return UICollectionHolder::getEntityForID(state.rows[(size_t)row]);
}

// The size a cell in this column should take. Pair it with grid_row when
// building the cell yourself; grid_cell uses the same thing.
inline ComponentSize grid_track(ElementResult grid_elem, int col,
                                int col_span = 1) {
  Entity &grid_entity = grid_elem.ent();
  if (!grid_entity.template has<HasGridRows>())
    return ComponentSize{percent(1.f), percent(1.f)};
  auto &state = grid_entity.template get<HasGridRows>();

  // Stale or undeclared columns fall back to expand() instead of reading OOB.
  if (col < 0 || col >= state.cols) {
    log_error("grid_track: column {} out of range for {} columns; "
              "falling back to expand()",
              col, state.cols);
    return ComponentSize{expand(), percent(1.f)};
  }

  const int span = std::max(1, std::min(col_span, state.cols - col));

  // A spanning cell takes its own track plus the ones it covers, so the rest
  // of the row still lines up with every other row.
  // strictness 0, matching expand(): 1 means "do not resize me", which leaves
  // every cell at nothing.
  if (state.col_widths.empty())
    return ComponentSize{expand(static_cast<float>(span)), percent(1.f)};
  if (col + span > static_cast<int>(state.col_widths.size()))
    return ComponentSize{expand(static_cast<float>(span)), percent(1.f)};
  float total = 0.f;
  for (int i = col; i < col + span; i++)
    total += state.col_widths[(size_t)i].value;
  return ComponentSize{Size{state.col_widths[(size_t)col].dim, total, 1.f},
                       percent(1.f)};
}

// Placed by coordinate rather than by call order, so a caller can skip a cell
// or fill them out of order without the grid drifting.
inline ElementResult grid_cell(HasUIContext auto &ctx, ElementResult grid_elem,
                               int row, int col,
                               ComponentConfig config = ComponentConfig(),
                               int col_span = 1) {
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
    cell = cell.with_border(state.cell_border_color,
                            border_px(state.cell_border));
  // Square by default. Adjacent rounded cells read as a row of separate pills
  // rather than a table; a caller who wants rounded can still say so.
  if (!cell.roundness.has_value() && !cell.corner_radius.has_value())
    cell = cell.with_roundness(0.f);
  if (cell.debug_name.empty())
    cell = cell.with_debug_name("grid_cell");

  return div(ctx, mk(row_opt.asE(), col), cell);
}

// Measured up front: imm stamps tracks before cells exist, so no
// layout auto-track second pass.

// Same defaults merge + measure_config as layout. Drift: theme scale
// (not layout-handed), no context scaling_mode. Declared px wins;
// expand/percent/empty do not vote; leaf padding not charged.
inline float grid_measure_cell(const ComponentConfig &cell,
                               const GridMeasureOptions &options = {}) {
  ComponentConfig merged = cell;
  if (!merged.is_internal)
    UIStylingDefaults::get().merge_with_defaults_into(ComponentType::Div,
                                                       merged);
  if (merged.font_name != UIComponent::UNSET_FONT)
    if (auto *fonts = EntityHelper::get_singleton_cmp<FontManager>())
      merged.font_name = fonts->resolve_weighted(merged.font_name,
                                                 merged.font_weight);
  if (merged.nine_slice_config.has_value() && !merged.text_inset.has_value()) {
    const NineSliceBorder &ns = merged.nine_slice_config.value();
    merged.with_text_inset(static_cast<float>(std::max(ns.left, ns.right)),
                           static_cast<float>(std::max(ns.top, ns.bottom)));
  }

  // Default 200px placeholder is overwritten by track; measure text.
  const bool declared = cell.has_size_override() &&
                        (merged.size.x_axis.dim == Dim::Pixels ||
                         merged.size.x_axis.dim == Dim::ScreenPercent);
  const bool no_opinion = cell.has_size_override() &&
                          (merged.size.x_axis.dim == Dim::Expand ||
                           merged.size.x_axis.dim == Dim::Percent);
  if (no_opinion)
    return 0.f;
  if (!declared) {
    if (merged.label.empty())
      return 0.f;
    merged.size.x_axis = Size{Dim::Text, -1.f, 1.f};
  }
  float width = measure_config(merged, 0.f).size.x;
  if (width <= 0.f)
    return 0.f;
  if (options.count_border && merged.border_config.has_value()) {
    const float screen_h = detail::measure_screen_dim(Axis::Y);
    for (const BorderSide &side :
         {merged.border_config->left, merged.border_config->right})
      if (side.thickness.dim == Dim::Pixels ||
          side.thickness.dim == Dim::ScreenPercent)
        width += detail::measure_edge(side.thickness, 0.f, screen_h);
  }
  return width + std::max(0.f, options.extra_px);
}

inline std::vector<Size>
grid_measure_columns(const std::vector<std::vector<ComponentConfig>> &rows,
                     const GridMeasureOptions &options = {}) {
  std::size_t cols = 0;
  for (const auto &row : rows)
    cols = std::max(cols, row.size());
  std::vector<float> widest(cols, 0.f);
  for (const auto &row : rows)
    for (std::size_t c = 0; c < row.size(); ++c)
      widest[c] = std::max(widest[c], grid_measure_cell(row[c], options));

  std::vector<Size> tracks;
  tracks.reserve(cols);
  for (const float width : widest) {
    float track = std::max(width, std::max(0.f, options.min_column_px));
    if (options.max_column_px > 0.f)
      track = std::min(track, options.max_column_px);
    tracks.push_back(pixels(track));
  }
  return tracks;
}

// Build cells from this same style config.
inline std::vector<Size> grid_measure_columns(
    const std::vector<std::vector<std::string>> &rows,
    const ComponentConfig &cell_style = {},
    const GridMeasureOptions &options = {}) {
  std::vector<std::vector<ComponentConfig>> configs;
  configs.reserve(rows.size());
  for (const auto &row : rows) {
    std::vector<ComponentConfig> cells;
    cells.reserve(row.size());
    for (const auto &text : row) {
      ComponentConfig cell = cell_style;
      cell.with_label(text);
      cells.push_back(std::move(cell));
    }
    configs.push_back(std::move(cells));
  }
  return grid_measure_columns(configs, options);
}

inline float grid_tracks_width(const std::vector<Size> &tracks,
                               float gap_px = 0.f) {
  float total = 0.f;
  for (const Size &track : tracks)
    if (track.dim == Dim::Pixels)
      total += track.value;
  if (tracks.size() > 1)
    total += gap_px * static_cast<float>(tracks.size() - 1);
  return total;
}

} // namespace imm
} // namespace ui
} // namespace afterhours

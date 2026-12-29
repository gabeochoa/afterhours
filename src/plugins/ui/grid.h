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
//
// Declared tracks are only half a table, though. A markdown table's columns
// are as wide as their widest cell -- an eleven-character shard name beside
// an eighty-character description -- so grid_measure_columns measures the
// cells you're about to build and hands back tracks for with_col_widths.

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

// How a measured column turns its widest cell into a track.
struct GridMeasureOptions {
  // The ceiling. One sentence in one cell shouldn't take the whole lane and
  // leave the other columns scrolling, so a column stops here and its long
  // cells ellipsize or wrap in what they got. Zero lifts the cap.
  float max_column_px = 320.f;
  // The floor, for a column whose cells are all empty or a single digit.
  float min_column_px = 24.f;
  // Room on top of what the cell already accounts for. The measured width
  // includes the text inset the renderer reserves, so cells that should
  // breathe more than that either set their own inset or ask here.
  float extra_px = 0.f;
  // Borders paint inside the box here rather than taking layout space, so
  // counting them is a choice: on, a bordered cell's text keeps its inset
  // clear of the line instead of touching it.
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
  if (!cell.roundness.has_value() && !cell.corner_radius.has_value() &&
      !cell.corner_radii.has_value())
    cell = cell.with_corner_radius(0.f);
  if (cell.debug_name.empty())
    cell = cell.with_debug_name("grid_cell");

  return div(ctx, mk(row_opt.asE(), col), cell);
}


// ---------------------------------------------------------------------------
// Measured tracks
//
// A Size that meant "my widest cell" would need the grid to know its cells
// before it lays anything out, and imm builds top down: the tracks are
// stamped on the row entities before a single cell exists, and grid_track
// answers a cell the moment it's built. Resolving auto tracks inside layout
// would mean a second pass over the tree and a track that changes meaning
// halfway through a frame. So this measures up front instead, from the same
// configs the caller is about to hand to grid_cell, and returns ordinary
// pixel tracks the rest of the grid already understands. Nothing about
// declared or equal columns changes.

// What one cell wants, in pixels.
//
// The config goes through the same defaults merge div() will give it, so the
// font isn't the caller's guess: an unset font becomes the app default, a
// Div-wide default config lands, and a nine-slice's inset counts. Then
// measure_config resolves the size the way layout does, through
// resolve_font_size and the TextMeasureCache that sits in front of
// FontManager. That's one measurement, shared with layout, rather than the
// character-count estimate an app writes when the library won't answer.
//
// Two places it can still drift, both narrow. measure_config reads Theme's
// ui_scale and text_scale where layout takes the scale it's handed, so an
// app laying out at a scale it didn't also put on the theme measures at the
// theme's. And a screen-level scaling_mode on the context isn't visible
// here, since there's no context; a cell that sets its own still wins, and
// otherwise the app default applies. Font weight is resolved below for the
// same reason layout resolves it: a bold header is wider than a regular one.
//
// A cell that declares its own pixel width wants that width, one that asks
// to expand or take a percentage has no opinion about content and doesn't
// vote, and an empty cell votes for nothing. Padding deliberately isn't
// counted, because padding on a leaf label doesn't shrink the label -- the
// renderer draws into the box minus text_inset and warns that the padding
// does nothing, so charging for it would make every column wider than its
// text needs.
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
  // Cells are divs, and div() applies this before layout sees the inset.
  if (merged.nine_slice_config.has_value() && !merged.text_inset.has_value()) {
    const NineSliceBorder &ns = merged.nine_slice_config.value();
    merged.with_text_inset(static_cast<float>(std::max(ns.left, ns.right)),
                           static_cast<float>(std::max(ns.top, ns.bottom)));
  }

  // Unless the caller declared absolute pixels, ask what the text wants.
  // Every ComponentConfig carries a 200px placeholder size that grid_cell is
  // about to overwrite with the track, so believing a default size would
  // measure every column at 200 and call it content. A Div-wide default
  // config's size goes the same way, since the track replaces it either way.
  const bool declared = cell.has_size_override() &&
                        resolves_without_tree(merged.size.x_axis.dim);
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
      if (resolves_without_tree(side.thickness.dim))
        width += detail::measure_edge(
            side.thickness, 0.f, screen_h,
            merged.scaling_mode.value_or(UIStylingDefaults::get().scaling_mode),
            ThemeDefaults::get().theme.ui_scale);
  }
  return width + std::max(0.f, options.extra_px);
}

// One track per column, from rows of the configs you're about to build. The
// widest cell wins, the cap clamps it, and a column nobody voted in gets the
// floor rather than collapsing. Columns come from the longest row, so ragged
// input doesn't lose its last column.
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

// The same measurement for a table that's text and nothing else, measured in
// a style config the caller supplies. Every cell inherits that style, so the
// font, size, inset and border the tracks come from are the ones the cells
// will be built with -- as long as you build them from the same style, which
// is the contract worth keeping in one variable.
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

// Measured tracks don't promise to fit anywhere; that's the caller's call,
// since only the caller knows whether the table scrolls, wraps or gets a
// wider pane. This is the number that decision needs, gaps included.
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

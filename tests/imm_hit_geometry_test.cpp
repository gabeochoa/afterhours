// A screen file builds widgets without the renderer or the UI systems.
// Syntax alone cannot prove that: widget bodies are templates, so a name
// that only rendering.h provided stays hidden until the widget is called.
// This TU therefore calls every widget family, plus the hit tests they
// share, and includes nothing that reaches rendering.h or systems.h.

#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY

// The screen entry on its own. If imm.h ever takes the renderer, the
// systems, or the solver back, header_checks.py says so by name.
#include <afterhours/src/plugins/ui/imm.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

static void place(Entity &entity, float x, float y, float w, float h) {
  UIComponent &cmp = entity.get<UIComponent>();
  cmp.computed_rel[Axis::X] = x;
  cmp.computed_rel[Axis::Y] = y;
  cmp.computed[Axis::X] = w;
  cmp.computed[Axis::Y] = h;
  cmp.computed_margin[Axis::left] = 0.f;
  cmp.computed_margin[Axis::top] = 0.f;
}

int main() {
  using namespace imm;

  Entity &measure = EntityHelper::createPermanentEntity();
  measure.addComponent<TextMeasureCache>().set_measure_function(
      [](std::string_view text, std::string_view, float font_size,
         float) -> Vector2Type {
        return {static_cast<float>(text.size()) * font_size * 0.5f,
                font_size};
      });
  EntityHelper::registerSingleton<TextMeasureCache>(measure);

  Entity &resolution = EntityHelper::createPermanentEntity();
  resolution.addComponent<window_manager::ProvidesCurrentResolution>(
      window_manager::Resolution{800, 600});
  EntityHelper::registerSingleton<
      window_manager::ProvidesCurrentResolution>(resolution);

  auto &coll = UICollectionHolder::get().collection;
  Entity &ctx_entity = coll.createEntity();
  UIContext<DefaultAction> &ctx =
      ctx_entity.addComponent<UIContext<DefaultAction>>();
  ctx.screen_width = 800.f;
  ctx.screen_height = 600.f;

  Entity &root = coll.createEntity();
  root.addComponent<UIComponent>(root.id);
  root.addComponent<AutoLayoutRoot>();
  coll.merge_entity_arrays();

  const ComponentConfig sized =
      ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(40)});
  auto row = hstack(ctx, mk(root, 0), sized);
  auto column = vstack(ctx, mk(root, 1), sized);
  div(ctx, mk(row.ent(), 0), sized);
  label(ctx, mk(row.ent(), 1), "Label", sized);
  label_muted(ctx, mk(row.ent(), 2), "Muted", sized);
  button(ctx, mk(row.ent(), 3),
         ComponentConfig(sized).with_label("Press"));
  spacer(ctx, mk(column.ent(), 0));
  divider_line(ctx, mk(column.ent(), 1), Axis::X, sized);
  value_pill(ctx, mk(column.ent(), 2), "42");
  alert(ctx, mk(column.ent(), 3), "Heads up", sized);
  tray(ctx, mk(column.ent(), 4), sized);

  bool checked = true;
  bool toggled = false;
  checkbox(ctx, mk(root, 2), checked, sized);
  toggle_switch(ctx, mk(root, 3), toggled, sized);

  float volume = 0.5f;
  slider(ctx, mk(root, 4), volume, sized);
  progress_bar(ctx, mk(root, 5), 0.75f, sized);
  circular_progress(ctx, mk(root, 6), 0.25f, sized);
  int stars = 3;
  rating(ctx, mk(root, 7), stars, 5, sized);
  int level = 2;
  integer_stepper(ctx, mk(root, 8), level, 0, 9, sized);

  const std::vector<std::string> options{"Low", "Medium", "High"};
  size_t stepped = 1;
  size_t dropped = 0;
  size_t tab = 0;
  size_t segmented = 1;
  size_t paged = 0;
  size_t navigated = 0;
  stepper(ctx, mk(root, 9), options, stepped, sized);
  dropdown(ctx, mk(root, 10), options, dropped, sized);
  tab_container(ctx, mk(root, 11), options, tab, sized);
  segmented_control(ctx, mk(root, 12), options, segmented, sized);
  pagination(ctx, mk(root, 13), options, paged, sized);
  navigation_bar(ctx, mk(root, 14), options, navigated, sized);
  button_group(ctx, mk(root, 15), options, sized);
  const std::array<std::string_view, 2> radios{"One", "Two"};
  size_t radio = 0;
  radio_group(ctx, mk(root, 16), radios, radio, sized);
  decorative_frame(ctx, mk(root, 17), sized);

  size_t rows_built = 0;
  virtual_list(
      ctx, mk(root, 18), 30, 20.f,
      [&](size_t, Entity &row_entity) {
        rows_built++;
        label(ctx, mk(row_entity, 0), "Row");
      },
      ComponentConfig{}.with_size(ComponentSize{pixels(300), pixels(200)}));

  bool menu_open = true;
  dropdown_menu(ctx, mk(root, 19), "File",
                std::vector<MenuItem>{MenuItem{"Open", "", false, false},
                                      MenuItem::check("Wrap", true)},
                menu_open, sized);
  bool popover_open = true;
  auto pop = popover(ctx, mk(root, 20),
                     RectangleType{100.f, 100.f, 120.f, 30.f}, popover_open,
                     overlay::Placement::Below, sized);
  if (pop)
    label(ctx, mk(pop.ent(), 0), "Panel");
  disclosure(
      ctx, mk(root, 21), "More",
      [&](Entity &body) { label(ctx, mk(body, 0), "Inside"); },
      DisclosureConfig{.default_expanded = true});
  prompt_bar(ctx, mk(root, 22),
             {PromptItem{"A", "Accept"}, PromptItem{"B", "Back"}});

  auto tbl = grid(ctx, mk(root, 24), GridConfig{}.with_rows(2).with_cols(2),
                  sized);
  grid_cell(ctx, tbl, 0, 0, ComponentConfig{}.with_label("cell"));
  bool music = true;
  setting_row_toggle(ctx, mk(root, 25), "Music", music);

  CHECK(row.ent().has<UIComponent>());
  CHECK(rows_built > 0);
  CHECK(checked && !toggled);
  CHECK(volume == 0.5f && stars == 3 && level == 2);

  // Hit geometry itself, with rects placed by hand so neither the solver
  // nor the renderer is part of the answer.
  auto parent = div(ctx, mk(root, 23), sized);
  auto child = button(ctx, mk(parent.ent(), 0), sized);
  coll.merge_entity_arrays();
  place(parent.ent(), 0.f, 0.f, 100.f, 100.f);
  place(child.ent(), 80.f, 10.f, 100.f, 40.f);

  using MousePosition = decltype(ctx.mouse.pos);
  CHECK(ui::detail::point_in_hit_rect(child.ent(), child.ent().get<UIComponent>(),
                                  MousePosition{90.f, 20.f}));
  CHECK(is_point_inside_entity_tree(parent.ent().id,
                                    MousePosition{150.f, 20.f}));
  CHECK(!is_point_inside_entity_tree(parent.ent().id,
                                     MousePosition{400.f, 400.f}));
  CHECK(!is_point_inside_entity_tree(-1, MousePosition{90.f, 20.f}));

  parent.ent().addComponentIfMissing<HasClipChildren>();
  const auto [clipped, clip] =
      ui::detail::compute_intersected_clip_rect(child.ent());
  CHECK(clipped);
  CHECK(clip.width == 100.f && clip.height == 100.f);
  const RectangleType hit =
      ui::detail::hit_rect(child.ent(), child.ent().get<UIComponent>());
  CHECK(hit.x == 80.f && hit.width == 20.f);
  CHECK(!ui::detail::point_in_hit_rect(child.ent(),
                                   child.ent().get<UIComponent>(),
                                   MousePosition{150.f, 20.f}));
  CHECK(!ui::detail::in_inert_subtree(child.ent()));
  parent.ent().addComponentIfMissing<Inert>();
  CHECK(ui::detail::in_inert_subtree(child.ent()));

  std::printf("imm_hit_geometry_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures == 0 ? 0 : 1;
}

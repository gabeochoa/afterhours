#define FMT_HEADER_ONLY
#include <fmt/format.h>

#define AFTER_HOURS_IMM_UI
#include <afterhours/src/plugins/ui/session_reset.h>
#include <afterhours/ah.h>

#include <cmath>
#include <cstdio>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const char *expr, int line) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
}
#define CHECK(e) check((e), #e, __LINE__)

static EntityID g_list_id = -1;
static EntityID g_panel_id = -1;
static EntityID g_button_id = -1;

struct BuildUI : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    auto panel = div(ctx, mk(entity, 1),
                     ComponentConfig{}
                         .with_size({screen_pct(0.5f), screen_pct(1.f)})
                         .with_debug_name("panel"));
    g_panel_id = panel.id();
    auto button_result = button(ctx, mk(panel.ent(), 2),
                                ComponentConfig{}
                                    .with_label("Open")
                                    .with_size({pixels(160), pixels(40)})
                                    .with_debug_name("open"));
    g_button_id = button_result.id();
    auto list = virtual_list(
        ctx, mk(panel.ent(), 3), 40, 24.f,
        [&](std::size_t i, Entity &row) {
          div(ctx, mk(row, 0),
              ComponentConfig{}
                  .with_label(fmt::format("Row {}", i))
                  .with_size({percent(1.f), pixels(24)}));
        },
        ComponentConfig{}.with_size({percent(1.f), pixels(180)}));
    g_list_id = list.id();
  }
};

struct Marker : BaseComponent {
  int value = 7;
};

static bool same_color(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static std::size_t ui_entities() {
  std::size_t count = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponent>())
      ++count;
  return count;
}

int main() {
  ThemeDefaults::get().set_theme_color(Theme::Usage::Primary,
                                       Color{12, 34, 56, 255});
  UIStylingDefaults::get().set_default_font("session-font", pixels(18));
  UIStylingDefaults::get().set_grid_snapping(true);
  const UIStylingSnapshot pristine = capture_ui_styling();

  SystemManager systems;
  ui::setup_with_resolution<>(systems, {800, 600},
                              std::make_unique<BuildUI>());
  toast::enforce_singletons(systems);
  modal::enforce_singletons(systems);
  auto &fonts = *EntityHelper::get_singleton_cmp<FontManager>();
  fonts.load_font("session-font", fonts.get_font(UIComponent::DEFAULT_FONT));
  Entity &marker = EntityHelper::createPermanentEntity();
  marker.addComponent<Marker>();
  const EntityID marker_id = marker.id;

  systems.run(1.f / 60.f);
  CHECK(ui_entities() > 5);
  CHECK(std::fabs(UICollectionHolder::getEntityForIDEnforce(g_panel_id)
                      .get<UIComponent>()
                      .rect()
                      .width -
                  400.f) < 2.f);

  auto &ctx = *EntityHelper::get_singleton_cmp<DefaultUIContext>();
  auto &list = UICollectionHolder::getEntityForIDEnforce(g_list_id);
  list.get<HasScrollView>().scroll_offset.y = 240.f;
  list.get<HasScrollView>().scroll_target.y = 240.f;
  ctx.set_focus(g_button_id, FocusSource::Explicit);
  ctx.hot_id = ctx.prev_hot_id = ctx.active_id = ctx.prev_active_id =
      g_button_id;
  ctx.mouse.left_down = true;
  ctx.mouse.click_count = 2;
  ctx.scaling_mode = ScalingMode::Adaptive;
  ctx.add_input_gate("dirty", [](EntityID) { return false; });
  bool deferred_ran = false;
  ctx.defer([&] { deferred_ran = true; });
  Theme loud = pristine.theme;
  loud.primary = Color{250, 0, 0, 255};
  ThemeDefaults::get().set_theme(loud);
  ctx.theme = loud;
  UIStylingDefaults::get().set_default_font("other", pixels(31));
  UIStylingDefaults::get().set_grid_snapping(false);
  UIStylingDefaults::get().set_pseudo_locale(PseudoLocale::DoubleWords);
  UIStylingDefaults::get().set_component_config(
      ComponentType::Button,
      ComponentConfig{}.with_size({pixels(999), pixels(999)}));
  UIStylingDefaults::get().validation.mode = ValidationMode::Strict;
  (void)EntityHelper::get_singleton_cmp<TextMeasureCache>()->measure(
      "dirty", "session-font", 18.f);
  measure_memo::store(measure_memo::key_for("dirty", 18.f, 1.f, 1), {1, 1});
  ui::detail::wrap_memo::store(123, {});
  blur_requests().push_back({{0, 0, 10, 10}, 4.f});
  auto *drag = EntityHelper::get_singleton_cmp<DragGroupState>();
  drag->dragging = true;
  drag->events.push_back({1, 2, 3, 4});
  auto *tooltip = EntityHelper::get_singleton_cmp<TooltipState>();
  tooltip->showing = g_button_id;
  tooltip->text = "dirty";
  EntityHelper::get_singleton_cmp<modal::ModalRoot>()->modal_stack.push_back(
      g_button_id);
  toast::send_info(ctx, "stale toast");
  fonts.active_font = "session-font";
  CHECK(!EntityHelper::get_singleton_cmp<UIEntityMappingCache>()
             ->components.empty());

  int host_resets = 0;
  CHECK(reset_ui_session<DefaultAction>(
      {.styling = pristine, .on_reset = [&] { ++host_resets; }}));
  CHECK(host_resets == 1);
  CHECK(!deferred_ran);
  CHECK(ui_entities() == 1);
  CHECK(existing_ui_elements.empty());
  CHECK(ui_element_children.empty());
  CHECK(ui_element_keys.empty());
  CHECK(ui_build_frame == 0);
  CHECK(ctx.focus_id == ctx.ROOT && ctx.hot_id == ctx.ROOT);
  CHECK(ctx.prev_hot_id == ctx.ROOT && ctx.prev_active_id == ctx.ROOT);
  CHECK(!ctx.has_interacted && ctx.deferred.empty());
  CHECK(ctx.input_gates.empty() && !ctx.mouse.left_down);
  CHECK(ctx.mouse.click_count == 0 && !ctx.scaling_mode);
  CHECK(same_color(ThemeDefaults::get().theme.primary,
                   pristine.theme.primary));
  CHECK(same_color(ThemeDefaults::get().app_default.primary,
                   pristine.app_default.primary));
  CHECK(same_color(ctx.theme.primary, pristine.theme.primary));
  CHECK(UIStylingDefaults::get().default_font_name == "session-font");
  CHECK(UIStylingDefaults::get().enable_grid_snapping);
  CHECK(UIStylingDefaults::get().pseudo_locale == PseudoLocale::None);
  CHECK(UIStylingDefaults::get().component_configs.empty());
  CHECK(UIStylingDefaults::get().validation.mode ==
        pristine.validation.mode);
  CHECK(EntityHelper::get_singleton_cmp<TextMeasureCache>()->size() == 0);
  CHECK(measure_memo::lru().empty());
  CHECK(ui::detail::wrap_memo::lru().empty());
  CHECK(blur_requests().empty());
  CHECK(!drag->dragging && drag->events.empty());
  CHECK(tooltip->showing == -1 && tooltip->text.empty());
  CHECK(EntityHelper::get_singleton_cmp<modal::ModalRoot>()
            ->modal_stack.empty());
  CHECK(EntityHelper::get_singleton_cmp<UIEntityMappingCache>()
            ->components.empty());
  CHECK(fonts.fonts.contains("session-font"));
  CHECK(fonts.active_font == UIComponent::DEFAULT_FONT);
  CHECK(EntityHelper::getEntityForID(marker_id).valid());
  CHECK(EntityHelper::getEntityForIDEnforce(marker_id).get<Marker>().value ==
        7);
  for (const auto &e : EntityHelper::get_entities())
    CHECK(!e || !e->has<toast::Toast>());

  EntityHelper::get_singleton_cmp<window_manager::ProvidesCurrentResolution>()
      ->current_resolution = {1280, 720};
  systems.run(1.f / 60.f);
  systems.run(1.f / 60.f);
  CHECK(ui_entities() > 5);
  CHECK(std::fabs(UICollectionHolder::getEntityForIDEnforce(g_panel_id)
                      .get<UIComponent>()
                      .rect()
                      .width -
                  640.f) < 2.f);
  auto &rebuilt = UICollectionHolder::getEntityForIDEnforce(g_list_id);
  CHECK(rebuilt.get<HasScrollView>().scroll_offset.y == 0.f);
  CHECK(rebuilt.get<HasScrollView>().scroll_target.y == 0.f);
  CHECK(!ctx.has_interacted);

  CHECK(reset_ui_session<DefaultAction>({.styling = pristine}));
  CHECK(ui_entities() == 1);

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

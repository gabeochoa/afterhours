#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>

#include <cstdlib>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
Entity *find_ent(ImmTestHarness &h, const std::string &name) {
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}
Vector2Type centre(Entity &e) {
  const auto r = e.get<UIComponent>().rect();
  return {r.x + r.width / 2, r.y + r.height / 2};
}
// The post-layout systems this bug lives in, in utilities.h order.
void post_layout(ImmTestHarness &h) {
  auto &ctx = h.context();
  ctx.focused_ids.clear();
  ctx.focus_order = ctx.build_tab_order();
  for (EntityID id : ctx.focus_order) ctx.focused_ids.insert(id);
  if (!ctx.focus_order.empty()) ctx.try_to_grab(ctx.focus_order.front());
  ResolveHitTarget<ui_test::TestInputAction> hit;
  hit.context = &ctx;
  hit.resolve();
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &ctx;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>() && e->has<HasClickListener>())
      clicks.for_each_with(*e, e->get<UIComponent>(),
                           e->get<HasClickListener>(), 0.f);
  if (Entity *tray = find_ent(h, "dropdown_options_tray");
      tray && tray->has<HasTray>()) {
    HandleTrayNavigation<ui_test::TestInputAction> nav;
    nav.context = &ctx;
    nav.for_each_with(*tray, tray->get<UIComponent>(), tray->get<HasTray>(),
                      0.016f);
  }
  ComputeVisualFocusId<ui_test::TestInputAction>{}.for_each_with(
      h.context_entity(), ctx, 0.f);
  EndUIContextManager<ui_test::TestInputAction>{}.for_each_with(
      h.context_entity(), ctx, 0.f);
}
void next_frame(ImmTestHarness &h) {
  auto &ctx = h.context();
  ctx.focus_source = FocusSource::Grab; // BeginUIContextManager
  ctx.prev_hot_id = ctx.hot_id;
  ctx.hot_id = ctx.ROOT;
  ctx.mouse.just_pressed = false;
  ctx.mouse.just_released = false;
  h.begin_frame();
}
void click(ImmTestHarness &h, Entity &target) {
  auto &ctx = h.context();
  ctx.mouse.pos = centre(target);
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.moved_this_frame = true;
  ResolveHitTarget<ui_test::TestInputAction> hit;
  hit.context = &ctx;
  hit.resolve();
  printf("  click at %.0f,%.0f hot %lld target %lld\n", ctx.mouse.pos.x,
         ctx.mouse.pos.y, (long long)ctx.hot_id, (long long)target.id);
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &ctx;
  clicks.for_each_with(target, target.get<UIComponent>(),
                       target.get<HasClickListener>(), 0.f);
  ctx.mouse.left_down = false;
}
ComponentConfig at(float y, const char *label) {
  return ComponentConfig{}.with_label(label)
      .with_size({pixels(420), pixels(44)})
      .with_absolute_position(80, y);
}
void render_frame(ImmTestHarness &h) {
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{24, 27, 36, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
}
} // namespace

TEST(empty_dropdown_is_a_disabled_stub_not_a_gap) {
  ImmTestHarness h;
  std::vector<std::string> options;
  size_t selected = 7;
  auto emit = [&] {
    return dropdown(h.context(), mk(h.root(), 0), options, selected,
                    at(80, "Resolution").with_placeholder("Auto"));
  };
  h.begin_frame();
  auto result = emit();
  h.layout_only();
  CHECK(!result);
  CHECK(selected == 0);
  CHECK(result.ent().has<UIComponent>());
  CHECK(result.cmp().rect().width == 420.f);
  CHECK(result.cmp().rect().height == 44.f);
  CHECK(result.ent().has<IsDisabled>());
  Entity *trigger = find_ent(h, "option 1");
  CHECK(trigger != nullptr);
  if (trigger) {
    CHECK(trigger->has<IsDisabled>());
    // The drawn triangle owns the trigger's children, so the value lives
    // in dropdown_value rather than in the button's own label.
    Entity *value = find_ent(h, "dropdown_value");
    CHECK(value && value->get<HasLabel>().label.find("Auto") !=
                       std::string::npos);
  }
  CHECK(find_ent(h, "dropdown_options_tray") == nullptr ||
        result.cmp().children.size() == 2);

  // Devices arrive: the same row becomes a real dropdown.
  options = {"1920 x 1080", "1280 x 720"};
  next_frame(h);
  emit();
  h.layout_only();
  CHECK(!result.ent().has<IsDisabled>());
  trigger = find_ent(h, "option 1");
  Entity *value = find_ent(h, "dropdown_value");
  CHECK(trigger && value &&
        value->get<HasLabel>().label.find("1920") != std::string::npos);
}

TEST(hovering_the_trigger_does_not_close_the_tray) {
  ImmTestHarness h;
  auto &ctx = h.context();
  ctx.theme.highlight_mode = HighlightMode::FollowsMostRecentInput;
  std::vector<std::string> options{"English", "Español", "Français"};
  std::vector<std::string> none;
  size_t selected = 0, empty_selected = 0;
  Entity *holder = nullptr;
  auto emit = [&] {
    holder = &dropdown(ctx, mk(h.root(), 0), options, selected,
                       at(70, "Language")).ent();
    dropdown(ctx, mk(h.root(), 1), none, empty_selected,
             at(330, "Resolution").with_placeholder("Auto"));
    button(ctx, mk(h.root(), 2),
           ComponentConfig{}.with_label("Elsewhere")
               .with_size({pixels(180), pixels(40)})
               .with_absolute_position(80, 430)
               .with_debug_name("elsewhere"));
    h.layout_only();
  };

  h.begin_frame();
  emit();
  Entity *trigger = find_ent(h, "option 1");
  CHECK(trigger != nullptr);
  if (!trigger) return;
  click(h, *trigger);
  CHECK(trigger->get<HasClickListener>().down);

  next_frame(h);
  emit(); // opens, focus handed to the tray
  CHECK(holder->get<HasDropdownState>().on);
  Entity *tray = find_ent(h, "dropdown_options_tray");
  CHECK(tray != nullptr);
  if (!tray) return;
  CHECK(ctx.focus_id == tray->id);
  ctx.mouse.pos = centre(*trigger);
  ctx.mouse.moved_this_frame = true;
  post_layout(h);

  next_frame(h);
  emit();
  CHECK(holder->get<HasDropdownState>().on);
  ctx.mouse.pos = {centre(*trigger).x + 6, centre(*trigger).y + 3};
  ctx.mouse.moved_this_frame = true;
  post_layout(h);
  printf("  after hover: focus %lld trigger %lld tray %lld\n",
         (long long)ctx.focus_id, (long long)trigger->id,
         (long long)tray->id);
  // This is the reported frame: FollowsMostRecentInput gave focus back to
  // the hovered trigger, and the tray-only check closed the list here.
  CHECK(ctx.focus_id == trigger->id);
  next_frame(h);
  emit();
  CHECK(holder->get<HasDropdownState>().on);

  // Focus dropped to nowhere is cleanup, not the user leaving.
  ctx.set_focus(ctx.ROOT, FocusSource::Grab);
  next_frame(h);
  emit();
  CHECK(holder->get<HasDropdownState>().on);
  CHECK(ctx.focus_id == tray->id);

  // Screenshot state, then prove an option is actually reachable.
  post_layout(h);
  render_frame(h);
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (shot) {
    int ink = 0;
    for (size_t i = 0; i + 3 < shot->pixels.size(); i += 4)
      if (shot->pixels[i] > 70 || shot->pixels[i + 1] > 70 ||
          shot->pixels[i + 2] > 90)
        ink++;
    printf("  dropdown ink pixels: %d\n", ink);
    CHECK(ink > 4000);
    if (const char *path = std::getenv("AH_GAPS2_SHOT")) {
      raylib::Image img{const_cast<unsigned char *>(shot->pixels.data()),
                        shot->width, shot->height, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      CHECK(raylib::ExportImage(img, path));
    }
  }
  Entity *option = find_ent(h, "dropdown_opt_1");
  CHECK(option != nullptr);
  if (!option) return;
  click(h, *option);
  next_frame(h);
  emit();
  CHECK(selected == 1);
  CHECK(!holder->get<HasDropdownState>().on);

  // Tabbing away still closes an open list.
  holder->get<HasDropdownState>().on = true;
  next_frame(h);
  emit();
  Entity *elsewhere = find_ent(h, "elsewhere");
  CHECK(elsewhere != nullptr);
  if (!elsewhere) return;
  ctx.set_focus(elsewhere->id, FocusSource::Explicit);
  next_frame(h);
  emit();
  CHECK(!holder->get<HasDropdownState>().on);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("dropdown empty and focus");
  graphics::shutdown();
  return result;
}

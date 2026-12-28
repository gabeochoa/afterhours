#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <cstdio>
#include <filesystem>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using Action = ui_test::TestInputAction;

namespace {

const Color PANEL{28, 35, 52, 255};
const Color ROW{48, 61, 88, 255};
const Color INK{238, 243, 255, 255};
const Color MUTED{160, 173, 199, 255};

ComponentConfig row_config(const std::string &label) {
  return ComponentConfig{}
      .with_label(label)
      .with_size({pixels(260), pixels(48)})
      .with_margin(Margin{.bottom = pixels(10)})
      .with_text_inset(14.f, 0.f)
      .with_custom_background(ROW)
      .with_custom_text_color(INK)
      .with_auto_text_color(false)
      .with_font_size(20.f)
      .with_alignment(TextAlignment::Left)
      .with_skip_grid_snap(true);
}

ComponentConfig panel_config(float x, float y, float w, float h) {
  return ComponentConfig{}
      .with_size({pixels(w), pixels(h)})
      .with_absolute_position(x, y)
      .with_padding(Padding::all(pixels(20)))
      .with_custom_background(PANEL)
      .with_skip_grid_snap(true);
}

void heading(ImmTestHarness &h, Entity &parent, int slot,
             const std::string &text) {
  div(h.context(), mk(parent, slot),
      ComponentConfig{}
          .with_label(text)
          .with_size({pixels(260), pixels(34)})
          .with_margin(Margin{.bottom = pixels(12)})
          .with_custom_background(PANEL)
          .with_custom_text_color(MUTED)
          .with_auto_text_color(false)
          .with_font_size(18.f)
          .with_alignment(TextAlignment::Left)
          .with_skip_tabbing(true)
          .with_skip_grid_snap(true));
}

struct Groups {
  EntityID before, level_group, easy, locked, hard, off, option_group, music,
      motion, after;
};

Groups build_groups(ImmTestHarness &h) {
  auto &ctx = h.context();
  h.begin_frame();
  Groups g{};
  g.before = button(ctx, mk(h.root(), 0),
                    row_config("Back")
                        .with_size({pixels(120), pixels(44)})
                        .with_margin(Margin::all(pixels(0)))
                        .with_absolute_position(60, 48))
                 .ent()
                 .id;
  auto levels = div(ctx, mk(h.root(), 1),
                    panel_config(60, 130, 310, 340).with_focus_group());
  g.level_group = levels.ent().id;
  heading(h, levels.ent(), 0, "LEVELS  -  arrows stay here");
  g.easy = button(ctx, mk(levels.ent(), 1), row_config("First broadcast"))
               .ent()
               .id;
  g.locked = button(ctx, mk(levels.ent(), 2),
                    row_config("Finale  (locked)").with_skip_tabbing(true))
                 .ent()
                 .id;
  g.hard = button(ctx, mk(levels.ent(), 3), row_config("Live debate"))
               .ent()
               .id;
  g.off = button(ctx, mk(levels.ent(), 4),
                 row_config("Unavailable").with_disabled(true))
              .ent()
              .id;
  auto options = div(ctx, mk(h.root(), 2),
                     panel_config(430, 130, 310, 340).with_focus_group());
  g.option_group = options.ent().id;
  heading(h, options.ent(), 0, "OPTIONS  -  Tab comes here");
  g.music = button(ctx, mk(options.ent(), 1), row_config("Music"))
                .ent()
                .id;
  g.motion = button(ctx, mk(options.ent(), 2), row_config("Reduce motion"))
                 .ent()
                 .id;
  g.after = button(ctx, mk(h.root(), 3),
                   row_config("Apply")
                       .with_size({pixels(120), pixels(44)})
                       .with_margin(Margin::all(pixels(0)))
                       .with_absolute_position(620, 48))
                .ent()
                .id;
  h.layout_only();
  return g;
}

struct TrayScene {
  EntityID before, tray_id, easy, normal, locked, hard, off, after;
};

TrayScene build_tray(ImmTestHarness &h) {
  auto &ctx = h.context();
  h.begin_frame();
  TrayScene t{};
  t.before = button(ctx, mk(h.root(), 0),
                    row_config("Back")
                        .with_size({pixels(120), pixels(44)})
                        .with_margin(Margin::all(pixels(0)))
                        .with_absolute_position(80, 48))
                 .ent()
                 .id;
  auto list = tray(ctx, mk(h.root(), 2),
                   panel_config(80, 130, 330, 390)
                       .with_flex_direction(FlexDirection::Column));
  t.tray_id = list.ent().id;
  heading(h, list.ent(), 0, "DIFFICULTY");
  t.easy = button(ctx, mk(list.ent(), 1), row_config("Relaxed")).ent().id;
  t.normal =
      button(ctx, mk(list.ent(), 2), row_config("Broadcast")).ent().id;
  t.locked = button(ctx, mk(list.ent(), 3),
                    row_config("Finale  (locked)").with_skip_tabbing(true))
                 .ent()
                 .id;
  t.hard = button(ctx, mk(list.ent(), 4), row_config("Live")).ent().id;
  t.off = button(ctx, mk(list.ent(), 5),
                 row_config("Unavailable").with_disabled(true))
              .ent()
              .id;
  auto note = div(ctx, mk(h.root(), 3),
                  panel_config(450, 130, 300, 390));
  heading(h, note.ent(), 0, "POINTER");
  div(ctx, mk(note.ent(), 1),
      ComponentConfig{}
          .with_label("Hovering Broadcast\nputs focus on it.\n\n"
                      "The locked and\nunavailable rows\ncannot take focus.")
          .with_size({pixels(230), pixels(180)})
          .with_custom_background(PANEL)
          .with_custom_text_color(INK)
          .with_auto_text_color(false)
          .with_font_size(19.f)
          .with_alignment(TextAlignment::Left)
          .with_skip_tabbing(true)
          .with_skip_grid_snap(true));
  t.after = button(ctx, mk(h.root(), 4),
                   row_config("Apply")
                       .with_size({pixels(120), pixels(44)})
                       .with_margin(Margin::all(pixels(0)))
                       .with_absolute_position(620, 48))
                .ent()
                .id;
  h.layout_only();
  return t;
}

std::vector<Entity *> ui_entities(ImmTestHarness &h) {
  std::vector<Entity *> out;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>())
      out.push_back(e.get());
  return out;
}

void tabbing_pass(ImmTestHarness &h) {
  auto &ctx = h.context();
  ctx.focus_order = ctx.build_tab_order();
  for (EntityID id : ctx.focus_order)
    ctx.focused_ids.insert(id);
  HandleTabbing<Action> tabbing;
  tabbing.context = &ctx;
  for (Entity *e : ui_entities(h))
    tabbing.for_each_with(*e, e->get<UIComponent>(), 0.016f);
}

void tray_pass(ImmTestHarness &h, EntityID tray_id) {
  Entity &e = UICollectionHolder::getEntityForID(tray_id).asE();
  HandleTrayNavigation<Action> nav;
  nav.context = &h.context();
  nav.for_each_with(e, e.get<UIComponent>(), e.get<HasTray>(), 0.016f);
}

void derive(ImmTestHarness &h) {
  ComputeVisualFocusId<Action> sys;
  sys.for_each_with(h.context_entity(), h.context(), 0.f);
}

void press(ImmTestHarness &h, Action action) {
  h.context().focus_source = FocusSource::Grab;
  h.context().mouse.moved_this_frame = false;
  h.context().last_action = action;
  tabbing_pass(h);
}

RectangleType rect_of(EntityID id) {
  return UICollectionHolder::getEntityForID(id)
      .asE()
      .get<UIComponent>()
      .rect();
}

void point_at(ImmTestHarness &h, EntityID id, bool down = false) {
  auto &ctx = h.context();
  const RectangleType r = rect_of(id);
  ctx.mouse.pos = {r.x + r.width / 2.f, r.y + r.height / 2.f};
  ctx.mouse.moved_this_frame = true;
  ctx.mouse.left_down = down;
  ctx.mouse.just_pressed = down;
  ctx.mouse.press_moved = false;
  ctx.hot_id = ctx.ROOT;
  if (!down)
    ctx.active_id = ctx.ROOT;
  ResolveHitTarget<Action> resolver;
  resolver.context = &ctx;
  resolver.resolve();
}

void hover(ImmTestHarness &h, EntityID id) {
  h.context().theme.highlight_mode = HighlightMode::FollowsMostRecentInput;
  h.context().focus_source = FocusSource::Grab;
  point_at(h, id);
  derive(h);
}

void click(ImmTestHarness &h, EntityID id) {
  h.context().focus_source = FocusSource::Grab;
  h.context().active_id = h.context().ROOT;
  point_at(h, id, true);
  HandleClicks<Action> clicks;
  clicks.context = &h.context();
  for (Entity *e : ui_entities(h))
    if (e->has<HasClickListener>())
      clicks.for_each_with(*e, e->get<UIComponent>(),
                           e->get<HasClickListener>(), 0.f);
  h.context().mouse.left_down = false;
  h.context().mouse.just_pressed = false;
}

int ring_pixels(const std::vector<uint8_t> &rgba, int width, int height,
                RectangleType r) {
  int n = 0;
  for (int y = std::max(0, static_cast<int>(r.y));
       y < std::min(height, static_cast<int>(r.y + r.height)); ++y)
    for (int x = std::max(0, static_cast<int>(r.x));
         x < std::min(width, static_cast<int>(r.x + r.width)); ++x) {
      const size_t o = (static_cast<size_t>(y) * width + x) * 4;
      if (rgba[o] > 220 && rgba[o + 1] > 120 && rgba[o + 1] < 210 &&
          rgba[o + 2] < 80)
        ++n;
    }
  return n;
}

void save_shot(ImmTestHarness &h, const char *path, EntityID ringed,
               EntityID plain) {
  h.context().theme.focus = Color{255, 170, 0, 255};
  derive(h);
  CHECK(h.context().visual_focus_id == ringed);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{13, 17, 28, 255});
  RenderImm<Action>{}.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  const int ringed_px = ring_pixels(capture->pixels, capture->width,
                                    capture->height, rect_of(ringed));
  const int plain_px = ring_pixels(capture->pixels, capture->width,
                                   capture->height, rect_of(plain));
  fprintf(stderr, "        %s ring pixels: focused=%d plain=%d\n", path,
          ringed_px, plain_px);
  CHECK(ringed_px > 80);
  CHECK(plain_px < 5);
  raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                    capture->width, capture->height, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  CHECK(raylib::ExportImage(img, path));
  CHECK(std::filesystem::exists(path));
  img.data = nullptr;
}

} // namespace

TEST(groups_are_one_tab_stop_and_arrows_wrap_inside) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Groups g = build_groups(h);
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({g.before, g.easy, g.hard, g.music, g.motion,
                               g.after}));
  CHECK(UICollectionHolder::getEntityForID(g.level_group)
            .asE()
            .has<FocusGroup>());

  ctx.set_focus(g.before);
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(g.easy));
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(g.music));
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(g.after));
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(g.before));
  press(h, Action::WidgetBack);
  CHECK(ctx.has_focus(g.after));

  ctx.set_focus(g.easy);
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(g.hard));
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(g.easy));
  press(h, Action::WidgetUp);
  CHECK(ctx.has_focus(g.hard));

  // Outside a group the arrows keep the flat walk they always had.
  ctx.set_focus(g.before);
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(g.easy));
  ctx.set_focus(g.after);
  press(h, Action::WidgetUp);
  CHECK(ctx.has_focus(g.motion));
}

TEST(mouse_focus_in_a_group_is_where_tab_returns) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Groups g = build_groups(h);
  ctx.set_focus(g.easy);
  hover(h, g.motion);
  CHECK(ctx.hot_id == g.motion);
  CHECK(ctx.has_focus(g.motion));
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(g.after));
  press(h, Action::WidgetBack);
  CHECK(ctx.has_focus(g.motion));

  hover(h, g.locked);
  CHECK(ctx.has_focus(g.motion));
  hover(h, g.off);
  CHECK(ctx.has_focus(g.motion));
  click(h, g.locked);
  CHECK(ctx.has_focus(g.motion));
}

TEST(a_group_whose_member_went_away_falls_back_to_its_first) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Groups g = build_groups(h);
  ctx.set_focus(g.motion);
  ctx.add_input_gate("test", [&](EntityID id) { return id != g.motion; });
  ctx.set_focus(g.before);
  press(h, Action::WidgetNext);
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(g.music));
  ctx.remove_input_gate("test");
  // A gate over a whole group removes that stop, not just its entry.
  ctx.add_input_gate("test", [&](EntityID id) {
    return id != g.music && id != g.motion;
  });
  ctx.set_focus(g.easy);
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(g.after));
}

TEST(scopes_confine_groups_and_nested_groups_keep_their_stop) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto scope = div(ctx, mk(h.root(), 0),
                   panel_config(40, 40, 500, 500).with_focus_scope());
  auto outer = div(ctx, mk(scope.ent(), 0),
                   ComponentConfig{}.with_focus_group().with_size(
                       {pixels(400), pixels(360)}));
  EntityID a = button(ctx, mk(outer.ent(), 0), row_config("Outer A")).ent().id;
  auto inner = div(ctx, mk(outer.ent(), 1),
                   ComponentConfig{}.with_focus_group().with_size(
                       {pixels(300), pixels(130)}));
  EntityID i1 =
      button(ctx, mk(inner.ent(), 0), row_config("Inner 1")).ent().id;
  EntityID i2 =
      button(ctx, mk(inner.ent(), 1), row_config("Inner 2")).ent().id;
  EntityID b = button(ctx, mk(outer.ent(), 2), row_config("Outer B")).ent().id;
  auto second = div(ctx, mk(scope.ent(), 1),
                    ComponentConfig{}.with_focus_group().with_size(
                        {pixels(400), pixels(80)}));
  EntityID c =
      button(ctx, mk(second.ent(), 0), row_config("Second")).ent().id;
  EntityID outside =
      button(ctx, mk(h.root(), 1), row_config("Outside")).ent().id;
  h.layout_only();

  ctx.set_focus(a);
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(b));
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(i1));
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(i2));
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(c));
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(b));
  CHECK(!ctx.has_focus(outside));
}

TEST(arrows_tab_off_leaves_arrows_to_the_app) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Groups g = build_groups(h);
  ctx.theme.arrows_tab = false;
  ctx.set_focus(g.easy);
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(g.easy));
  CHECK(ctx.last_action == Action::WidgetDown);
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(g.music));
}

TEST(a_tray_inside_a_group_keeps_its_arrows) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto group = div(ctx, mk(h.root(), 0),
                   panel_config(40, 40, 400, 460).with_focus_group());
  EntityID first =
      button(ctx, mk(group.ent(), 0), row_config("First")).ent().id;
  auto list = tray(ctx, mk(group.ent(), 1),
                   ComponentConfig{}
                       .with_size({pixels(300), pixels(160)})
                       .with_flex_direction(FlexDirection::Column));
  button(ctx, mk(list.ent(), 0), row_config("One"));
  button(ctx, mk(list.ent(), 1), row_config("Two"));
  EntityID last =
      button(ctx, mk(group.ent(), 2), row_config("Last")).ent().id;
  EntityID after =
      button(ctx, mk(h.root(), 1), row_config("After")).ent().id;
  h.layout_only();
  tray_pass(h, list.ent().id);

  ctx.set_focus(first);
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(list.ent().id));
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(list.ent().id));
  CHECK(ctx.last_action == Action::WidgetDown);
  tray_pass(h, list.ent().id);
  CHECK(list.ent().get<HasTray>().selection_index == 1);
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(after));
  press(h, Action::WidgetBack);
  CHECK(ctx.has_focus(list.ent().id));
  (void)last;
}

TEST(tray_children_are_pointer_focusable_not_tab_stops) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const TrayScene t = build_tray(h);
  tray_pass(h, t.tray_id);
  Entity &list = UICollectionHolder::getEntityForID(t.tray_id).asE();
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({t.before, t.tray_id, t.after}));
  for (EntityID id : {t.easy, t.normal, t.locked, t.hard, t.off})
    CHECK(!UICollectionHolder::getEntityForID(id)
               .asE()
               .has<SkipWhenTabbing>());
  CHECK(list.get<HasTray>().navigable_children ==
        std::vector<EntityID>({t.easy, t.normal, t.hard}));

  ctx.set_focus(t.before);
  point_at(h, t.normal);
  tray_pass(h, t.tray_id);
  ctx.theme.highlight_mode = HighlightMode::FollowsMostRecentInput;
  ctx.focus_source = FocusSource::Grab;
  derive(h);
  CHECK(ctx.has_focus(t.normal));
  CHECK(ctx.visual_focus_id == t.normal);
  CHECK(list.get<HasTray>().selection_index == 1);

  // Tabbing runs first and must leave the arrow for the tray.
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(t.normal));
  tray_pass(h, t.tray_id);
  derive(h);
  CHECK(ctx.has_focus(t.hard));
  CHECK(ctx.visual_focus_id == t.hard);
  CHECK(list.get<HasTray>().selection_index == 2);
  press(h, Action::WidgetDown);
  tray_pass(h, t.tray_id);
  CHECK(ctx.has_focus(t.easy));
  CHECK(list.get<HasTray>().selection_index == 0);

  // The child is live focus at the end of the frame, at the tray's slot.
  ctx.focused_ids.clear();
  tabbing_pass(h);
  CHECK(ctx.focused_ids.contains(t.easy));
  EndUIContextManager<Action>{}.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.has_focus(t.easy));
  CHECK(ctx.prev_focus_index == 1);

  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(t.after));
  press(h, Action::WidgetBack);
  CHECK(ctx.has_focus(t.tray_id));
  press(h, Action::WidgetDown);
  tray_pass(h, t.tray_id);
  derive(h);
  CHECK(ctx.has_focus(t.tray_id));
  CHECK(ctx.visual_focus_id == t.normal);
}

TEST(locked_and_disabled_tray_rows_refuse_the_pointer) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const TrayScene t = build_tray(h);
  tray_pass(h, t.tray_id);
  Entity &list = UICollectionHolder::getEntityForID(t.tray_id).asE();
  ctx.set_focus(t.normal);
  list.get<HasTray>().selection_index = 1;

  hover(h, t.locked);
  CHECK(ctx.has_focus(t.normal));
  tray_pass(h, t.tray_id);
  CHECK(list.get<HasTray>().selection_index == 1);
  hover(h, t.off);
  CHECK(ctx.has_focus(t.normal));
  click(h, t.locked);
  CHECK(ctx.has_focus(t.normal));

  click(h, t.hard);
  CHECK(ctx.has_focus(t.hard));
  tray_pass(h, t.tray_id);
  CHECK(list.get<HasTray>().selection_index == 2);

  // WidgetPress on the focused child fires that child once. The tray only
  // propagates its own press, so it does not fire the child a second time.
  int child_fired = 0;
  UICollectionHolder::getEntityForID(t.hard)
      .asE()
      .get<HasClickListener>()
      .cb = [&](Entity &) { ++child_fired; };
  ctx.last_action = Action::WidgetPress;
  HandleClicks<Action> clicks;
  clicks.context = &ctx;
  for (Entity *e : ui_entities(h))
    if (e->has<HasClickListener>())
      clicks.for_each_with(*e, e->get<UIComponent>(),
                           e->get<HasClickListener>(), 0.f);
  tray_pass(h, t.tray_id);
  CHECK(child_fired == 1);
}

TEST(hovering_an_open_dropdown_option_does_not_close_it) {
  ImmTestHarness h;
  auto &ctx = h.context();
  std::vector<std::string> opts = {"One", "Two", "Three"};
  size_t idx = 0;
  const auto emit = [&] {
    dropdown(ctx, mk(h.root(), 0), opts, idx,
             ComponentConfig{}
                 .with_size(ComponentSize{pixels(180), pixels(32)})
                 .with_absolute_position(60.f, 60.f));
  };
  h.begin_frame();
  emit();
  h.layout_only();
  Entity *dd = nullptr;
  for (Entity *e : ui_entities(h))
    if (e->has<HasDropdownState>())
      dd = e;
  CHECK(dd != nullptr);
  if (!dd)
    return;
  dd->get<HasDropdownState>().on = true;
  h.begin_frame();
  emit();
  h.layout_only();
  UIComponent *option = h.find("dropdown_opt_1");
  CHECK(option != nullptr);
  if (!option)
    return;
  ctx.set_focus(option->id, FocusSource::Pointer);
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(dd->get<HasDropdownState>().on);
  CHECK(h.find("dropdown_options_tray") != nullptr);
}

TEST(focus_group_survives_apply_overrides) {
  ComponentConfig base;
  base.apply_overrides_from(ComponentConfig{}.with_focus_group());
  CHECK(base.is_focus_group());
  ComponentConfig plain;
  plain.apply_overrides_from(ComponentConfig{});
  CHECK(!plain.is_focus_group());
}

TEST(groups_screenshot) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Groups g = build_groups(h);
  ctx.set_focus(g.before);
  press(h, Action::WidgetNext);
  press(h, Action::WidgetDown);
  press(h, Action::WidgetNext);
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(g.motion));
  save_shot(h, "/tmp/puz-focus-groups.png", g.motion, g.locked);
}

TEST(tray_screenshot) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const TrayScene t = build_tray(h);
  tray_pass(h, t.tray_id);
  ctx.set_focus(t.before);
  point_at(h, t.normal);
  tray_pass(h, t.tray_id);
  ctx.theme.highlight_mode = HighlightMode::FollowsMostRecentInput;
  ctx.focus_source = FocusSource::Grab;
  derive(h);
  CHECK(ctx.has_focus(t.normal));
  save_shot(h, "/tmp/puz-focus-tray.png", t.normal, t.locked);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("focus groups");
  graphics::shutdown();
  return result;
}

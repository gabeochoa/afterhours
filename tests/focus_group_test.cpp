#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>

#include <afterhours/src/plugins/ui/text_input/component.h>

#include <array>
#include <cstdio>
#include <cstdlib>
#include <fstream>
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
  // One stop per group in the list itself, not collapsed later.
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({g.before, g.easy, g.music, g.after}));
  CHECK(ctx.focus_group_members(g.level_group) ==
        std::vector<EntityID>({g.easy, g.hard}));
  CHECK(UICollectionHolder::getEntityForID(g.level_group)
            .asE()
            .has<HasFocusGroup>());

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

  // Outside a group, arrows walk stops like Tab, so coming up from after
  // lands on the member the options group remembers, not its last row.
  ctx.set_focus(g.before);
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(g.hard)); // the remembered member, not the first row
  ctx.set_focus(g.after);
  press(h, Action::WidgetUp);
  CHECK(ctx.has_focus(g.music));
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
  // Asking for a group is asking for its axis, the bargain trays make.
  ctx.set_focus(g.easy);
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(g.hard));
  // Outside a group the app still owns every arrow.
  ctx.set_focus(g.before);
  press(h, Action::WidgetDown);
  CHECK(ctx.has_focus(g.before));
  CHECK(ctx.last_action == Action::WidgetDown);
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(g.hard)); // the remembered member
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

// --- The toolbar and visual-order cases, against the same model. ---------

namespace {

void key(UIContext<Action> &ctx, Action action) {
  ctx.last_action = action;
  ctx.process_tabbing(ctx.focus_id);
}
void tab(UIContext<Action> &ctx) { key(ctx, Action::WidgetNext); }
void shift_tab(UIContext<Action> &ctx) { key(ctx, Action::WidgetBack); }

ComponentConfig box(float w = 100.f, float h = 36.f) {
  return ComponentConfig{}.with_size(ComponentSize{pixels(w), pixels(h)});
}

Entity *by_name(ImmTestHarness &h, const char *name) {
  UIComponent *cmp = h.find(name);
  return cmp ? &UICollectionHolder::getEntityForID(cmp->id).asE() : nullptr;
}

// HandleTabbing without the singleton, in the order the real pass runs it.
void run_tabbing(ImmTestHarness &h) {
  auto &ctx = h.context();
  HandleTabbing<Action> tabbing;
  tabbing.context = &ctx;
  ctx.focus_order = ctx.build_tab_order();
  for (EntityID id : ctx.focus_order)
    ctx.focused_ids.insert(id);
  if (!ctx.focus_order.empty())
    ctx.try_to_grab(ctx.focus_order.front());
  h.coll.merge_entity_arrays();
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>())
      tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
}

void run_clicks(ImmTestHarness &h) {
  ResolveHitTarget<Action> resolver;
  resolver.context = &h.context();
  resolver.resolve();
  HandleClicks<Action> clicks;
  clicks.context = &h.context();
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>() && e->has<HasClickListener>())
      clicks.for_each_with(*e, e->get<UIComponent>(),
                           e->get<HasClickListener>(), 0.f);
}

struct Screen {
  EntityID before, group, after;
  std::vector<EntityID> items;
};

// Before, a row toolbar, after. `build` is the source order of the toolbar's
// mk indices, so a case can reorder the tree without changing identity.
Screen build_screen(ImmTestHarness &h, std::vector<int> build = {0, 1, 2},
                    int skip = -1, int disabled = -1) {
  auto &ctx = h.context();
  h.begin_frame();
  Screen out{-1, -1, -1, std::vector<EntityID>(build.size(), -1)};
  out.before = button(ctx, mk(h.root(), 0), box()).ent().id;
  auto group = div(ctx, mk(h.root(), 1),
                   box(500.f, 48.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  out.group = group.ent().id;
  for (int i : build) {
    auto config = box();
    if (i == skip)
      config.with_skip_tabbing(true);
    if (i == disabled)
      config.with_disabled(true);
    out.items[static_cast<std::size_t>(i)] =
        button(ctx, mk(group.ent(), i), config).ent().id;
  }
  out.after = button(ctx, mk(h.root(), 2), box()).ent().id;
  h.layout_only();
  return out;
}

} // namespace

TEST(a_group_is_one_stop_and_arrows_walk_it) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Screen s = build_screen(h);

  CHECK(ctx.focus_group_members(s.group) == s.items);
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({s.before, s.items[0], s.after}));
  CHECK(!can_be_focused(ctx, UICollectionHolder::getEntityForID(s.group).asE()));

  ctx.set_focus(s.before);
  tab(ctx);
  CHECK(ctx.has_focus(s.items[0]));
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(s.items[1]));
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(s.items[2]));
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(s.items[0])); // wraps the way a tray wraps
  key(ctx, Action::WidgetLeft);
  CHECK(ctx.has_focus(s.items[2]));

  // Tab leaves from wherever the arrows got to, and comes back there.
  tab(ctx);
  CHECK(ctx.has_focus(s.after));
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({s.before, s.items[2], s.after}));
  shift_tab(ctx);
  CHECK(ctx.has_focus(s.items[2]));
  shift_tab(ctx);
  CHECK(ctx.has_focus(s.before));

  // Down crosses a row rather than walking it, since arrows_tab still owns
  // the axis the group didn't ask for.
  ctx.set_focus(s.items[1]);
  key(ctx, Action::WidgetDown);
  CHECK(ctx.has_focus(s.after));
}

TEST(a_column_group_keeps_up_and_down_and_ignores_arrows_tab) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto before = button(ctx, mk(h.root(), 0), box());
  auto group = div(ctx, mk(h.root(), 1),
                   box(160.f, 160.f)
                       .with_flex_direction(FlexDirection::Column)
                       .with_focus_group());
  std::vector<EntityID> items;
  for (int i = 0; i < 3; ++i)
    items.push_back(button(ctx, mk(group.ent(), i), box()).ent().id);
  auto after = button(ctx, mk(h.root(), 2), box());
  h.layout_only();

  // An app that took the arrows over wholesale still gets the arrows it
  // asked this group for, exactly as it would from a tray.
  ctx.theme.arrows_tab = false;
  ctx.set_focus(before.ent().id);
  key(ctx, Action::WidgetDown);
  CHECK(ctx.has_focus(before.ent().id));
  tab(ctx);
  CHECK(ctx.has_focus(items[0]));
  key(ctx, Action::WidgetDown);
  CHECK(ctx.has_focus(items[1]));
  key(ctx, Action::WidgetDown);
  key(ctx, Action::WidgetDown);
  CHECK(ctx.has_focus(items[0]));
  key(ctx, Action::WidgetUp);
  CHECK(ctx.has_focus(items[2]));
  key(ctx, Action::WidgetLeft);
  CHECK(ctx.has_focus(items[2])); // not this group's axis, and not eaten
  CHECK(ctx.last_action == Action::WidgetLeft);
  ctx.last_action = Action::None;
  tab(ctx);
  CHECK(ctx.has_focus(after.ent().id));
}

TEST(a_held_arrow_steps_once_per_frame) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Screen s = build_screen(h);
  ctx.set_focus(s.items[0]);
  // A real held key arrives as the press and the repeat together, and
  // HandleTabbing goes on to visit the control focus moved to.
  ctx.last_action = Action::WidgetRight;
  ctx.all_actions_repeat[magic_enum::enum_index<Action>(Action::WidgetRight)
                             .value()] = true;
  run_tabbing(h);
  CHECK(ctx.has_focus(s.items[1]));

  // The repeat alone still walks, so holding the arrow isn't dead.
  ctx.focused_ids.clear();
  ctx.all_actions_repeat[magic_enum::enum_index<Action>(Action::WidgetRight)
                             .value()] = true;
  run_tabbing(h);
  CHECK(ctx.has_focus(s.items[2]));
}

TEST(clicking_a_member_focuses_it_and_the_frame_end_keeps_it) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Screen s = build_screen(h);
  ctx.set_focus(s.before);
  run_tabbing(h);
  CHECK(ctx.focused_ids.contains(s.items[1]));

  const RectangleType rect =
      UICollectionHolder::getEntityForID(s.items[1]).asE().get<UIComponent>().rect();
  ctx.mouse.pos = input::MousePosition{rect.x + rect.width * .5f,
                                       rect.y + rect.height * .5f};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.press_moved = false;
  run_clicks(h);
  CHECK(ctx.has_focus(s.items[1]));
  CHECK(UICollectionHolder::getEntityForID(s.items[1])
            .asE()
            .get<HasClickListener>()
            .down);

  EndUIContextManager<Action>{}.for_each_with(h.context_entity(), ctx, .016f);
  CHECK(ctx.has_focus(s.items[1]));
  // The order was built before the click, so it named the first member. The
  // slot still has to be the group's, or removing this control next frame
  // would drop focus instead of landing beside it.
  CHECK(ctx.prev_focus_index == 1);
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({s.before, s.items[1], s.after}));
}

TEST(hover_follow_reaches_a_member_and_the_group_remembers_it) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Screen s = build_screen(h);
  ctx.theme.highlight_mode = HighlightMode::FollowsMostRecentInput;
  ctx.set_focus(s.before, FocusSource::Grab);
  ctx.focus_source = FocusSource::Grab;
  ctx.hot_id = s.items[2];
  ctx.mouse.moved_this_frame = true;
  ComputeVisualFocusId<Action>{}.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.has_focus(s.items[2]));
  ctx.set_focus(s.after);
  shift_tab(ctx);
  CHECK(ctx.has_focus(s.items[2]));
}

TEST(the_memory_is_identity_not_an_index) {
  ImmTestHarness h;
  auto &ctx = h.context();
  Screen s = build_screen(h, {0, 1, 2, 3});
  ctx.set_focus(s.items[1]);
  ctx.set_focus(s.before);

  // Same four controls, built backwards. An index would now name item 2.
  s = build_screen(h, {3, 2, 1, 0});
  CHECK(ctx.focus_group_members(s.group) ==
        std::vector<EntityID>({s.items[3], s.items[2], s.items[1], s.items[0]}));
  tab(ctx);
  CHECK(ctx.has_focus(s.items[1]));

  // A memory that stopped being a member falls back to the first, and a
  // reset forgets it altogether.
  ctx.set_focus(s.before);
  s = build_screen(h, {3, 2, 1, 0}, /*skip=*/1);
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({s.before, s.items[3], s.after}));
  s = build_screen(h, {3, 2, 1, 0});
  ctx.set_focus(s.items[0]);
  ctx.set_focus(s.before);
  CHECK(ctx.build_tab_order()[1] == s.items[0]);
  ctx.reset();
  CHECK(ctx.build_tab_order()[1] == s.items[3]);
}

TEST(skip_tabbing_and_disabled_members_are_not_reachable) {
  ImmTestHarness h;
  auto &ctx = h.context();
  Screen s = build_screen(h, {0, 1, 2, 3}, /*skip=*/1, /*disabled=*/2);
  CHECK(ctx.focus_group_members(s.group) ==
        std::vector<EntityID>({s.items[0], s.items[3]}));
  ctx.set_focus(s.items[0]);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(s.items[3]));

  // Focus parked on a member that has since been disabled: Tab moves
  // relative to the group rather than to the front of the screen, and an
  // arrow repairs to the stop instead of stepping from nowhere.
  s = build_screen(h, {0, 1, 2, 3});
  ctx.set_focus(s.items[2]);
  s = build_screen(h, {0, 1, 2, 3}, -1, /*disabled=*/2);
  CHECK(ctx.has_focus(s.items[2]));
  run_tabbing(h);
  ctx.last_action = Action::WidgetNext;
  run_tabbing(h);
  CHECK(ctx.has_focus(s.after));

  ctx.set_focus(s.items[2]);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(s.items[0]));

  // Skip-tabbing takes the control out of can_be_focused entirely, which
  // used to mean nobody was left to ask about Tab.
  s = build_screen(h, {0, 1, 2, 3});
  ctx.set_focus(s.items[1]);
  s = build_screen(h, {0, 1, 2, 3}, /*skip=*/1);
  ctx.focused_ids.clear();
  ctx.last_action = Action::WidgetNext;
  run_tabbing(h);
  CHECK(ctx.has_focus(s.after));
}

TEST(a_group_inside_a_scope_stays_trapped) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto outside = button(ctx, mk(h.root(), 0), box());
  auto pane = div(ctx, mk(h.root(), 1),
                  box(400.f, 160.f).with_focus_scope());
  auto group = div(ctx, mk(pane.ent(), 0),
                   box(340.f, 48.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  std::vector<EntityID> items;
  for (int i = 0; i < 3; ++i)
    items.push_back(button(ctx, mk(group.ent(), i), box()).ent().id);
  auto in_pane = button(ctx, mk(pane.ent(), 1), box());
  h.layout_only();

  ctx.set_focus(items[1]);
  tab(ctx);
  CHECK(ctx.has_focus(in_pane.ent().id));
  tab(ctx);
  CHECK(ctx.has_focus(items[1])); // wrapped inside the pane, at the member
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(items[2]));
  shift_tab(ctx);
  CHECK(ctx.has_focus(in_pane.ent().id));
  (void)outside;
}

TEST(a_scope_inside_a_group_gets_its_own_stop) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto before = button(ctx, mk(h.root(), 0), box());
  auto group = div(ctx, mk(h.root(), 1),
                   box(600.f, 60.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  auto a = button(ctx, mk(group.ent(), 0), box(80.f));
  auto pane = div(ctx, mk(group.ent(), 1),
                  box(200.f, 48.f)
                      .with_flex_direction(FlexDirection::Row)
                      .with_focus_scope());
  auto b = button(ctx, mk(pane.ent(), 0), box(80.f));
  auto c = button(ctx, mk(pane.ent(), 1), box(80.f));
  auto d = button(ctx, mk(group.ent(), 2), box(80.f));
  auto after = button(ctx, mk(h.root(), 2), box());
  h.layout_only();

  // One stop for the group's outside members and one for the scope's, or
  // whichever slice didn't hold the memory would be unreachable.
  CHECK(ctx.build_tab_order() == std::vector<EntityID>({before.ent().id, a.ent().id,
                                                        b.ent().id, after.ent().id}));
  ctx.set_focus(b.ent().id);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(c.ent().id));
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(b.ent().id)); // arrows aren't a way out of a scope
  tab(ctx);
  CHECK(ctx.has_focus(b.ent().id));

  ctx.set_focus(a.ent().id);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(d.ent().id)); // the outside slice skips the scope
  tab(ctx);
  CHECK(ctx.has_focus(b.ent().id));
}

TEST(nested_groups_each_get_a_stop) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto outer = div(ctx, mk(h.root(), 0),
                   box(600.f, 60.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  auto a = button(ctx, mk(outer.ent(), 0), box(80.f));
  auto inner = div(ctx, mk(outer.ent(), 1),
                   box(200.f, 48.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  auto x = button(ctx, mk(inner.ent(), 0), box(80.f));
  auto y = button(ctx, mk(inner.ent(), 1), box(80.f));
  auto b = button(ctx, mk(outer.ent(), 2), box(80.f));
  h.layout_only();

  CHECK(ctx.focus_group_members(outer.ent().id) ==
        std::vector<EntityID>({a.ent().id, b.ent().id}));
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({a.ent().id, x.ent().id}));
  ctx.set_focus(a.ent().id);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(b.ent().id));
  tab(ctx);
  CHECK(ctx.has_focus(x.ent().id));
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(y.ent().id));
  tab(ctx);
  CHECK(ctx.has_focus(b.ent().id));
}

TEST(empty_and_single_groups_do_nothing_strange) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto before = button(ctx, mk(h.root(), 0), box());
  auto empty = div(ctx, mk(h.root(), 1),
                   box(200.f, 48.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  div(ctx, mk(empty.ent(), 0), box(60.f));
  auto single = div(ctx, mk(h.root(), 2),
                    box(200.f, 48.f)
                        .with_flex_direction(FlexDirection::Row)
                        .with_focus_group());
  auto only = button(ctx, mk(single.ent(), 0), box());
  auto after = button(ctx, mk(h.root(), 3), box());
  h.layout_only();

  CHECK(ctx.focus_group_members(empty.ent().id).empty());
  CHECK(ctx.build_tab_order() == std::vector<EntityID>(
                                     {before.ent().id, only.ent().id, after.ent().id}));
  ctx.set_focus(only.ent().id);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(only.ent().id));
  tab(ctx);
  CHECK(ctx.has_focus(after.ent().id));
}

TEST(a_segmented_control_in_a_toolbar_keeps_its_arrows) {
  ImmTestHarness h;
  auto &ctx = h.context();
  std::array<std::string_view, 3> labels{"Day", "Week", "Month"};
  size_t selected = 1;
  h.begin_frame();
  auto group = div(ctx, mk(h.root(), 0),
                   box(700.f, 64.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  auto first = button(ctx, mk(group.ent(), 0), box(90.f, 44.f));
  auto seg = segmented_control(ctx, mk(group.ent(), 1), labels, selected,
                               box(300.f, 44.f));
  auto last = button(ctx, mk(group.ent(), 2), box(90.f, 44.f));
  auto after = button(ctx, mk(h.root(), 1), box());
  h.layout_only();

  // One stop for the toolbar, and the segmented control is a member of it
  // rather than three segments loose in the order.
  CHECK(ctx.focus_group_members(group.ent().id) ==
        std::vector<EntityID>({first.ent().id, seg.ent().id, last.ent().id}));
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({first.ent().id, after.ent().id}));

  ctx.set_focus(first.ent().id);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(seg.ent().id));
  // This Right belongs to the segmented control, so it has to still be
  // there when the tray system runs.
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(seg.ent().id));
  CHECK(ctx.last_action == Action::WidgetRight);
  HandleTrayNavigation<Action> nav;
  nav.context = &ctx;
  nav.for_each_with(seg.ent(), seg.ent().get<UIComponent>(),
                    seg.ent().get<HasTray>(), .016f);
  CHECK(seg.ent().get<HasTray>().selection_index == 2);
  tab(ctx);
  CHECK(ctx.has_focus(after.ent().id));
}

TEST(a_slider_in_a_row_keeps_left_and_right) {
  ImmTestHarness h;
  auto &ctx = h.context();
  float value = .5f;
  h.begin_frame();
  auto group = div(ctx, mk(h.root(), 0),
                   box(700.f, 64.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  auto first = button(ctx, mk(group.ent(), 0), box(90.f, 44.f));
  slider(ctx, mk(group.ent(), 1), value, box(240.f, 36.f));
  auto last = button(ctx, mk(group.ent(), 2), box(90.f, 44.f));
  h.layout_only();
  Entity *track = by_name(h, "slider_background");
  CHECK(track != nullptr);
  if (!track)
    return;
  CHECK(ctx.focus_group_members(group.ent().id) ==
        std::vector<EntityID>({first.ent().id, track->id, last.ent().id}));

  ctx.set_focus(first.ent().id);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(track->id));
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(track->id));
  CHECK(ctx.last_action == Action::WidgetRight);
  HandleLeftRight<Action> left_right;
  left_right.context = &ctx;
  left_right.for_each_with(*track, track->get<UIComponent>(),
                           track->get<HasLeftRightListener>(), .016f);
  CHECK(track->get<HasSliderState>().value > .5f);
}

TEST(a_text_field_in_a_column_keeps_its_arrows) {
  ImmTestHarness h;
  auto &ctx = h.context();
  std::string text = "filter";
  EntityID first = -1, after = -1;
  for (int frame = 0; frame < 2; ++frame) {
    h.begin_frame();
    auto group = div(ctx, mk(h.root(), 0),
                     box(320.f, 200.f)
                         .with_flex_direction(FlexDirection::Column)
                         .with_focus_group());
    first = button(ctx, mk(group.ent(), 0), box()).ent().id;
    imm::text_input(ctx, mk(group.ent(), 1), text,
               ComponentConfig{}.with_size({pixels(220), pixels(44)}));
    button(ctx, mk(group.ent(), 2), box());
    after = button(ctx, mk(h.root(), 1), box()).ent().id;
    h.layout_only();
  }
  Entity *field = by_name(h, "text_input_field");
  CHECK(field != nullptr);
  if (!field)
    return;

  ctx.set_focus(first);
  key(ctx, Action::WidgetDown);
  CHECK(ctx.has_focus(field->id));
  key(ctx, Action::WidgetDown);
  CHECK(ctx.has_focus(field->id)); // the field's caret, not the group
  ctx.last_action = Action::None;
  tab(ctx);
  CHECK(ctx.has_focus(after));
}

TEST(config_overrides_carry_the_group_and_inheritance_does_not) {
  ComponentConfig base;
  base.apply_overrides_from(ComponentConfig{}.with_focus_group());
  CHECK(base.is_focus_group());
  // A composite shouldn't hand its own group down to its internals, for the
  // same reason a focus scope isn't inherited.
  CHECK(!ComponentConfig::inherit_from(base).is_focus_group());
}

TEST(initial_focus_lands_on_the_first_stop) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto group = div(ctx, mk(h.root(), 0),
                   box(400.f, 56.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  auto first = button(ctx, mk(group.ent(), 0), box());
  button(ctx, mk(group.ent(), 1), box());
  h.layout_only();

  EntityHelper::registerSingleton<UIContext<Action>>(h.context_entity());
  HandleTabbing<Action> tabbing;
  tabbing.once(.016f);
  EntityHelper::get_default_collection().singletonMap.erase(
      components::get_type_id<UIContext<Action>>());
  CHECK(ctx.has_focus(first.ent().id));
  CHECK(!ctx.has_interacted); // a grab still isn't an interaction

  // And with no initial focus asked for, Tab is what starts it.
  ImmTestHarness h2;
  auto &ctx2 = h2.context();
  ctx2.grab_initial_focus = false;
  const Screen s = build_screen(h2);
  run_tabbing(h2);
  CHECK(ctx2.focus_id == ctx2.ROOT);
  ctx2.focused_ids.clear();
  ctx2.last_action = Action::WidgetNext;
  run_tabbing(h2);
  CHECK(ctx2.has_focus(s.before));
}

TEST(visual_order_reads_rows_and_tree_stays_the_default) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  // Built bottom-right, top-right, bottom-left, top-left, with the top
  // right a few pixels lower than its neighbour.
  auto br = button(ctx, mk(h.root(), 0),
                   box(120.f, 36.f).with_absolute_position(300.f, 120.f));
  auto tr = button(ctx, mk(h.root(), 1),
                   box(120.f, 36.f).with_absolute_position(300.f, 44.f));
  auto bl = button(ctx, mk(h.root(), 2),
                   box(120.f, 36.f).with_absolute_position(60.f, 120.f));
  auto tl = button(ctx, mk(h.root(), 3),
                   box(120.f, 36.f).with_absolute_position(60.f, 40.f));
  h.layout_only();

  CHECK(ctx.tab_order_mode == TabOrderMode::Tree);
  CHECK(ctx.build_tab_order() == std::vector<EntityID>({br.ent().id, tr.ent().id,
                                                        bl.ent().id, tl.ent().id}));
  ctx.tab_order_mode = TabOrderMode::Visual;
  CHECK(ctx.build_tab_order() == std::vector<EntityID>({tl.ent().id, tr.ent().id,
                                                        bl.ent().id, br.ent().id}));
  ctx.set_focus(tl.ent().id);
  tab(ctx);
  CHECK(ctx.has_focus(tr.ent().id));
  tab(ctx);
  CHECK(ctx.has_focus(bl.ent().id));
}

TEST(a_tall_control_does_not_bridge_the_rows_beside_it) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto tall = button(ctx, mk(h.root(), 0),
                     box(90.f, 170.f).with_absolute_position(40.f, 40.f));
  auto a = button(ctx, mk(h.root(), 1),
                  box(110.f, 34.f).with_absolute_position(170.f, 42.f));
  auto b = button(ctx, mk(h.root(), 2),
                  box(110.f, 34.f).with_absolute_position(170.f, 100.f));
  auto c = button(ctx, mk(h.root(), 3),
                  box(110.f, 34.f).with_absolute_position(320.f, 100.f));
  auto d = button(ctx, mk(h.root(), 4),
                  box(110.f, 34.f).with_absolute_position(170.f, 158.f));
  h.layout_only();
  ctx.tab_order_mode = TabOrderMode::Visual;
  // One row spanning the card would put d before c, since they share an x.
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({tall.ent().id, a.ent().id, b.ent().id,
                               c.ent().id, d.ent().id}));
}

TEST(visual_order_believes_transforms_and_the_tree_breaks_ties) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto high = button(ctx, mk(h.root(), 0),
                     box(110.f, 34.f).with_absolute_position(60.f, 40.f));
  // Laid out beside `high`, drawn two rows lower.
  auto panel = div(ctx, mk(h.root(), 1),
                   box(200.f, 60.f)
                       .with_absolute_position(240.f, 40.f)
                       .with_translate(0.f, 130.f));
  auto moved = button(ctx, mk(panel.ent(), 0), box(110.f, 34.f));
  auto middle = button(ctx, mk(h.root(), 2),
                       box(110.f, 34.f).with_absolute_position(60.f, 100.f));
  // Exactly on top of each other: position can't answer, so the tree does.
  auto tie_first = button(ctx, mk(h.root(), 3),
                          box(110.f, 34.f).with_absolute_position(60.f, 250.f));
  auto tie_second = button(ctx, mk(h.root(), 4),
                           box(110.f, 34.f).with_absolute_position(60.f, 250.f));
  h.layout_only();
  ctx.tab_order_mode = TabOrderMode::Visual;
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({high.ent().id, middle.ent().id, moved.ent().id,
                               tie_first.ent().id, tie_second.ent().id}));
}

TEST(visual_order_walks_a_group_the_way_it_looks) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto before = button(ctx, mk(h.root(), 0),
                       box(110.f, 36.f).with_absolute_position(60.f, 30.f));
  auto group = div(ctx, mk(h.root(), 1),
                   box(560.f, 70.f)
                       .with_absolute_position(60.f, 110.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  // Absolute members, built right to left.
  std::vector<EntityID> items(3, -1);
  for (int i = 0; i < 3; ++i)
    items[static_cast<std::size_t>(i)] =
        button(ctx, mk(group.ent(), i),
               box(130.f, 44.f).with_absolute_position(
                   static_cast<float>((2 - i) * 170), 10.f))
            .ent()
            .id;
  auto after = button(ctx, mk(h.root(), 2),
                      box(110.f, 36.f).with_absolute_position(60.f, 240.f));
  h.layout_only();

  ctx.set_focus(before.ent().id);
  tab(ctx);
  CHECK(ctx.has_focus(items[0])); // tree: the one on the right
  ctx.tab_order_mode = TabOrderMode::Visual;
  ctx.reset();
  ctx.set_focus(before.ent().id);
  tab(ctx);
  CHECK(ctx.has_focus(items[2])); // visual: the one on the left
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(items[1]));
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(items[0]));
  tab(ctx);
  CHECK(ctx.has_focus(after.ent().id));
  shift_tab(ctx);
  CHECK(ctx.has_focus(items[0]));
}

TEST(a_tray_is_one_stop_on_its_first_frame_and_stamps_nothing) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto t = tray(ctx, mk(h.root(), 0),
                box(400.f, 60.f).with_flex_direction(FlexDirection::Row));
  std::vector<EntityID> items;
  for (int i = 0; i < 3; ++i)
    items.push_back(button(ctx, mk(t.ent(), i), box()).ent().id);
  auto after = button(ctx, mk(h.root(), 1), box());
  h.layout_only();

  // HandleTrayNavigation hasn't run yet. When it was the system stamping
  // SkipWhenTabbing, this first frame offered all three children.
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({t.ent().id, after.ent().id}));

  HandleTrayNavigation<Action> nav;
  nav.context = &ctx;
  nav.for_each_with(t.ent(), t.ent().get<UIComponent>(), t.ent().get<HasTray>(),
                    .016f);
  CHECK(t.ent().get<HasTray>().navigable_children == items);
  for (EntityID id : items)
    CHECK(UICollectionHolder::getEntityForID(id).asE().is_missing<SkipWhenTabbing>());

  // Nothing persists, so a container that stops being a tray gives its
  // children back to the Tab list their configs asked for.
  t.ent().removeComponentIfExists<HasTray>();
  CHECK(ctx.build_tab_order().size() == 5);
  for (EntityID id : items)
    CHECK(std::find(ctx.build_tab_order().begin(), ctx.build_tab_order().end(),
                    id) != ctx.build_tab_order().end());
}

TEST(public_skip_tabbing_wins_inside_a_tray) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto t = tray(ctx, mk(h.root(), 0),
                box(400.f, 60.f).with_flex_direction(FlexDirection::Row));
  auto a = button(ctx, mk(t.ent(), 0), box());
  auto skipped = button(ctx, mk(t.ent(), 1), box().with_skip_tabbing(true));
  auto c = button(ctx, mk(t.ent(), 2), box());
  h.layout_only();

  ctx.set_focus(t.ent().id);
  HandleTrayNavigation<Action> nav;
  nav.context = &ctx;
  nav.for_each_with(t.ent(), t.ent().get<UIComponent>(), t.ent().get<HasTray>(),
                    .016f);
  CHECK(t.ent().get<HasTray>().navigable_children ==
        std::vector<EntityID>({a.ent().id, c.ent().id}));

  ctx.last_action = Action::WidgetRight;
  nav.for_each_with(t.ent(), t.ent().get<UIComponent>(), t.ent().get<HasTray>(),
                    .016f);
  CHECK(t.ent().get<HasTray>().selection_index == 1);
  ComputeVisualFocusId<Action>{}.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.visual_focus_id == c.ent().id);
  CHECK(ctx.visual_focus_id != skipped.ent().id);
}

TEST(clicking_a_segment_lands_on_the_segmented_control) {
  ImmTestHarness h;
  auto &ctx = h.context();
  std::array<std::string_view, 3> labels{"Day", "Week", "Month"};
  size_t selected = 0;
  h.begin_frame();
  auto before = button(ctx, mk(h.root(), 0), box());
  auto group = div(ctx, mk(h.root(), 1),
                   box(620.f, 64.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group());
  auto first = button(ctx, mk(group.ent(), 0), box(90.f, 44.f));
  auto seg = segmented_control(ctx, mk(group.ent(), 1), labels, selected,
                               box(300.f, 44.f));
  auto after = button(ctx, mk(h.root(), 2), box());
  h.layout_only();
  Entity *segment = by_name(h, "segmented_control_segment_2");
  CHECK(segment != nullptr);
  if (!segment)
    return;

  ctx.set_focus(before.ent().id);
  run_tabbing(h);
  ctx.prev_focus_index = 0;
  const RectangleType rect = segment->get<UIComponent>().rect();
  ctx.mouse.pos = input::MousePosition{rect.x + rect.width * .5f,
                                       rect.y + rect.height * .5f};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.press_moved = false;
  run_clicks(h);
  CHECK(ctx.has_focus(segment->id));
  HandleTrayNavigation<Action> nav;
  nav.context = &ctx;
  nav.for_each_with(seg.ent(), seg.ent().get<UIComponent>(),
                    seg.ent().get<HasTray>(), .016f);
  EndUIContextManager<Action>{}.for_each_with(h.context_entity(), ctx, .016f);
  // The segment itself, not the button that held focus before the click:
  // pointer focus on a tray stop is real focus, while the toolbar
  // remembers the control rather than the segment inside it.
  CHECK(ctx.has_focus(segment->id));
  CHECK(ctx.focus_owner(segment->id) == seg.ent().id);
  CHECK(seg.ent().get<HasTray>().selection_index == 2);
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({before.ent().id, seg.ent().id, after.ent().id}));
  (void)first;
}

TEST(a_gate_hides_a_group_and_tab_escapes_it) {
  ImmTestHarness h;
  auto &ctx = h.context();
  const Screen s = build_screen(h);
  ctx.set_focus(s.items[1]);
  ctx.add_input_gate("modal", [&](EntityID id) { return id == s.after; });
  CHECK(ctx.build_tab_order() == std::vector<EntityID>({s.after}));
  ctx.last_action = Action::WidgetNext;
  run_tabbing(h);
  CHECK(ctx.has_focus(s.after));
  ctx.remove_input_gate("modal");
  CHECK(ctx.build_tab_order().size() == 3);
}

TEST(a_group_can_be_its_own_scope) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  button(ctx, mk(h.root(), 0), box());
  auto group = div(ctx, mk(h.root(), 1),
                   box(400.f, 60.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_focus_group()
                       .with_focus_scope());
  std::vector<EntityID> items;
  for (int i = 0; i < 3; ++i)
    items.push_back(button(ctx, mk(group.ent(), i), box()).ent().id);
  button(ctx, mk(h.root(), 2), box());
  h.layout_only();
  ctx.set_focus(items[0]);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(items[1]));
  tab(ctx);
  CHECK(ctx.has_focus(items[1])); // the only stop its scope has
}


TEST(a_mirrored_row_arrows_the_way_it_looks) {
  UIStylingDefaults::get().set_pseudo_locale(PseudoLocale::RtlWords);
  ImmTestHarness h;
  auto &ctx = h.context();
  const Screen s = build_screen(h);
  UIStylingDefaults::get().set_pseudo_locale(PseudoLocale::None);
  const float first_x =
      UICollectionHolder::getEntityForID(s.items[0]).asE().get<UIComponent>().rect().x;
  const float last_x =
      UICollectionHolder::getEntityForID(s.items[2]).asE().get<UIComponent>().rect().x;
  CHECK(first_x > last_x); // the row really did mirror
  ctx.set_focus(s.items[1]);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(s.items[0]));
  key(ctx, Action::WidgetLeft);
  CHECK(ctx.has_focus(s.items[1]));
}


namespace {

// The scene the PR picture comes from, so the pixels below and the picture
// can't describe different things. Tab goes through the toolbar, Right
// moves to Link, Tab leaves for Share, and Shift+Tab comes back to Link.
struct Shot {
  EntityID ringed;
  RectangleType rect;
};

Shot build_shot(ImmTestHarness &h) {
  auto &ctx = h.context();
  ctx.theme.focus = Color{96, 180, 255, 255};
  h.begin_frame();
  div(ctx, mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
          .with_absolute_position(0.f, 0.f)
          .with_custom_background(Color{17, 21, 30, 255})
          .disable_rounded_corners());
  label(ctx, mk(h.root(), 1), "Focus groups",
        ComponentConfig{}
            .with_size(ComponentSize{pixels(400.f), pixels(44.f)})
            .with_absolute_position(56.f, 72.f)
            .with_font_size(pixels(34.f))
            .with_custom_text_color(Color{238, 242, 250, 255}));
  label(ctx, mk(h.root(), 2),
        "Tab reaches the toolbar once. Arrows move inside it.",
        ComponentConfig{}
            .with_size(ComponentSize{pixels(650.f), pixels(30.f)})
            .with_absolute_position(56.f, 128.f)
            .with_font_size(pixels(19.f))
            .with_custom_text_color(Color{158, 170, 188, 255}));

  const auto plain = [](const char *text, float x) {
    return ComponentConfig{}
        .with_size(ComponentSize{pixels(104.f), pixels(52.f)})
        .with_absolute_position(x, 226.f)
        .with_label(text)
        .with_font_size(pixels(20.f))
        .with_custom_background(Color{38, 46, 62, 255})
        .with_custom_text_color(Color{226, 232, 244, 255})
        .with_border(Color{70, 82, 104, 255}, pixels(1.f));
  };
  auto open = button(ctx, mk(h.root(), 3), plain("Open", 56.f));
  auto toolbar = div(ctx, mk(h.root(), 4),
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(448.f), pixels(84.f)})
                         .with_absolute_position(176.f, 210.f)
                         .with_flex_direction(FlexDirection::Row)
                         .with_focus_group()
                         .with_padding(Padding::all(pixels(14.f)))
                         .with_gap(pixels(10.f))
                         .with_custom_background(Color{25, 31, 44, 255})
                         .with_border(Color{58, 70, 92, 255}, pixels(1.f)));
  std::vector<EntityID> items;
  for (int i = 0; i < 4; ++i) {
    const char *names[] = {"Bold", "Italic", "Code", "Link"};
    items.push_back(
        button(ctx, mk(toolbar.ent(), i),
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(96.f), pixels(52.f)})
                   .with_label(names[i])
                   .with_font_size(pixels(19.f))
                   .with_custom_background(Color{46, 56, 76, 255})
                   .with_custom_text_color(Color{232, 238, 248, 255})
                   .with_border(Color{78, 92, 116, 255}, pixels(1.f)))
            .ent()
            .id);
  }
  auto share = button(ctx, mk(h.root(), 5), plain("Share", 640.f));
  label(ctx, mk(h.root(), 6),
        "Tab, Right three times, Tab to Share, Shift+Tab: Link again.",
        ComponentConfig{}
            .with_size(ComponentSize{pixels(650.f), pixels(30.f)})
            .with_absolute_position(56.f, 350.f)
            .with_font_size(pixels(19.f))
            .with_custom_text_color(Color{158, 170, 188, 255}));
  h.layout_only();

  ctx.set_focus(open.ent().id);
  tab(ctx);
  key(ctx, Action::WidgetRight);
  key(ctx, Action::WidgetRight);
  key(ctx, Action::WidgetRight);
  CHECK(ctx.has_focus(items[3]));
  tab(ctx);
  CHECK(ctx.has_focus(share.ent().id));
  shift_tab(ctx);
  CHECK(ctx.has_focus(items[3]));
  ComputeVisualFocusId<Action>{}.for_each_with(h.context_entity(), ctx, 0.f);
  CHECK(ctx.visual_focus_id == items[3]);
  return {items[3],
          UICollectionHolder::getEntityForID(items[3]).asE().get<UIComponent>().rect()};
}

void check_shot_pixels(bool batched) {
  ImmTestHarness h;
  const Shot shot = build_shot(h);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{17, 21, 30, 255});
  if (batched)
    RenderBatched<Action>{}.for_each_with_derived(h.root(), h.context(), fonts,
                                                  0.f);
  else
    RenderImm<Action>{}.for_each_with_derived(h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();

  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture)
    return;
  // The ring is inset by the theme offset. Look along the top of the
  // remembered button for its blue, and along a neighbour's top for none.
  const auto ring_pixels = [&](float x0, float y) {
    int found = 0;
    for (int x = static_cast<int>(x0) + 10; x < static_cast<int>(x0) + 80; ++x)
      for (int dy = -3; dy <= 3; ++dy) {
        const std::size_t at =
            (static_cast<std::size_t>(static_cast<int>(y) + dy) * capture->width +
             static_cast<std::size_t>(x)) * 4;
        if (capture->pixels[at + 2] > 190 && capture->pixels[at] > 50 &&
            capture->pixels[at] < 150)
          ++found;
      }
    return found;
  };
  CHECK(ring_pixels(shot.rect.x, shot.rect.y + 4.f) > 20);
  CHECK(ring_pixels(shot.rect.x - 104.f, shot.rect.y + 4.f) == 0);

  if (!batched) {
    if (const char *out = std::getenv("AH_FOCUS_GROUP_PNG")) {
      auto png = capture_render_texture_png(graphics::get_render_texture());
      CHECK(png.has_value());
      if (png) {
        std::filesystem::create_directories(
            std::filesystem::path(out).parent_path());
        std::ofstream file(out, std::ios::binary);
        file.write(reinterpret_cast<const char *>(png->bytes.data()),
                   static_cast<std::streamsize>(png->bytes.size()));
      }
    }
  }
}

} // namespace

TEST(the_ring_sits_on_the_remembered_member_in_both_renderers) {
  check_shot_pixels(false);
  check_shot_pixels(true);
}

TEST(a_wrapped_segmented_control_is_one_stop_with_pointer_focus) {
  ImmTestHarness h;
  auto &ctx = h.context();
  std::array<std::string_view, 6> labels{"Space", "Folder", "Status",
                                         "Origin", "Node",  "None"};
  size_t selected = 0;
  h.begin_frame();
  auto before = button(ctx, mk(h.root(), 0), box());
  SegmentedStyle style{.sizing = SegmentedSizing::Hug,
                       .segment_padding = 10.f,
                       .wrap = true,
                       .line_gap = pixels(4.f)};
  style.disabled_segments = {2};
  auto seg = segmented_control(
      ctx, mk(h.root(), 1), labels, selected,
      ComponentConfig{}
          .with_size({pixels(240), pixels(40)})
          .with_font_size(pixels(20.f))
          .with_segmented_style(style)
          .with_debug_name("segmented_control"));
  auto after = button(ctx, mk(h.root(), 2), box());
  h.layout_only();
  CHECK(by_name(h, "segmented_control_line_1") != nullptr);
  std::vector<EntityID> segments;
  for (int i = 0; i < 6; ++i) {
    Entity *e = by_name(h, fmt::format("segmented_control_segment_{}", i).c_str());
    CHECK(e != nullptr);
    if (e)
      segments.push_back(e->id);
  }
  // Segments in line tracks still belong to the tray.
  CHECK(ctx.build_tab_order() ==
        std::vector<EntityID>({before.ent().id, seg.ent().id, after.ent().id}));
  tray_pass(h, seg.ent().id);
  CHECK(seg.ent().get<HasTray>().navigable_children.size() == 5);
  ctx.set_focus(before.ent().id);
  click(h, segments[1]);
  tray_pass(h, seg.ent().id);
  CHECK(ctx.has_focus(segments[1]));
  press(h, Action::WidgetRight);
  tray_pass(h, seg.ent().id);
  // Across the line break, past the disabled segment.
  CHECK(ctx.has_focus(segments[3]));
  press(h, Action::WidgetNext);
  CHECK(ctx.has_focus(after.ent().id));
}

TEST(disabled_focus_eviction_stays_with_its_group_tray_and_scope) {
  {
  ImmTestHarness h;
  auto &ctx = h.context();
  // Group: the next member, not the next stop and not the front.
  Screen s = build_screen(h);
  ctx.prepare_focus_order();
  ctx.set_focus(s.items[1]);
  ctx.focus_order.clear(); // what BeginUIContextManager does every frame
  s = build_screen(h, {0, 1, 2}, -1, 1);
  ctx.prepare_focus_order();
  CHECK(ctx.has_focus(s.items[2]));

  }
  {
  ImmTestHarness h;
  auto &ctx = h.context();
  // A pointer-focused tray stop goes to its tray.
  h.begin_frame();
  auto t = tray(ctx, mk(h.root(), 10),
                box(300.f, 60.f).with_flex_direction(FlexDirection::Row));
  auto item = button(ctx, mk(t.ent(), 0), box());
  button(ctx, mk(t.ent(), 1), box());
  h.layout_only();
  ctx.prepare_focus_order();
  ctx.set_focus(item.ent().id, FocusSource::Pointer);
  item.ent().addComponentIfMissing<IsDisabled>();
  ctx.focus_order.clear();
  ctx.prepare_focus_order();
  CHECK(ctx.has_focus(t.ent().id));

  }
  {
  ImmTestHarness h;
  auto &ctx = h.context();
  // Nothing left in the scope drops focus rather than escaping it.
  h.begin_frame();
  auto outside = button(ctx, mk(h.root(), 20), box());
  auto scope = div(ctx, mk(h.root(), 21), box(300.f, 80.f).with_focus_scope());
  auto inside = button(ctx, mk(scope.ent(), 0), box());
  h.layout_only();
  ctx.prepare_focus_order();
  ctx.set_focus(inside.ent().id);
  inside.ent().addComponentIfMissing<IsDisabled>();
  ctx.focus_order.clear();
  ctx.prepare_focus_order();
  CHECK(ctx.focus_id == ctx.ROOT);
  (void)outside;
  }
}

TEST(focus_forced_onto_a_disabled_control_blurs_instead_of_arming_the_front) {
  ImmTestHarness h;
  auto &ctx = h.context();
  h.begin_frame();
  auto first = button(ctx, mk(h.root(), 30), box());
  auto disabled = button(ctx, mk(h.root(), 31), box().with_disabled(true));
  h.layout_only();
  ctx.prepare_focus_order();
  ctx.set_focus(disabled.ent().id);
  ctx.focus_order.clear();
  ctx.prepare_focus_order();
  CHECK(ctx.focus_id == ctx.FAKE);
  CHECK(!ctx.has_focus(first.ent().id));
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

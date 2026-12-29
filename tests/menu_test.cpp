// menu_test.cpp
// D13: dropdown_menu / context_menu share one anchored list, so flipping,
// separators, disabled items and dismissal behave the same in both.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/menu.h>

#include "menu_driver.h"


#include <cmath>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
std::vector<MenuItem> sample() {
  return {MenuItem{"Open", "Cmd+O", false, false},
          MenuItem{"Save", "Cmd+S", false, false},
          MenuItem::sep(),
          MenuItem{"Quit", "", false, true}};
}

std::vector<MenuItem> marked_sample() {
  return {MenuItem::check("Word wrap", true),
          MenuItem::check("Line numbers", false),
          MenuItem::sep(),
          MenuItem::radio("Light", false),
          MenuItem::radio("Dark", true),
          MenuItem{"Reset view", "", false, false}};
}

std::vector<MenuItem> many_items(int n) {
  std::vector<MenuItem> items;
  for (int i = 0; i < n; i++)
    items.push_back(MenuItem{"Recent file " + std::to_string(i + 1), "",
                             false, false});
  return items;
}

int count_named(const std::string &prefix) {
  int n = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name().rfind(prefix, 0) == 0)
      n++;
  }
  return n;
}
} // namespace

TEST(menu_closed_renders_nothing) {
  ImmTestHarness h;
  bool open = false;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
               open, ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}));
  h.layout_only();
  ui_test::check(h.find("menu_list") == nullptr, "a closed menu builds nothing",
                 __FILE__, __LINE__);
}

TEST(menu_open_renders_items_and_separator) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
               open, ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}));
  h.layout_only();
  ui_test::check(h.find("menu_list") != nullptr, "the list exists", __FILE__,
                 __LINE__);
  ui_test::check(count_named("menu_item_") == 3, "three selectable items",
                 __FILE__, __LINE__);
  ui_test::check(count_named("menu_separator") == 1, "one separator", __FILE__,
                 __LINE__);
  ui_test::check(count_named("menu_shortcut") >= 2, "shortcuts rendered",
                 __FILE__, __LINE__);
}

TEST(context_menu_opens_at_the_point) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{120, 90},
               open, ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}));
  h.layout_only();
  UIComponent *list = h.find("menu_list");
  ui_test::check(list != nullptr, "the list exists", __FILE__, __LINE__);
  if (list) {
    CHECK_APPROX(list->rect().x, 120.f);
    CHECK_APPROX(list->rect().y, 90.f);
  }
}

// The reason the shared engine exists: a menu opened near the bottom must not
// run off screen.
TEST(context_menu_flips_near_the_bottom_edge) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{120, 560},
               open, ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}));
  h.layout_only();
  UIComponent *list = h.find("menu_list");
  ui_test::check(list != nullptr, "the list exists", __FILE__, __LINE__);
  if (list) {
    ui_test::check(list->rect().y < 560.f, "flips above the click point",
                   __FILE__, __LINE__);
    ui_test::check(list->rect().y >= 0.f, "stays on screen", __FILE__,
                   __LINE__);
  }
}

TEST(dropdown_menu_anchors_under_its_trigger) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  dropdown_menu(h.context(), mk(h.root(), 0), "File", sample(), open,
                ComponentConfig{}
                    .with_size(ComponentSize{pixels(180), pixels(28)})
                    .with_absolute_position(60.f, 40.f));
  h.layout_only();
  h.begin_frame();
  dropdown_menu(h.context(), mk(h.root(), 0), "File", sample(), open,
                ComponentConfig{}
                    .with_size(ComponentSize{pixels(180), pixels(28)})
                    .with_absolute_position(60.f, 40.f));
  h.layout_only();

  UIComponent *list = h.find("menu_list");
  ui_test::check(list != nullptr, "the list exists", __FILE__, __LINE__);
  if (list)
    ui_test::check(list->rect().y > 40.f, "opens below the trigger", __FILE__,
                   __LINE__);
}

// The wm showcase case: a menu-bar trigger near the bottom edge. Only the
// downward case was covered before, which is why this went unnoticed.
TEST(dropdown_menu_flips_near_the_bottom) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    dropdown_menu(h.context(), mk(h.root(), 0), "Bottom", sample(), open,
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(150), pixels(32)})
                      .with_absolute_position(24.f, 540.f));
  };
  h.begin_frame(); emit(); h.layout_only();
  h.begin_frame(); emit(); h.layout_only();

  UIComponent *list = h.find("menu_list");
  ui_test::check(list != nullptr, "the list exists", __FILE__, __LINE__);
  if (list) {
    const float y = list->rect().y;
    ui_test::check(y < 540.f, "flips above the trigger", __FILE__, __LINE__);
    ui_test::check(y >= 0.f && y + list->rect().height <= 601.f,
                   "stays on screen", __FILE__, __LINE__);
    if (y >= 540.f)
      fprintf(stderr, "        list y=%.1f h=%.1f\n", y, list->rect().height);
  }
}

// Screenshot bug: every menu sat exactly one trigger-height too low -- the
// bottom-anchored menu drew its last item over its own trigger, and the top
// ones left a 32px gap under theirs.
//
// The list's absolute position is relative to its immediate parent, which is
// the zero-size menu_root, but the screen->local conversion was subtracting
// menu_root's PARENT (the dropdown holder). menu_root flows after the trigger
// inside that holder, so the difference was the trigger's height every time.
//
// "y > trigger" was the old assertion and it passed throughout. Flush is the
// property that actually pins this down.
TEST(dropdown_menu_list_sits_flush_under_the_trigger) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    dropdown_menu(h.context(), mk(h.root(), 0), "File", sample(), open,
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(180), pixels(28)})
                      .with_absolute_position(60.f, 40.f));
  };
  // Two frames: the conversion reads rects laid out by the previous one.
  h.begin_frame(); emit(); h.layout_only();
  h.begin_frame(); emit(); h.layout_only();

  UIComponent *holder = h.find("dropdown_menu");
  UIComponent *list = h.find("menu_list");
  ui_test::check(holder != nullptr && list != nullptr, "both exist", __FILE__,
                 __LINE__);
  if (!holder || !list)
    return;
  const float trigger_bottom = holder->rect().y + holder->rect().height;
  ui_test::check(std::abs(list->rect().y - trigger_bottom) < 0.5f,
                 "the list touches the bottom of the trigger", __FILE__,
                 __LINE__);
  ui_test::check(std::abs(list->rect().x - holder->rect().x) < 0.5f,
                 "the list shares the trigger's left edge", __FILE__, __LINE__);
  if (std::abs(list->rect().y - trigger_bottom) >= 0.5f)
    fprintf(stderr, "        list y=%.1f trigger bottom=%.1f\n", list->rect().y,
            trigger_bottom);
}

// The flipped mirror of the above: the menu's bottom edge lands on the top of
// the trigger, and in particular does NOT overlap it.
TEST(flipped_dropdown_sits_flush_above_the_trigger) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    dropdown_menu(h.context(), mk(h.root(), 0), "Bottom", sample(), open,
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(150), pixels(32)})
                      .with_absolute_position(24.f, 540.f));
  };
  h.begin_frame(); emit(); h.layout_only();
  h.begin_frame(); emit(); h.layout_only();

  UIComponent *holder = h.find("dropdown_menu");
  UIComponent *list = h.find("menu_list");
  ui_test::check(holder != nullptr && list != nullptr, "both exist", __FILE__,
                 __LINE__);
  if (!holder || !list)
    return;
  const float list_bottom = list->rect().y + list->rect().height;
  ui_test::check(list_bottom <= holder->rect().y + 0.5f,
                 "the list does not overlap its own trigger", __FILE__,
                 __LINE__);
  if (list_bottom > holder->rect().y + 0.5f)
    fprintf(stderr, "        list bottom=%.1f trigger top=%.1f\n", list_bottom,
            holder->rect().y);
}

// Screenshot bug: the item label defaults to centre alignment across the full
// row, so with a shortcut sitting in the right-hand gutter the two run
// together -- "New" and "Cmd+N" rendered as "NewCmd+N". The label has to be
// left-aligned so it starts at the row's left edge and leaves the gutter free.
//
// Asserting on the drawn text positions rather than on the component rects,
// because the rects were already correct when this shipped broken: the item
// spans the whole row by design and it is only the *text* inside it that moved.
TEST(menu_label_starts_at_the_left_edge) {
  ImmTestHarness h;
  bool open = true;
  std::vector<MenuItem> items{MenuItem{"Open", "Cmd+O", false, false}};
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), items, Vector2Type{40, 40}, open,
               ComponentConfig{}.with_size(
                   ComponentSize{pixels(200), pixels(28)}));
  h.render();

  UIComponent *item = h.find("menu_item_0");
  ui_test::check(item != nullptr, "the item exists", __FILE__, __LINE__);
  if (!item)
    return;

  float label_x = -1.f, shortcut_x = -1.f;
  for (const auto &c : h.drawn("text")) {
    if (c.text == "Open")
      label_x = c.rect.x;
    if (c.text == "Cmd+O")
      shortcut_x = c.rect.x;
  }
  ui_test::check(label_x >= 0.f, "the label was drawn", __FILE__, __LINE__);
  ui_test::check(shortcut_x >= 0.f, "the shortcut was drawn", __FILE__,
                 __LINE__);
  if (label_x < 0.f || shortcut_x < 0.f)
    return;

  // Centred in a 200px row, "Open" would land near x+80. Left-aligned it sits
  // within the text margin of the edge, so a quarter of the width is a wide
  // margin that still separates the two cases cleanly.
  const float left_limit = item->rect().x + item->rect().width * 0.25f;
  ui_test::check(label_x < left_limit, "the label is left-aligned", __FILE__,
                 __LINE__);
  ui_test::check(label_x < shortcut_x, "the label starts before the shortcut",
                 __FILE__, __LINE__);
  ui_test::check(label_x > item->rect().x + 1.f,
                 "the label is not flush against the row edge", __FILE__,
                 __LINE__);
  if (label_x >= left_limit)
    fprintf(stderr, "        label x=%.1f limit=%.1f shortcut x=%.1f\n",
            label_x, left_limit, shortcut_x);
}

namespace {
// Width of the shortcut gutter for a menu whose only item has this shortcut.
// Each harness clears the UI collection on construction, so these do not see
// each other's entities as long as they are built one at a time.
float gutter_width_for(const std::string &shortcut) {
  ImmTestHarness h;
  bool open = true;
  std::vector<MenuItem> items{MenuItem{"Open", shortcut, false, false}};
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), items, Vector2Type{40, 40}, open,
               ComponentConfig{}.with_size(
                   ComponentSize{pixels(200), pixels(28)}));
  h.layout_only();
  UIComponent *sc = h.find("menu_shortcut");
  return sc ? sc->rect().width : -1.f;
}
} // namespace

// The other half of the same screenshot: the gutter was a fixed fraction of the
// menu width, so a long shortcut overflowed it and drew over the next column.
// It has to scale with the content it holds.
TEST(menu_gutter_grows_with_the_longest_shortcut) {
  const float narrow = gutter_width_for("Cmd+S");
  const float wide = gutter_width_for("Shift+Cmd+Z");
  ui_test::check(narrow > 0.f && wide > 0.f, "both gutters were built",
                 __FILE__, __LINE__);
  ui_test::check(wide > narrow, "a longer shortcut gets a wider gutter",
                 __FILE__, __LINE__);
  // Half the menu is the ceiling -- past that the label has nowhere to go, and
  // truncating the shortcut is the better failure.
  ui_test::check(wide <= 100.f, "the gutter never takes more than half",
                 __FILE__, __LINE__);
  if (wide <= narrow)
    fprintf(stderr, "        narrow=%.1f wide=%.1f\n", narrow, wide);
}

// The shortcut is right-aligned, so its box's right edge is where the last
// glyph lands. Running that box out to the panel edge left the final character
// clipped in half -- "Cmd+C" rendered as "Cmd+" and a sliver.
TEST(menu_shortcut_is_held_off_the_panel_edge) {
  ImmTestHarness h;
  bool open = true;
  std::vector<MenuItem> items{MenuItem{"Copy path", "Cmd+C", false, false}};
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), items, Vector2Type{40, 40}, open,
               ComponentConfig{}.with_size(
                   ComponentSize{pixels(200), pixels(28)}));
  h.layout_only();

  UIComponent *list = h.find("menu_list");
  UIComponent *sc = h.find("menu_shortcut");
  ui_test::check(list != nullptr && sc != nullptr, "menu and shortcut exist",
                 __FILE__, __LINE__);
  if (!list || !sc)
    return;

  const float panel_right = list->rect().x + list->rect().width;
  const float shortcut_right = sc->rect().x + sc->rect().width;
  ui_test::check(shortcut_right < panel_right,
                 "the shortcut stops before the panel edge", __FILE__,
                 __LINE__);
  // And still inside it -- an inset big enough to push the box out the far
  // side would be its own bug.
  ui_test::check(sc->rect().x > list->rect().x,
                 "the shortcut stays within the panel", __FILE__, __LINE__);
  auto sc_entity = UICollectionHolder::getEntityForID(sc->id);
  ui_test::check(sc_entity.valid() && !sc_entity->get<HasLabel>().is_disabled,
                 "shortcut text is not rendered as disabled", __FILE__,
                 __LINE__);
  if (shortcut_right >= panel_right)
    fprintf(stderr, "        shortcut_right=%.1f panel_right=%.1f\n",
            shortcut_right, panel_right);
}

namespace {
// True when the named element carries rounded corners.
bool has_rounding(const std::string &name) {
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e->has<HasRoundedCorners>();
  }
  return false;
}
} // namespace

// The theme rounds all four corners by default, so every part of a menu
// inherited it: rounded rows notched into each other, and the rounded panel
// showed through the last row wherever that row was disabled -- disabled
// backgrounds are translucent (Theme::disabled_variant scales alpha), so the
// panel's curved corner was visible straight through it.
//
// Nothing inside a menu should round. with_roundness(0) is NOT enough: it is
// only read when rounded_corners is also set, so the theme's corners survive
// and the element stays rounded.
TEST(menu_rows_take_padding_colour_and_hover_from_the_config) {
  ImmTestHarness h;
  bool open = true;
  const Color hover{10, 200, 30, 255};
  std::vector<MenuItem> items{MenuItem{"Open", "Cmd+O", false, false}};
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), items, Vector2Type{40, 40}, open,
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(200), pixels(28)})
                   .with_padding(Padding::all(pixels(10)))
                   .with_background(Theme::Usage::Secondary)
                   .with_custom_hover_bg(hover));
  h.render();

  UIComponent *item = h.find("menu_item_0");
  UIComponent *sc = h.find("menu_shortcut");
  ui_test::check(item && sc, "row and shortcut exist", __FILE__, __LINE__);
  if (!item || !sc)
    return;
  auto row = UICollectionHolder::getEntityForID(item->id);
  const Color want = h.context().theme.from_usage(Theme::Usage::Secondary);
  const Color got = row->get<HasColor>().color();
  ui_test::check(got.r == want.r && got.g == want.g && got.b == want.b,
                 "the row takes the menu's theme usage", __FILE__, __LINE__);
  const Color got_hover = row->get<HasColor>().hover_bg();
  ui_test::check(got_hover.g == hover.g && got_hover.r == hover.r,
                 "the row takes the menu's hover colour", __FILE__, __LINE__);

  float label_x = -1.f;
  for (const auto &c : h.drawn("text"))
    if (c.text == "Open")
      label_x = c.rect.x;
  ui_test::check(std::fabs(label_x - item->rect().x - 10.f) < 1.f,
                 "the label sits one row pad in from the edge", __FILE__,
                 __LINE__);
  ui_test::check(std::fabs(sc->rect().y - item->rect().y) < 1.f,
                 "the shortcut still lines up with a padded row", __FILE__,
                 __LINE__);
}

namespace {
void menu_press_at(UIContext<ui_test::TestInputAction> &ctx, float x, float y) {
  ctx.mouse.pos = input::MousePosition{x, y};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.press_moved = false;
  ctx.set_hot(ctx.ROOT);
  ctx.set_active(ctx.ROOT);
}

void menu_run_clicks(ImmTestHarness &h) {
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &h.context();
  resolver.resolve();

  HandleClicks<ui_test::TestInputAction> sys;
  sys.context = &h.context();
  for (const auto &e : UICollectionHolder::get().collection.get_entities()) {
    if (!e || !e->has<UIComponent>() || !e->has<HasClickListener>())
      continue;
    sys.for_each_with(*e, e->get<UIComponent>(), e->get<HasClickListener>(),
                      0.f);
  }
}
}
TEST(disabled_menu_row_blocks_the_click_and_the_menu_stays_open) {
  ImmTestHarness h;
  bool open = true;
  std::vector<MenuItem> items{MenuItem{"Open", "Cmd+O", false, false},
                              MenuItem{"Quit", "", false, true}};
  auto emit = [&]() {
    return context_menu(h.context(), mk(h.root(), 1), items,
                        Vector2Type{100, 100}, open,
                        ComponentConfig{}.with_size(
                            ComponentSize{pixels(180), pixels(28)}));
  };
  h.begin_frame();
  auto under = button(
      h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(180), pixels(28)})
          .with_absolute_position(100.f, 128.f)
          .with_label("Under"));
  int under_fired = 0;
  under.ent().get<HasClickListener>().cb = [&](Entity &) { ++under_fired; };
  emit();
  h.layout_only();
  ui_test::check(open, "the menu is open", __FILE__, __LINE__);
  UIComponent *disabled_row = h.find("menu_item_1");
  ui_test::check(disabled_row != nullptr, "the disabled row exists", __FILE__,
                 __LINE__);
  if (!disabled_row)
    return;

  menu_press_at(h.context(), 190.f, 142.f);
  menu_run_clicks(h);
  ui_test::check(h.context().hot_id == disabled_row->id &&
                     h.context().active_id == disabled_row->id,
                 "the disabled row owns the press", __FILE__, __LINE__);
  ui_test::check(under_fired == 0,
                 "the control beneath the disabled row does not fire",
                 __FILE__, __LINE__);

  h.begin_frame();
  int chosen = emit();
  h.layout_only();
  ui_test::check(chosen == NO_MENU_SELECTION,
                 "a press on a disabled row chooses nothing", __FILE__,
                 __LINE__);
  ui_test::check(open, "the menu stays open", __FILE__, __LINE__);
}

TEST(enabled_menu_row_still_chooses_on_press) {
  ImmTestHarness h;
  bool open = true;
  std::vector<MenuItem> items{MenuItem{"Open", "Cmd+O", false, false},
                              MenuItem{"Quit", "", false, true}};
  auto emit = [&]() {
    return context_menu(h.context(), mk(h.root(), 0), items,
                        Vector2Type{100, 100}, open,
                        ComponentConfig{}.with_size(
                            ComponentSize{pixels(180), pixels(28)}));
  };
  h.begin_frame();
  emit();
  h.layout_only();

  menu_press_at(h.context(), 190.f, 114.f);
  menu_run_clicks(h);

  h.begin_frame();
  int chosen = emit();
  h.layout_only();
  ui_test::check(chosen == 0, "the enabled row is chosen", __FILE__, __LINE__);
  ui_test::check(!open, "the menu closes", __FILE__, __LINE__);
}

TEST(menu_rows_take_the_config_text_colour) {
  ImmTestHarness h;
  bool open = true;
  std::vector<MenuItem> items{MenuItem{"Open", "Cmd+O", false, false}};
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), items, Vector2Type{40, 40}, open,
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(200), pixels(28)})
                   .with_text_color(Theme::Usage::Accent));
  h.layout_only();

  const Color want = h.context().theme.from_usage(Theme::Usage::Accent);
  UIComponent *item = h.find("menu_item_0");
  UIComponent *sc = h.find("menu_shortcut");
  ui_test::check(item && sc, "row and shortcut exist", __FILE__, __LINE__);
  if (!item || !sc)
    return;
  auto colour_of = [&](UIComponent *c) {
    auto e = UICollectionHolder::getEntityForID(c->id);
    auto colour = e->get<HasLabel>().explicit_text_color;
    return colour.has_value() && colour->r == want.r && colour->g == want.g &&
           colour->b == want.b;
  };
  ui_test::check(colour_of(item),
                 "the row label takes the menu's text colour", __FILE__,
                 __LINE__);
  ui_test::check(colour_of(sc),
                 "the shortcut takes the menu's text colour", __FILE__,
                 __LINE__);
}

TEST(menu_parts_have_no_rounded_corners) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    dropdown_menu(h.context(), mk(h.root(), 0), "File", sample(), open,
                  ComponentConfig{}
                      .with_size(ComponentSize{pixels(180), pixels(28)})
                      .with_absolute_position(60.f, 40.f));
  };
  h.begin_frame(); emit(); h.layout_only();
  h.begin_frame(); emit(); h.layout_only();

  for (const char *name : {"menu_list", "menu_item_0", "menu_separator",
                           "dropdown_menu_trigger"}) {
    ui_test::check(!has_rounding(name),
                   (std::string(name) + " has square corners").c_str(),
                   __FILE__, __LINE__);
  }
}

// Click-outside dismissal. detail::menu_lost_focus was written for this and
// then never called, so an open menu stayed open forever -- opening all four
// menus in the wm showcase left all four on screen at once.
//
// Same mechanism dropdown already uses: focus moves to the list when it opens,
// and anything that takes focus away closes it. was_open_last_frame is what
// stops the opening click from counting as an outside click, since on that
// first frame focus has not reached the list yet.
TEST(menu_stays_open_while_it_holds_focus) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
                 open, ComponentConfig{}.with_size(
                           ComponentSize{pixels(180), pixels(28)}));
  };
  h.begin_frame(); emit(); h.layout_only();
  ui_test::check(open, "still open on the frame it opened", __FILE__, __LINE__);

  h.begin_frame(); emit(); h.layout_only();
  ui_test::check(open, "still open while it holds focus", __FILE__, __LINE__);
}

TEST(menu_closes_when_focus_moves_away) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
                 open, ComponentConfig{}.with_size(
                           ComponentSize{pixels(180), pixels(28)}));
  };
  h.begin_frame(); emit(); h.layout_only();
  h.begin_frame(); emit(); h.layout_only();
  ui_test::check(open, "open before the outside click", __FILE__, __LINE__);

  // What a click on something else does: focus lands on that other thing.
  h.context().set_focus(h.root().id);
  h.begin_frame(); emit(); h.layout_only();
  ui_test::check(!open, "an outside click closes it", __FILE__, __LINE__);
}

// Consequence of focus-based dismissal worth stating outright: only one menu
// can hold focus, so opening a second closes the first. That is what a menu
// bar should do, but it also means "several menus open at once" is not a
// reachable state -- a screenshot that shows one is capturing a frame that
// never survives.
TEST(opening_a_second_menu_closes_the_first) {
  ImmTestHarness h;
  bool first = true, second = true;
  auto emit = [&] {
    context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{50, 50},
                 first, ComponentConfig{}.with_size(
                            ComponentSize{pixels(180), pixels(28)}));
    context_menu(h.context(), mk(h.root(), 1), sample(), Vector2Type{300, 50},
                 second, ComponentConfig{}.with_size(
                             ComponentSize{pixels(180), pixels(28)}));
  };
  h.begin_frame(); emit(); h.layout_only();
  ui_test::check(first && second, "both open on the first frame", __FILE__,
                 __LINE__);

  h.begin_frame(); emit(); h.layout_only();
  ui_test::check(!first, "the first menu gave up focus and closed", __FILE__,
                 __LINE__);
  ui_test::check(second, "the menu holding focus stays open", __FILE__,
                 __LINE__);
}

// popover: the third D13 widget. Same anchoring and dismissal as a menu, but
// the caller draws the contents, so it needs one thing a menu does not --
// clicking a control INSIDE it must not dismiss it. A menu closes when an item
// takes focus because choosing an item is the point; a popover holding a text
// input or a slider would be unusable under that rule.
TEST(popover_closed_builds_nothing) {
  ImmTestHarness h;
  bool open = false;
  h.begin_frame();
  auto pop = popover(h.context(), mk(h.root(), 0),
                     RectangleType{100, 100, 120, 30}, open,
                     overlay::Placement::Below,
                     ComponentConfig{}.with_size(
                         ComponentSize{pixels(200), pixels(120)}));
  h.layout_only();
  ui_test::check(!pop, "a closed popover is falsy", __FILE__, __LINE__);
  ui_test::check(h.find("popover_panel") == nullptr, "and builds no panel",
                 __FILE__, __LINE__);
}

TEST(popover_closed_creates_no_menu_state) {
  ImmTestHarness h;
  bool open = false;
  h.begin_frame();
  auto pop = popover(h.context(), mk(h.root(), 0),
                     RectangleType{100, 100, 120, 30}, open,
                     overlay::Placement::Below,
                     ComponentConfig{}.with_size(
                         ComponentSize{pixels(200), pixels(120)}));
  h.layout_only();
  CHECK(!pop);
  auto holder = UICollectionHolder::getEntityForID(pop.ent().id);
  CHECK(holder.valid());
  if (holder.valid())
    CHECK(!holder.asE().has<HasMenuState>());
}

TEST(popover_keeps_caller_debug_name) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  popover(h.context(), mk(h.root(), 0), RectangleType{100, 100, 120, 30}, open,
          overlay::Placement::Below,
          ComponentConfig{}
              .with_debug_name("model_popover")
              .with_size(ComponentSize{pixels(200), pixels(120)}));
  h.layout_only();
  CHECK(h.find("model_popover") != nullptr);
  CHECK(h.find("popover_panel") == nullptr);
}

TEST(popover_delivers_pending_click_before_focus_loss_dismissal) {
  ImmTestHarness h;
  bool open = true;
  bool clicked = false;
  int body_runs = 0;
  auto emit = [&] {
    auto pop = popover(h.context(), mk(h.root(), 0),
                       RectangleType{100, 100, 120, 30}, open,
                       overlay::Placement::Below,
                       ComponentConfig{}.with_size(
                           ComponentSize{pixels(200), pixels(120)}));
    if (pop) {
      body_runs++;
      clicked = static_cast<bool>(
          button(h.context(), mk(pop.ent(), 0),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(80), pixels(24)})
                     .with_label("Apply")
                     .with_debug_name("popover_button")));
    }
  };
  h.begin_frame(); emit(); h.layout_only();
  h.begin_frame(); emit(); h.layout_only();
  auto *btn = h.find("popover_button");
  CHECK(btn != nullptr);
  if (!btn) return;
  auto btn_entity = UICollectionHolder::getEntityForID(btn->id);
  btn_entity->get<HasClickListener>().down = true;
  h.context().set_focus(h.root().id);
  clicked = false;
  h.begin_frame(); emit(); h.layout_only();
  CHECK(clicked);
  CHECK(!open);
  const int runs_after_dismissal = body_runs;
  clicked = false;
  h.begin_frame(); emit(); h.layout_only();
  CHECK(!clicked);
  CHECK(body_runs == runs_after_dismissal);
}

TEST(popover_lifecycle_close_during_enter_anchor_gone_and_reopen) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    return popover(h.context(), mk(h.root(), 0),
                   RectangleType{100, 100, 120, 30}, open,
                   overlay::Placement::Below,
                   ComponentConfig{}.with_size(
                       ComponentSize{pixels(200), pixels(120)}));
  };
  h.begin_frame(); CHECK(emit()); h.layout_only();
  open = false;
  h.begin_frame(); CHECK(!emit()); h.layout_only();
  open = true;
  h.begin_frame(); CHECK(emit()); h.layout_only();
  h.begin_frame(); CHECK(emit()); h.layout_only();
  CHECK(open);
  h.begin_frame(); h.layout_only();
  open = false;
  h.begin_frame(); CHECK(!emit()); h.layout_only();
  open = true;
  h.begin_frame(); CHECK(emit()); h.layout_only();
  h.begin_frame(); CHECK(emit()); h.layout_only();
  CHECK(open);
}

TEST(popover_anchors_and_flips_like_a_menu) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&](float anchor_y) {
    return popover(h.context(), mk(h.root(), 0),
                   RectangleType{100, anchor_y, 120, 30}, open,
                   overlay::Placement::Below,
                   ComponentConfig{}.with_size(
                       ComponentSize{pixels(200), pixels(120)}));
  };
  h.begin_frame(); emit(100.f); h.layout_only();
  UIComponent *panel = h.find("popover_panel");
  ui_test::check(panel != nullptr, "the panel exists", __FILE__, __LINE__);
  if (panel) {
    CHECK_APPROX(panel->rect().x, 100.f);
    CHECK_APPROX(panel->rect().y, 130.f);
  }

  // Near the bottom it flips above, same overlay::place as the menus.
  ImmTestHarness h2;
  bool open2 = true;
  h2.begin_frame();
  popover(h2.context(), mk(h2.root(), 0), RectangleType{100, 550, 120, 30},
          open2, overlay::Placement::Below,
          ComponentConfig{}.with_size(ComponentSize{pixels(200), pixels(120)}));
  h2.layout_only();
  UIComponent *flipped = h2.find("popover_panel");
  ui_test::check(flipped != nullptr, "the flipped panel exists", __FILE__,
                 __LINE__);
  if (flipped)
    ui_test::check(flipped->rect().y + 120.f <= 550.f + 0.5f,
                   "flips above the anchor", __FILE__, __LINE__);
}

TEST(popover_nested_first_frame_anchors_to_screen) {
  ImmTestHarness h;
  bool open = false;
  auto emit = [&] {
    auto parent = div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(300), pixels(200)})
                          .with_absolute_position(100.f, 100.f)
                          .with_debug_name("nested_parent"));
    popover(h.context(), mk(parent.ent(), 0), RectangleType{120, 120, 100, 30},
            open, overlay::Placement::Below,
            ComponentConfig{}.with_size(
                ComponentSize{pixels(200), pixels(120)}));
  };
  // The running-screen case: the popover sits closed inside its offset
  // parent for frames, then opens. Its holder must already have a laid
  // out rect by then, or the panel lands a parent-offset away for one
  // frame and snaps back on the next.
  h.begin_frame(); emit(); h.layout_only();
  open = true;
  h.begin_frame(); emit(); h.layout_only();
  UIComponent *panel = h.find("popover_panel");
  ui_test::check(panel != nullptr, "the nested panel exists", __FILE__,
                 __LINE__);
  if (panel) {
    CHECK_APPROX(panel->rect().x, 120.f);
    CHECK_APPROX(panel->rect().y, 150.f);
  }
}

TEST(popover_hosts_caller_drawn_content) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  auto pop = popover(h.context(), mk(h.root(), 0),
                     RectangleType{100, 100, 120, 30}, open,
                     overlay::Placement::Below,
                     ComponentConfig{}.with_size(
                         ComponentSize{pixels(200), pixels(120)}));
  ui_test::check(!!pop, "an open popover is truthy", __FILE__, __LINE__);
  if (pop)
    button(h.context(), mk(pop.ent(), 0),
           ComponentConfig{}
               .with_size(ComponentSize{pixels(80), pixels(24)})
               .with_label("Apply")
               .with_debug_name("popover_button"));
  h.layout_only();

  UIComponent *panel = h.find("popover_panel");
  UIComponent *btn = h.find("popover_button");
  ui_test::check(panel != nullptr && btn != nullptr, "both exist", __FILE__,
                 __LINE__);
  if (panel && btn) {
    // The child is laid out inside the panel, which is what makes the panel
    // usable as a container rather than just a positioned rectangle.
    ui_test::check(btn->rect().x >= panel->rect().x &&
                       btn->rect().y >= panel->rect().y,
                   "content is laid out inside the panel", __FILE__, __LINE__);
  }
}

// The behaviour that separates popover from menu_list.
TEST(popover_survives_focus_on_its_own_content) {
  ImmTestHarness h;
  bool open = true;
  EntityID child_id = -1;
  auto emit = [&] {
    auto pop = popover(h.context(), mk(h.root(), 0),
                       RectangleType{100, 100, 120, 30}, open,
                       overlay::Placement::Below,
                       ComponentConfig{}.with_size(
                           ComponentSize{pixels(200), pixels(120)}));
    if (pop) {
      auto b = button(h.context(), mk(pop.ent(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(80), pixels(24)})
                          .with_label("Apply")
                          .with_debug_name("popover_button"));
      child_id = b.ent().id;
    }
  };
  h.begin_frame(); emit(); h.layout_only();
  h.begin_frame(); emit(); h.layout_only();
  ui_test::check(open, "open while it holds focus", __FILE__, __LINE__);

  // Clicking a control inside the popover puts focus on that control. A menu
  // would close here; a popover must not.
  h.context().set_focus(child_id);
  h.begin_frame(); emit(); h.layout_only();
  ui_test::check(open, "focus on its own content does not dismiss it", __FILE__,
                 __LINE__);

  // Focus genuinely elsewhere still dismisses.
  h.context().set_focus(h.root().id);
  h.begin_frame(); emit(); h.layout_only();
  ui_test::check(!open, "focus outside dismisses it", __FILE__, __LINE__);
}


TEST(escape_closes_menu_and_restores_its_trigger) {
  ImmTestHarness h;
  auto trigger = button(h.context(), mk(h.root(), 9), ComponentConfig{}.with_label("Open"));
  h.context().set_focus(trigger.ent().id);
  bool open = true;
  auto emit = [&] {
    context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
                 open, ComponentConfig{}.with_size({pixels(180), pixels(28)}));
  };
  emit(); h.layout_only();
  h.context().last_action = ui_test::TestInputAction::MenuBack;
  h.begin_frame(); emit();
  CHECK(!open);
  CHECK(h.context().focus_id == trigger.ent().id);
  CHECK(!h.context().pressed(ui_test::TestInputAction::MenuBack));
}

TEST(clicking_blank_space_dismisses_popover_without_focus_transfer) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    popover(h.context(), mk(h.root(), 0), {100, 100, 100, 30}, open,
            overlay::Placement::Below,
            ComponentConfig{}.with_size({pixels(180), pixels(100)}));
  };
  emit(); h.layout_only();
  h.context().mouse.pos = {700, 500};
  h.context().mouse.just_pressed = true;
  h.begin_frame(); emit();
  CHECK(!open);
}

TEST(dropdown_closes_on_blank_space_press) {
  ImmTestHarness h;
  std::vector<std::string> options{"First", "Second"};
  size_t selected = 0;
  auto emit = [&] { return dropdown(h.context(), mk(h.root(), 0), options, selected,
      ComponentConfig{}.with_size({pixels(200), pixels(40)})); };
  auto holder = emit();
  holder.ent().get<HasDropdownState>().on = true;
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(holder.ent().get<HasDropdownState>().on);
  h.begin_frame();
  h.context().mouse.pos = {1000.f, 700.f};
  h.context().mouse.just_pressed = true;
  emit();
  CHECK(!holder.ent().get<HasDropdownState>().on);
  CHECK(selected == 0);
}

TEST(dropdown_trigger_fills_resolved_percentage_width) {
  for (const bool labeled : {false, true}) {
    ImmTestHarness h;
    std::vector<std::string> options{"First", "Second"};
    size_t selected = 0;
    auto holder = dropdown(h.context(), mk(h.root(), 0), options, selected,
        ComponentConfig{}.with_size({percent(.8f), pixels(40)})
            .with_label(labeled ? "Label" : ""));
    h.layout_only();
    float width = 0;
    for (auto id : holder.cmp().children) {
      auto child = UICollectionHolder::getEntityForID(id);
      width += child->get<UIComponent>().rect().width;
    }
    CHECK_APPROX(width, holder.cmp().rect().width);
  }
}

// Stale caller indices clamp at entry instead of reading past the shrunken set.
TEST(dropdown_clamps_a_stale_selection_when_options_shrink) {
  ImmTestHarness h;
  std::vector<std::string> options{"First", "Second", "Third"};
  size_t selected = 2;
  auto emit = [&] {
    return dropdown(h.context(), mk(h.root(), 0), options, selected,
                    ComponentConfig{}.with_size({pixels(200), pixels(40)}));
  };
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(selected == 2);

  options = {"Only"};
  h.begin_frame();
  auto result = emit();
  h.layout_only();
  CHECK(selected == 0);
  CHECK(result.as<int>() == 0);
}

TEST(navigation_bar_clamps_a_stale_selection_when_options_shrink) {
  ImmTestHarness h;
  std::vector<std::string> options{"First", "Second", "Third"};
  size_t selected = 2;
  auto emit = [&] {
    return navigation_bar(h.context(), mk(h.root(), 0), options, selected,
                          ComponentConfig{}.with_size(
                              ComponentSize{pixels(400), pixels(48)}));
  };
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(selected == 2);

  options = {"Only"};
  h.begin_frame();
  auto result = emit();
  h.layout_only();
  CHECK(selected == 0);
  CHECK(result.as<int>() == 0);
}

// Growth must unstick the clamp: retained options start at the first build's count.
TEST(navigation_bar_accepts_a_selection_when_options_grow) {
  ImmTestHarness h;
  std::vector<std::string> options{"Only"};
  size_t selected = 0;
  auto emit = [&] {
    return navigation_bar(h.context(), mk(h.root(), 0), options, selected,
                          ComponentConfig{}.with_size(
                              ComponentSize{pixels(400), pixels(48)}));
  };
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(selected == 0);

  options = {"First", "Second", "Third"};
  selected = 2;
  h.begin_frame();
  auto result = emit();
  h.layout_only();
  CHECK(selected == 2);
  CHECK(result.as<int>() == 2);
}

TEST(radio_group_clamps_a_stale_selection_when_labels_shrink) {
  ImmTestHarness h;
  const std::array<std::string_view, 3> labels{"A", "B", "C"};
  size_t selected = 2;
  h.begin_frame();
  radio_group(h.context(), mk(h.root(), 0), labels, selected,
              ComponentConfig{}.with_size(
                  ComponentSize{pixels(300), pixels(120)}));
  h.layout_only();
  CHECK(selected == 2);

  const std::array<std::string_view, 1> one{"A"};
  h.begin_frame();
  auto result = radio_group(h.context(), mk(h.root(), 0), one, selected,
                            ComponentConfig{}.with_size(
                                ComponentSize{pixels(300), pixels(120)}));
  h.layout_only();
  CHECK(selected == 0);
  CHECK(result.as<int>() == 0);
}

TEST(menu_delivers_pending_selection_before_focus_loss_dismissal) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    return context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
        open, ComponentConfig{}.with_size({pixels(180), pixels(28)}));
  };
  emit(); h.layout_only();
  auto *item = h.find("menu_item_0");
  CHECK(item != nullptr);
  if (!item) return;
  auto entity = UICollectionHolder::getEntityForID(item->id);
  entity->get<HasClickListener>().down = true;
  h.context().set_focus(h.root().id);
  h.begin_frame();
  CHECK(emit() == 0);
  CHECK(!open);
  h.layout_only();
}

TEST(menu_marks_render_for_checked_items_only) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), marked_sample(),
               Vector2Type{100, 100}, open,
               ComponentConfig{}.with_size(
                   ComponentSize{pixels(220), pixels(28)}));
  h.layout_only();
  ui_test::check(count_named("menu_item_") == 5, "five selectable items",
                 __FILE__, __LINE__);
  ui_test::check(count_named("menu_mark_") == 2,
                 "one mark per checked item, none for unchecked or plain",
                 __FILE__, __LINE__);

  auto *row = h.find("menu_item_0");
  auto *mark = h.find("menu_mark_0");
  ui_test::check(row != nullptr && mark != nullptr, "row and mark exist",
                 __FILE__, __LINE__);
  if (row && mark) {
    const auto rr = row->rect();
    const auto mr = mark->rect();
    const bool inside =
        mr.x >= rr.x - 0.5f && mr.x + mr.width <= rr.x + rr.width + 0.5f;
    const bool centred = std::abs((mr.y + mr.height * 0.5f) -
                                  (rr.y + rr.height * 0.5f)) < 1.f;
    ui_test::check(inside, "the mark sits inside its row", __FILE__, __LINE__);
    ui_test::check(centred, "the mark is centred on its row", __FILE__,
                   __LINE__);
    if (!inside || !centred)
      fprintf(stderr, "        mark x=%.1f y=%.1f w=%.1f h=%.1f row x=%.1f y=%.1f w=%.1f h=%.1f\n",
              mr.x, mr.y, mr.width, mr.height, rr.x, rr.y, rr.width, rr.height);
  }
}

TEST(menu_mark_column_insets_every_label) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), marked_sample(),
               Vector2Type{100, 100}, open,
               ComponentConfig{}.with_size(
                   ComponentSize{pixels(220), pixels(28)}));
  h.layout_only();
  for (const char *name : {"menu_item_0", "menu_item_5"}) {
    auto *row = h.find(name);
    ui_test::check(row != nullptr, "the row exists", __FILE__, __LINE__);
    if (!row)
      continue;
    auto entity = UICollectionHolder::getEntityForID(row->id);
    const auto &inset = entity->get<HasLabel>().text_inset;
    ui_test::check(inset.has_value() && inset->x >= 27.5f,
                   "labels leave room for the mark column", __FILE__,
                   __LINE__);
  }
}

TEST(menu_without_marks_has_no_mark_column) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
               open, ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}));
  h.layout_only();
  ui_test::check(count_named("menu_mark_") == 0, "no marks are built",
                 __FILE__, __LINE__);
  auto *row = h.find("menu_item_0");
  ui_test::check(row != nullptr, "the row exists", __FILE__, __LINE__);
  if (row) {
    auto entity = UICollectionHolder::getEntityForID(row->id);
    const auto &inset = entity->get<HasLabel>().text_inset;
    ui_test::check(!inset.has_value() || inset->x < 27.5f,
                   "labels keep the full row width", __FILE__, __LINE__);
  }
}

TEST(long_menu_is_bounded_and_scrollable) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&] {
    return context_menu(h.context(), mk(h.root(), 0), many_items(40),
                        Vector2Type{100, 100}, open,
                        ComponentConfig{}.with_size(
                            ComponentSize{pixels(220), pixels(28)}));
  };
  h.begin_frame(); emit(); h.layout_only();
  h.begin_frame(); emit(); h.layout_only();

  UIComponent *list = h.find("menu_list");
  ui_test::check(list != nullptr, "the list exists", __FILE__, __LINE__);
  if (!list)
    return;
  ui_test::check(list->rect().height < 40.f * 28.f,
                 "the panel stops at the available room", __FILE__, __LINE__);
  ui_test::check(list->rect().y >= 0.f &&
                     list->rect().y + list->rect().height <= 601.f,
                 "the bounded panel stays on screen", __FILE__, __LINE__);
  ui_test::check(count_named("menu_item_") == 40, "every item is built",
                 __FILE__, __LINE__);
  auto entity = UICollectionHolder::getEntityForID(list->id);
  ui_test::check(entity->has<HasScrollView>(),
                 "the bounded list scrolls", __FILE__, __LINE__);
}

TEST(menu_panel_keeps_its_background_when_hot) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
               open, ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}));
  h.layout_only();
  UIComponent *list = h.find("menu_list");
  ui_test::check(list != nullptr, "the list exists", __FILE__, __LINE__);
  if (!list)
    return;
  auto entity = UICollectionHolder::getEntityForID(list->id);
  ui_test::check(entity->has<HasColor>() &&
                     entity->get<HasColor>().skip_hover_override,
                 "hot on the panel (over a separator) cannot repaint the "
                 "panel behind the rows",
                 __FILE__, __LINE__);
}

TEST(short_menu_needs_no_scroll_view) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
               open, ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}));
  h.layout_only();
  UIComponent *list = h.find("menu_list");
  ui_test::check(list != nullptr, "the list exists", __FILE__, __LINE__);
  if (!list)
    return;
  auto entity = UICollectionHolder::getEntityForID(list->id);
  ui_test::check(!entity->has<HasScrollView>(),
                 "a menu that fits does not become a scroll view", __FILE__,
                 __LINE__);
}

namespace {
int shadowed_entities() {
  int n = 0;
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<HasShadow>())
      n++;
  return n;
}
} // namespace

// A shadow-configured menu used to show no shadow at all, because the panel
// is built through inherit_from and a shadow is deliberately not inheritable.
// It has to stay that way for everything under the panel, so these cases count
// the whole tree rather than asking the panel alone.
TEST(menu_shadow_lands_on_the_panel_and_nowhere_else) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), marked_sample(),
               Vector2Type{100, 100}, open,
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(220), pixels(28)})
                   .with_hard_shadow(6.f, 9.f, Color{3, 4, 5, 150}));
  h.layout_only();
  UIComponent *list = h.find("menu_list");
  CHECK(list != nullptr);
  if (!list)
    return;
  auto panel = UICollectionHolder::getEntityForID(list->id);
  CHECK(panel->has<HasShadow>());
  if (panel->has<HasShadow>()) {
    const Shadow got = panel->get<HasShadow>().shadow;
    CHECK(got.style == ShadowStyle::Hard);
    CHECK_APPROX(got.offset_x, 6.f);
    CHECK_APPROX(got.offset_y, 9.f);
    CHECK(got.color.a == 150);
  }
  // Rows, the separator, marks and the zero-size root included: one shadow
  // per menu, not one stripe under every row.
  CHECK(shadowed_entities() == 1);
}

TEST(menu_without_a_shadow_stays_unshadowed) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  context_menu(h.context(), mk(h.root(), 0), sample(), Vector2Type{100, 100},
               open, ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}));
  h.layout_only();
  CHECK(h.find("menu_list") != nullptr);
  CHECK(shadowed_entities() == 0);
}

TEST(dropdown_shadow_belongs_to_the_open_panel_not_the_trigger) {
  ImmTestHarness h;
  bool open = false;
  auto emit = [&] {
    return dropdown_menu(
        h.context(), mk(h.root(), 0), "File", sample(), open,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(180), pixels(28)})
            .with_absolute_position(60.f, 40.f)
            .with_soft_shadow(4.f, 7.f, 14.f, Color{0, 0, 0, 90}));
  };
  h.begin_frame();
  emit();
  h.layout_only();
  CHECK(shadowed_entities() == 0);

  open = true;
  h.begin_frame();
  emit();
  h.layout_only();
  UIComponent *list = h.find("menu_list");
  CHECK(list != nullptr);
  if (!list)
    return;
  auto panel = UICollectionHolder::getEntityForID(list->id);
  CHECK(panel->has<HasShadow>());
  if (panel->has<HasShadow>()) {
    CHECK(panel->get<HasShadow>().shadow.style == ShadowStyle::Soft);
    CHECK_APPROX(panel->get<HasShadow>().shadow.layered_spread, 14.f);
  }
  CHECK(shadowed_entities() == 1);
}

TEST(popover_shadow_lands_on_the_panel_not_its_content) {
  ImmTestHarness h;
  bool open = true;
  h.begin_frame();
  auto pop = popover(h.context(), mk(h.root(), 0),
                     RectangleType{100, 100, 120, 30}, open,
                     overlay::Placement::Below,
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(220), pixels(130)})
                         .with_hard_shadow(5.f, 5.f, Color{0, 0, 0, 140}));
  CHECK(pop);
  if (pop)
    button(h.context(), mk(pop.ent(), 0),
           ComponentConfig{}
               .with_label("Apply")
               .with_size(ComponentSize{pixels(120), pixels(32)}));
  h.layout_only();
  UIComponent *panel_ui = h.find("popover_panel");
  CHECK(panel_ui != nullptr);
  if (!panel_ui)
    return;
  CHECK(UICollectionHolder::getEntityForID(panel_ui->id)->has<HasShadow>());
  CHECK(shadowed_entities() == 1);
}

// Panels are reused across frames, so dropping the shadow from the config has
// to take the component back off rather than leave last frame's shadow under a
// menu that no longer asks for one.
TEST(removing_the_menu_shadow_clears_the_reused_panel) {
  ImmTestHarness h;
  bool open = true;
  auto emit = [&](bool shadow) {
    ComponentConfig config =
        ComponentConfig{}.with_size(ComponentSize{pixels(180), pixels(28)});
    if (shadow)
      config.with_hard_shadow(6.f, 6.f);
    return context_menu(h.context(), mk(h.root(), 0), sample(),
                        Vector2Type{100, 100}, open, config);
  };
  h.begin_frame();
  emit(true);
  h.layout_only();
  CHECK(shadowed_entities() == 1);
  const EntityID panel_id = h.find("menu_list")->id;

  h.begin_frame();
  emit(false);
  h.layout_only();
  CHECK(h.find("menu_list") != nullptr);
  CHECK(h.find("menu_list")->id == panel_id);
  CHECK(shadowed_entities() == 0);
}

TEST(destructive_named_and_custom_rows) {
  ImmTestHarness h;
  bool open = true;
  int custom_calls = 0;
  MenuItem custom;
  custom.label = "Recent: tooltip.h";
  custom.debug_name = "menu_recent";
  custom.height = 56.f;
  custom.render_row = [&](Entity &row, bool) {
    ++custom_calls;
    div(h.context(), mk(row, 0),
        ComponentConfig{}
            .with_size({pixels(200), pixels(24)})
            .with_label("tooltip.h")
            .with_debug_name("menu_recent_title"));
  };
  MenuItem discard = MenuItem::destructive_item("Discard changes", "Cmd+D");
  discard.debug_name = "menu_discard";
  const std::vector<MenuItem> items = {
      MenuItem{.label = "Open", .shortcut = "Cmd+O"}, custom, MenuItem::sep(),
      discard};
  auto emit = [&] {
    context_menu(h.context(), mk(h.root(), 0), items, Vector2Type{100, 100},
                 open, ComponentConfig{}.with_size(
                           ComponentSize{pixels(260), pixels(28)}));
  };
  h.begin_frame(); emit(); h.layout_only();
  h.begin_frame(); emit(); h.layout_only();

  auto entity_named = [&](const std::string &name) -> Entity * {
    for (const auto &e : UICollectionHolder::get().collection.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        return e.get();
    return nullptr;
  };
  Entity *danger = entity_named("menu_discard");
  Entity *recent = entity_named("menu_recent");
  CHECK(danger != nullptr && recent != nullptr);
  if (!danger || !recent)
    return;
  const auto danger_color = danger->get<HasLabel>().explicit_text_color;
  CHECK(danger_color && danger_color->r == h.context().theme.error.r &&
        danger_color->g == h.context().theme.error.g &&
        danger_color->b == h.context().theme.error.b);
  CHECK(custom_calls >= 2);
  CHECK(entity_named("menu_recent_title") != nullptr);
  CHECK(!recent->has<HasLabel>() || recent->get<HasLabel>().label.empty());
  CHECK(recent->has<HasAccessibility>() &&
        recent->get<HasAccessibility>().name == "Recent: tooltip.h");
  CHECK_APPROX(recent->get<UIComponent>().rect().height, 56.f);
  UIComponent *list = h.find("menu_list");
  CHECK(list != nullptr);
  if (list)
    CHECK(list->rect().height >= 28.f + 56.f + 7.f + 28.f - 1.f);
  CHECK(open);
}

TEST(menu_mixed_mark_reserves_the_column_and_still_chooses) {
  ImmTestHarness h;
  bool open = true;
  // Mixed alone: no check or radio in the menu to reserve the column for it.
  const std::vector<MenuItem> items = {
      MenuItem::mixed("Italic in part of the selection", "Cmd+I"),
      MenuItem{"Plain", "", false, false}};
  auto emit = [&] {
    return context_menu(h.context(), mk(h.root(), 0), items,
                        Vector2Type{100, 100}, open,
                        ComponentConfig{}.with_size(
                            ComponentSize{pixels(260), pixels(28)}));
  };
  h.begin_frame();
  emit();
  h.layout_only();
  ui_test::check(count_named("menu_mark_") == 1,
                 "a mixed item builds exactly its own mark", __FILE__,
                 __LINE__);
  for (const char *name : {"menu_item_0", "menu_item_1"}) {
    auto *row = h.find(name);
    ui_test::check(row != nullptr, "the row exists", __FILE__, __LINE__);
    if (!row) continue;
    auto entity = UICollectionHolder::getEntityForID(row->id);
    const auto &inset = entity->get<HasLabel>().text_inset;
    ui_test::check(inset.has_value() && inset->x >= 27.5f,
                   "mixed alone still reserves the mark column for every row",
                   __FILE__, __LINE__);
  }

  // Mixed is a state, not a disabled row: choosing it is how a caller makes
  // the selection agree.
  auto *item = h.find("menu_item_0");
  CHECK(item != nullptr);
  if (!item) return;
  UICollectionHolder::getEntityForID(item->id)
      ->get<HasClickListener>()
      .down = true;
  h.begin_frame();
  CHECK(emit() == 0);
  h.layout_only();
}
namespace {
using menu_test_driver::MenuDriver;

std::vector<MenuItem> nested_sample() {
  return {
      MenuItem{"Open", "Cmd+O", false, false},
      MenuItem::submenu(
          "Export",
          {MenuItem{"PDF", "", false, false},
           MenuItem::check("Word document", true, "Cmd+E"),
           MenuItem::submenu("More formats",
                             {MenuItem{"Plain text", "", false, false},
                              MenuItem{"HTML", "", false, false},
                              MenuItem::submenu(
                                  "Archive",
                                  {MenuItem{"Zip", "", false, false},
                                   MenuItem{"Tar", "", false, false}})}),
           MenuItem{"Print", "Cmd+P", false, false}}),
      MenuItem::submenu("Share", {MenuItem{"Copy link", "", false, false},
                                  MenuItem{"Mail", "", false, false}}),
      MenuItem::sep(),
      MenuItem{"Quit", "Cmd+Q", false, false},
  };
}
} // namespace

TEST(submenu_keyboard_reaches_four_levels_and_reports_the_path) {
  MenuDriver d(nested_sample(), {60.f, 70.f},
               ComponentConfig{}.with_size(
                   ComponentSize{pixels(170), pixels(30)}));
  const EntityID trigger = d.built("menu_trigger")->id;
  CHECK(d.levels() == 1);
  d.down(); // Export
  d.right();
  CHECK(d.levels() == 2);
  CHECK(d.ctx().focus_id == d.state().panels[1]);
  // The child panel is a tray like any other, so its first row carries the
  // ring and the tray's own arrows move it.
  CHECK(d.ctx().visual_focus_id == d.built("menu_submenu_1_item_0")->id);
  d.down();
  d.down(); // More formats
  CHECK(d.ctx().visual_focus_id == d.built("menu_submenu_1_item_2")->id);
  d.right();
  CHECK(d.levels() == 3);
  d.down();
  d.down(); // Archive
  d.right();
  // Real recursion: the fourth panel isn't a special case anybody coded.
  CHECK(d.levels() == 4);
  CHECK(d.built("menu_submenu_3") != nullptr);
  CHECK(d.ctx().focus_id == d.state().panels[3]);
  d.down(); // Tar
  const MenuSelection chosen = d.enter();
  CHECK(chosen.path == std::vector<int>({1, 2, 2, 1}));
  const MenuItem *leaf = chosen.item_in(d.items);
  CHECK(leaf && leaf->label == "Tar");
  // Choosing a leaf closes the whole menu, not its own level.
  CHECK(!d.open);
  CHECK(d.levels() == 0);
  CHECK(d.ctx().focus_id == trigger);
}

TEST(submenu_left_and_escape_peel_one_level_each) {
  MenuDriver d(nested_sample());
  const EntityID trigger = d.built("menu_trigger")->id;
  d.down();
  d.right();
  d.down();
  d.down();
  d.right();
  CHECK(d.levels() == 3);

  d.left();
  CHECK(d.levels() == 2);
  CHECK(d.ctx().focus_id == d.state().panels[1]);
  CHECK(d.ctx().last_action == ui_test::TestInputAction::None);

  d.escape();
  CHECK(d.open);
  CHECK(d.levels() == 1);
  CHECK(d.ctx().focus_id == d.state().panels[0]);
  // Consumed, so a modal under the menu doesn't close on the same press.
  CHECK(d.ctx().last_action == ui_test::TestInputAction::None);

  d.escape();
  CHECK(!d.open);
  CHECK(d.ctx().focus_id == trigger);
}

TEST(submenu_arrows_at_the_ends_do_nothing_but_stay_consumed) {
  MenuDriver d(nested_sample());
  d.left(); // already at the top
  CHECK(d.open && d.levels() == 1);
  CHECK(d.ctx().last_action == ui_test::TestInputAction::None);
  d.right(); // Open is a leaf
  CHECK(d.open && d.levels() == 1);
  CHECK(d.ctx().last_action == ui_test::TestInputAction::None);
  // Enter on a parent moves in rather than reporting it as chosen.
  d.down();
  const MenuSelection entered = d.enter();
  CHECK(!entered);
  CHECK(d.levels() == 2);
  CHECK(d.ctx().focus_id == d.state().panels[1]);
  // Wrapping is the tray's, and it works in a submenu too.
  d.up();
  CHECK(d.ctx().visual_focus_id == d.built("menu_submenu_1_item_3")->id);
}

TEST(submenu_hover_opens_immediately_and_follows_the_pointer_in) {
  MenuDriver d(nested_sample());
  d.hover("menu_item_1"); // Export
  CHECK(d.levels() == 2);
  CHECK(d.ctx().focus_id == d.state().panels[0]);
  d.hover("menu_submenu_1_item_2"); // More formats
  CHECK(d.levels() == 3);
  // The pointer is in the second panel now, so the keyboard continues there.
  CHECK(d.ctx().focus_id == d.state().panels[1]);
  d.down();
  // Moving the selection in a panel takes its submenu away at once.
  CHECK(d.levels() == 2);
}

TEST(submenu_hover_grace_lets_a_diagonal_trip_arrive) {
  MenuDriver d(nested_sample());
  d.hover("menu_item_1"); // Export
  CHECK(d.levels() == 2);
  // Crossing Share on the way to a lower Export item. The submenu has to
  // survive the crossing, because that's the gesture everybody makes.
  d.hover("menu_item_2");
  CHECK(d.levels() == 2);
  CHECK(d.built("menu_submenu_1_item_3") != nullptr); // still Export's rows
  d.hover("menu_submenu_1_item_3");                    // Print
  d.rest(0.5f);
  CHECK(d.levels() == 2);
  CHECK(d.state().open_path == std::vector<int>({1}));
}

TEST(submenu_hover_slowly_switches_branches_and_closes_on_a_leaf) {
  MenuDriver d(nested_sample());
  d.hover("menu_item_1");
  d.hover("menu_submenu_1_item_2");
  CHECK(d.levels() == 3);
  d.hover("menu_item_2"); // Share, and rest there this time
  CHECK(d.levels() == 3);
  d.rest(MENU_SUBMENU_HOVER_GRACE_SECONDS + 0.1f);
  CHECK(d.state().open_path == std::vector<int>({2}));
  CHECK(d.levels() == 2);
  // The reused panel shows Share's two rows, not Export's four, and its
  // selection didn't come from the branch that used the entity last.
  CHECK(d.built("menu_submenu_1_item_1") != nullptr);
  CHECK(d.built("menu_submenu_1_item_2") == nullptr);
  CHECK(d.state().selections[1] == 0);

  d.hover("menu_item_0"); // Open, a leaf
  d.rest(MENU_SUBMENU_HOVER_GRACE_SECONDS + 0.1f);
  CHECK(d.levels() == 1);
}

TEST(submenu_parked_pointer_does_not_fight_the_keyboard) {
  MenuDriver d(nested_sample());
  d.hover("menu_item_0"); // the pointer rests on Open from here on
  d.down();
  d.right();
  d.rest(0.5f);
  CHECK(d.levels() == 2);
  CHECK(d.ctx().focus_id == d.state().panels[1]);
}

TEST(submenu_clicks_move_in_then_choose_a_nested_leaf) {
  MenuDriver d(nested_sample());
  const EntityID trigger = d.built("menu_trigger")->id;
  d.click("menu_item_1");
  CHECK(d.open && d.levels() == 2);
  CHECK(d.ctx().focus_id == d.state().panels[1]);
  d.click("menu_submenu_1_item_2");
  CHECK(d.levels() == 3);
  const MenuSelection chosen = d.click("menu_submenu_2_item_1");
  CHECK(chosen.path == std::vector<int>({1, 2, 1}));
  CHECK(!d.open);
  CHECK(d.ctx().focus_id == trigger);
}

TEST(submenu_outside_press_closes_every_level) {
  MenuDriver d(nested_sample());
  d.down();
  d.right();
  d.down();
  d.down();
  d.right();
  CHECK(d.levels() == 3);
  // A press inside the deepest panel is inside the menu, even though that
  // panel isn't a child of the top one.
  const RectangleType deep = d.rect("menu_submenu_2_item_2");
  d.press_at(deep.x + deep.width * 0.5f, deep.y + deep.height * 0.5f);
  CHECK(d.open);
  d.release(); // Archive, so the menu is still open and a level deeper
  CHECK(d.open && d.levels() == 4);
  d.press_at(770.f, 570.f);
  CHECK(!d.open);
  CHECK(d.levels() == 0);
}

TEST(submenu_flips_at_the_right_edge_and_again_below_it) {
  MenuDriver d(nested_sample(), {560.f, 80.f});
  d.down();
  d.right();
  d.down();
  d.down();
  d.right();
  CHECK(d.levels() == 3);
  const RectangleType top = d.rect("menu_list");
  const RectangleType first = d.rect("menu_submenu_1");
  const RectangleType second = d.rect("menu_submenu_2");
  const RectangleType export_row = d.rect("menu_item_1");
  const RectangleType more_row = d.rect("menu_submenu_1_item_2");
  fprintf(stderr,
          "        top %.0f,%.0f first %.0f,%.0f second %.0f,%.0f\n",
          top.x, top.y, first.x, first.y, second.x, second.y);
  // #578's placement, through the real menu: four pixels of overlap so the
  // pointer can't fall through a gap, and the panel's top on its parent row.
  CHECK_APPROX(first.x + first.width, top.x + 4.f);
  CHECK_APPROX(first.y, export_row.y);
  // The second level has no room on the right of the first either, since the
  // top menu is already there, so it keeps going left.
  CHECK_APPROX(second.x + second.width, first.x + 4.f);
  CHECK_APPROX(second.y, more_row.y);
  CHECK(second.x >= 4.f);
  CHECK(top.x + top.width <= 800.f);
}

TEST(submenu_opens_to_the_right_when_there_is_room) {
  {
  MenuDriver d(nested_sample(), {80.f, 80.f});
  d.hover("menu_item_1");
  const RectangleType top = d.rect("menu_list");
  const RectangleType first = d.rect("menu_submenu_1");
  CHECK_APPROX(first.x, top.x + top.width - 4.f);
  CHECK(first.width == top.width);
  }
  // A submenu at the bottom clamps its top instead of running off screen.
  MenuDriver low(nested_sample(), {80.f, 430.f});
  low.hover("menu_item_1");
  const RectangleType clamped = low.rect("menu_submenu_1");
  CHECK(clamped.y >= 4.f);
  CHECK(clamped.y + clamped.height <= 596.f + 1.5f);
}

TEST(disabled_menu_parent_keeps_its_children_unreachable) {
  MenuItem locked = MenuItem::submenu(
      "Export", {MenuItem{"PDF", "", false, false}});
  locked.disabled = true;
  MenuDriver d(
      {locked,
       MenuItem::submenu("Share", {MenuItem{"Mail", "", false, false}}),
       MenuItem{"Quit", "", false, false}});
  // The chevron still says there's something under the row.
  CHECK(d.built("menu_chevron_0") != nullptr);
  CHECK(d.built("menu_chevron_1") != nullptr);
  CHECK(d.built("menu_chevron_2") == nullptr);
  d.hover("menu_item_0");
  d.rest(0.5f);
  CHECK(d.levels() == 1);
  d.click("menu_item_0");
  CHECK(d.open && d.levels() == 1);
  // The tray never lands on it, so the right arrow can't reach it either.
  CHECK(d.state().selections[0] == 1);
  d.right();
  CHECK(d.state().open_path == std::vector<int>({1}));
}

TEST(submenu_of_disabled_rows_opens_and_gives_focus_back) {
  MenuItem child{"PDF", "", false, true};
  MenuDriver d({MenuItem::submenu("Export", {child}),
                MenuItem{"Quit", "", false, false}});
  d.right();
  CHECK(d.levels() == 2);
  CHECK(d.ctx().focus_id == d.state().panels[1]);
  CHECK(d.state().selections[1] == -1);
  const MenuSelection entered = d.enter();
  CHECK(!entered && d.open && d.levels() == 2);
  d.left();
  CHECK(d.levels() == 1);
  CHECK(d.ctx().focus_id == d.state().panels[0]);
}

TEST(long_submenu_scrolls_inside_the_screen) {
  std::vector<MenuItem> children;
  for (int i = 0; i < 40; i++)
    children.push_back(
        MenuItem{"Recent file " + std::to_string(i), "", false, false});
  MenuDriver d({MenuItem::submenu("Open recent", children),
                MenuItem{"Quit", "", false, false}},
               {80.f, 200.f});
  d.right();
  const RectangleType panel = d.rect("menu_submenu_1");
  CHECK(panel.y >= 4.f);
  CHECK(panel.y + panel.height <= 596.f + 1.5f);
  CHECK(panel.height < 40.f * 30.f);
  CHECK(d.entity("menu_submenu_1")->has<HasScrollView>());
}

TEST(submenu_escapes_a_scrolling_parent_clip) {
  std::vector<MenuItem> items = many_items(30);
  items[3] = MenuItem::submenu("Export", {MenuItem{"PDF", "", false, false},
                                          MenuItem{"HTML", "", false, false}});
  MenuDriver d(items, {80.f, 60.f});
  CHECK(d.entity("menu_list")->has<HasScrollView>());
  d.hover("menu_item_3");
  CHECK(d.levels() == 2);
  // Sibling of the scrolling panel, so its rows are hit where they're drawn
  // instead of being clipped to a panel they sit beside.
  CHECK(d.entity("menu_submenu_1")->get<UIComponent>().parent ==
        d.entity("menu_list")->get<UIComponent>().parent);
  const MenuSelection chosen = d.click("menu_submenu_1_item_1");
  CHECK(chosen.path == std::vector<int>({3, 1}));
}

TEST(submenu_opens_beside_a_scrolled_row) {
  std::vector<MenuItem> items = many_items(30);
  items[18] = MenuItem::submenu("Export", {MenuItem{"PDF", "", false, false}});
  MenuDriver d(items, {80.f, 60.f});
  auto &scroll = d.entity("menu_list")->get<HasScrollView>();
  scroll.scroll_offset.y = 360.f;
  scroll.scroll_target.y = 360.f;
  d.frame();
  const RectangleType row = d.rect("menu_item_18");
  d.hover("menu_item_18");
  CHECK(d.levels() == 2);
  // Beside the row as the scroll view shows it, not where layout left it.
  CHECK_APPROX(d.rect("menu_submenu_1").y, row.y);
  CHECK(row.y > 60.f && row.y < 400.f);
}

TEST(submenu_marks_shortcuts_and_chevrons_share_the_row) {
  MenuDriver d(nested_sample());
  d.down();
  d.right();
  // Word document carries a check and a shortcut inside the submenu, and
  // More formats carries the chevron that says the chain continues.
  CHECK(d.built("menu_submenu_1_mark_1") != nullptr);
  CHECK(d.built("menu_submenu_1_shortcut_1") != nullptr);
  CHECK(d.built("menu_submenu_1_chevron_2") != nullptr);
  const RectangleType shortcut = d.rect("menu_submenu_1_shortcut_1");
  const RectangleType chevron = d.rect("menu_submenu_1_chevron_2");
  const RectangleType panel = d.rect("menu_submenu_1");
  const RectangleType mark = d.rect("menu_submenu_1_mark_1");
  // One right edge for the shortcuts, clear of the chevron column.
  CHECK(shortcut.x + shortcut.width <= chevron.x + 1.5f);
  CHECK(chevron.x + chevron.width <= panel.x + panel.width + 1.5f);
  CHECK(mark.x < shortcut.x);
  // The open parent stays lit, because neither the pointer nor the ring is
  // on it once the keyboard has moved inside.
  const Color open_fill = d.entity("menu_item_1")->get<HasColor>().color();
  const Color plain_fill = d.entity("menu_item_0")->get<HasColor>().color();
  CHECK(open_fill.r != plain_fill.r || open_fill.g != plain_fill.g ||
        open_fill.b != plain_fill.b);
  auto *access = d.entity("menu_item_1");
  CHECK(access->has<HasAccessibility>());
  if (access->has<HasAccessibility>())
    CHECK(access->get<HasAccessibility>().description ==
          "submenu, expanded");
}

TEST(submenu_survives_the_callers_items_changing_under_it) {
  MenuDriver d(nested_sample());
  d.down();
  d.right();
  d.down();
  d.down();
  d.right();
  CHECK(d.levels() == 3);
  // Export stops being a parent between frames, the way a live file list
  // does. The chain truncates there and focus comes back to a live panel.
  d.items[1].children.clear();
  d.frame();
  CHECK(d.open && d.levels() == 1);
  CHECK(d.ctx().focus_id == d.state().panels[0]);

  MenuSelection stale;
  stale.path = {1, 2, 1};
  CHECK(stale.item_in(d.items) == nullptr);
  // Empty children make a leaf, and a separator ignores children outright.
  MenuItem sep = MenuItem::sep();
  sep.children = {MenuItem{"Nope", "", false, false}};
  CHECK(!MenuItem::submenu("Empty", {}).has_submenu());
  CHECK(!sep.has_submenu());
}

TEST(submenu_panels_hold_keyboard_focus_through_the_frame_end) {
  MenuDriver d(nested_sample());
  d.down();
  d.right();
  // EndUIContextManager drops focus that isn't in the tab order, so a
  // submenu panel has to be a tab stop to hold the keyboard at all.
  const auto order = d.ctx().build_tab_order();
  CHECK(std::find(order.begin(), order.end(), d.state().panels[1]) !=
        order.end());
  d.frame();
  CHECK(d.ctx().focus_id == d.state().panels[1]);
  // Tab leaves the menu, and the next frame closes it on focus loss.
  d.key(ui_test::TestInputAction::WidgetNext);
  d.frame();
  CHECK(!d.open);
}

TEST(dropdown_menu_reports_a_submenu_path) {
  MenuDriver d(nested_sample(), {80.f, 40.f});
  d.dropdown = true;
  d.reopen();
  CHECK(d.open && d.levels() == 1);
  d.down();
  d.right();
  const MenuSelection chosen = d.click("menu_submenu_1_item_0");
  CHECK(chosen.path == std::vector<int>({1, 0}));
  CHECK(!d.open);
}

TEST(plain_int_menu_refuses_to_name_a_nested_leaf) {
  MenuDriver d(nested_sample());
  d.plain = true;
  d.reopen();
  d.click("menu_item_1");
  d.click("menu_submenu_1_item_0");
  // Reporting 1 would tell the caller it chose Export. It says nothing was
  // chosen and warns once, naming menu_list_selection.
  CHECK(d.chosen_index == NO_MENU_SELECTION);
  CHECK(!d.open);
  // A flat choice still reports exactly as it always has.
  d.reopen();
  d.click("menu_item_4");
  CHECK(d.chosen_index == 4);
}

TEST(dropdown_visible_row_cap) {
  std::vector<std::string> options;
  for (int i = 0; i < 20; ++i) options.push_back("Option " + std::to_string(i + 1));
  const auto open_with = [&](ImmTestHarness &h, size_t cap, float y = 40.f) {
    size_t selected = 0;
    auto emit = [&] {
      return dropdown(h.context(), mk(h.root(), 0), options, selected,
                      ComponentConfig{}
                          .with_size({pixels(220), pixels(40)})
                          .with_absolute_position(40, y)
                          .with_dropdown_max_visible_rows(cap));
    };
    h.begin_frame();
    auto holder = emit();
    h.layout_only();
    holder.ent().get<HasDropdownState>().on = true;
    h.begin_frame();
    emit();
    h.layout_only();
    return h.find("dropdown_options_tray");
  };

  {
    ImmTestHarness h;
    UIComponent *tray = open_with(h, 5);
    CHECK(tray != nullptr);
    if (!tray) return;
    CHECK_APPROX(tray->rect().height, 200.f);
    CHECK(tray->children.size() == 20);
    auto tray_entity = UICollectionHolder::getEntityForID(tray->id);
    CHECK(tray_entity->has<HasScrollView>());
    const auto last_row =
        UICollectionHolder::getEntityForID(tray->children.back());
    CHECK(last_row->get<UIComponent>().rect().y +
                  last_row->get<UIComponent>().rect().height -
                  tray->rect().y >=
              800.f);

    // Keyboard reaches the last option, and revealing it scrolls.
    EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
        h.context_entity());
    h.context().focus_id = tray->id;
    ui::HandleTrayNavigation<ui_test::TestInputAction> nav;
    nav.once(0.f);
    auto &state = tray_entity->get<HasTray>();
    for (int i = 0; i < 19; ++i) {
      h.context().last_action = ui_test::TestInputAction::WidgetDown;
      nav.for_each_with(tray_entity.asE(), *tray, state, 0.016f);
    }
    CHECK(state.selection_index == 19);
    auto last = UICollectionHolder::getEntityForID(
        state.navigable_children[19]);
    ui::scroll_to_entity(last.asE());
    CHECK(tray_entity->get<HasScrollView>().scroll_offset.y > 0.f);
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<ui_test::TestInputAction>>());
  }
  {
    // Uncapped is what it always did, bounded only by the screen.
    ImmTestHarness h;
    UIComponent *tray = open_with(h, 0);
    CHECK(tray != nullptr && tray->rect().height > 200.f);
  }
  {
    // A cap above the count, and a small window, both win over the cap.
    ImmTestHarness h;
    UIComponent *tray = open_with(h, 50);
    ImmTestHarness h2;
    UIComponent *uncapped = open_with(h2, 0);
    CHECK(tray && uncapped && tray->rect().height == uncapped->rect().height);
  }
  {
    ImmTestHarness h;
    UIComponent *tray = open_with(h, 5, 520.f);
    CHECK(tray != nullptr);
    if (tray)
      CHECK(tray->rect().y >= 0.f &&
            tray->rect().y + tray->rect().height <= 600.f);
  }
  // The field survives apply_overrides, which is a hand-written list.
  CHECK(ComponentConfig{}
            .apply_overrides(
                ComponentConfig{}.with_dropdown_max_visible_rows(5))
            .dropdown_max_visible_rows == 5);
}

namespace {
Entity *named_entity(ImmTestHarness &h, const std::string &name) {
  h.coll.merge_entity_arrays();
  for (auto &e : h.coll.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}
MenuMotion slow_menu() { return {.enter_seconds = 0.6f, .exit_seconds = 0.45f, .from_scale = 0.8f}; }
} // namespace

TEST(menu_grows_from_its_anchor_even_when_clamped_and_flipped) {
  ImmTestHarness h;
  h.context().dt = 1.f / 60.f;
  bool open = true;
  auto emit = [&] {
    return menu_list(h.context(), mk(h.root(), 0), sample(),
                     RectangleType{680, 100, 100, 30}, open,
                     overlay::Placement::Below,
                     ComponentConfig{}.with_size(
                         ComponentSize{pixels(180), pixels(28)}),
                     slow_menu());
  };
  h.begin_frame(); emit(); h.layout_only();
  Entity *panel = named_entity(h, "menu_list");
  CHECK(panel != nullptr);
  if (!panel) return;
  CHECK_APPROX(panel->get<HasOpacity>().value, 0.f);
  CHECK(std::fabs(panel->get<HasUIModifiers>().scale - 0.8f) < 0.01f);
  // Clamped to x=620, anchor centre 730: the origin follows the button,
  // not the middle of the panel's top edge.
  CHECK(std::fabs(panel->get<HasUIModifiers>().origin_x - 110.f / 180.f) < 0.02f);
  CHECK_APPROX(panel->get<HasUIModifiers>().origin_y, 0.f);
  for (int i = 0; i < 9; i++) { h.begin_frame(); emit(); h.layout_only(); }
  CHECK(panel->get<HasOpacity>().value > 0.1f);
  CHECK(panel->get<HasOpacity>().value < 1.f);
  CHECK(panel->get<HasUIModifiers>().scale > 0.8f);
  for (int i = 0; i < 40; i++) { h.begin_frame(); emit(); h.layout_only(); }
  CHECK_APPROX(panel->get<HasOpacity>().value, 1.f);
  CHECK_APPROX(panel->get<HasUIModifiers>().scale, 1.f);

  ImmTestHarness h2;
  h2.context().dt = 1.f / 60.f;
  bool flipped = true;
  h2.begin_frame();
  menu_list(h2.context(), mk(h2.root(), 0), sample(),
            RectangleType{100, 550, 120, 30}, flipped,
            overlay::Placement::Below,
            ComponentConfig{}.with_size(ComponentSize{pixels(180), pixels(28)}),
            slow_menu());
  h2.layout_only();
  Entity *above = named_entity(h2, "menu_list");
  CHECK(above != nullptr);
  if (above) CHECK_APPROX(above->get<HasUIModifiers>().origin_y, 1.f);
}

TEST(outside_dismissal_fades_but_choosing_a_row_is_instant) {
  ImmTestHarness h;
  h.context().dt = 1.f / 60.f;
  bool open = true;
  auto emit = [&] {
    return context_menu(h.context(), mk(h.root(), 0), sample(),
                        Vector2Type{100, 100}, open,
                        ComponentConfig{}.with_size(
                            ComponentSize{pixels(180), pixels(28)}),
                        slow_menu());
  };
  for (int i = 0; i < 45; i++) { h.begin_frame(); emit(); h.layout_only(); }
  Entity *panel = named_entity(h, "menu_list");
  CHECK(panel && !panel->has<ShouldHide>());
  h.context().set_focus(h.root().id);
  h.begin_frame(); CHECK(emit() == NO_MENU_SELECTION); h.layout_only();
  CHECK(!open);
  CHECK(!panel->has<ShouldHide>()); // still there, on its way out
  for (int i = 0; i < 8; i++) {
    h.begin_frame(); CHECK(emit() == NO_MENU_SELECTION); h.layout_only();
  }
  CHECK(panel->get<HasOpacity>().value > 0.f);
  CHECK(panel->get<HasOpacity>().value < 0.9f);
  CHECK_APPROX(panel->get<HasUIModifiers>().scale, 1.f); // fade only
  const float mid_exit = panel->get<HasOpacity>().value;
  for (int i = 0; i < 35; i++) { h.begin_frame(); emit(); h.layout_only(); }
  CHECK(panel->has<ShouldHide>());
  CHECK(mid_exit < 1.f);

  ImmTestHarness h2;
  h2.context().dt = 1.f / 60.f;
  bool open2 = true;
  std::vector<MenuItem> items{MenuItem{"Open", "Cmd+O", false, false},
                              MenuItem{"Quit", "", false, true}};
  auto emit2 = [&] {
    return context_menu(h2.context(), mk(h2.root(), 0), items,
                        Vector2Type{100, 100}, open2,
                        ComponentConfig{}.with_size(
                            ComponentSize{pixels(180), pixels(28)}),
                        slow_menu());
  };
  for (int i = 0; i < 45; i++) { h2.begin_frame(); emit2(); h2.layout_only(); }
  menu_press_at(h2.context(), 190.f, 114.f);
  menu_run_clicks(h2);
  h2.begin_frame();
  CHECK(emit2() == 0);
  h2.layout_only();
  Entity *chosen_panel = named_entity(h2, "menu_list");
  CHECK(!open2);
  CHECK(chosen_panel && chosen_panel->has<ShouldHide>());
}

TEST(reopening_mid_exit_resumes_and_popover_content_draws_through_its_fade) {
  ImmTestHarness h;
  h.context().dt = 1.f / 60.f;
  bool open = true;
  int body_runs = 0;
  auto emit = [&] {
    auto pop = popover(h.context(), mk(h.root(), 0),
                       RectangleType{100, 100, 120, 30}, open,
                       overlay::Placement::Below,
                       ComponentConfig{}.with_size(
                           ComponentSize{pixels(200), pixels(120)}),
                       slow_menu());
    if (pop) {
      body_runs++;
      button(h.context(), mk(pop.ent(), 0),
             ComponentConfig{}.with_label("Apply")
                 .with_debug_name("popover_button"));
    }
    return pop;
  };
  for (int i = 0; i < 45; i++) { h.begin_frame(); emit(); h.layout_only(); }
  Entity *panel = named_entity(h, "popover_panel");
  CHECK(panel != nullptr);
  if (!panel) return;
  const int settled_runs = body_runs;
  open = false;
  for (int i = 0; i < 8; i++) { h.begin_frame(); emit(); h.layout_only(); }
  CHECK(body_runs > settled_runs + 4); // caller content is the exit
  CHECK(named_entity(h, "popover_button") != nullptr);
  const float mid = panel->get<HasOpacity>().value;
  CHECK(mid > 0.f && mid < 0.9f);
  open = true;
  h.begin_frame(); emit(); h.layout_only();
  CHECK(std::fabs(panel->get<HasOpacity>().value - mid) < 0.15f);
  for (int i = 0; i < 45; i++) { h.begin_frame(); emit(); h.layout_only(); }
  CHECK_APPROX(panel->get<HasOpacity>().value, 1.f);
}

TEST(reduced_motion_menus_fade_quickly_without_growing) {
  motion::set_reduced(true);
  ImmTestHarness h;
  h.context().dt = 1.f / 60.f;
  bool open = true;
  auto emit = [&] {
    return context_menu(h.context(), mk(h.root(), 0), sample(),
                        Vector2Type{100, 100}, open,
                        ComponentConfig{}.with_size(
                            ComponentSize{pixels(180), pixels(28)}),
                        slow_menu());
  };
  h.begin_frame(); emit(); h.layout_only();
  Entity *panel = named_entity(h, "menu_list");
  for (int i = 0; i < 4; i++) { h.begin_frame(); emit(); h.layout_only(); }
  CHECK(panel != nullptr);
  if (panel) {
    CHECK_APPROX(panel->get<HasUIModifiers>().scale, 1.f);
    CHECK(panel->get<HasOpacity>().value > 0.f);
    CHECK(panel->get<HasOpacity>().value < 1.f);
    for (int i = 0; i < 8; i++) { h.begin_frame(); emit(); h.layout_only(); }
    CHECK_APPROX(panel->get<HasOpacity>().value, 1.f); // 150ms, not 600
  }
  motion::set_reduced(false);
}

TEST(without_motion_a_menu_still_pops_and_vanishes) {
  ImmTestHarness h;
  h.context().dt = 1.f / 60.f;
  bool open = true;
  auto emit = [&] {
    return context_menu(h.context(), mk(h.root(), 0), sample(),
                        Vector2Type{100, 100}, open,
                        ComponentConfig{}.with_size(
                            ComponentSize{pixels(180), pixels(28)}));
  };
  h.begin_frame(); emit(); h.layout_only();
  Entity *panel = named_entity(h, "menu_list");
  CHECK(panel != nullptr);
  if (!panel) return;
  CHECK_APPROX(panel->get<HasOpacity>().value, 1.f);
  h.begin_frame(); emit(); h.layout_only();
  h.context().set_focus(h.root().id);
  h.begin_frame(); emit(); h.layout_only();
  CHECK(!open);
  CHECK(panel->has<ShouldHide>());
}

int main() { return ui_test::run_registered_tests("menu"); }

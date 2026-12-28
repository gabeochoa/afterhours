#include "ui_test_harness.h"
#include <afterhours/src/plugins/ui/breadcrumbs.h>

#include <afterhours/src/graphics.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

struct BreadcrumbsFixture {
  ImmTestHarness h;
  std::array<std::string_view, 5> labels{"Home", "Library", "Books",
                                         "Fiction", "Dune"};
  size_t current = 2;
  Entity *self = nullptr;

  ElementResult build(ComponentConfig config = ComponentConfig{},
                      std::string_view separator = ">") {
    h.begin_frame();
    auto result = breadcrumbs(h.context(), mk(h.root(), 0), labels, current,
                              config, separator);
    h.layout_only();
    self = &result.ent();
    return result;
  }

  Entity *find(const std::string &name) {
    Entity *found = nullptr;
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        found = e.get();
    return found;
  }

  bool click(const std::string &name,
             ComponentConfig config = ComponentConfig{}) {
    Entity *target = find(name);
    if (!target || !target->has<HasClickListener>())
      return false;
    target->get<HasClickListener>().down = true;
    auto result = build(config);
    target->get<HasClickListener>().down = false;
    return static_cast<bool>(result);
  }

  Entity *by_id(EntityID id) {
    for (const auto &e : h.coll.get_entities())
      if (e && e->id == id)
        return e.get();
    return nullptr;
  }

  std::vector<Entity *> children() {
    std::vector<Entity *> out;
    if (!self)
      return out;
    for (EntityID id : self->get<UIComponent>().children)
      if (Entity *e = by_id(id))
        out.push_back(e);
    return out;
  }

  Entity *child_named(const std::string &name) {
    for (Entity *e : children())
      if (e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        return e;
    return nullptr;
  }

  int current_count() {
    int count = 0;
    for (Entity *e : children())
      if (e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == "breadcrumb_current")
        ++count;
    return count;
  }

  std::vector<std::string> crumb_labels() {
    std::vector<std::string> out;
    for (Entity *e : children()) {
      if (!e->has<UIComponentDebug>() || !e->has<HasLabel>())
        continue;
      std::string name = e->get<UIComponentDebug>().name();
      if (name.rfind("breadcrumb_separator_", 0) == 0)
        continue;
      out.push_back(e->get<HasLabel>().label);
    }
    return out;
  }
};

} // namespace

TEST(breadcrumbs_renders_current_and_crumbs) {
  BreadcrumbsFixture f;
  auto result = f.build();
  CHECK(!result);
  CHECK(f.current == 2);
  CHECK(result.as<int>() == 2);

  Entity *current = f.find("breadcrumb_current");
  CHECK(current != nullptr);
  if (current) {
    CHECK(current->has<HasLabel>());
    CHECK(current->get<HasLabel>().label == "Books");
  }
  for (size_t i = 0; i < f.labels.size(); ++i) {
    if (i == f.current)
      continue;
    Entity *crumb = f.find("breadcrumb_" + std::to_string(i));
    CHECK(crumb != nullptr);
    if (crumb) {
      CHECK(crumb->has<HasLabel>());
      CHECK(crumb->get<HasLabel>().label == f.labels[i]);
      CHECK(crumb->has<HasClickListener>());
    }
  }
}

TEST(breadcrumbs_root_is_a_group_with_current_value) {
  BreadcrumbsFixture f;
  f.build();
  CHECK(f.self != nullptr);
  CHECK(f.self->has<HasAccessibility>());
  if (f.self->has<HasAccessibility>()) {
    auto &a11y = f.self->get<HasAccessibility>();
    CHECK(a11y.role == AccessibleRole::Group);
    CHECK(a11y.value == "Books");
  }
}

TEST(breadcrumbs_click_ancestor_then_later_crumb) {
  BreadcrumbsFixture f;
  CHECK(!f.build());
  CHECK(f.click("breadcrumb_0"));
  CHECK(f.current == 0);
  CHECK(f.click("breadcrumb_4"));
  CHECK(f.current == 4);
  CHECK(!f.build());
  CHECK(f.current == 4);
}

TEST(breadcrumbs_click_frame_renders_one_current) {
  BreadcrumbsFixture f;
  CHECK(!f.build());
  CHECK(f.current_count() == 1);

  CHECK(f.click("breadcrumb_0"));
  CHECK(f.current == 0);
  CHECK(f.children().size() == 10);  // + the zero-size menu holder
  CHECK(f.current_count() == 1);
  Entity *current = f.child_named("breadcrumb_current");
  CHECK(current != nullptr);
  if (current) {
    CHECK(current->get<HasLabel>().label == "Books");
    CHECK(!current->has<HasClickListener>());
    CHECK(current->get<HasAccessibility>().role == AccessibleRole::Text);
  }
  CHECK(f.child_named("breadcrumb_2") == nullptr);
  Entity *clicked = f.child_named("breadcrumb_0");
  CHECK(clicked != nullptr);
  if (clicked)
    CHECK(clicked->has<HasClickListener>());
  std::vector<std::string> expected_labels{"Home", "Library", "Books",
                                           "Fiction", "Dune"};
  CHECK(f.crumb_labels() == expected_labels);
  CHECK(f.self->get<HasAccessibility>().value == "Books");

  CHECK(!f.build());
  CHECK(f.current_count() == 1);
  current = f.child_named("breadcrumb_current");
  CHECK(current != nullptr);
  if (current)
    CHECK(current->get<HasLabel>().label == "Home");
  Entity *books = f.child_named("breadcrumb_2");
  CHECK(books != nullptr);
  if (books) {
    CHECK(books->get<HasLabel>().label == "Books");
    CHECK(books->has<HasClickListener>());
  }
  CHECK(f.self->get<HasAccessibility>().value == "Home");
}

TEST(breadcrumbs_forward_click_frame_renders_one_current) {
  BreadcrumbsFixture f;
  f.current = 0;
  CHECK(!f.build());
  CHECK(f.current_count() == 1);

  CHECK(f.click("breadcrumb_4"));
  CHECK(f.current == 4);
  CHECK(f.children().size() == 10);  // + the zero-size menu holder
  CHECK(f.current_count() == 1);
  Entity *current = f.child_named("breadcrumb_current");
  CHECK(current != nullptr);
  if (current)
    CHECK(current->get<HasLabel>().label == "Home");
  CHECK(f.child_named("breadcrumb_0") == nullptr);
  Entity *clicked = f.child_named("breadcrumb_4");
  CHECK(clicked != nullptr);
  if (clicked)
    CHECK(clicked->has<HasClickListener>());
  CHECK(f.self->get<HasAccessibility>().value == "Home");

  CHECK(!f.build());
  CHECK(f.current_count() == 1);
  current = f.child_named("breadcrumb_current");
  CHECK(current != nullptr);
  if (current)
    CHECK(current->get<HasLabel>().label == "Dune");
  CHECK(f.child_named("breadcrumb_0") != nullptr);
  CHECK(f.self->get<HasAccessibility>().value == "Dune");
}

TEST(breadcrumbs_current_is_not_a_button) {
  BreadcrumbsFixture f;
  CHECK(!f.build());
  Entity *current = f.find("breadcrumb_current");
  CHECK(current != nullptr);
  if (current) {
    CHECK(!current->has<HasClickListener>());
    auto &a11y = current->get<HasAccessibility>();
    CHECK(a11y.role == AccessibleRole::Text);
    CHECK(a11y.name == "Books");
  }
  CHECK(!f.build());
  CHECK(f.current == 2);
}

TEST(breadcrumbs_empty_is_safe) {
  ImmTestHarness h;
  std::vector<std::string> labels;
  size_t current = 0;
  h.begin_frame();
  auto result = breadcrumbs(h.context(), mk(h.root(), 0), labels, current,
                            ComponentConfig{}.with_debug_name("crumbs"));
  CHECK(!result);
  CHECK(h.find("breadcrumb_current") == nullptr);
  CHECK(h.find("breadcrumb_0") == nullptr);
}

TEST(breadcrumbs_one_item_is_current_only) {
  ImmTestHarness h;
  std::array<std::string_view, 1> labels{"Home"};
  size_t current = 0;
  h.begin_frame();
  auto result = breadcrumbs(h.context(), mk(h.root(), 0), labels, current,
                            ComponentConfig{}.with_debug_name("crumbs"));
  h.layout_only();
  CHECK(!result);
  CHECK(current == 0);
  UIComponent *root = h.find("crumbs");
  CHECK(root != nullptr);
  if (root)
    CHECK(root->children.size() == 2);  // the crumb and the menu holder
  UIComponent *only = h.find("breadcrumb_current");
  CHECK(only != nullptr);
  CHECK(h.find("breadcrumb_separator_0") == nullptr);
  CHECK(h.find("breadcrumb_0") == nullptr);
}

TEST(breadcrumbs_stale_index_clamps) {
  BreadcrumbsFixture f;
  f.current = 99;
  auto result = f.build();
  CHECK(f.current == 4);
  CHECK(result.as<int>() == 4);
  Entity *current = f.find("breadcrumb_current");
  CHECK(current != nullptr);
  if (current)
    CHECK(current->get<HasLabel>().label == "Dune");
}

TEST(breadcrumbs_disabled_ignores_clicks) {
  BreadcrumbsFixture f;
  auto config = ComponentConfig{}.with_disabled(true);
  CHECK(!f.build(config));
  CHECK(!f.click("breadcrumb_0", config));
  CHECK(f.current == 2);
}

TEST(breadcrumbs_separators_count_order_and_geometry) {
  BreadcrumbsFixture f;
  f.build(ComponentConfig{}.with_debug_name("crumbs"), "/");

  Entity *root_ent = f.find("crumbs");
  CHECK(root_ent != nullptr);
  if (!root_ent)
    return;
  UIComponent *root = &root_ent->get<UIComponent>();
  // 5 crumbs + 4 separators + the zero-size menu holder menu_list needs
  // in place before the first dropdown opens.
  CHECK(root->children.size() == 10);

  float prev_right = -1.f;
  for (size_t i = 0; i + 1 < f.labels.size(); ++i) {
    Entity *sep_ent =
        f.find("breadcrumb_separator_" + std::to_string(i));
    UIComponent *sep = sep_ent ? &sep_ent->get<UIComponent>() : nullptr;
    CHECK(sep != nullptr);
    if (!sep)
      continue;
    CHECK(sep->rect().x >= prev_right - 0.5f);
    CHECK(sep->rect().width > 0.f);
    CHECK(sep->rect().height > 0.f);
    prev_right = sep->rect().x + sep->rect().width;
  }

  auto cmp_of = [](Entity *e) -> UIComponent * {
    return e ? &e->get<UIComponent>() : nullptr;
  };
  UIComponent *first = cmp_of(f.find("breadcrumb_0"));
  UIComponent *sep0 = cmp_of(f.find("breadcrumb_separator_0"));
  UIComponent *second = cmp_of(f.find("breadcrumb_1"));
  UIComponent *current = cmp_of(f.find("breadcrumb_current"));
  CHECK(first && sep0 && second && current);
  if (first && sep0 && second && current) {
    CHECK(sep0->rect().x > first->rect().x);
    CHECK(sep0->rect().x + sep0->rect().width <= second->rect().x + 0.5f);
    CHECK_APPROX(sep0->rect().y, first->rect().y);
    CHECK_APPROX(current->rect().y, first->rect().y);
    CHECK(current->rect().x > second->rect().x);
  }
}

TEST(breadcrumbs_custom_separator_text) {
  BreadcrumbsFixture f;
  f.build(ComponentConfig{}, " / ");
  Entity *sep = f.find("breadcrumb_separator_0");
  CHECK(sep != nullptr);
  if (sep) {
    CHECK(sep->has<HasLabel>());
    CHECK(sep->get<HasLabel>().label == " / ");
  }
}

TEST(breadcrumbs_crumbs_shrink_to_content) {
  BreadcrumbsFixture f;
  f.build(ComponentConfig{}.with_debug_name("crumbs"));
  Entity *root_ent = f.find("crumbs");
  Entity *crumb_ent = f.find("breadcrumb_0");
  CHECK(root_ent && crumb_ent);
  UIComponent *root = root_ent ? &root_ent->get<UIComponent>() : nullptr;
  UIComponent *crumb = crumb_ent ? &crumb_ent->get<UIComponent>() : nullptr;
  if (root && crumb) {
    CHECK(crumb->rect().width > 0.f);
    CHECK(crumb->rect().width < 150.f);
    CHECK(root->rect().width < 800.f);
    CHECK(root->rect().height > 0.f);
    CHECK(root->rect().height <= 48.f);
  }
}

// ---------------------------------------------------------------------------
// WP-P08: middle collapse, the crumbs it hid, sibling dropdowns, keyboard.
// The keyboard case runs HandleClicks and HandleTrayNavigation for real
// rather than poking a row's click flag, since the tray is the claim.
// ---------------------------------------------------------------------------

namespace {

using Action = ui_test::TestInputAction;

struct Trail {
  ImmTestHarness h;
  std::vector<BreadcrumbItem> items;
  size_t current = 5;
  ComponentConfig config = ComponentConfig{}.with_debug_name("crumbs");
  BreadcrumbConfig options;
  float wrapper_w = 0.f;
  bool changed = false;
  std::vector<std::pair<size_t, size_t>> sibling_calls;

  Trail() {
    items = {
        {.label = "Home"},
        {.label = "Documents"},
        {.label = "Writing"},
        {.label = "Quarterly reports"},
        {.label = "Drafts", .siblings = {"Archive", "Drafts", "Published"}},
        {.label = "Tuesday notes",
         .siblings = {"Monday notes", "Tuesday notes", "Wednesday notes",
                      "Appendix"}},
    };
    options.on_sibling = [this](size_t segment, size_t sibling) {
      sibling_calls.emplace_back(segment, sibling);
      // What an app does: rewrite the segment, drop what hung below it.
      items[segment].label = items[segment].siblings[sibling];
      items.resize(segment + 1);
    };
  }

  bool frame() {
    h.begin_frame();
    h.context().render_cmds.clear();  // BeginUIContextManager, in an app
    Entity *parent = &h.root();
    if (wrapper_w > 0.f) {
      auto bar = div(h.context(), mk(h.root(), 9),
                     ComponentConfig{}
                         .with_size(ComponentSize{pixels(wrapper_w), pixels(40.f)})
                         .with_debug_name("bar"));
      parent = &bar.ent();
    }
    changed = breadcrumbs(h.context(), mk(*parent, 0), items, current, config,
                          ">", options);
    h.layout_only(false, {800, 600}, h.context().theme.ui_scale);
    for (const auto &e : h.coll.get_entities())
      if (e && e->has<HasClickListener>())
        e->get<HasClickListener>().down = false;
    h.context().mouse.just_pressed = false;
    return changed;
  }

  void walk(Entity &e, std::vector<Entity *> &out) {
    // A dismissed menu stays in the tree for that frame with ShouldHide,
    // which is how the renderer knows not to paint it.
    if (e.has<ShouldHide>() || (e.has<UIComponent>() && e.get<UIComponent>().should_hide))
      return;
    out.push_back(&e);
    if (!e.has<UIComponent>())
      return;
    for (EntityID id : e.get<UIComponent>().children) {
      auto child = UICollectionHolder::getEntityForID(id);
      if (child.valid())
        walk(child.asE(), out);
    }
  }
  Entity *find(const std::string &name) {
    std::vector<Entity *> tree;
    walk(h.root(), tree);
    for (Entity *e : tree)
      if (e->has<UIComponentDebug>() &&
          e->get<UIComponentDebug>().name() == name)
        return e;
    return nullptr;
  }
  std::string label(const std::string &name) {
    Entity *e = find(name);
    return e && e->has<HasLabel>() ? e->get<HasLabel>().label : std::string{};
  }
  RectangleType rect(const std::string &name) {
    Entity *e = find(name);
    return e ? e->get<UIComponent>().rect() : RectangleType{};
  }
  bool click(const std::string &name) {
    Entity *e = find(name);
    if (!e || !e->has<HasClickListener>())
      return false;
    e->get<HasClickListener>().down = true;
    return frame();
  }
  // Everything the trail drew, not counting the zero-size menu holder or
  // a dropdown hanging below it.
  float extent() {
    Entity *root = find("crumbs");
    if (!root)
      return 0.f;
    const float left = root->get<UIComponent>().rect().x;
    float right = left;
    for (EntityID id : root->get<UIComponent>().children) {
      auto child = UICollectionHolder::getEntityForID(id);
      if (!child.valid() || !child.asE().has<UIComponentDebug>())
        continue;
      if (child.asE().get<UIComponentDebug>().name() == "menu_root")
        continue;
      const auto r = child.asE().get<UIComponent>().rect();
      right = std::max(right, r.x + r.width);
    }
    return right - left;
  }
  void width(float w) {
    config.with_size(ComponentSize{pixels(w), pixels(36.f)});
  }
};

struct SingletonContext {
  explicit SingletonContext(ImmTestHarness &h) {
    EntityHelper::registerSingleton<UIContext<Action>>(h.context_entity());
  }
  ~SingletonContext() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<Action>>());
  }
};

}  // namespace

TEST(unbounded_trail_keeps_every_crumb_and_adds_chevrons_where_useful) {
  Trail t;
  t.frame();
  CHECK(t.find("breadcrumb_0") != nullptr);
  CHECK(t.find("breadcrumb_3") != nullptr);
  CHECK(t.label("breadcrumb_current") == "Tuesday notes");
  CHECK(t.find("breadcrumb_overflow_1") == nullptr);
  CHECK(t.find("breadcrumb_siblings_4") != nullptr);
  CHECK(t.find("breadcrumb_siblings_5") != nullptr);
  CHECK(t.find("breadcrumb_siblings_0") == nullptr);  // no siblings

  Trail plain;
  plain.options.on_sibling = nullptr;
  plain.frame();
  CHECK(plain.find("breadcrumb_siblings_5") == nullptr);
}

TEST(a_narrow_trail_collapses_the_middle_and_still_offers_it) {
  Trail t;
  t.width(420.f);
  t.frame();
  t.frame();
  CHECK(t.find("breadcrumb_0") != nullptr);              // Home survives
  CHECK(t.label("breadcrumb_current") == "Tuesday notes");
  CHECK(t.find("breadcrumb_4") != nullptr);              // its parent too
  CHECK(t.find("breadcrumb_1") == nullptr);
  CHECK(t.find("breadcrumb_3") == nullptr);
  CHECK(t.label("breadcrumb_overflow_1") == "...");
  CHECK(t.extent() <= 420.5f);

  CHECK(!t.click("breadcrumb_overflow_1"));  // opening isn't a change
  CHECK(t.label("menu_item_0") == "Documents");
  CHECK(t.label("menu_item_1") == "Writing");
  CHECK(t.label("menu_item_2") == "Quarterly reports");
  CHECK(t.click("menu_item_1"));
  CHECK(t.current == 2);
  CHECK(t.find("menu_list") == nullptr);
}

TEST(the_current_crumb_survives_in_the_middle_and_at_absurd_widths) {
  Trail t;
  t.items.push_back({.label = "Figures"});
  t.items.push_back({.label = "Final"});
  t.current = 3;  // Quarterly reports, with crumbs on both sides
  t.width(320.f);
  t.frame();
  CHECK(t.label("breadcrumb_current") == "Quarterly reports");
  CHECK(t.find("breadcrumb_0") != nullptr);
  CHECK(t.extent() <= 320.5f);

  Trail tiny;
  tiny.width(180.f);
  tiny.frame();
  CHECK(tiny.find("breadcrumb_0") != nullptr);
  CHECK(tiny.label("breadcrumb_current") == "Tuesday notes");
  CHECK(tiny.find("breadcrumb_overflow_1") != nullptr);
  CHECK(tiny.extent() <= 180.5f);
  // Ellipsized, not merely clipped, so the truncation is visible.
  Entity *current = tiny.find("breadcrumb_current");
  CHECK(current && current->has<HasLabel>());
  if (current && current->has<HasLabel>())
    CHECK(current->get<HasLabel>().text_overflow == TextOverflow::Ellipsis);
}

TEST(expand_and_percent_trails_take_their_width_from_the_bar) {
  Trail t;
  t.wrapper_w = 420.f;
  t.config.with_size(ComponentSize{expand(), pixels(36.f)});
  t.frame();
  t.frame();  // the parent has a rect now
  CHECK(t.find("breadcrumb_overflow_1") != nullptr);
  CHECK(t.extent() <= 420.5f);

  Trail wide;
  wide.wrapper_w = 780.f;
  wide.config.with_size(ComponentSize{expand(), pixels(36.f)});
  wide.frame();
  wide.frame();
  CHECK(wide.find("breadcrumb_overflow_1") == nullptr);

  Trail pct;
  pct.wrapper_w = 700.f;
  pct.config.with_size(ComponentSize{percent(0.6f), pixels(36.f)});
  pct.frame();
  pct.frame();
  CHECK(pct.find("breadcrumb_overflow_1") != nullptr);
}

TEST(labels_only_trails_collapse_the_same_way) {
  ImmTestHarness h;
  std::vector<std::string> labels{"Home", "Documents", "Writing",
                                  "Quarterly reports", "Drafts",
                                  "Tuesday notes"};
  size_t current = 5;
  auto frame = [&] {
    h.begin_frame();
    h.context().render_cmds.clear();
    bool changed = breadcrumbs(
        h.context(), mk(h.root(), 0), labels, current,
        ComponentConfig{}
            .with_size(ComponentSize{pixels(400.f), pixels(36.f)})
            .with_debug_name("crumbs"));
    h.layout_only();
    return changed;
  };
  frame();
  CHECK(h.find("breadcrumb_overflow_1") != nullptr);
  CHECK(h.find("breadcrumb_current") != nullptr);
  auto *more = h.find("breadcrumb_overflow_1");
  UICollectionHolder::getEntityForID(more->id)
      .asE()
      .get<HasClickListener>()
      .down = true;
  frame();
  CHECK(h.find("menu_item_0") != nullptr);
}

TEST(sibling_dropdown_marks_where_you_are_and_rewrites_the_path) {
  Trail t;
  t.frame();
  t.frame();
  CHECK(!t.click("breadcrumb_siblings_5"));
  CHECK(t.label("menu_item_0") == "Monday notes");
  CHECK(t.label("menu_item_1") == "Tuesday notes");
  CHECK(t.find("menu_mark_1") != nullptr);  // the radio dot
  CHECK(t.find("menu_mark_0") == nullptr);
  // Under the segment, on screen.
  const auto menu = t.rect("menu_list");
  CHECK(menu.y >= t.rect("crumbs").y + 30.f);
  CHECK(menu.x + menu.width <= 800.5f);

  CHECK(t.click("menu_item_2"));  // Wednesday notes
  CHECK(t.sibling_calls.size() == 1);
  CHECK(t.sibling_calls[0] == std::make_pair(size_t(5), size_t(2)));
  CHECK(t.current == 5);
  t.frame();
  CHECK(t.label("breadcrumb_current") == "Wednesday notes");

  // Picking the sibling you're already in changes nothing.
  Trail same;
  same.frame();
  same.click("breadcrumb_siblings_4");
  CHECK(!same.click("menu_item_1"));  // Drafts itself
  CHECK(same.sibling_calls.empty());
  CHECK(same.current == 5);

  // Picking an ancestor's sibling moves you onto that ancestor.
  Trail up;
  up.frame();
  up.click("breadcrumb_siblings_4");
  CHECK(up.click("menu_item_2"));  // Published
  CHECK(up.current == 4);
  up.frame();
  CHECK(up.label("breadcrumb_current") == "Published");
}

TEST(disabled_trails_open_nothing_and_a_resize_closes_a_stale_menu) {
  Trail t;
  t.config.with_disabled(true);
  t.frame();
  t.click("breadcrumb_siblings_5");
  CHECK(t.find("menu_list") == nullptr);
  CHECK(t.sibling_calls.empty());

  Trail r;
  r.frame();
  r.click("breadcrumb_siblings_4");
  CHECK(r.find("menu_list") != nullptr);
  r.width(190.f);  // Drafts no longer fits
  r.frame();
  CHECK(r.find("breadcrumb_4") == nullptr);
  CHECK(r.find("menu_list") == nullptr);
}

TEST(a_long_sibling_list_stays_on_screen) {
  Trail t;
  t.items[5].siblings.clear();
  for (int i = 0; i < 30; ++i)
    t.items[5].siblings.push_back("Draft number " + std::to_string(i + 1));
  t.items[5].sibling_index = 7;
  t.frame();
  t.click("breadcrumb_siblings_5");
  const auto menu = t.rect("menu_list");
  CHECK(menu.height > 0.f);
  CHECK(menu.y + menu.height <= 600.5f);
  Entity *list = t.find("menu_list");
  CHECK(list && list->has<HasScrollView>());
}

TEST(keyboard_opens_walks_picks_and_escape_gives_focus_back) {
  Trail t;
  t.width(520.f);
  t.frame();
  t.frame();
  Entity *chevron = t.find("breadcrumb_siblings_5");
  CHECK(chevron != nullptr);
  if (!chevron) return;
  const EntityID chevron_id = chevron->id;
  SingletonContext singleton(t.h);

  // Enter on the focused chevron, through the real click system.
  t.h.context().set_focus(chevron_id);
  t.h.context().last_action = Action::WidgetPress;
  HandleClicks<Action> clicks;
  clicks.once(0.f);
  clicks.for_each_with(*chevron, chevron->get<UIComponent>(),
                       chevron->get<HasClickListener>(), 0.f);
  t.frame();
  Entity *panel = t.find("menu_list");
  CHECK(panel != nullptr);
  if (!panel) return;
  CHECK(t.h.context().focus_id == panel->id);
  // Selection starts on the sibling you're in, not at the top.
  CHECK(panel->get<HasTray>().selection_index == 1);

  HandleTrayNavigation<Action> nav;
  nav.once(0.f);
  t.h.context().last_action = Action::WidgetDown;
  nav.for_each_with(*panel, panel->get<UIComponent>(), panel->get<HasTray>(),
                    0.f);
  CHECK(panel->get<HasTray>().selection_index == 2);
  t.h.context().last_action = Action::WidgetUp;
  nav.for_each_with(*panel, panel->get<UIComponent>(), panel->get<HasTray>(),
                    0.f);
  CHECK(panel->get<HasTray>().selection_index == 1);

  // Escape closes it and the chevron gets focus back.
  t.h.context().last_action = Action::MenuBack;
  t.frame();
  CHECK(t.find("menu_list") == nullptr);
  CHECK(t.h.context().focus_id == chevron_id);
  CHECK(t.sibling_calls.empty());

  // Reopen, walk down one, and press Enter on the tray.
  chevron = t.find("breadcrumb_siblings_5");
  t.h.context().set_focus(chevron->id);
  t.h.context().last_action = Action::WidgetPress;
  clicks.for_each_with(*chevron, chevron->get<UIComponent>(),
                       chevron->get<HasClickListener>(), 0.f);
  t.frame();
  panel = t.find("menu_list");
  CHECK(panel != nullptr);
  if (!panel) return;
  t.h.context().last_action = Action::WidgetDown;
  nav.for_each_with(*panel, panel->get<UIComponent>(), panel->get<HasTray>(),
                    0.f);
  t.h.context().last_action = Action::WidgetPress;
  clicks.for_each_with(*panel, panel->get<UIComponent>(),
                       panel->get<HasClickListener>(), 0.f);
  nav.for_each_with(*panel, panel->get<UIComponent>(), panel->get<HasTray>(),
                    0.f);
  CHECK(t.frame());
  CHECK(t.sibling_calls.size() == 1);
  CHECK(t.sibling_calls[0] == std::make_pair(size_t(5), size_t(2)));
}

TEST(gap_and_adaptive_scaling_are_in_the_budget) {
  Trail t;
  t.width(420.f);
  t.config.with_gap(pixels(10.f));
  t.frame();
  CHECK(t.find("breadcrumb_overflow_1") != nullptr);
  CHECK(t.extent() <= 420.5f);

  Trail a;
  a.h.context().scaling_mode = ScalingMode::Adaptive;
  a.h.context().theme.ui_scale = 1.5f;
  a.h.context().set_theme(a.h.context().theme);
  a.width(420.f);  // logical, so 630 screen pixels
  a.frame();
  a.frame();
  CHECK(a.label("breadcrumb_current") == "Tuesday notes");
  CHECK(a.extent() <= 630.5f);
  a.h.context().theme.ui_scale = 1.f;
  a.h.context().set_theme(a.h.context().theme);
}

TEST(render_collapsed_trail_with_sibling_dropdown_to_png) {
  ImmTestHarness h;
  std::vector<BreadcrumbItem> items{
      {.label = "Home"},
      {.label = "Documents"},
      {.label = "Writing"},
      {.label = "Quarterly reports"},
      {.label = "Drafts", .siblings = {"Archive", "Drafts", "Published"}},
      {.label = "Tuesday notes",
       .siblings = {"Monday notes", "Tuesday notes", "Wednesday notes",
                    "Appendix"}},
  };
  size_t current = 5;
  BreadcrumbConfig options;
  options.on_sibling = [](size_t, size_t) {};
  bool open_it = false;

  auto frame = [&] {
    h.begin_frame();
    h.context().render_cmds.clear();
    auto screen = div(h.context(), mk(h.root(), 0),
                      ComponentConfig{}
                          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
                          .with_background(Theme::Usage::Background)
                          .with_flex_direction(FlexDirection::Column)
                          .with_debug_name("screen"));
    auto bar = div(h.context(), mk(screen.ent(), 0),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(800.f), pixels(64.f)})
                       .with_background(Theme::Usage::Surface)
                       .with_flex_direction(FlexDirection::Row)
                       .with_align_items(AlignItems::Center)
                       .with_padding(Padding::horizontal(pixels(20.f)))
                       .with_gap(pixels(16.f))
                       .with_debug_name("toolbar"));
    breadcrumbs(h.context(), mk(bar.ent(), 0), items, current,
                ComponentConfig{}
                    .with_size(ComponentSize{pixels(520.f), pixels(38.f)})
                    .with_debug_name("crumbs"),
                ">", options);
    button(h.context(), mk(bar.ent(), 1),
           ComponentConfig{}
               .with_size(ComponentSize{pixels(92.f), pixels(36.f)})
               .with_label("Share"));
    const char *lines[] = {
        "The draft went out on Tuesday, and most of what came back was",
        "about the opening. Two readers wanted the numbers earlier;",
        "one wanted them gone entirely. The compromise is a short",
        "summary above the argument, with the detail kept in an",
        "appendix nobody has to read unless they disagree.",
        "",
        "Still open: who owns the migration, whether the old export",
        "path can go in the same release, and a date anyone believes.",
    };
    auto page = div(h.context(), mk(screen.ent(), 1),
                    ComponentConfig{}
                        .with_size(ComponentSize{pixels(800.f), pixels(536.f)})
                        .with_flex_direction(FlexDirection::Column)
                        .with_padding(Padding::all(pixels(36.f)))
                        .with_gap(pixels(6.f))
                        .with_transparent_bg());
    div(h.context(), mk(page.ent(), 0),
        ComponentConfig{}
            .with_size(ComponentSize{pixels(500.f), pixels(36.f)})
            .with_label("Tuesday notes")
            .with_font_size(pixels(26.f))
            .with_font_weight(colors::FontWeight::Bold)
            .with_alignment(TextAlignment::Left)
            .with_custom_text_color(h.context().theme.font)
            .with_transparent_bg());
    for (int i = 0; i < 8; ++i)
      div(h.context(), mk(page.ent(), 10 + i),
          ComponentConfig{}
              .with_size(ComponentSize{pixels(640.f), pixels(26.f)})
              .with_label(lines[i])
              .with_font_size(pixels(17.f))
              .with_alignment(TextAlignment::Left)
              .with_custom_text_color(h.context().theme.font_muted)
              .with_transparent_bg());
    h.layout_only();
    if (open_it) {
      open_it = false;
      if (auto *chevron = h.find("breadcrumb_siblings_5"))
        UICollectionHolder::getEntityForID(chevron->id)
            .asE()
            .get<HasClickListener>()
            .down = true;
    } else {
      for (const auto &e : h.coll.get_entities())
        if (e && e->has<HasClickListener>())
          e->get<HasClickListener>().down = false;
    }
  };

  frame();
  frame();
  open_it = true;
  frame();  // records the chevron press
  frame();  // the dropdown opens under a laid-out trail
  frame();
  CHECK(h.find("breadcrumb_overflow_1") != nullptr);
  CHECK(h.find("menu_list") != nullptr);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  const auto capture = [&](const char *path, bool batched) {
    graphics::begin_frame();
    graphics::clear_background(h.context().theme.background);
    if (batched)
      RenderBatched<Action>{}.for_each_with_derived(h.root(), h.context(),
                                                    fonts, 0.f);
    else
      RenderImm<Action>{}.for_each_with_derived(h.root(), h.context(), fonts,
                                                0.f);
    graphics::end_frame();
    auto png = capture_render_texture_png(graphics::get_render_texture());
    CHECK(png.has_value());
    if (!png) return;
    CHECK(png->bytes.size() > 1000);
    std::ofstream file(path, std::ios::binary);
    file.write(reinterpret_cast<const char *>(png->bytes.data()),
               static_cast<std::streamsize>(png->bytes.size()));
  };
  capture("/tmp/wordproc-wp-p08-breadcrumb-overflow.png", false);
  frame();
  capture("/tmp/wordproc-wp-p08-batched.png", true);
}


int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("breadcrumbs tests");
  graphics::shutdown();
  return result;
}

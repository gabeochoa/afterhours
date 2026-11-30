#include "ui_test_harness.h"

#include <array>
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
  CHECK(f.children().size() == 9);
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
  CHECK(f.children().size() == 9);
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
    CHECK(root->children.size() == 1);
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
  // 5 crumbs + 4 separators.
  CHECK(root->children.size() == 9);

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

int main() { return ui_test::run_registered_tests("breadcrumbs tests"); }

#include "ui_test_harness.h"

#include <afterhours/src/plugins/e2e_testing/test_input.h>
#include <afterhours/src/plugins/ui/text_input/component.h>
#include <afterhours/src/plugins/ui/text_input/text_area.h>

#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

struct Typing {
  Typing() {
    testing::test_input::reset_all();
    testing::test_input::detail::test_mode = true;
  }
  ~Typing() {
    testing::test_input::reset_all();
    testing::test_input::detail::test_mode = false;
  }
  void type(const std::string &text) {
    testing::test_input::reset_frame();
    testing::test_input::push_text(text);
  }
  void idle_frame() { testing::test_input::reset_frame(); }
};

Entity *find_by_name(const char *name) {
  for (const auto &e : UICollectionHolder::get().collection.get_entities())
    if (e && e->has<UIComponentDebug>() &&
        e->get<UIComponentDebug>().name() == name)
      return e.get();
  return nullptr;
}

struct Fields {
  ImmTestHarness h;
  std::string first;
  std::string second;
  bool first_disabled = false;
  bool first_readonly = false;
  bool show_second = false;
  Entity *second_outer = nullptr;

  void build() {
    h.begin_frame();
    imm::text_input(h.context(), mk(h.root(), 0), first,
                    ComponentConfig{}
                        .with_size({pixels(320), pixels(44)})
                        .with_disabled(first_disabled)
                        .with_readonly(first_readonly));
    if (show_second)
      second_outer =
          &imm::text_input(h.context(), mk(h.root(), 1), second,
                           ComponentConfig{}.with_size({pixels(320), pixels(44)}))
               .ent();
    h.layout_only();
  }
  void build_area() {
    h.begin_frame();
    text_input::text_area(h.context(), mk(h.root(), 0), first,
                          ComponentConfig{}
                              .with_size({pixels(320), pixels(120)})
                              .with_disabled(first_disabled));
    h.layout_only();
  }
  bool focus(const char *name) {
    Entity *inner = find_by_name(name);
    if (!inner) return false;
    h.context().set_focus(inner->id, FocusSource::Pointer);
    return true;
  }
  bool focus_second() {
    if (!second_outer) return false;
    h.context().set_focus(second_outer->id, FocusSource::Pointer);
    return true;
  }
};

} // namespace

TEST(typing_at_a_disabled_field_does_not_land_later) {
  Typing t;
  Fields f;
  f.first_disabled = true;
  f.build();
  CHECK(f.focus("text_input_field"));

  t.type("abc");
  f.build();
  CHECK(f.first.empty()); // a disabled field shows nothing, as before
  t.idle_frame();
  f.build();

  f.first_disabled = false;
  CHECK(f.focus("text_input_field"));
  t.type("d");
  f.build();
  CHECK(f.first == "d"); // not "abcd"
}

TEST(a_sheet_covered_card_keeps_nothing_for_later) {
  Typing t;
  Fields f;
  f.first_disabled = true;
  f.build_area();
  CHECK(f.focus("text_area_field"));
  t.type("leaked");
  f.build_area();
  CHECK(f.first.empty());

  f.first_disabled = false;
  CHECK(f.focus("text_area_field"));
  t.type("lands");
  f.build_area();
  CHECK(f.first == "lands");
}

TEST(typing_at_nothing_does_not_land_in_the_next_field) {
  Typing t;
  Fields f;
  t.type("wasd");
  t.idle_frame();
  f.build();
  CHECK(f.focus("text_input_field"));
  t.type("x");
  f.build();
  CHECK(f.first == "x");
}

TEST(a_run_does_not_cross_to_a_different_field) {
  Typing t;
  Fields f;
  f.show_second = true;
  f.first_disabled = true;
  f.build();
  CHECK(f.focus("text_input_field"));
  t.type("leaked");
  f.build();

  CHECK(f.focus_second());
  t.type("ok");
  f.build();
  CHECK(f.second == "ok");
  CHECK(f.first.empty());
}

TEST(typing_a_focused_field_can_read_still_arrives_whole) {
  Typing t;
  Fields f;
  f.build();
  CHECK(f.focus("text_input_field"));
  t.type("the quick brown fox");
  f.build();
  CHECK(f.first == "the quick brown fox");
  t.type(" jumps");
  f.build();
  CHECK(f.first == "the quick brown fox jumps");
}

TEST(a_readonly_field_still_drains_what_it_is_offered) {
  Typing t;
  Fields f;
  f.show_second = true;
  f.first = "fixed";
  f.first_readonly = true;
  f.build();
  CHECK(f.focus("text_input_field"));
  t.type("nope");
  f.build();
  CHECK(f.first == "fixed");
  CHECK(f.focus_second());
  t.type("y");
  f.build();
  CHECK(f.second == "y");
}

TEST(the_injector_drops_characters_and_keeps_queued_keys) {
  Typing t;
  testing::test_input::push_text("abc");
  testing::test_input::KeyPress key;
  key.is_char = false;
  key.key = keys::ENTER;
  testing::test_input::detail::key_queue.push(key);
  testing::test_input::push_text("z");

  testing::test_input::reset_frame();
  CHECK(testing::test_input::detail::key_queue.size() == 1);
  CHECK(!testing::test_input::detail::key_queue.front().is_char);
  CHECK(testing::test_input::detail::key_queue.front().key == keys::ENTER);
  CHECK(input::get_char_pressed() == 0);
}

TEST(an_unread_run_is_gone_rather_than_partly_kept) {
  Typing t;
  testing::test_input::push_text("leaked");
  testing::test_input::reset_frame();
  CHECK(input::get_char_pressed() == 0);
  testing::test_input::push_text("d");
  CHECK(input::get_char_pressed() == 'd');
  CHECK(input::get_char_pressed() == 0);
}

int main() { return ui_test::run_registered_tests("char_queue_frame"); }

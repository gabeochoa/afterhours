// enum_table_test.cpp
// The one place that pays for magic_enum scans of library enums, so no
// other TU has to.
//
// Library enums carry written-down tables and switches (src/enum_table.h),
// which can drift: an enumerator added without its spelling would write an
// empty theme key, an unnamed role in a dump, or a blank inspector line,
// and nothing would say so. Here each table is held against reflection,
// order and spelling included, so adding an enumerator fails this test by
// name. A game's own action enum still goes through magic_enum whole, which
// the sparse case at the end shows.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/layout_inspector.h>
#include <afterhours/src/plugins/ui_motion.h>

#include <functional>
#include <magic_enum/magic_enum.hpp>
#include <string>
#include <string_view>

using namespace afterhours;
using namespace afterhours::ui;
using ui_test::TestInputAction;

namespace {

// The snake case accessible_role_name used to derive at runtime.
std::string snake(std::string_view name) {
  std::string out;
  for (size_t i = 0; i < name.size(); i++) {
    char c = name[i];
    if (c >= 'A' && c <= 'Z') {
      if (i > 0)
        out.push_back('_');
      out.push_back(static_cast<char>(c - 'A' + 'a'));
    } else {
      out.push_back(c);
    }
  }
  return out;
}

template <typename E, size_t N>
void check_table(const enum_table::Entry<E> (&table)[N], const char *what,
                 bool snake_case = false) {
  const auto values = magic_enum::enum_values<E>();
  if (N != values.size())
    std::fprintf(stderr, "        %s holds %zu of %zu enumerators\n", what, N,
                 values.size());
  CHECK(N == values.size());
  for (size_t i = 0; i < N && i < values.size(); i++) {
    CHECK(table[i].value == values[i]);
    const std::string want = snake_case
                                 ? snake(magic_enum::enum_name(values[i]))
                                 : std::string(magic_enum::enum_name(values[i]));
    if (table[i].name != want)
      std::fprintf(stderr, "        %s: '%s' should be '%s'\n", what,
                   std::string(table[i].name).c_str(), want.c_str());
    CHECK(table[i].name == want);
    CHECK(enum_table::name_of(table, values[i]) == table[i].name);
    CHECK(enum_table::index_of(table, values[i]) == i);
  }
}

template <typename E, typename Name> void check_switch(Name name) {
  for (E value : magic_enum::enum_values<E>())
    CHECK(name(value) == magic_enum::enum_name(value));
}

} // namespace

TEST(library_enum_tables_are_exhaustive) {
  check_table(translation::LANGUAGE_NAMES, "LANGUAGE_NAMES");
  check_table(Theme::USAGE_NAMES, "USAGE_NAMES");
  check_table(CLICK_ACTIVATION_MODE_NAMES, "CLICK_ACTIVATION_MODE_NAMES");
  check_table(HIGHLIGHT_MODE_NAMES, "HIGHLIGHT_MODE_NAMES");
  check_table(ACCESSIBLE_ROLE_NAMES, "ACCESSIBLE_ROLE_NAMES", true);

  CHECK(translation::language_name(translation::Language::Arabic) == "Arabic");
  CHECK(Theme::usage_name(Theme::Usage::FontMuted) == "FontMuted");
  CHECK(Theme::usage_name(static_cast<Theme::Usage>(999)).empty());
  CHECK(click_activation_mode_name(ClickActivationMode::Press) == "Press");
  CHECK(highlight_mode_name(HighlightMode::FollowsMostRecentInput) ==
        "FollowsMostRecentInput");

  // accessible_roles is a second list of the same enum, so hold it too.
  CHECK(std::size(accessible_roles) ==
        magic_enum::enum_count<AccessibleRole>());
  for (AccessibleRole role : magic_enum::enum_values<AccessibleRole>()) {
    AccessibleRole back = AccessibleRole::None;
    CHECK(accessible_role_from_name(accessible_role_name(role), back));
    CHECK(back == role);
  }
}

TEST(inspector_and_debug_switches_are_exhaustive) {
  LayoutInspector<TestInputAction> inspector(TestInputAction::None);
  check_switch<JustifyContent>(
      [&](JustifyContent v) { return inspector.enum_str(v); });
  check_switch<AlignItems>([&](AlignItems v) { return inspector.enum_str(v); });
  check_switch<SelfAlign>([&](SelfAlign v) { return inspector.enum_str(v); });
  check_switch<FlexWrap>([&](FlexWrap v) { return inspector.enum_str(v); });
  CHECK(inspector.enum_str(static_cast<FlexWrap>(999)).empty());

  CHECK(magic_enum::enum_count<UIComponentDebug::Type>() == 3);
  CHECK(UIComponentDebug(UIComponentDebug::Type::unknown).name() == "unknown");
  CHECK(UIComponentDebug("mine").name() == "mine");
  UIComponentDebug from_label(UIComponentDebug::Type::unknown);
  from_label.set_from_label("Save");
  CHECK(from_label.name() == "Save");
  CHECK(UIComponentDebug(static_cast<UIComponentDebug::Type>(999))
            .name()
            .empty());

  CHECK(ui_motion::kMotionProperties ==
        magic_enum::enum_count<ui_motion::MotionProperty>());
}

TEST(gamepad_buttons_all_have_a_name_and_an_icon) {
  for (auto button : magic_enum::enum_values<raylib::GamepadButton>()) {
    if (input::name_for_button(button).empty())
      std::fprintf(stderr, "        no name for %s\n",
                   std::string(magic_enum::enum_name(button)).c_str());
    CHECK(!input::name_for_button(button).empty());
    CHECK(!input::icon_for_button(button).empty());
  }
  // The friendly names stay, and the rest answer raylib's own spelling.
  CHECK(input::name_for_button(raylib::GAMEPAD_BUTTON_LEFT_FACE_UP) ==
        "D-Pad Up");
  CHECK(input::name_for_button(raylib::GAMEPAD_BUTTON_LEFT_TRIGGER_1) ==
        "GAMEPAD_BUTTON_LEFT_TRIGGER_1");
  CHECK(input::name_for_button(raylib::GAMEPAD_BUTTON_UNKNOWN) ==
        "GAMEPAD_BUTTON_UNKNOWN");
  CHECK(input::name_for_button(static_cast<raylib::GamepadButton>(999))
            .empty());
}

TEST(default_action_range_keeps_every_action) {
  CHECK(magic_enum::enum_count<DefaultAction>() == 28);
  CHECK(magic_enum::enum_cast<DefaultAction>("TextWordRight") ==
        DefaultAction::TextWordRight);
  CHECK(magic_enum::enum_cast<DefaultAction>("None") == DefaultAction::None);
  // Headroom, so an appended action is seen by the count above rather than
  // dropped by the range.
  CHECK(static_cast<int>(DefaultAction::TextWordRight) <
        magic_enum::customize::enum_range<DefaultAction>::max);
}

namespace {

// A game's enum, with values no library range would allow.
enum struct SparseAction { None = 0, WidgetNext = -100, WidgetDown = 100 };

} // namespace

TEST(user_enums_keep_the_full_range) {
  CHECK(magic_enum::enum_count<SparseAction>() == 3);
  CHECK(magic_enum::enum_name(SparseAction::WidgetNext) == "WidgetNext");
  CHECK(UIContext<SparseAction>::InputBitset{}.size() == 3);
}

int main() { return ui_test::run_registered_tests("enum tables"); }

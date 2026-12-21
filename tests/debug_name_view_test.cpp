// UIComponentDebug::name() returned std::string, copying the name that was
// sitting in the component. AddressSanitizer caught a consumer hashing
// freed heap through a string_view bound to that return value -- an app bug,
// and the one this signature invites, because a name reads like a stored
// field. The quieter cost was per frame: anything identifying a widget by
// name copied a heap string per candidate it examined.
//
// Pointer identity is the assertion, because equality of the characters is
// exactly what the copy also satisfied.

#include "ui_test_harness.h"

#include <string_view>
#include <type_traits>

using namespace afterhours;
using namespace afterhours::ui;
using ui_test::ImmTestHarness;

static_assert(std::is_same_v<decltype(std::declval<const UIComponentDebug &>()
                                          .name()),
                             std::string_view>);

TEST(a_custom_name_is_lent_not_copied) {
  // Long enough that no small-string optimisation can make a copy look free.
  const std::string long_name =
      "a_debug_name_long_enough_to_live_on_the_heap_for_certain";
  UIComponentDebug debug(long_name);
  const std::string_view view = debug.name();
  CHECK(view == long_name);
  CHECK(view.data() == debug.name_value.data());
  CHECK(view.size() == debug.name_value.size());

  // The fingerprint shape that dangled: keep the view, use it later.
  std::size_t hashed = std::hash<std::string_view>{}(view);
  CHECK(hashed == std::hash<std::string_view>{}(long_name));
  CHECK(view == long_name);
}

TEST(an_auto_label_name_is_the_stored_one_too) {
  UIComponentDebug debug(UIComponentDebug::Type::unknown);
  debug.set_from_label("Save the document before closing it");
  CHECK(debug.name().data() == debug.name_value.data());
  CHECK(debug.name() == "Save the document before closing it");
}

TEST(an_unnamed_widget_reads_as_its_enum_spelling_in_static_storage) {
  UIComponentDebug debug(UIComponentDebug::Type::unknown);
  UIComponentDebug other(UIComponentDebug::Type::unknown);
  CHECK(debug.name() == "unknown");
  CHECK(debug.name().data() == other.name().data());
  // Clearing a name goes back to the spelling rather than to an empty view
  // of a string that still holds the old one.
  debug.set("renamed");
  CHECK(debug.name() == "renamed");
  debug.set("");
  CHECK(debug.name() == "unknown");
}

TEST(lookups_by_name_still_find_the_widget) {
  ImmTestHarness h;
  auto box = imm::div(h.context(), imm::mk(h.root(), 0),
                      imm::ComponentConfig{}.with_debug_name(
                          "the_row_a_lookup_is_looking_for"));
  h.layout_only();
  CHECK(h.find("the_row_a_lookup_is_looking_for") != nullptr);
  CHECK(h.context().entity_by_debug_name("the_row_a_lookup_is_looking_for") ==
        box.ent().id);
  CHECK(h.find("no_such_row") == nullptr);
}

int main() { return ui_test::run_registered_tests("debug name view"); }

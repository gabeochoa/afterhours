// imm::default_component_size was a namespace-scope static in a header: one
// copy per translation unit, and the only mutable internal-linkage data
// symbol in the UI headers. Nothing wrote it, which was the problem -- the
// first consumer to set a house default at startup would have seen it work
// in the unit that set it, be ignored everywhere else, and gone looking for
// a layout bug.
//
// So the test is two units. One unit cannot tell static from inline.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;

namespace second_unit {
const void *default_size_address();
Vector2Type read_default_size();
void write_default_size(Vector2Type size);
} // namespace second_unit

TEST(both_units_hold_the_same_variable) {
  CHECK(static_cast<const void *>(&imm::default_component_size) ==
        second_unit::default_size_address());
  CHECK_APPROX(imm::default_component_size.x, 200.f);
  CHECK_APPROX(imm::default_component_size.y, 50.f);
}

TEST(a_write_in_one_unit_is_what_the_other_unit_sizes_from) {
  const Vector2Type before = imm::default_component_size;
  second_unit::write_default_size({320.f, 64.f});
  CHECK_APPROX(imm::default_component_size.x, 320.f);
  CHECK_APPROX(imm::default_component_size.y, 64.f);

  // And through the reader that made the copy matter: a config nobody sized
  // takes its size from this variable.
  const imm::ComponentConfig config;
  CHECK_APPROX(config.size.x_axis.value, 320.f);
  CHECK_APPROX(config.size.y_axis.value, 64.f);
  CHECK(config.size.is_default);

  imm::default_component_size = before;
  CHECK_APPROX(second_unit::read_default_size().x, before.x);
  CHECK_APPROX(second_unit::read_default_size().y, before.y);
}

int main() { return ui_test::run_registered_tests("default component size"); }

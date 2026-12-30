// A widget that hasn't been laid out yet sits at the origin. It used to keep
// whatever was in memory, so a menu's first frame could open where a deleted
// widget had been.
#include "ui_test_harness.h"

#include <cstring>
#include <new>

using namespace afterhours::ui;

TEST(new_widget_starts_at_the_origin) {
  alignas(UIComponent) unsigned char memory[sizeof(UIComponent)];
  std::memset(memory, 0x42, sizeof(memory));
  auto *widget = new (memory) UIComponent(7);
  CHECK(widget->rect().x == 0.f);
  CHECK(widget->rect().y == 0.f);
  widget->~UIComponent();
}

int main() { return ui_test::run_registered_tests("new widget position"); }

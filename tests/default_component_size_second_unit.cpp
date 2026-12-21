// The other translation unit for default_component_size_test. Nothing here
// is interesting except that it is a separate unit including the same
// header, which is the whole question.

#define AFTER_HOURS_USE_NONE
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/autolayout.h>
#include <afterhours/src/plugins/ui/component_init.h>

namespace second_unit {

const void *default_size_address() {
  return &afterhours::ui::imm::default_component_size;
}

Vector2Type read_default_size() {
  return afterhours::ui::imm::default_component_size;
}

void write_default_size(Vector2Type size) {
  afterhours::ui::imm::default_component_size = size;
}

} // namespace second_unit

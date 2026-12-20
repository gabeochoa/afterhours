#include <cassert>
#include <cstdio>
#include <string>

// The one relative library include left in the catalog, on purpose:
// <afterhours/...> arrives via -isystem, which would silence the pedantic
// warnings this example exists to promote to errors.
#include "../../../../src/graphics_common.h"

int main() {
  afterhours::graphics::RunConfig config;
  config.title = "built with -Werror=pedantic";
  std::printf("%s\n", config.title);
  assert(std::string(config.title) == "built with -Werror=pedantic");
  assert(config.width > 0 && config.height > 0);
  return 0;
}

#include <cstdio>

#include <afterhours/src/plugins/settings.h>

#include "systems/greeting.h"
#include "volume.h"

int main() {
  auto settings = json::parse(R"({"volume": 7})");
  std::printf("%s, volume %d\n", greeting(), settings.value("volume", 0));
  return default_volume() == 7 && settings.value("volume", 0) == 7 ? 0 : 1;
}

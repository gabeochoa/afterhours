#include <afterhours/src/plugins/units.h>

#include <cmath>
#include <cstdio>
#include <string>

using namespace afterhours::units;
static int run_count = 0, passed = 0;
static void eq(const std::string &got, const std::string &want) {
  ++run_count;
  if (got == want) ++passed;
  else std::fprintf(stderr, "  FAIL: got '%s' want '%s'\n", got.c_str(), want.c_str());
}
static void check(bool c, const char *what) {
  ++run_count;
  if (c) ++passed;
  else std::fprintf(stderr, "  FAIL: %s\n", what);
}

int main() {
  eq(format_distance(0, UnitSystem::Metric), "0.0 m");
  eq(format_distance(2.44, UnitSystem::Metric), "2.4 m");
  eq(format_distance(42.4, UnitSystem::Metric), "42 m");
  eq(format_distance(999.4, UnitSystem::Metric), "999 m");
  eq(format_distance(999.6, UnitSystem::Metric), "1.0 km");
  eq(format_distance(12345, UnitSystem::Metric), "12 km");
  eq(format_distance(-3.25, UnitSystem::Metric), "-3.2 m");
  eq(format_distance(-0.04, UnitSystem::Metric, 0), "0 m");
  eq(format_distance(0.3048, UnitSystem::Imperial), "1.0 ft");
  eq(format_distance(3.048, UnitSystem::Imperial), "10 ft");
  eq(format_distance(1609.344, UnitSystem::Imperial), "1.0 mi");
  // One foot short of a mile, rounded to no decimals, is a mile.
  eq(format_distance(1609.344 - 0.1, UnitSystem::Imperial), "1.0 mi");
  eq(format_distance(1500, UnitSystem::Imperial), "4921 ft");
  eq(format_distance(1234.5, UnitSystem::Metric, 2), "1.23 km");
  eq(format_distance(5, UnitSystem::Metric, 0), "5 m");
  eq(format_distance(5, UnitSystem::Metric, 99), "5.000000 m");
  eq(format_distance(std::nan(""), UnitSystem::Metric), "-");
  eq(format_distance(INFINITY, UnitSystem::Imperial), "-");

  eq(format_speed(0, UnitSystem::Metric), "0.0 km/h");
  eq(format_speed(10, UnitSystem::Metric), "36 km/h");
  eq(format_speed(26.8224, UnitSystem::Imperial), "60 mph");
  eq(format_speed(1.4, UnitSystem::Metric), "5.0 km/h");
  eq(format_speed(std::nan(""), UnitSystem::Imperial), "-");

  check(from_name(name(UnitSystem::Metric)) == UnitSystem::Metric, "metric roundtrips");
  check(from_name(name(UnitSystem::Imperial)) == UnitSystem::Imperial, "imperial roundtrips");
  check(!from_name("Metric"), "settings text is exact, not guessed");
  check(!from_name(""), "empty is no value");

  std::printf("units_test: %d/%d\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}

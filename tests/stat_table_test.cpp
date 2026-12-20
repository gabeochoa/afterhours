#include <afterhours/src/plugins/stat_table.h>
#include <limits>
#include <cstdio>
static int checks_run = 0, checks_passed = 0;
static void check_(bool c, const char *e, int l) {
  checks_run++;
  if (c) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check_(static_cast<bool>(e), #e, __LINE__)

using namespace afterhours;
enum class Stat { RoundLength, MaxOrders, Patience, Unset };
int main() {
  MixedStatTable<Stat> t;
  CHECK(t.set_base(Stat::RoundLength, 60.f));
  CHECK(t.set_base(Stat::MaxOrders, 4));
  CHECK(t.set_base(Stat::Patience, 1.f));
  CHECK(!t.contains(Stat::Unset));
  CHECK(!t.get<float>(Stat::Unset).has_value());
  CHECK(!t.get<int>(Stat::RoundLength).has_value()); // wrong type refuses
  CHECK(!t.set_base(Stat::RoundLength, 60));         // type already fixed
  CHECK(!t.add_modifier(Stat::Unset, StatOperation::Add, 1.f));
  CHECK(!t.add_modifier(Stat::MaxOrders, StatOperation::Add, 1.f));
  CHECK(!t.add_modifier(Stat::Patience, StatOperation::Add, 1.f, std::numeric_limits<double>::quiet_NaN()));
  // Order is insertion order: (60+10)*2/4 = 35, not 60*2/4+10
  t.add_modifier(Stat::RoundLength, StatOperation::Add, 10.f);
  t.add_modifier(Stat::RoundLength, StatOperation::Multiply, 2.f);
  t.add_modifier(Stat::RoundLength, StatOperation::Divide, 4.f);
  CHECK(t.get<float>(Stat::RoundLength) == 35.f);
  CHECK(t.base<float>(Stat::RoundLength) == 60.f);
  MixedStatTable<Stat> t2; t2.set_base(Stat::RoundLength, 60.f);
  t2.add_modifier(Stat::RoundLength, StatOperation::Multiply, 2.f);
  t2.add_modifier(Stat::RoundLength, StatOperation::Add, 10.f);
  CHECK(t2.get<float>(Stat::RoundLength) == 130.f);
  // Expiry boundary: gone AT expires_at; other keys untouched
  t.add_modifier(Stat::Patience, StatOperation::Add, 0.5f, 100.0);
  t.add_modifier(Stat::MaxOrders, StatOperation::Add, 2, 50.0);
  CHECK(t.get<float>(Stat::Patience, 99.999) == 1.5f);
  CHECK(t.get<float>(Stat::Patience, 100.0) == 1.f);
  CHECK(t.get<int>(Stat::MaxOrders, 49.0) == 6);
  t.expire(50.0);
  CHECK(t.get<int>(Stat::MaxOrders, 0.0) == 4); // pruned, not just hidden
  CHECK(t.get<float>(Stat::Patience, 0.0) == 1.5f);
  t.clear_temporary();
  CHECK(t.get<float>(Stat::Patience, 0.0) == 1.f);
  CHECK(t.get<float>(Stat::RoundLength) == 35.f); // permanent survives
  // Divide by zero: skipped for float and int, later mods still apply
  MixedStatTable<Stat> z; z.set_base(Stat::Patience, 8.f); z.set_base(Stat::MaxOrders, 8);
  z.add_modifier(Stat::Patience, StatOperation::Divide, 0.f);
  z.add_modifier(Stat::Patience, StatOperation::Add, 2.f);
  z.add_modifier(Stat::MaxOrders, StatOperation::Divide, 0);
  CHECK(z.get<float>(Stat::Patience) == 10.f);
  CHECK(z.get<int>(Stat::MaxOrders) == 8);
  // Integer division truncates as C++ does
  z.add_modifier(Stat::MaxOrders, StatOperation::Divide, 3);
  CHECK(z.get<int>(Stat::MaxOrders) == 2);
  z.clear_modifiers(Stat::MaxOrders);
  CHECK(z.get<int>(Stat::MaxOrders) == 8 && z.get<float>(Stat::Patience) == 10.f);
  // Sparse/garbage enum value refuses
  CHECK(!t.set_base(static_cast<Stat>(99), 1.f));
  CHECK(!t.contains(static_cast<Stat>(99)));
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run && checks_run > 0 ? 0 : 1;
}

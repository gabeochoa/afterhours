#include "ui_test_harness.h"

#include <cstdlib>
#include <set>

using namespace afterhours;
using namespace afterhours::ui;
using ui_test::ImmTestHarness;

static std::size_t g_allocs = 0;
static bool g_counting = false;
void *operator new(std::size_t n) {
  if (g_counting)
    g_allocs++;
  return std::malloc(n);
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }

namespace {

template <typename F> std::size_t allocations_of(F &&fn) {
  g_allocs = 0;
  g_counting = true;
  fn();
  g_counting = false;
  return g_allocs;
}

bool answered_the_old_way(std::string_view s) {
  std::vector<std::uint32_t> out;
  for (std::size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    std::uint32_t cp = c;
    std::size_t len = 1;
    if (c >= 0xF0) { cp = c & 7; len = 4; }
    else if (c >= 0xE0) { cp = c & 15; len = 3; }
    else if (c >= 0xC0) { cp = c & 31; len = 2; }
    for (std::size_t k = 1; k < len && i + k < s.size(); ++k)
      cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    out.push_back(cp);
    i += len;
  }
  for (const std::uint32_t cp : out)
    if (arabic_detail::is_arabic(cp))
      return true;
  return false;
}

std::vector<EntityID> build_rows(ImmTestHarness &h, int count) {
  using namespace imm;
  h.begin_frame();
  std::vector<EntityID> ids;
  for (int i = 0; i < count; i++) {
    auto row = button(h.context(), mk(h.root(), i),
                      ComponentConfig{}
                          .with_size({pixels(40), pixels(10)})
                          .with_absolute_position(0, static_cast<float>(i * 2))
                          .with_skip_grid_snap(true));
    ids.push_back(row.ent().id);
  }
  h.layout_only();
  return ids;
}

} // namespace

TEST(asking_a_label_whether_it_is_arabic_allocates_nothing) {
  const std::string sidebar(400, 'x');
  const std::string accented = "caf\xC3\xA9 \xE2\x80\x94 na\xC3\xAFve";
  bool plain = true, latin = true, arabic = false;
  const std::size_t allocs = allocations_of([&] {
    for (int frame = 0; frame < 370; frame++) {
      plain = contains_arabic(sidebar);
      latin = contains_arabic(accented);
      arabic = contains_arabic("\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7");
    }
  });
  CHECK(allocs == 0);
  CHECK(!plain);
  CHECK(!latin);
  CHECK(arabic);
}

TEST(the_answer_including_for_bytes_that_are_not_utf8) {
  CHECK(contains_arabic("\xD9\x85\xD8\xB1\xD8\xAD\xD8\xA8\xD8\xA7")); // مرحبا
  CHECK(contains_arabic("\xEF\xBA\x8D"));  // a presentation form
  CHECK(contains_arabic("a \xD8\xA7 b"));
  CHECK(!contains_arabic(""));
  CHECK(!contains_arabic("\xD7\x90"));     // Hebrew
  CHECK(!contains_arabic("\xF0\x9F\x8D\x89")); // watermelon
  CHECK(contains_arabic("\xF0\x9F\x8D\x89 \xD8\xA7"));

  std::size_t disagreements = 0;
  for (int a = 0; a < 256; a++) {
    const char one[] = {static_cast<char>(a)};
    disagreements += contains_arabic({one, 1}) != answered_the_old_way({one, 1});
    for (int b = 0; b < 256; b++) {
      const char two[] = {static_cast<char>(a), static_cast<char>(b)};
      disagreements +=
          contains_arabic({two, 2}) != answered_the_old_way({two, 2});
    }
  }
  std::uint32_t state = 0x9E3779B9u;
  for (int sample = 0; sample < 20000; sample++) {
    char bytes[7];
    const std::size_t n = 3 + static_cast<std::size_t>(sample % 5);
    for (std::size_t i = 0; i < n; i++) {
      state = state * 1664525u + 1013904223u;
      bytes[i] = static_cast<char>(state >> 24);
    }
    disagreements +=
        contains_arabic({bytes, n}) != answered_the_old_way({bytes, n});
  }
  CHECK(disagreements == 0);
}

TEST(the_tab_order_allocates_the_vector_it_returns_and_nothing_else) {
  ImmTestHarness h;
  const auto ids = build_rows(h, 160);
  auto &ctx = h.context();
  CHECK(ctx.build_tab_order() == ids);

  std::vector<EntityID> order;
  const std::size_t allocs =
      allocations_of([&] { order = ctx.build_tab_order(); });
  CHECK(order == ids);
  CHECK(allocs == 1);

  const auto more = build_rows(h, 240);
  CHECK(ctx.build_tab_order() == more);
  CHECK(allocations_of([&] { order = ctx.build_tab_order(); }) == 1);
  CHECK(order == more);
}

TEST(a_gate_that_asks_for_the_tab_order_does_not_corrupt_it) {
  ImmTestHarness h;
  const auto ids = build_rows(h, 12);
  auto &ctx = h.context();
  std::vector<EntityID> inner;
  bool asked = false;
  ctx.add_input_gate("curious", [&](EntityID) {
    if (!asked) {
      asked = true;
      inner = ctx.build_tab_order();
    }
    return true;
  });
  const auto outer = ctx.build_tab_order();
  CHECK(asked);
  CHECK(inner == ids);
  CHECK(outer == ids);
}

TEST(a_cycle_and_an_orphan_are_visited_once_and_still_tab) {
  ImmTestHarness h;
  const auto ids = build_rows(h, 4);
  auto &ctx = h.context();
  auto root_opt = UICollectionHolder::getEntityForID(h.root().id);
  CHECK(root_opt.valid());
  auto first = UICollectionHolder::getEntityForID(ids[0]);
  first.asE().get<UIComponent>().children.push_back(h.root().id);
  auto orphan = UICollectionHolder::getEntityForID(ids[3]);
  orphan.asE().get<UIComponent>().parent = 999999;
  auto &root_children = h.root().get<UIComponent>().children;
  root_children.erase(
      std::remove(root_children.begin(), root_children.end(), ids[3]),
      root_children.end());

  const auto order = ctx.build_tab_order();
  CHECK(order.size() == 4);
  CHECK(order.back() == ids[3]);
  CHECK(std::set<EntityID>(order.begin(), order.end()).size() == 4);
}

int main() { return ui_test::run_registered_tests("per-frame allocations"); }

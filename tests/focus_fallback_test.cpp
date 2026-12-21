
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using ui_test::ImmTestHarness;

namespace {
std::vector<Entity *> build_rows(ImmTestHarness &h, int slots, int skip) {
  using namespace afterhours::ui::imm;
  h.begin_frame();
  std::vector<Entity *> rows;
  for (int i = 0; i < slots; i++) {
    if (i == skip)
      continue;
    auto r = button(h.context(), mk(h.root(), i), ComponentConfig{});
    rows.push_back(&r.ent());
  }
  h.layout_only();
  HandleTabbing<ui_test::TestInputAction> tabbing;
  tabbing.context = &h.context();
  h.context().focus_order.clear();
  for (Entity *e : rows)
    h.context().focus_order.push_back(e->id);
  for (Entity *e : rows)
    tabbing.for_each_with(*e, e->get<UIComponent>(), .016f);
  return rows;
}

void end_frame(ImmTestHarness &h) {
  EndUIContextManager<ui_test::TestInputAction>{}.for_each_with(
      h.context_entity(), h.context(), .016f);
}
}

TEST(focused_row_removed_falls_to_next_sibling) {
  ImmTestHarness h;
  auto &ctx = h.context();
  auto rows = build_rows(h, 3, -1);
  ctx.set_focus(rows[1]->id, FocusSource::Explicit);
  end_frame(h);
  CHECK(ctx.has_focus(rows[1]->id));

  auto survivors = build_rows(h, 3, 1);
  CHECK(survivors.size() == 2);
  end_frame(h);
  CHECK(ctx.has_focus(survivors[1]->id));

  auto again = build_rows(h, 3, 1);
  end_frame(h);
  CHECK(ctx.has_focus(again[1]->id));
}

TEST(focused_last_row_removed_falls_to_previous) {
  ImmTestHarness h;
  auto &ctx = h.context();
  auto rows = build_rows(h, 3, -1);
  ctx.set_focus(rows[2]->id, FocusSource::Explicit);
  end_frame(h);

  auto survivors = build_rows(h, 3, 2);
  end_frame(h);
  CHECK(ctx.has_focus(survivors[1]->id));
}

TEST(focused_first_row_removed_falls_to_next_not_first) {
  ImmTestHarness h;
  auto &ctx = h.context();
  auto rows = build_rows(h, 3, -1);
  ctx.set_focus(rows[0]->id, FocusSource::Explicit);
  end_frame(h);

  auto survivors = build_rows(h, 3, 0);
  end_frame(h);
  CHECK(ctx.has_focus(survivors[0]->id));
}

TEST(focused_only_row_removed_clears_focus) {
  ImmTestHarness h;
  auto &ctx = h.context();
  auto rows = build_rows(h, 1, -1);
  ctx.set_focus(rows[0]->id, FocusSource::Explicit);
  end_frame(h);

  build_rows(h, 1, 0);
  end_frame(h);
  CHECK(ctx.focus_id == ctx.ROOT);
}

TEST(a_live_focus_is_never_moved_by_the_fallback) {
  ImmTestHarness h;
  auto &ctx = h.context();
  auto rows = build_rows(h, 3, -1);
  ctx.set_focus(rows[2]->id, FocusSource::Explicit);
  end_frame(h);
  auto same = build_rows(h, 3, -1);
  end_frame(h);
  CHECK(ctx.has_focus(same[2]->id));
}

// The gate that used to be at the top of EndUIContextManager was meant for
// the fallback above, but it returned before the pointer, the focus set and
// the text cache too. A disabled widget wins hit testing and claims
// active_id without taking focus, so with nothing focused its release never
// retired the pointer and every later click was a no-op until something took
// focus by keyboard. ROOT and FAKE both, because both returned.
namespace {
void unfocused_frame_is_still_retired(bool fake) {
  ImmTestHarness h;
  auto &ctx = h.context();
  auto rows = build_rows(h, 3, -1);
  ctx.focus_id = fake ? ctx.FAKE : ctx.ROOT;
  ctx.set_active(rows[1]->id);
  ctx.mouse.left_down = false;
  ctx.prev_focus_index = 1;
  CHECK(!ctx.focused_ids.empty());
  auto *cache = EntityHelper::get_singleton_cmp<TextMeasureCache>();
  CHECK(cache != nullptr);
  const auto generation = cache ? cache->generation() : 0;

  end_frame(h);

  CHECK(ctx.active_id == ctx.ROOT);
  CHECK(ctx.focused_ids.empty());
  CHECK(ctx.prev_focus_index == -1);
  CHECK(cache && cache->generation() == generation + 1);
  // Cleanup is not a focus grab: the fallback is still the gated half, so a
  // frame nobody focused does not acquire a focused row on the way out.
  CHECK(ctx.focus_id == (fake ? ctx.FAKE : ctx.ROOT));
}
} // namespace

TEST(root_focus_still_retires_the_pointer_and_the_focus_set) {
  unfocused_frame_is_still_retired(false);
}

TEST(fake_focus_still_retires_the_pointer_and_the_focus_set) {
  unfocused_frame_is_still_retired(true);
}

// While the button is down the same cleanup has the other half to do: an
// unclaimed press becomes FAKE, so a press that began on empty space is not
// claimed by a widget the pointer reaches later. A widget that did claim it
// keeps it until release.
TEST(unfocused_press_is_fake_and_a_claimed_one_is_kept) {
  ImmTestHarness h;
  auto &ctx = h.context();
  auto rows = build_rows(h, 3, -1);
  ctx.focus_id = ctx.ROOT;
  ctx.set_active(ctx.ROOT);
  ctx.mouse.left_down = true;
  end_frame(h);
  CHECK(ctx.active_id == ctx.FAKE);

  build_rows(h, 3, -1);
  ctx.focus_id = ctx.FAKE;
  ctx.set_active(rows[0]->id);
  ctx.mouse.left_down = true;
  end_frame(h);
  CHECK(ctx.active_id == rows[0]->id);

  ctx.mouse.left_down = false;
  end_frame(h);
  CHECK(ctx.active_id == ctx.ROOT);
}

int main() { return ui_test::run_registered_tests("focus fallback tests"); }

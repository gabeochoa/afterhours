// frame_counters_test.cpp
// hanabi #146: "did this stay O(1) in the data?" was answered by walking the
// UI collection after the frame, which counts survivors rather than work --
// a widget built and discarded inside the frame was invisible to it, and a
// frame that laid out twice looked like one that laid out once.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
ComponentConfig box(float w = 80.f, float h = 24.f) {
  return ComponentConfig{}
      .with_size(ComponentSize{pixels(w), pixels(h)})
      .with_custom_background(Color{40, 80, 160, 255});
}

// A clip with one child inside it and one entirely outside.
void clipped(ImmTestHarness &h) {
  h.begin_frame();
  auto parent = div(h.context(), mk(h.root(), 0),
                    box(100.f, 100.f)
                        .with_overflow(Overflow::Hidden)
                        .with_flex_direction(FlexDirection::Column));
  div(h.context(), mk(parent.ent(), 0), box(50.f, 100.f));
  // In the flow, below the clip: an absolute child carries modifiers, and
  // the immediate renderer deliberately does not cull those.
  div(h.context(), mk(parent.ent(), 1), box(50.f, 20.f));
}
} // namespace

TEST(counters_charge_work_not_survivors) {
  ImmTestHarness h;
  reset_frame_counters();
  h.begin_frame();
  for (int i = 0; i < 3; i++)
    div(h.context(), mk(h.root(), i), box());
  div(h.context(), mk(h.root(), 3), box().with_hidden(true));
  // Built, then thrown away before layout. A collection walk after the
  // frame cannot see this one at all.
  auto transient = div(h.context(), mk(h.root(), 4), box());
  transient.ent().cleanup = true;
  h.coll.cleanup();

  CHECK(frame_counters().built == 5);
  h.render();
  // The root and the four still in the tree, hidden included: it was laid
  // out. Three painted.
  CHECK(frame_counters().laid_out == 5);
  CHECK(frame_counters().drawn == 3);
}

TEST(rebuilding_and_relaying_out_charge_again) {
  ImmTestHarness h;
  reset_frame_counters();
  h.begin_frame();
  div(h.context(), mk(h.root(), 0), box());
  div(h.context(), mk(h.root(), 0), box());
  // One entity, two builds.
  CHECK(frame_counters().built == 2);
  // Building it twice also put it in the tree twice, so layout walks it
  // twice a pass. Work, again, not the one entity there is.
  h.layout_only();
  CHECK(frame_counters().laid_out == 3);
  h.layout_only();
  CHECK(frame_counters().laid_out == 6);
}

// The renderers really do different work here, and the counter says so
// rather than smoothing it over.
TEST(clip_culling_counts_differently_in_the_two_renderers) {
  {
    ImmTestHarness h;
    reset_frame_counters();
    clipped(h);
    h.render();
    CHECK(frame_counters().built == 3);
    CHECK(frame_counters().laid_out == 4);
    CHECK(frame_counters().drawn == 2);
  }
  {
    ImmTestHarness h;
    reset_frame_counters();
    clipped(h);
    h.render_batched();
    CHECK(frame_counters().built == 3);
    CHECK(frame_counters().laid_out == 4);
    // Collected under a scissor, so collected is what it counts.
    CHECK(frame_counters().drawn == 3);
  }
}

// The gate hanabi wanted: the same work at two data sizes, as a ratio no
// shared machine can move.
TEST(built_is_the_scaling_gate) {
  const auto frame = [](int sessions) {
    ImmTestHarness h;
    reset_frame_counters();
    h.begin_frame();
    const int visible = std::min(sessions, 12);
    for (int i = 0; i < visible; i++)
      div(h.context(), mk(h.root(), i), box(300.f, 28.f));
    h.render();
    return frame_counters();
  };
  const FrameCounters small = frame(20);
  const FrameCounters large = frame(2000);
  CHECK(small.built == 12);
  CHECK(large.built == small.built);
  CHECK(large.laid_out == small.laid_out);
  CHECK(large.drawn == small.drawn);
}

// BeginUIContextManager is the reset point, and it archives: a system that
// gates on a frame runs after the next one has begun.
TEST(begin_archives_the_frame_that_ended) {
  ImmTestHarness h;
  reset_frame_counters();
  h.begin_frame();
  div(h.context(), mk(h.root(), 0), box());
  div(h.context(), mk(h.root(), 1), box());
  h.render();
  CHECK(frame_counters().built == 2);

  BeginUIContextManager<ui_test::TestInputAction> begin;
  begin.for_each_with(h.context_entity(), h.context(), 1.0f / 60.0f);
  CHECK(frame_counters().built == 0);
  CHECK(frame_counters().laid_out == 0);
  CHECK(frame_counters().drawn == 0);
  CHECK(last_frame_counters().built == 2);
  CHECK(last_frame_counters().laid_out == 3);
  CHECK(last_frame_counters().drawn == 2);
}

int main() { return ui_test::run_registered_tests("per-frame UI counters"); }

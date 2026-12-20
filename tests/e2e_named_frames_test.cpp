#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/named_frames.h>

using namespace afterhours;
using namespace afterhours::testing;

// One logical scene (100x50) drawn at any device scale. The badge at
// logical 60,10 20x20 is what an action can change.
static Image scene(int scale, bool badge = false) {
  auto img = make_image(100 * scale, 50 * scale, Color{30, 40, 60, 255});
  if (!img) return {};
  draw_rectangle(*img, 0, 40 * scale, 100 * scale, 10 * scale,
                 Color{80, 140, 70, 255});
  draw_rectangle(*img, 10 * scale, 10 * scale, 20 * scale, 20 * scale,
                 Color{200, 200, 200, 255});
  if (badge)
    draw_rectangle(*img, 60 * scale, 10 * scale, 20 * scale, 20 * scale,
                   Color{220, 60, 50, 255});
  return *img;
}

static NamedFrames logical_frames() {
  ScreenshotBaselineOptions opts;
  opts.logical_size = ImageSize{100, 50};
  return NamedFrames(opts);
}

static const RectangleType BADGE{60.f, 10.f, 20.f, 20.f};
static const RectangleType ELSEWHERE{0.f, 0.f, 40.f, 50.f};

TEST(a_changed_region_is_exactly_the_region_that_changed) {
  auto frames = logical_frames();
  CHECK(frames.capture("before", scene(2)));
  CHECK(frames.capture("after", scene(2, true)));
  const auto changed = frames.expect_changed("before", "after", BADGE);
  CHECK(changed.passed);
  CHECK(changed.diff.mismatched_pixels == 400);
  CHECK(changed.diff.total_pixels == 400);  // logical, not device pixels
  CHECK(frames.expect_unchanged("before", "after", ELSEWHERE).passed);
  CHECK(!frames.expect_changed("before", "after", ELSEWHERE).passed);
  const auto wrong = frames.expect_unchanged("before", "after", BADGE);
  CHECK(!wrong.passed);
  CHECK(wrong.message.find("60,10 20x20") != std::string::npos);
  CHECK(frames.expect_changed("before", "after", std::nullopt, 1.0).passed);
  CHECK(!frames.expect_changed("before", "after", std::nullopt, 50.0).passed);
}

TEST(identical_scenes_pass_across_device_scales) {
  auto frames = logical_frames();
  CHECK(frames.capture("one_x", scene(1, true)));
  CHECK(frames.capture("two_x", scene(2, true)));
  const auto same = frames.expect_unchanged("one_x", "two_x");
  CHECK(same.passed);
  CHECK(same.diff.a_size.width == 100 && same.diff.b_size.width == 200);
  CHECK(same.diff.total_pixels == 5000);
  CHECK(!frames.expect_changed("one_x", "two_x", BADGE).passed);
  // Without a logical size the same pair is refused, never stretched.
  NamedFrames strict;
  CHECK(strict.capture("one_x", scene(1)));
  CHECK(strict.capture("two_x", scene(2)));
  const auto refused = strict.expect_unchanged("one_x", "two_x");
  CHECK(!refused.passed);
  CHECK(refused.diff.status == ScreenshotDiffStatus::SizeMismatch);
  CHECK(refused.diff.total_pixels == 0);
}

TEST(missing_stale_and_out_of_frame_assertions_fail) {
  auto frames = logical_frames();
  CHECK(frames.capture("before", scene(1)));
  CHECK(!frames.capture("before", scene(1, true)));  // no silent overwrite
  CHECK(!frames.capture("empty", Image{}));
  CHECK(!frames.expect_unchanged("before", "after").passed);
  CHECK(frames.capture("after", scene(1)));
  // Clipping this rectangle would check less than the script asked for.
  const auto outside =
      frames.expect_unchanged("before", "after", RectangleType{90, 0, 20, 20});
  CHECK(!outside.passed);
  CHECK(outside.diff.status == ScreenshotDiffStatus::InvalidRegion);
  CHECK(!frames.expect_unchanged("before", "after", std::nullopt, 101.0).passed);
  frames.clear("before");
  CHECK(!frames.has("before") && frames.size() == 1);
  CHECK(frames.capture("before", scene(1, true)));
}

static PendingE2ECommand run(HandleNamedFramesCommand &handler,
                             const std::string &name,
                             std::vector<std::string> args) {
  EntityCollection coll;
  Entity &e = coll.createEntity();
  PendingE2ECommand cmd;
  cmd.name = name;
  cmd.args = std::move(args);
  handler.for_each_with(e, cmd, 0.f);
  return cmd;
}

TEST(commands_capture_after_a_render_and_assert_in_logical_coordinates) {
  Image current = scene(2);
  int captures = 0;
  ScreenshotBaselineOptions opts;
  opts.logical_size = ImageSize{100, 50};
  HandleNamedFramesCommand handler(
      [&] {
        captures++;
        return std::optional<Image>(current);
      },
      opts);
  EntityCollection coll;
  Entity &e = coll.createEntity();
  PendingE2ECommand cmd;
  cmd.name = "capture_frame";
  cmd.args = {"before"};
  handler.for_each_with(e, cmd, 0.f);
  CHECK(cmd.is_retry() && captures == 0);  // not the previous render
  VisibleTextRegistry::instance().clear();
  cmd.reset_retry();
  handler.for_each_with(e, cmd, 0.f);
  CHECK(cmd.is_consumed() && cmd.succeeded() && captures == 1);

  // The badge appears, the next render lands, and only its region moved.
  current = scene(2, true);
  PendingE2ECommand after;
  after.name = "capture_frame";
  after.args = {"after"};
  handler.for_each_with(e, after, 0.f);
  VisibleTextRegistry::instance().clear();
  after.reset_retry();
  handler.for_each_with(e, after, 0.f);
  CHECK(after.succeeded());
  CHECK(run(handler, "expect_frame_changed",
            {"before", "after", "60", "10", "20", "20"})
            .succeeded());
  CHECK(run(handler, "expect_frame_unchanged",
            {"before", "after", "0", "0", "40", "50"})
            .succeeded());
  const auto bad = run(handler, "expect_frame_unchanged",
                       {"before", "after", "60", "10", "20", "20"});
  CHECK(bad.is_consumed() && !bad.succeeded());
  CHECK(bad.error_message.find("expect_frame_unchanged") == 0);
  CHECK(run(handler, "capture_frame", {"before"}).succeeded() == false);
  CHECK(run(handler, "clear_frames", {}).succeeded());
  CHECK(handler.frames()->size() == 0);
}

TEST(bad_command_shapes_and_failed_captures_fail) {
  HandleNamedFramesCommand handler([] { return std::optional<Image>{}; }, ScreenshotBaselineOptions{},
                                   false);
  CHECK(!run(handler, "capture_frame", {"x"}).succeeded());
  CHECK(!run(handler, "expect_frame_changed", {"only"}).succeeded());
  CHECK(!run(handler, "expect_frame_changed",
             {"a", "b", "0", "0", "wide", "2"})
             .succeeded());
  CHECK(!run(handler, "expect_frame_changed", {"a", "b", "0", "0", "1x", "2"})
             .succeeded());
  HandleNamedFramesCommand none(FrameCaptureFn{});
  CHECK(!run(none, "capture_frame", {"x"}).succeeded());
}

int main() { return ui_test::run_registered_tests("E2E named frames"); }

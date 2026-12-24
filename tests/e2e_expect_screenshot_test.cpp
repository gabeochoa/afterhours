#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include "ui_test_harness.h"
#include <afterhours/src/plugins/e2e_testing/screenshot_baseline.h>

#include <unistd.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::testing;

static std::filesystem::path dir_for(const std::string &what) {
  auto dir = std::filesystem::temp_directory_path() /
             ("afterhours-expect-" + what + "-" + std::to_string(::getpid()));
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

static std::vector<std::uint8_t> pixels(int w, int h, std::uint8_t r) {
  std::vector<std::uint8_t> p(static_cast<std::size_t>(w) * h * 4, 255);
  for (std::size_t i = 0; i < p.size(); i += 4) p[i] = r;
  return p;
}

static bool write_png(const std::filesystem::path &path,
                      const std::vector<std::uint8_t> &p, int w, int h) {
  return stbi_write_png(path.string().c_str(), w, h, 4, p.data(), w * 4) != 0;
}

static Image image_of(const std::vector<std::uint8_t> &p, int w, int h) {
  return Image{w, h, p};
}

static PendingE2ECommand run_expect(HandleExpectScreenshotCommand handler,
                                    const std::string &name) {
  EntityCollection coll;
  Entity &e = coll.createEntity();
  PendingE2ECommand cmd;
  cmd.name = "expect_screenshot";
  cmd.args = {name};
  handler.for_each_with(e, cmd, 0.f);
  return cmd;
}

static ScreenshotCaptureFn capture_of(std::vector<std::uint8_t> p, int w,
                                      int h) {
  return [p = std::move(p), w, h](const std::string &path) {
    return write_png(path, p, w, h);
  };
}

// The same little scene drawn independently at any capture size, so a 2x
// frame really does rasterise its own edges instead of being an upscale of
// the 1x one. Coordinates are logical (320x180); the tower is the landmark
// a test can remove. Hard edges move about 0.5% of pixels when the 2x frame
// comes back down to logical size, while the missing tower moves about 6%,
// which is why the logical tolerance below sits at 1%.
static Image scene(int width, int height, bool landmark = true) {
  auto img = make_image(width, height, Color{135, 190, 220, 255});
  if (!img) return {};
  const double s = static_cast<double>(width) / 320.0;
  const auto at = [&](double logical) {
    return static_cast<int>(std::lround(logical * s));
  };
  const auto rect = [&](int x, int y, int w, int h, Color c) {
    draw_rectangle(*img, at(x), at(y), at(x + w) - at(x), at(y + h) - at(y), c);
  };
  rect(0, 130, 320, 50, Color{80, 140, 70, 255});   // ground
  rect(0, 118, 120, 12, Color{100, 150, 90, 255});  // hill
  draw_circle(*img, at(272), at(38), static_cast<float>(18 * s),
              Color{240, 210, 90, 255});  // sun
  draw_line_ex(*img, Vector2Type{0.f, static_cast<float>(178 * s)},
               Vector2Type{static_cast<float>(150 * s),
                           static_cast<float>(130 * s)},
               static_cast<float>(3 * s), Color{190, 170, 130, 255});  // path
  rect(20, 96, 28, 34, Color{120, 110, 100, 255});  // shed
  rect(16, 90, 36, 8, Color{90, 70, 60, 255});
  if (landmark) {
    rect(142, 52, 36, 78, Color{170, 80, 60, 255});  // tower
    rect(136, 44, 48, 10, Color{90, 60, 50, 255});
    rect(154, 66, 12, 16, Color{240, 220, 150, 255});
    rect(154, 102, 12, 28, Color{70, 50, 40, 255});
    draw_circle(*img, at(160), at(36), static_cast<float>(7 * s),
                Color{200, 60, 50, 255});
  }
  return *img;
}

static Image solid(int width, int height) {
  auto img = make_image(width, height, Color{135, 190, 220, 255});
  return img ? *img : Image{};
}

static ScreenshotBaselineOptions logical_opts() {
  ScreenshotBaselineOptions opts;
  opts.logical_size = ImageSize{320, 180};
  opts.max_mismatch_pct = 1.0;
  return opts;
}

static std::string read_bytes(const std::filesystem::path &path) {
  std::ifstream file(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(file), {});
}

static ScreenshotCaptureFn capture_image(Image image) {
  return [image = std::move(image)](const std::string &path) {
    return export_image(image, path);
  };
}

TEST(identical_images_pass) {
  auto p = pixels(4, 4, 10);
  auto d = diff_images(image_of(p, 4, 4), image_of(p, 4, 4));
  CHECK(d.size_match && d.mismatched_pixels == 0);
  CHECK(d.within({}));
}

TEST(one_channel_off_by_one_is_within_tolerance) {
  auto a = pixels(4, 4, 10);
  auto b = a;
  b[0] = 11;
  auto d = diff_images(image_of(a, 4, 4), image_of(b, 4, 4));
  CHECK(d.mismatched_pixels == 0);
  CHECK(d.max_channel_delta == 1);
  CHECK(d.within({}));
}

TEST(real_diff_fails_and_reports_counts) {
  auto dir = dir_for("diff");
  auto base = pixels(10, 10, 10);
  auto cur = base;
  cur[0] = 200;
  CHECK(write_png(dir / "menu.png", base, 10, 10));
  ScreenshotBaselineOptions opts;
  opts.baseline_dir = dir.string();
  auto cmd = run_expect(
      HandleExpectScreenshotCommand(capture_of(cur, 10, 10), opts), "menu");
  CHECK(cmd.is_consumed() && !cmd.succeeded());
  CHECK(cmd.error_message.find("1/100 pixels differ") != std::string::npos);
  std::filesystem::remove_all(dir);
}

TEST(missing_baseline_fails) {
  auto dir = dir_for("missing");
  ScreenshotBaselineOptions opts;
  opts.baseline_dir = dir.string();
  auto cmd = run_expect(HandleExpectScreenshotCommand(
                            capture_of(pixels(2, 2, 10), 2, 2), opts),
                        "nope");
  CHECK(cmd.is_consumed() && !cmd.succeeded());
  CHECK(cmd.error_message.find("missing baseline") != std::string::npos);
  CHECK(cmd.error_message.find("--update-baselines") != std::string::npos);
  std::filesystem::remove_all(dir);
}

TEST(update_mode_writes_then_check_passes) {
  auto dir = dir_for("update");
  ScreenshotBaselineOptions opts;
  opts.baseline_dir = dir.string();
  opts.update_baselines = true;
  auto p = pixels(4, 4, 42);
  auto cmd = run_expect(
      HandleExpectScreenshotCommand(capture_of(p, 4, 4), opts), "menu");
  CHECK(cmd.is_consumed() && cmd.succeeded());
  CHECK(std::filesystem::exists(dir / "menu.png"));
  opts.update_baselines = false;
  auto again = run_expect(
      HandleExpectScreenshotCommand(capture_of(p, 4, 4), opts), "menu");
  CHECK(again.is_consumed() && again.succeeded());
  std::filesystem::remove_all(dir);
}

TEST(failed_capture_fails) {
  ScreenshotBaselineOptions opts;
  opts.baseline_dir = dir_for("capfail").string();
  auto cmd = run_expect(HandleExpectScreenshotCommand(
                            [](const std::string &) { return false; }, opts),
                        "menu");
  CHECK(cmd.is_consumed() && !cmd.succeeded());
  CHECK(cmd.error_message.find("failed to capture") != std::string::npos);
}

TEST(strict_size_matching_stays_the_default) {
  const auto one = scene(320, 180);
  const auto two = scene(640, 360);
  const auto plain = diff_images(two, one);
  CHECK(plain.status == ScreenshotDiffStatus::SizeMismatch);
  CHECK(!plain.size_match && !plain.within({}));
  CHECK(plain.total_pixels == 0 && plain.mismatch_pct() == 100.0);
  // Default options mean the same strict comparison, as does a tolerance
  // generous enough to pass anything that was actually compared.
  ScreenshotBaselineOptions generous;
  generous.max_mismatch_pct = 100.0;
  CHECK(diff_images(two, one, generous).status ==
        ScreenshotDiffStatus::SizeMismatch);
  CHECK(!diff_images(two, one, generous).within(generous));
  CHECK(diff_images(one, one, generous).status ==
        ScreenshotDiffStatus::Compared);
}

TEST(same_scene_at_1x_and_2x_passes_at_a_logical_size) {
  const auto opts = logical_opts();
  const auto one = scene(320, 180);
  const auto two = scene(640, 360);
  const auto d = diff_images(two, one, opts);
  CHECK(d.status == ScreenshotDiffStatus::Compared);
  CHECK(d.size_match && d.within(opts));
  CHECK(d.total_pixels == 320LL * 180);
  CHECK(d.compared_size.width == 320 && d.compared_size.height == 180);
  CHECK(d.a_size.width == 640 && d.a_size.height == 360);
  CHECK(d.b_size.width == 320 && d.b_size.height == 180);
  // Resampling really happened: the hard edges aren't pixel-identical, so
  // a pass here isn't a comparison that quietly scanned nothing.
  CHECK(d.mismatched_pixels > 0);
  // Either side may be the big capture, a different resolution at the same
  // aspect works too, and both sides normalise when neither is logical.
  CHECK(diff_images(one, two, opts).mismatched_pixels == d.mismatched_pixels);
  CHECK(diff_images(scene(480, 270), one, opts).within(opts));
  const auto both_big = diff_images(two, scene(480, 270), opts);
  CHECK(both_big.within(opts) && both_big.total_pixels == 320LL * 180);
  auto loose = opts;
  loose.channel_tolerance = 255;
  CHECK(diff_images(two, one, loose).mismatched_pixels == 0);
  // The frames themselves came back untouched.
  CHECK(two.width == 640 && one.width == 320);
}

TEST(removing_a_landmark_still_fails_at_a_logical_size) {
  const auto opts = logical_opts();
  const auto d = diff_images(scene(640, 360, false), scene(320, 180), opts);
  CHECK(d.status == ScreenshotDiffStatus::Compared);
  CHECK(!d.within(opts));
  CHECK(d.mismatch_pct() > 3.0);
  CHECK(!diff_images(scene(320, 180, false), scene(640, 360), opts)
             .within(opts));
}

TEST(different_aspect_ratios_are_refused_not_stretched) {
  const auto opts = logical_opts();
  // Same solid colour throughout: stretching would produce a perfect
  // match, so only a real aspect check can fail these.
  const auto wider = diff_images(solid(320, 240), solid(320, 180), opts);
  CHECK(wider.status == ScreenshotDiffStatus::AspectMismatch);
  CHECK(!wider.size_match && wider.total_pixels == 0);
  CHECK(!wider.within(opts));
  // The baseline side has to match the logical aspect as well.
  CHECK(diff_images(solid(320, 180), solid(640, 480), opts).status ==
        ScreenshotDiffStatus::AspectMismatch);
  // Agreeing with each other isn't enough when neither matches the
  // declared logical size, and 16:10 isn't close enough to 16:9.
  CHECK(diff_images(solid(640, 480), solid(320, 240), opts).status ==
        ScreenshotDiffStatus::AspectMismatch);
  CHECK(diff_images(solid(320, 200), solid(320, 180), opts).status ==
        ScreenshotDiffStatus::AspectMismatch);
  CHECK(diff_images(solid(320, 170), solid(320, 180), opts).status ==
        ScreenshotDiffStatus::AspectMismatch);
}

TEST(rounding_to_whole_pixels_is_not_a_different_aspect) {
  // 1366x768 is what letterboxing 1280x720 content rounds to on a common
  // display; it's within half a pixel of the logical aspect, not a new one.
  ScreenshotBaselineOptions opts;
  opts.logical_size = ImageSize{1280, 720};
  opts.max_mismatch_pct = 1.0;
  const auto d = diff_images(solid(1366, 768), solid(1280, 720), opts);
  CHECK(d.status == ScreenshotDiffStatus::Compared);
  CHECK(d.within(opts));
  CHECK(d.total_pixels == 1280LL * 720);
}

TEST(invalid_logical_sizes_and_images_never_pass) {
  const auto one = scene(320, 180);
  for (ImageSize bad : {ImageSize{0, 180}, ImageSize{320, 0},
                        ImageSize{-320, 180}, ImageSize{20000, 11250}}) {
    auto opts = logical_opts();
    opts.logical_size = bad;
    const auto d = diff_images(one, one, opts);
    CHECK(d.status == ScreenshotDiffStatus::InvalidLogicalSize);
    CHECK(!d.within(opts) && d.total_pixels == 0);
  }
  // A truncated frame has matching dimensions and nothing to compare,
  // which used to read as a perfect match.
  const Image truncated{320, 180, {}};
  const auto opts = logical_opts();
  CHECK(diff_images(truncated, one).status ==
        ScreenshotDiffStatus::InvalidImage);
  CHECK(!diff_images(truncated, one).within({}));
  CHECK(diff_images(one, truncated, opts).status ==
        ScreenshotDiffStatus::InvalidImage);
  CHECK(diff_images(Image{}, one, opts).status ==
        ScreenshotDiffStatus::InvalidImage);
}

TEST(region_comparison_ignores_what_changed_outside_it) {
  const auto before = scene(320, 180);
  const auto after = scene(320, 180, false);  // tower gone, shed untouched
  const RectangleType shed{0.f, 80.f, 70.f, 60.f};
  const RectangleType tower{130.f, 30.f, 60.f, 110.f};
  const auto quiet = diff_image_region(after, before, shed);
  CHECK(quiet.status == ScreenshotDiffStatus::Compared);
  CHECK(quiet.mismatched_pixels == 0 && quiet.total_pixels == 70LL * 60);
  CHECK(quiet.compared_size.width == 70 && quiet.compared_size.height == 60);
  CHECK(quiet.within({}));
  // The whole frame did change, and the tower's own region says so loudly:
  // the percentage is of the region, not of the frame it came from.
  CHECK(!diff_images(after, before).within({}));
  const auto loud = diff_image_region(after, before, tower);
  CHECK(loud.total_pixels == 60LL * 110);
  CHECK(loud.mismatch_pct() > 20.0);
  CHECK(!loud.within({}));
  // Without a logical size a region still needs matching captures.
  CHECK(diff_image_region(scene(640, 360), before, shed).status ==
        ScreenshotDiffStatus::SizeMismatch);
}

TEST(region_coordinates_are_logical_at_any_capture_scale) {
  auto opts = logical_opts();
  opts.max_mismatch_pct = 2.0;  // edges are a bigger share of a small region
  const RectangleType tower{130.f, 30.f, 60.f, 110.f};
  const auto same = diff_image_region(scene(640, 360), scene(320, 180),
                                      tower, opts);
  CHECK(same.status == ScreenshotDiffStatus::Compared);
  CHECK(same.within(opts) && same.mismatched_pixels > 0);
  CHECK(same.total_pixels == 60LL * 110);
  CHECK(same.a_size.width == 640 && same.compared_size.width == 60);
  const auto gone = diff_image_region(scene(640, 360, false), scene(320, 180),
                                      tower, opts);
  CHECK(gone.status == ScreenshotDiffStatus::Compared);
  CHECK(!gone.within(opts) && gone.mismatch_pct() > 20.0);
  // 300..340 fits inside the 640-wide capture but not inside the logical
  // frame, which is the frame the region is written against.
  CHECK(diff_image_region(scene(640, 360), scene(320, 180),
                          RectangleType{300.f, 0.f, 40.f, 40.f}, opts)
            .status == ScreenshotDiffStatus::InvalidRegion);
  // Aspect refusal applies before any cropping happens.
  CHECK(diff_image_region(solid(320, 240), solid(320, 180), tower, opts)
            .status == ScreenshotDiffStatus::AspectMismatch);
}

TEST(invalid_regions_are_refused_instead_of_clipped) {
  const auto one = scene(320, 180);
  const float nan = std::numeric_limits<float>::quiet_NaN();
  // Clipping any of these to fit would compare less than the caller asked
  // for, and a landmark in the clipped-away part would never be missed.
  for (RectangleType bad :
       {RectangleType{300.f, 0.f, 40.f, 40.f},
        RectangleType{0.f, 170.f, 40.f, 40.f},
        RectangleType{-1.f, 0.f, 40.f, 40.f},
        RectangleType{0.f, -1.f, 40.f, 40.f},
        RectangleType{10.f, 10.f, 0.f, 40.f},
        RectangleType{10.f, 10.f, 40.f, -5.f},
        RectangleType{320.f, 0.f, 1.f, 1.f}, RectangleType{nan, 0.f, 4.f, 4.f},
        RectangleType{0.f, 0.f, nan, 4.f}}) {
    const auto d = diff_image_region(one, one, bad);
    CHECK(d.status == ScreenshotDiffStatus::InvalidRegion);
    CHECK(!d.within({}) && d.total_pixels == 0);
  }
  // The edges themselves are fine: the full frame, and one pixel of it.
  CHECK(diff_image_region(one, one, RectangleType{0.f, 0.f, 320.f, 180.f})
            .total_pixels == 320LL * 180);
  CHECK(diff_image_region(one, one, RectangleType{319.f, 179.f, 1.f, 1.f})
            .total_pixels == 1);
  // Fractional edges grow to cover the pixels they touch, as crop() does.
  const auto fractional =
      diff_image_region(one, one, RectangleType{10.5f, 10.5f, 20.f, 20.f});
  CHECK(fractional.compared_size.width == 21);
  CHECK(fractional.compared_size.height == 21);
}

TEST(a_logical_baseline_check_passes_and_leaves_both_files_alone) {
  auto dir = dir_for("logical");
  CHECK(export_image(scene(320, 180), dir / "meadow.png"));
  const auto current = dir / "current.png";
  CHECK(export_image(scene(640, 360), current));
  const auto baseline_before = read_bytes(dir / "meadow.png");
  const auto current_before = read_bytes(current);

  ScreenshotBaselineOptions strict;
  strict.baseline_dir = dir.string();
  const auto refused = check_screenshot_baseline(current, "meadow", strict);
  CHECK(refused.status == ExpectScreenshotStatus::SizeMismatch);
  CHECK(expect_screenshot_message("meadow", refused, strict)
            .find("current 640x360, baseline 320x180") != std::string::npos);

  auto opts = logical_opts();
  opts.baseline_dir = dir.string();
  const auto result = check_screenshot_baseline(current, "meadow", opts);
  CHECK(result.status == ExpectScreenshotStatus::Passed);
  CHECK(result.diff.total_pixels == 320LL * 180);
  // Normalising happens in memory. The reference isn't rewritten to make
  // the comparison pass, and the game's capture stays where it put it.
  CHECK(read_bytes(dir / "meadow.png") == baseline_before);
  CHECK(read_bytes(current) == current_before);
  std::filesystem::remove_all(dir);
}

TEST(logical_baseline_failures_report_why_and_keep_the_reference) {
  auto dir = dir_for("logical-fail");
  CHECK(export_image(scene(320, 180), dir / "meadow.png"));
  const auto baseline_before = read_bytes(dir / "meadow.png");
  auto opts = logical_opts();
  opts.baseline_dir = dir.string();

  const auto gone = dir / "gone.png";
  CHECK(export_image(scene(640, 360, false), gone));
  const auto mismatch = check_screenshot_baseline(gone, "meadow", opts);
  CHECK(mismatch.status == ExpectScreenshotStatus::Mismatch);
  const auto mismatch_message =
      expect_screenshot_message("meadow", mismatch, opts);
  CHECK(mismatch_message.find("pixels differ") != std::string::npos);
  CHECK(mismatch_message.find("logical 320x180") != std::string::npos);
  // The failing capture is the game's failure image, so it stays put.
  CHECK(std::filesystem::exists(gone));

  const auto squarish = dir / "squarish.png";
  CHECK(export_image(solid(640, 480), squarish));
  const auto aspect = check_screenshot_baseline(squarish, "meadow", opts);
  CHECK(aspect.status == ExpectScreenshotStatus::AspectMismatch);
  const auto aspect_message = expect_screenshot_message("meadow", aspect, opts);
  CHECK(aspect_message.find("aspect mismatch") != std::string::npos);
  CHECK(aspect_message.find("current 640x480") != std::string::npos);
  CHECK(aspect_message.find("stretch") != std::string::npos);

  auto bad_logical = opts;
  bad_logical.logical_size = ImageSize{0, 180};
  const auto invalid = check_screenshot_baseline(gone, "meadow", bad_logical);
  CHECK(invalid.status == ExpectScreenshotStatus::InvalidLogicalSize);
  CHECK(expect_screenshot_message("meadow", invalid, bad_logical)
            .find("invalid logical size 0x180") != std::string::npos);

  auto bad_region = opts;
  bad_region.region = RectangleType{300.f, 0.f, 40.f, 40.f};
  const auto region = check_screenshot_baseline(gone, "meadow", bad_region);
  CHECK(region.status == ExpectScreenshotStatus::InvalidRegion);
  CHECK(expect_screenshot_message("meadow", region, bad_region)
            .find("invalid region") != std::string::npos);

  // A logical size doesn't invent a missing reference either.
  CHECK(check_screenshot_baseline(gone, "nowhere", opts).status ==
        ExpectScreenshotStatus::MissingBaseline);
  CHECK(!std::filesystem::exists(dir / "nowhere.png"));
  CHECK(read_bytes(dir / "meadow.png") == baseline_before);
  std::filesystem::remove_all(dir);
}

TEST(the_update_switch_is_the_only_rewrite_and_keeps_the_capture_size) {
  auto dir = dir_for("logical-update");
  CHECK(export_image(scene(320, 180, false), dir / "meadow.png"));
  const auto current = dir / "current.png";
  CHECK(export_image(scene(640, 360), current));
  auto opts = logical_opts();
  opts.baseline_dir = dir.string();
  CHECK(check_screenshot_baseline(current, "meadow", opts).status ==
        ExpectScreenshotStatus::Mismatch);

  opts.update_baselines = true;
  CHECK(check_screenshot_baseline(current, "meadow", opts).status ==
        ExpectScreenshotStatus::Updated);
  // The explicit switch stores the capture as captured rather than a
  // normalised copy, and later checks normalise both sides in memory.
  const auto stored = load_image(dir / "meadow.png");
  CHECK(stored && stored->width == 640 && stored->height == 360);
  const auto stored_bytes = read_bytes(dir / "meadow.png");
  opts.update_baselines = false;
  const auto small = dir / "small.png";
  CHECK(export_image(scene(320, 180), small));
  CHECK(check_screenshot_baseline(small, "meadow", opts).status ==
        ExpectScreenshotStatus::Passed);
  CHECK(read_bytes(dir / "meadow.png") == stored_bytes);
  std::filesystem::remove_all(dir);
}

TEST(a_baseline_region_only_watches_the_region) {
  auto dir = dir_for("logical-region");
  CHECK(export_image(scene(320, 180), dir / "meadow.png"));
  const auto current = dir / "current.png";
  CHECK(export_image(scene(640, 360, false), current));
  auto opts = logical_opts();
  opts.baseline_dir = dir.string();
  CHECK(check_screenshot_baseline(current, "meadow", opts).status ==
        ExpectScreenshotStatus::Mismatch);
  opts.region = RectangleType{0.f, 80.f, 70.f, 60.f};  // shed, logical px
  const auto result = check_screenshot_baseline(current, "meadow", opts);
  CHECK(result.status == ExpectScreenshotStatus::Passed);
  CHECK(result.diff.total_pixels == 70LL * 60);
  std::filesystem::remove_all(dir);
}

TEST(expect_screenshot_honours_the_logical_size_it_was_registered_with) {
  auto dir = dir_for("logical-handler");
  CHECK(export_image(scene(320, 180), dir / "meadow.png"));
  const auto baseline_before = read_bytes(dir / "meadow.png");
  auto opts = logical_opts();
  opts.baseline_dir = dir.string();

  auto same = run_expect(
      HandleExpectScreenshotCommand(capture_image(scene(640, 360)), opts),
      "meadow");
  CHECK(same.is_consumed() && same.succeeded());
  auto gone = run_expect(HandleExpectScreenshotCommand(
                             capture_image(scene(640, 360, false)), opts),
                         "meadow");
  CHECK(gone.is_consumed() && !gone.succeeded());
  CHECK(gone.error_message.find("pixels differ") != std::string::npos);
  auto squarish = run_expect(
      HandleExpectScreenshotCommand(capture_image(solid(640, 480)), opts),
      "meadow");
  CHECK(squarish.is_consumed() && !squarish.succeeded());
  CHECK(squarish.error_message.find("aspect mismatch") != std::string::npos);
  CHECK(read_bytes(dir / "meadow.png") == baseline_before);

  // The command's own update switch also stores the capture as captured.
  opts.update_baselines = true;
  auto updated = run_expect(
      HandleExpectScreenshotCommand(capture_image(scene(640, 360)), opts),
      "meadow");
  CHECK(updated.is_consumed() && updated.succeeded());
  const auto stored = load_image(dir / "meadow.png");
  CHECK(stored && stored->width == 640 && stored->height == 360);
  std::filesystem::remove_all(dir);
}

// One noisy screen must not raise the budget for every screen.
TEST(per_screen_tolerance_only_loosens_the_screen_it_names) {
  auto dir = dir_for("per-screen");
  CHECK(export_image(scene(320, 180), dir / "lava.png"));
  CHECK(export_image(scene(320, 180), dir / "quiet.png"));
  const auto current = dir / "current.png";
  CHECK(export_image(scene(320, 180, false), current)); // tower gone, ~6%

  ScreenshotBaselineOptions opts;
  opts.baseline_dir = dir.string();
  opts.per_screen["lava"] = {.max_mismatch_pct = 10.0};
  CHECK(check_screenshot_baseline(current, "lava", opts).status ==
        ExpectScreenshotStatus::Passed);
  // The same pixels on a screen nobody named still fail at the global budget.
  const auto quiet = check_screenshot_baseline(current, "quiet", opts);
  CHECK(quiet.status == ExpectScreenshotStatus::Mismatch);
  CHECK(expect_screenshot_message("quiet", quiet, opts)
            .find("budget 0.05") != std::string::npos);
  std::filesystem::remove_all(dir);
}

TEST(prefix_tolerances_and_exact_names) {
  ScreenshotBaselineOptions opts;
  opts.per_screen["lava_*"] = {.channel_tolerance = 20,
                               .max_mismatch_pct = 5.0};
  opts.per_screen["lava_boss_*"] = {.max_mismatch_pct = 9.0};
  opts.per_screen["lava_boss_720p"] = {.max_mismatch_pct = 1.0};

  const auto sized = opts.for_screen("lava_720p");
  CHECK(sized.channel_tolerance == 20 && sized.max_mismatch_pct == 5.0);
  // Longest prefix wins, and a field it leaves unset keeps the global answer
  // rather than inheriting a shorter prefix's.
  const auto boss = opts.for_screen("lava_boss_1080p");
  CHECK(boss.max_mismatch_pct == 9.0);
  CHECK(boss.channel_tolerance == opts.channel_tolerance);
  CHECK(opts.for_screen("lava_boss_720p").max_mismatch_pct == 1.0);
  const auto other = opts.for_screen("meadow");
  CHECK(other.channel_tolerance == opts.channel_tolerance &&
        other.max_mismatch_pct == opts.max_mismatch_pct);
  // A prefix is not a substring match.
  CHECK(opts.for_screen("xlava_720p").max_mismatch_pct ==
        opts.max_mismatch_pct);
}

TEST(a_tighter_screen_and_an_impossible_budget) {
  auto dir = dir_for("per-screen-tight");
  CHECK(export_image(scene(320, 180), dir / "hud.png"));
  auto noisy = scene(320, 180);
  draw_rectangle(noisy, 0, 0, 8, 8, Color{255, 0, 0, 255});
  const auto current = dir / "current.png";
  CHECK(export_image(noisy, current));

  ScreenshotBaselineOptions opts;
  opts.baseline_dir = dir.string();
  opts.max_mismatch_pct = 5.0; // globally forgiving
  opts.per_screen["hud"] = {.max_mismatch_pct = 0.0};
  CHECK(check_screenshot_baseline(current, "hud", opts).status ==
        ExpectScreenshotStatus::Mismatch);

  // A budget no comparison could mean is refused, not treated as a pass.
  opts.per_screen["hud"] = {.max_mismatch_pct = 400.0};
  const auto bad = check_screenshot_baseline(current, "hud", opts);
  CHECK(bad.status == ExpectScreenshotStatus::InvalidTolerance);
  CHECK(bad.diff.total_pixels == 0);
  CHECK(expect_screenshot_message("hud", bad, opts)
            .find("invalid tolerance") != std::string::npos);
  opts.per_screen["hud"] = {.channel_tolerance = -1};
  CHECK(check_screenshot_baseline(current, "hud", opts).status ==
        ExpectScreenshotStatus::InvalidTolerance);
  std::filesystem::remove_all(dir);
}

TEST(expect_screenshot_reads_the_per_screen_table) {
  auto dir = dir_for("per-screen-handler");
  CHECK(export_image(scene(320, 180), dir / "lava_720p.png"));
  ScreenshotBaselineOptions opts;
  opts.baseline_dir = dir.string();
  opts.per_screen["lava_*"] = {.max_mismatch_pct = 10.0};
  auto gone = run_expect(HandleExpectScreenshotCommand(
                             capture_image(scene(320, 180, false)), opts),
                         "lava_720p");
  CHECK(gone.is_consumed() && gone.succeeded());
  std::filesystem::remove_all(dir);
}

int main() { return ui_test::run_registered_tests("E2E expect_screenshot"); }

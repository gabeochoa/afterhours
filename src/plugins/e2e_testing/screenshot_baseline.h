#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <format>
#include <map>
#include <optional>
#include <string>

#include "../../image.h"
#include "pending_command.h"

namespace afterhours {
namespace testing {

// Screenshot comparisons are strict about size by default: a capture whose
// dimensions differ from the reference fails, however similar it looks.
// A game rendering the same scene at 1x on one machine and 2x on another
// can opt in to a declared logical size instead, and can watch one region
// of the frame rather than all of it. Both are options below because the
// baseline check, the expect_screenshot command and the frame-to-frame
// diffs all want the same contract.
// One screen's tolerance, for the screen that is legitimately noisier than
// the rest -- particles, a shader backdrop, text that rasterises differently
// per machine. Either field may be left unset to keep the global answer.
struct ScreenshotTolerance {
  std::optional<int> channel_tolerance;
  std::optional<double> max_mismatch_pct;
};

struct ScreenshotBaselineOptions {
  int channel_tolerance = 8;
  double max_mismatch_pct = 0.05;
  std::string baseline_dir = "screenshot-baselines";
  bool update_baselines = false;
  // Opt-in logical size, e.g. {1280, 720}. When set, both frames are
  // resized to this size in memory before they're compared, so 1x and 2x
  // captures of one scene can pass within tolerance while a removed
  // landmark still fails. Each frame has to carry the logical aspect
  // ratio (whole-pixel rounding aside); anything else is refused rather
  // than stretched. Resampling moves pixels along hard edges, so a game
  // turning this on usually raises max_mismatch_pct to match its art.
  // References are never rewritten to make a comparison pass: only
  // update_baselines writes one, and it stores the capture as captured.
  std::optional<ImageSize> logical_size;
  // Opt-in sub-rectangle to compare, in logical coordinates when
  // logical_size is set and in capture pixels otherwise. The mismatch
  // percentage is of the region itself. A region that doesn't lie fully
  // inside the compared frame is refused, since clipping it would check
  // less than the caller asked for.
  std::optional<RectangleType> region;
  // Per-screen tolerances by baseline name. Without these, one noisy screen
  // raises the budget for every screen, which is how a removed landmark on a
  // quiet screen starts passing (WM kept its own per-screen table for this).
  // A key ending in `*` is a prefix -- "lava_*" covers a screen captured at
  // several sizes -- and the longest matching prefix wins, with an exact
  // name beating any prefix. Nothing here loosens a screen nobody named.
  std::map<std::string, ScreenshotTolerance> per_screen;

  // The options one baseline is actually compared under.
  ScreenshotBaselineOptions for_screen(const std::string &name) const {
    ScreenshotBaselineOptions out = *this;
    const ScreenshotTolerance *chosen = nullptr;
    if (auto exact = per_screen.find(name); exact != per_screen.end()) {
      chosen = &exact->second;
    } else {
      size_t longest = 0;
      for (const auto &[pattern, tolerance] : per_screen) {
        if (pattern.empty() || pattern.back() != '*')
          continue;
        const std::string_view prefix(pattern.data(), pattern.size() - 1);
        if (name.size() >= prefix.size() &&
            std::string_view(name).substr(0, prefix.size()) == prefix &&
            prefix.size() >= longest) {
          longest = prefix.size();
          chosen = &tolerance;
        }
      }
    }
    if (chosen) {
      if (chosen->channel_tolerance)
        out.channel_tolerance = *chosen->channel_tolerance;
      if (chosen->max_mismatch_pct)
        out.max_mismatch_pct = *chosen->max_mismatch_pct;
    }
    return out;
  }

  bool tolerance_valid() const {
    return channel_tolerance >= 0 && channel_tolerance <= 255 &&
           std::isfinite(max_mismatch_pct) && max_mismatch_pct >= 0.0 &&
           max_mismatch_pct <= 100.0;
  }
};

// Why a comparison produced the diff it did. Only Compared means pixels
// were actually looked at; every refusal leaves total_pixels at zero, so
// it can't be mistaken for a clean match by a caller that only reads the
// mismatch percentage.
enum class ScreenshotDiffStatus {
  NotCompared,
  Compared,
  SizeMismatch,        // strict comparison, captures differ in size
  AspectMismatch,      // a frame doesn't carry the logical aspect ratio
  InvalidImage,        // empty or truncated frame
  InvalidLogicalSize,  // non-positive, or beyond ImageLimits
  InvalidRegion,       // empty, non-finite, or not inside the frame
  InvalidTolerance,    // a budget no comparison could mean
};

struct ScreenshotDiff {
  // True only when pixels were compared, which after logical-size
  // normalisation doesn't mean the captures arrived the same size.
  bool size_match = false;
  long long mismatched_pixels = 0;
  long long total_pixels = 0;
  int max_channel_delta = 0;
  ScreenshotDiffStatus status = ScreenshotDiffStatus::NotCompared;
  ImageSize a_size;         // first frame as captured
  ImageSize b_size;         // second frame as captured
  ImageSize compared_size;  // what was diffed; {0, 0} on a refusal
  double mismatch_pct() const {
    return total_pixels == 0 ? 100.0
                             : 100.0 * static_cast<double>(mismatched_pixels) /
                                   static_cast<double>(total_pixels);
  }
  bool within(const ScreenshotBaselineOptions &o) const {
    return status == ScreenshotDiffStatus::Compared && size_match &&
           total_pixels > 0 && mismatch_pct() <= o.max_mismatch_pct;
  }
};

namespace screenshot_baseline_detail {

inline ImageSize size_of(const Image &image) {
  return ImageSize{image.width, image.height};
}

inline ScreenshotDiff refused(ScreenshotDiffStatus status, const Image &a,
                              const Image &b) {
  ScreenshotDiff d;
  d.status = status;
  d.a_size = size_of(a);
  d.b_size = size_of(b);
  return d;
}

inline bool logical_size_valid(ImageSize size) {
  const ImageLimits limits;
  if (size.width <= 0 || size.height <= 0 ||
      size.width > limits.max_dimension ||
      size.height > limits.max_dimension)
    return false;
  const std::size_t bytes = static_cast<std::size_t>(size.width) *
                            static_cast<std::size_t>(size.height) * 4;
  return bytes <= limits.max_bytes;
}

// A capture carries the logical aspect when it's within half a pixel of an
// exact scaling of it in each dimension. Exact multiples (1280x720 at 2x)
// are the common case, but letterboxing rounds to whole pixels too, and
// 1366x768 content isn't a different aspect from 1280x720 in any sense a
// game would care about. The cross-product form keeps this in integers:
// rounding each dimension by at most half a pixel moves
// |w*H - h*W| by at most (W + H) / 2.
inline bool aspect_matches(ImageSize size, ImageSize logical) {
  const long long cross = static_cast<long long>(size.width) * logical.height -
                          static_cast<long long>(size.height) * logical.width;
  const long long distance = cross < 0 ? -cross : cross;
  return 2 * distance <=
         static_cast<long long>(logical.width) + logical.height;
}

inline bool region_fits(RectangleType region, ImageSize frame) {
  return std::isfinite(region.x) && std::isfinite(region.y) &&
         std::isfinite(region.width) && std::isfinite(region.height) &&
         region.width > 0.f && region.height > 0.f && region.x >= 0.f &&
         region.y >= 0.f &&
         region.x + region.width <= static_cast<float>(frame.width) &&
         region.y + region.height <= static_cast<float>(frame.height);
}

inline std::string size_text(ImageSize size) {
  return std::format("{}x{}", size.width, size.height);
}

inline std::string region_text(RectangleType region) {
  return std::format("{:g},{:g} {:g}x{:g}", region.x, region.y, region.width,
                     region.height);
}

}  // namespace screenshot_baseline_detail

// Strict tolerant diff: the frames have to be the same size, and that's
// still what every caller gets unless it asks for something else.
inline ScreenshotDiff diff_images(const Image &a, const Image &b,
                                  int channel_tolerance = 8) {
  namespace detail = screenshot_baseline_detail;
  if (!image_valid(a) || !image_valid(b))
    return detail::refused(ScreenshotDiffStatus::InvalidImage, a, b);
  if (a.width != b.width || a.height != b.height)
    return detail::refused(ScreenshotDiffStatus::SizeMismatch, a, b);
  ScreenshotDiff d;
  d.status = ScreenshotDiffStatus::Compared;
  d.size_match = true;
  d.a_size = detail::size_of(a);
  d.b_size = detail::size_of(b);
  d.compared_size = d.a_size;
  d.total_pixels = static_cast<long long>(a.width) * a.height;
  const std::size_t n = static_cast<std::size_t>(d.total_pixels);
  for (std::size_t i = 0; i < n; ++i) {
    int mx = 0;
    for (int c = 0; c < 4; ++c) {
      int delta = std::abs(static_cast<int>(a.rgba[i * 4 + c]) -
                           static_cast<int>(b.rgba[i * 4 + c]));
      mx = std::max(mx, delta);
    }
    d.max_channel_delta = std::max(d.max_channel_delta, mx);
    if (mx > channel_tolerance) ++d.mismatched_pixels;
  }
  return d;
}

// The options form honours logical_size and region on top of the strict
// diff. Default options behave exactly like the strict call, and
// baseline_dir/update_baselines mean nothing here: nothing is read from or
// written to disk, and neither frame is modified.
inline ScreenshotDiff diff_images(const Image &a, const Image &b,
                                  const ScreenshotBaselineOptions &opts) {
  namespace detail = screenshot_baseline_detail;
  if (!opts.tolerance_valid())
    return detail::refused(ScreenshotDiffStatus::InvalidTolerance, a, b);
  if (!opts.logical_size && !opts.region)
    return diff_images(a, b, opts.channel_tolerance);
  if (!image_valid(a) || !image_valid(b))
    return detail::refused(ScreenshotDiffStatus::InvalidImage, a, b);

  ImageSize frame;
  if (opts.logical_size) {
    if (!detail::logical_size_valid(*opts.logical_size))
      return detail::refused(ScreenshotDiffStatus::InvalidLogicalSize, a, b);
    // Both frames answer to the declared size, not to each other, so two
    // 4:3 captures can't talk their way into a 16:9 comparison.
    if (!detail::aspect_matches(detail::size_of(a), *opts.logical_size) ||
        !detail::aspect_matches(detail::size_of(b), *opts.logical_size))
      return detail::refused(ScreenshotDiffStatus::AspectMismatch, a, b);
    frame = *opts.logical_size;
  } else {
    if (a.width != b.width || a.height != b.height)
      return detail::refused(ScreenshotDiffStatus::SizeMismatch, a, b);
    frame = detail::size_of(a);
  }
  if (opts.region && !detail::region_fits(*opts.region, frame))
    return detail::refused(ScreenshotDiffStatus::InvalidRegion, a, b);

  Image left = a;
  Image right = b;
  if (opts.logical_size) {
    const auto at_logical = [&](Image &image) {
      if (image.width == frame.width && image.height == frame.height)
        return true;  // already logical; leave its pixels exactly as drawn
      return resize(image, frame.width, frame.height);
    };
    if (!at_logical(left) || !at_logical(right))
      return detail::refused(ScreenshotDiffStatus::InvalidLogicalSize, a, b);
  }
  if (opts.region && (!crop(left, *opts.region) || !crop(right, *opts.region)))
    return detail::refused(ScreenshotDiffStatus::InvalidRegion, a, b);

  ScreenshotDiff d = diff_images(left, right, opts.channel_tolerance);
  d.a_size = detail::size_of(a);
  d.b_size = detail::size_of(b);
  return d;
}

// Compare one region of two captured frames, e.g. the frames before and
// after an action. The region argument replaces any region in opts; a
// logical_size in opts means the coordinates are logical, so the same
// rectangle works at 1x and at 2x.
inline ScreenshotDiff
diff_image_region(const Image &a, const Image &b, RectangleType region,
                  const ScreenshotBaselineOptions &opts = {}) {
  ScreenshotBaselineOptions region_opts = opts;
  region_opts.region = region;
  return diff_images(a, b, region_opts);
}

enum class ExpectScreenshotStatus {
  Passed,
  Updated,
  MissingBaseline,
  Mismatch,
  SizeMismatch,
  UnreadableCurrent,
  UnreadableBaseline,
  AspectMismatch,
  InvalidImage,
  InvalidLogicalSize,
  InvalidRegion,
  InvalidTolerance,
};

struct ExpectScreenshotResult {
  ExpectScreenshotStatus status;
  ScreenshotDiff diff;
  std::string baseline_path;
  bool passed() const {
    return status == ExpectScreenshotStatus::Passed ||
           status == ExpectScreenshotStatus::Updated;
  }
};

inline ScreenshotBaselineOptions
screenshot_baseline_options(bool update_baselines,
                            const std::string &screenshot_dir = "") {
  ScreenshotBaselineOptions opts;
  opts.update_baselines = update_baselines;
  if (!screenshot_dir.empty()) opts.baseline_dir = screenshot_dir;
  return opts;
}

inline std::string baseline_path_for(const ScreenshotBaselineOptions &o,
                                     const std::string &name) {
  return (std::filesystem::path(o.baseline_dir) / (name + ".png")).string();
}

// Compare a capture the game wrote to current_path against its baseline.
// Checking never writes anything, so the reference keeps its bytes and the
// capture stays put as the game's failure image; opts.update_baselines is
// the one explicit switch that rewrites a reference.
inline ExpectScreenshotResult
check_screenshot_baseline(const std::filesystem::path &current_path,
                          const std::string &name,
                          const ScreenshotBaselineOptions &given) {
  const ScreenshotBaselineOptions opts = given.for_screen(name);
  const auto baseline = baseline_path_for(opts, name);
  ExpectScreenshotResult r{ExpectScreenshotStatus::Mismatch, {}, baseline};
  if (opts.update_baselines) {
    // The capture goes in as captured, logical size or not. Later checks
    // normalise both sides in memory, so a reference updated from a 2x
    // machine still accepts a 1x capture.
    std::error_code ec;
    std::filesystem::create_directories(opts.baseline_dir, ec);
    std::filesystem::copy_file(
        current_path, baseline,
        std::filesystem::copy_options::overwrite_existing, ec);
    r.status = ec ? ExpectScreenshotStatus::UnreadableCurrent
                  : ExpectScreenshotStatus::Updated;
    return r;
  }
  if (!std::filesystem::exists(baseline)) {
    r.status = ExpectScreenshotStatus::MissingBaseline;
    return r;
  }
  auto current = load_image(current_path);
  if (!current) {
    r.status = ExpectScreenshotStatus::UnreadableCurrent;
    return r;
  }
  auto base = load_image(baseline);
  if (!base) {
    r.status = ExpectScreenshotStatus::UnreadableBaseline;
    return r;
  }
  r.diff = diff_images(*current, *base, opts);
  switch (r.diff.status) {
    case ScreenshotDiffStatus::Compared:
      r.status = r.diff.within(opts) ? ExpectScreenshotStatus::Passed
                                     : ExpectScreenshotStatus::Mismatch;
      break;
    case ScreenshotDiffStatus::SizeMismatch:
      r.status = ExpectScreenshotStatus::SizeMismatch;
      break;
    case ScreenshotDiffStatus::AspectMismatch:
      r.status = ExpectScreenshotStatus::AspectMismatch;
      break;
    case ScreenshotDiffStatus::InvalidLogicalSize:
      r.status = ExpectScreenshotStatus::InvalidLogicalSize;
      break;
    case ScreenshotDiffStatus::InvalidRegion:
      r.status = ExpectScreenshotStatus::InvalidRegion;
      break;
    case ScreenshotDiffStatus::InvalidTolerance:
      r.status = ExpectScreenshotStatus::InvalidTolerance;
      break;
    case ScreenshotDiffStatus::InvalidImage:
    case ScreenshotDiffStatus::NotCompared:
      r.status = ExpectScreenshotStatus::InvalidImage;
      break;
  }
  return r;
}

inline std::string
expect_screenshot_message(const std::string &name,
                          const ExpectScreenshotResult &r,
                          const ScreenshotBaselineOptions &given) {
  const ScreenshotBaselineOptions opts = given.for_screen(name);
  switch (r.status) {
    case ExpectScreenshotStatus::Passed:
      return "";
    case ExpectScreenshotStatus::Updated:
      return "";
    case ExpectScreenshotStatus::MissingBaseline:
      return "expect_screenshot '" + name + "': missing baseline " +
             r.baseline_path + " (run with --update-baselines to create it)";
    case ExpectScreenshotStatus::UnreadableCurrent:
      return "expect_screenshot '" + name + "': captured image unreadable";
    case ExpectScreenshotStatus::UnreadableBaseline:
      return "expect_screenshot '" + name + "': baseline unreadable: " +
             r.baseline_path;
    case ExpectScreenshotStatus::SizeMismatch:
      return std::format(
          "expect_screenshot '{}': size mismatch (current {}, baseline {}) "
          "vs {}; size matching is strict unless logical_size is set",
          name, screenshot_baseline_detail::size_text(r.diff.a_size),
          screenshot_baseline_detail::size_text(r.diff.b_size),
          r.baseline_path);
    case ExpectScreenshotStatus::AspectMismatch:
      return std::format(
          "expect_screenshot '{}': aspect mismatch (current {}, baseline "
          "{}, logical {}) vs {}; refusing to stretch across aspect ratios",
          name, screenshot_baseline_detail::size_text(r.diff.a_size),
          screenshot_baseline_detail::size_text(r.diff.b_size),
          opts.logical_size
              ? screenshot_baseline_detail::size_text(*opts.logical_size)
              : std::string{"unset"},
          r.baseline_path);
    case ExpectScreenshotStatus::InvalidLogicalSize:
      return std::format("expect_screenshot '{}': invalid logical size {}",
                         name,
                         opts.logical_size
                             ? screenshot_baseline_detail::size_text(
                                   *opts.logical_size)
                             : std::string{"unset"});
    case ExpectScreenshotStatus::InvalidRegion:
      return std::format(
          "expect_screenshot '{}': invalid region {} for the compared "
          "frame vs {}",
          name,
          opts.region ? screenshot_baseline_detail::region_text(*opts.region)
                      : std::string{"unset"},
          r.baseline_path);
    case ExpectScreenshotStatus::InvalidImage:
      return std::format("expect_screenshot '{}': captured or baseline "
                         "image is empty or truncated (current {}, baseline "
                         "{}) vs {}",
                         name,
                         screenshot_baseline_detail::size_text(r.diff.a_size),
                         screenshot_baseline_detail::size_text(r.diff.b_size),
                         r.baseline_path);
    case ExpectScreenshotStatus::InvalidTolerance:
      return std::format(
          "expect_screenshot '{}': invalid tolerance (channel {}, budget "
          "{}%); a budget outside 0..100 or a channel outside 0..255 is a "
          "config bug, not a pass",
          name, opts.channel_tolerance, opts.max_mismatch_pct);
    case ExpectScreenshotStatus::Mismatch: {
      std::string context;
      if (opts.logical_size)
        context += " at logical " +
                   screenshot_baseline_detail::size_text(*opts.logical_size);
      if (opts.region)
        context += " in region " +
                   screenshot_baseline_detail::region_text(*opts.region);
      return "expect_screenshot '" + name + "': " +
             std::to_string(r.diff.mismatched_pixels) + "/" +
             std::to_string(r.diff.total_pixels) + " pixels differ (" +
             std::to_string(r.diff.mismatch_pct()) + "%, budget " +
             std::to_string(opts.max_mismatch_pct) + "%, max channel delta " +
             std::to_string(r.diff.max_channel_delta) + ")" + context +
             " vs " + r.baseline_path;
    }
  }
  return "expect_screenshot '" + name + "': failed";
}

// Capture-to-path callback: writes the current frame as PNG to `path`.
using ScreenshotCaptureFn = std::function<bool(const std::string &)>;

inline void take_expect_screenshot(const ScreenshotCaptureFn &fn,
                                   PendingE2ECommand &cmd,
                                   const ScreenshotBaselineOptions &opts) {
    if (!cmd.has_args(1)) {
        cmd.fail("expect_screenshot requires a baseline name");
        return;
    }
    if (!fn) {
        cmd.fail("expect_screenshot capture callback not set");
        return;
    }
    const std::string &name = cmd.args[0];
    if (opts.update_baselines) {
        std::error_code ec;
        std::filesystem::create_directories(opts.baseline_dir, ec);
        if (!fn(baseline_path_for(opts, name))) {
            cmd.fail(std::format("expect_screenshot '{}' failed to capture", name));
            return;
        }
        cmd.consume();
        return;
    }
    const auto current = std::filesystem::temp_directory_path() /
                           ("afterhours-expect-" + name + ".png");
    if (!fn(current.string())) {
        cmd.fail(std::format("expect_screenshot '{}' failed to capture", name));
        return;
    }
    auto result = check_screenshot_baseline(current, name, opts);
    std::error_code ec;
    std::filesystem::remove(current, ec);
    if (result.passed())
        cmd.consume();
    else
        cmd.fail(expect_screenshot_message(name, result, opts));
}

struct HandleExpectScreenshotCommand : System<PendingE2ECommand> {
    HandleExpectScreenshotCommand(ScreenshotCaptureFn fn,
                                  ScreenshotBaselineOptions opts = {})
        : capture_fn_(std::move(fn)), opts_(std::move(opts)) {}

    virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                               float) override {
        if (cmd.is_consumed() || !cmd.is("expect_screenshot")) return;
        take_expect_screenshot(capture_fn_, cmd, opts_);
    }

   private:
    ScreenshotCaptureFn capture_fn_;
    ScreenshotBaselineOptions opts_;
};


} // namespace testing
} // namespace afterhours

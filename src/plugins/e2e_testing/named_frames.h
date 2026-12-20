#pragma once

#include <cmath>
#include <format>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "../../render_capture.h"
#include "screenshot_baseline.h"
#include "visible_text.h"

namespace afterhours {
namespace testing {

struct NamedFrameResult {
  bool passed = false;
  ScreenshotDiff diff;
  std::string message;
};

// Frames a script captured by name, compared against each other rather
// than a committed baseline. Construction options carry the logical
// size and tolerance; baseline_dir means nothing here, and nothing is
// read from or written to disk.
struct NamedFrames {
  ScreenshotBaselineOptions options;

  explicit NamedFrames(ScreenshotBaselineOptions opts = {}) : options(opts) {}

  // A duplicate name fails instead of overwriting: asserting against a
  // stale frame from an earlier script should never pass quietly.
  bool capture(std::string_view name, Image image) {
    if (name.empty() || !image_valid(image) || frames_.count(std::string(name)))
      return false;
    frames_.emplace(std::string(name), std::move(image));
    return true;
  }

  bool has(std::string_view name) const {
    return frames_.count(std::string(name)) != 0;
  }
  const Image *get(std::string_view name) const {
    const auto it = frames_.find(std::string(name));
    return it == frames_.end() ? nullptr : &it->second;
  }
  void clear() { frames_.clear(); }
  void clear(std::string_view name) { frames_.erase(std::string(name)); }
  std::size_t size() const { return frames_.size(); }

  NamedFrameResult
  expect_changed(std::string_view before, std::string_view after,
                 std::optional<RectangleType> region = std::nullopt,
                 std::optional<double> budget_pct = std::nullopt) const {
    return expect(before, after, region, budget_pct, true);
  }
  NamedFrameResult
  expect_unchanged(std::string_view before, std::string_view after,
                   std::optional<RectangleType> region = std::nullopt,
                   std::optional<double> budget_pct = std::nullopt) const {
    return expect(before, after, region, budget_pct, false);
  }

private:
  std::map<std::string, Image> frames_;

  static std::string_view refusal(ScreenshotDiffStatus status) {
    switch (status) {
      case ScreenshotDiffStatus::SizeMismatch:
        return "captures differ in size and no logical size is set";
      case ScreenshotDiffStatus::AspectMismatch:
        return "a capture doesn't carry the logical aspect ratio";
      case ScreenshotDiffStatus::InvalidImage:
        return "a capture is empty or truncated";
      case ScreenshotDiffStatus::InvalidLogicalSize:
        return "the logical size is invalid";
      case ScreenshotDiffStatus::InvalidRegion:
        return "the region doesn't lie fully inside the frame";
      case ScreenshotDiffStatus::NotCompared:
      case ScreenshotDiffStatus::Compared:
        return "nothing was compared";
    }
    return "nothing was compared";
  }

  NamedFrameResult expect(std::string_view before, std::string_view after,
                          std::optional<RectangleType> region,
                          std::optional<double> budget_pct,
                          bool want_change) const {
    const std::string where =
        region ? std::format(" in region {:g},{:g} {:g}x{:g}", region->x,
                             region->y, region->width, region->height)
               : "";
    const auto fail = [&](std::string why) {
      return NamedFrameResult{
          false, {},
          std::format("'{}' -> '{}'{}: {}", before, after, where, why)};
    };
    const Image *a = get(before);
    const Image *b = get(after);
    if (!a) return fail(std::format("no frame named '{}'", before));
    if (!b) return fail(std::format("no frame named '{}'", after));
    const double budget = budget_pct.value_or(options.max_mismatch_pct);
    if (!std::isfinite(budget) || budget < 0.0 || budget > 100.0)
      return fail(std::format("budget {:g}% isn't between 0 and 100", budget));

    ScreenshotBaselineOptions opts = options;
    opts.region = region;
    opts.max_mismatch_pct = budget;
    NamedFrameResult result;
    result.diff = diff_images(*a, *b, opts);
    if (result.diff.status != ScreenshotDiffStatus::Compared) {
      result.message = std::format(
          "'{}' -> '{}'{}: {} ({}x{} and {}x{})", before, after, where,
          refusal(result.diff.status), result.diff.a_size.width,
          result.diff.a_size.height, result.diff.b_size.width,
          result.diff.b_size.height);
      return result;
    }
    const double pct = result.diff.mismatch_pct();
    result.passed = want_change ? pct > budget : pct <= budget;
    if (!result.passed)
      result.message = std::format(
          "'{}' -> '{}'{}: {}/{} pixels differ ({:.3f}%, budget {:g}%, max "
          "channel delta {}), expected {}",
          before, after, where, result.diff.mismatched_pixels,
          result.diff.total_pixels, pct, budget,
          result.diff.max_channel_delta, want_change ? "a change" : "no change");
    return result;
  }
};

// Returns the current frame as CPU pixels, or nothing when capture failed.
using FrameCaptureFn = std::function<std::optional<Image>()>;

inline std::optional<Image> image_from_capture(std::optional<RGBACapture> shot) {
  if (!shot) return std::nullopt;
  Image image{shot->width, shot->height, std::move(shot->pixels)};
  return image_valid(image) ? std::optional<Image>(std::move(image))
                            : std::nullopt;
}

namespace named_frames_detail {
inline std::optional<float> number(std::string_view text) {
  try {
    std::size_t used = 0;
    const float value = std::stof(std::string(text), &used);
    if (used != text.size() || !std::isfinite(value)) return std::nullopt;
    return value;
  } catch (...) {
    return std::nullopt;
  }
}
} // namespace named_frames_detail

// capture_frame, expect_frame_changed, expect_frame_unchanged, and
// clear_frames. Assertions fail immediately, since captured frames
// don't change and retrying one would only waste the script's budget.
struct HandleNamedFramesCommand : System<PendingE2ECommand> {
  explicit HandleNamedFramesCommand(FrameCaptureFn fn,
                                    ScreenshotBaselineOptions opts = {},
                                    bool wait_for_render = true)
      : capture_fn_(std::move(fn)),
        frames_(std::make_shared<NamedFrames>(opts)),
        wait_for_render_(wait_for_render) {}
  HandleNamedFramesCommand(FrameCaptureFn fn,
                           std::shared_ptr<NamedFrames> frames,
                           bool wait_for_render = true)
      : capture_fn_(std::move(fn)), frames_(std::move(frames)),
        wait_for_render_(wait_for_render) {}

  std::shared_ptr<NamedFrames> frames() const { return frames_; }

  virtual void for_each_with(Entity &, PendingE2ECommand &cmd,
                             float) override {
    if (cmd.is_consumed()) return;
    if (cmd.is("capture_frame"))
      capture(cmd);
    else if (cmd.is("expect_frame_changed"))
      check(cmd, true);
    else if (cmd.is("expect_frame_unchanged"))
      check(cmd, false);
    else if (cmd.is("clear_frames")) {
      if (cmd.args.size() > 1)
        cmd.fail("clear_frames takes at most one frame name");
      else {
        if (cmd.args.empty()) frames_->clear(); else frames_->clear(cmd.args[0]);
        cmd.consume();
      }
    }
  }

private:
  FrameCaptureFn capture_fn_;
  std::shared_ptr<NamedFrames> frames_;
  bool wait_for_render_;

  void capture(PendingE2ECommand &cmd) {
    if (cmd.args.size() != 1 || cmd.args[0].empty()) {
      cmd.fail("capture_frame requires one frame name");
      return;
    }
    if (!capture_fn_) {
      cmd.fail("capture_frame: no capture callback registered");
      return;
    }
    if (frames_->has(cmd.args[0])) {
      cmd.fail(std::format("capture_frame '{}' is already captured; "
                           "clear_frames first", cmd.args[0]));
      return;
    }
    if (wait_for_render_) {
      const long long gen = static_cast<long long>(
          VisibleTextRegistry::instance().generation());
      if (cmd.seen_render < 0) cmd.seen_render = gen;
      if (cmd.seen_render == gen) {
        cmd.retry();
        return;
      }
    }
    auto image = capture_fn_();
    if (!image || !frames_->capture(cmd.args[0], std::move(*image)))
      cmd.fail(std::format("capture_frame '{}' failed to capture", cmd.args[0]));
    else
      cmd.consume();
  }

  void check(PendingE2ECommand &cmd, bool want_change) {
    const std::string usage =
        std::format("{} before after [budget_pct | x y w h [budget_pct]]", cmd.name);
    if (cmd.args.size() != 2 && cmd.args.size() != 3 && cmd.args.size() != 6 &&
        cmd.args.size() != 7) {
      cmd.fail("usage: " + usage);
      return;
    }
    std::optional<RectangleType> region;
    std::optional<double> budget;
    const auto read = [&](std::size_t i) {
      return named_frames_detail::number(cmd.arg(i));
    };
    if (cmd.args.size() >= 6) {
      const auto x = read(2), y = read(3), w = read(4), h = read(5);
      if (!x || !y || !w || !h) {
        cmd.fail("usage: " + usage + " (region isn't numbers)");
        return;
      }
      region = RectangleType{*x, *y, *w, *h};
    }
    if (cmd.args.size() == 3 || cmd.args.size() == 7) {
      const auto value = read(cmd.args.size() - 1);
      if (!value) {
        cmd.fail("usage: " + usage + " (budget isn't a number)");
        return;
      }
      budget = static_cast<double>(*value);
    }
    const auto result =
        want_change ? frames_->expect_changed(cmd.args[0], cmd.args[1], region, budget)
                    : frames_->expect_unchanged(cmd.args[0], cmd.args[1], region, budget);
    if (result.passed)
      cmd.consume();
    else
      cmd.fail(std::format("{} {}", cmd.name, result.message));
  }
};

} // namespace testing
} // namespace afterhours

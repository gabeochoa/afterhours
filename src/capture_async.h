#pragma once

#include "config.h"

#include <chrono>
#include <filesystem>
#include <future>
#include <optional>

#include "render_capture.h"

// <future> stays: SaveJob/encode_async put it in public API.

namespace afterhours::capture_async {

std::optional<PNGCapture> encode_png(const RGBACapture &capture);

bool save_png(const RGBACapture &capture,
              const std::filesystem::path &path);

struct SaveJob {
  std::future<bool> future;
  bool valid() const { return future.valid(); }
  bool done() {
    return future.valid() &&
           future.wait_for(std::chrono::seconds(0)) ==
               std::future_status::ready;
  }

  bool wait() { return future.valid() ? future.get() : false; }
};

SaveJob save_async(RGBACapture capture, std::filesystem::path path);

std::future<std::optional<PNGCapture>>
encode_async(RGBACapture capture);

} // namespace afterhours::capture_async

#ifndef AH_COMPILED
#include "capture_async_impl.h"
#endif

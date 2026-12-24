#!/bin/bash
# No suitable device warns loudly; with one, a test SKIP is a failure.
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BIN="$ROOT/output/linux"

"$BIN/vulkan_probe"
probe=$?
if [ "$probe" -ne 0 ]; then
  echo "::warning::No Vulkan device here meets afterhours' requirements (probe exit $probe); the Linux tests compiled and linked, but nothing ran against a driver."
  exit 0
fi

fail=0
for t in render_capture_vulkan_test sokol_screenshot_test sokol_blend_test sokol_geometry_test; do
  echo "Running $t"
  out="$("$BIN/$t" 2>&1)"
  status=$?
  printf '%s\n' "$out"
  if [ "$status" -ne 0 ]; then
    echo "::error::$t failed ($status)"
    fail=1
  elif printf '%s' "$out" | grep -q '^SKIP'; then
    echo "::error::$t skipped although the probe found a suitable device"
    fail=1
  fi
done
exit "$fail"

#include "check.h"

#include <afterhours/src/frame_rate_stats.h>

#include <cmath>
#include <cstdio>

using afterhours::FrameRateStats;

#define NEAR(a, b) (std::fabs((a) - (b)) < 0.01f)

int main() {
  {
    FrameRateStats stats(2.f);
    int windows = 0;
    for (int i = 0; i < 119; i++)
      windows += stats.add(1.f / 60.f);
    CHECK(windows == 0);
    CHECK(!stats.ready());
    windows += stats.add(1.f / 60.f);
    CHECK(windows == 1);
    CHECK(stats.ready());
    CHECK(NEAR(stats.fps(), 60.f));
    CHECK(NEAR(stats.avg_frame_ms(), 1000.f / 60.f));
  }

  {
    FrameRateStats stats(1.f);
    for (int i = 0; i < 9; i++)
      stats.add(0.1f);
    stats.add(0.1f);
    CHECK(NEAR(stats.fps(), 10.f));
    for (int i = 0; i < 8; i++)
      stats.add(0.05f);
    stats.add(0.6f);
    CHECK(NEAR(stats.fps(), 9.f));
    CHECK(NEAR(stats.max_frame_ms(), 600.f));
  }

  return report();
}

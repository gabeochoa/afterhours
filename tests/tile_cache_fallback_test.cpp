// tile_cache_fallback_test.cpp
// The tile cache is raylib-only. On a backend without it, asking for one must
// still draw the whole frame, every frame, and say why in stats -- not draw
// nothing, and not warn once a frame about being unimplemented.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;

TEST(unsupported_backend_renders_uncached) {
  FontManager fonts;
  TileCachedRenderer cache;
  for (int frame = 0; frame < 3; ++frame) {
    Arena arena(Arena::DEFAULT_CAPACITY);
    RenderCommandBuffer buffer(arena);
    buffer.add_rectangle({10, 10, 80, 40}, Color{200, 90, 60, 255}, 0);
    buffer.add_rectangle({30, 70, 80, 40}, Color{60, 90, 200, 255}, 0);
    clear_draw_calls();
    const TileCacheStats stats = cache.render(buffer, fonts, 512, 384);
    CHECK(!stats.cached);
    CHECK(stats.fallback == TileCacheFallback::UnsupportedBackend);
    CHECK(draw_calls().size() == 2);
  }
  CHECK(cache.stats().uncacheable_frames == 3);
}

int main() { return ui_test::run_registered_tests("tile cache fallback"); }

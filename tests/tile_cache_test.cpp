// tile_cache_test.cpp
// The tile hash cache against the uncached batched renderer, in pixels.
// A cache bug is a stale tile, so every case renders the same commands both
// ways and compares the whole surface: static, moved, retexted, translucent,
// clipped, across tile borders, resized, hidpi, and the fallbacks.
//
// RGB tolerance is 3/255 a channel. Tiles store premultiplied 8-bit colour,
// so a translucent pixel rounds once going in and once coming out; opaque
// pixels are exact. Anything structural -- a stale tile, a flipped scissor,
// double alpha -- is off by tens at least.
//
// Alpha is compared separately, on purpose. Raylib's default blend applies
// SrcAlpha to the alpha channel too, so uncached translucent UI punches the
// render texture's alpha down (a 50% pixel over an opaque clear leaves 191,
// not 255) and presenting that texture then fades it again. The cache stores
// real coverage, so its alpha is the correct one and cannot match the bug.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/utilities.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

static constexpr int WIDTH = 512;
static constexpr int HEIGHT = 384;
static constexpr Color BACKGROUND{24, 28, 36, 255};

static FontManager &test_fonts() {
  static FontManager fonts;
  if (fonts.fonts.empty()) {
    fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  }
  return fonts;
}

static void card(RenderCommandBuffer &b, float x, float y, float w, float h,
                 Color fill, const std::string &label) {
  const RectangleType rect{x, y, w, h};
  b.add_rounded_rectangle(rect, fill, .25f, 8, std::bitset<4>().set(), 0);
  b.add_border(rect, Color{220, 228, 240, 255}, .25f, 8,
               std::bitset<4>().set(), 2.f, 0, -1);
  b.add_scissor_start(static_cast<int>(x), static_cast<int>(y),
                      static_cast<int>(w), static_cast<int>(h), 0);
  b.add_text({x + 8.f, y, w - 16.f, h}, label, UIComponent::DEFAULT_FONT,
             18.f, Color{245, 248, 252, 255}, TextAlignment::Left, 0);
  b.add_scissor_end(0);
}

static void scene(RenderCommandBuffer &b) {
  for (int row = 0; row < 4; ++row)
    for (int col = 0; col < 4; ++col)
      card(b, 12.f + col * 126.f, 12.f + row * 92.f, 112.f, 76.f,
           Color{static_cast<unsigned char>(50 + col * 40),
                 static_cast<unsigned char>(80 + row * 30), 150, 255},
           "Item " + std::to_string(row * 4 + col));
}

template <typename Build, typename Execute>
static RGBACapture shoot(Build build, Execute execute, int w = WIDTH,
                         int h = HEIGHT) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  build(buffer);
  graphics::begin_frame();
  graphics::clear_background(BACKGROUND);
  execute(buffer, w, h);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  return capture.value_or(RGBACapture{});
}

template <typename Build>
static RGBACapture uncached(Build build, int w = WIDTH, int h = HEIGHT) {
  return shoot(
      build,
      [](RenderCommandBuffer &b, int, int) {
        BatchedRenderer renderer;
        renderer.render(b, test_fonts());
      },
      w, h);
}

template <typename Build>
static RGBACapture cached(TileCachedRenderer &cache, Build build,
                          int w = WIDTH, int h = HEIGHT) {
  return shoot(
      build,
      [&cache](RenderCommandBuffer &b, int width, int height) {
        cache.render(b, test_fonts(), width, height);
      },
      w, h);
}

static void check_same(const RGBACapture &a, const RGBACapture &b,
                       const char *what) {
  CHECK(a.width == b.width && a.height == b.height);
  int worst = 0;
  int worst_alpha = 0;
  size_t different = 0;
  for (size_t i = 0; i < std::min(a.pixels.size(), b.pixels.size()); ++i) {
    const int d = std::abs(static_cast<int>(a.pixels[i]) - b.pixels[i]);
    if (i % 4 == 3) {
      worst_alpha = std::max(worst_alpha, d);
      continue;
    }
    worst = std::max(worst, d);
    if (d > 0) ++different;
  }
  printf("    %s: worst RGB %d (%zu channels differ), worst alpha %d\n", what,
         worst, different, worst_alpha);
  CHECK(worst <= 3);
}

static std::vector<tile_cache_detail::Entry>
flattened(const std::function<void(RenderCommandBuffer &)> &build) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  build(buffer);
  std::vector<tile_cache_detail::Entry> entries;
  const auto flat =
      tile_cache_detail::flatten(buffer, test_fonts(), WIDTH, HEIGHT, entries);
  CHECK(flat.fallback == TileCacheFallback::None);
  return entries;
}

TEST(hash_covers_colour_text_clip_and_order) {
  const auto base = flattened([](RenderCommandBuffer &b) { scene(b); });
  const auto again = flattened([](RenderCommandBuffer &b) { scene(b); });
  CHECK(base.size() == again.size());
  for (size_t i = 0; i < base.size(); ++i) CHECK(base[i].hash == again[i].hash);

  const auto colour = flattened([](RenderCommandBuffer &b) {
    card(b, 12, 12, 112, 76, Color{51, 80, 150, 255}, "Item 0");
  });
  CHECK(colour[0].hash != base[0].hash);

  const auto text = flattened([](RenderCommandBuffer &b) {
    card(b, 12, 12, 112, 76, Color{50, 80, 150, 255}, "Item zero");
  });
  CHECK(text[2].hash != base[2].hash);

  const auto clipped = flattened([](RenderCommandBuffer &b) {
    b.add_scissor_start(0, 0, 60, HEIGHT, 0);
    b.add_rectangle({12, 12, 112, 76}, Color{50, 80, 150, 255}, 0);
    b.add_scissor_end(0);
  });
  const auto plain = flattened([](RenderCommandBuffer &b) {
    b.add_rectangle({12, 12, 112, 76}, Color{50, 80, 150, 255}, 0);
  });
  CHECK(clipped[0].hash != plain[0].hash);
  CHECK(clipped[0].bounds.x + clipped[0].bounds.width <= 60.f);

  const auto forward = flattened([](RenderCommandBuffer &b) {
    b.add_rectangle({0, 0, 80, 80}, Color{255, 0, 0, 128}, 0);
    b.add_rectangle({20, 20, 80, 80}, Color{0, 0, 255, 128}, 0);
  });
  const auto reversed = flattened([](RenderCommandBuffer &b) {
    b.add_rectangle({20, 20, 80, 80}, Color{0, 0, 255, 128}, 0);
    b.add_rectangle({0, 0, 80, 80}, Color{255, 0, 0, 128}, 0);
  });
  CHECK(forward[0].hash == reversed[1].hash);
  CHECK(forward[0].hash != reversed[0].hash);
}

TEST(shader_is_uncacheable_before_any_draw) {
  Arena arena(Arena::DEFAULT_CAPACITY);
  RenderCommandBuffer buffer(arena);
  graphics::ShaderType shader{};
  shader.id = 42;
  buffer.add_shader_start(&shader, 0);
  buffer.add_rectangle({0, 0, 40, 40}, Color{255, 0, 0, 255}, 0);
  buffer.add_shader_end(0);
  std::vector<tile_cache_detail::Entry> entries;
  CHECK(tile_cache_detail::flatten(buffer, test_fonts(), WIDTH, HEIGHT, entries)
            .fallback == TileCacheFallback::Shader);
}

TEST(bounds_are_conservative) {
  const auto rotated = flattened([](RenderCommandBuffer &b) {
    // 100x20 at 90 degrees around its centre is 20x100.
    b.add_rectangle({206, 182, 100, 20}, Color{255, 0, 0, 255}, 0, -1, 90.f);
  });
  CHECK(rotated[0].bounds.width > 18.f && rotated[0].bounds.width < 30.f);
  CHECK(rotated[0].bounds.height >= 100.f);
  CHECK(rotated[0].bounds.y <= 142.f);

  const auto outline = flattened([](RenderCommandBuffer &b) {
    b.add_rectangle_outline({100, 100, 80, 40}, Color{255, 0, 0, 255}, 0, -1,
                            9.f);
  });
  CHECK(outline[0].bounds.x <= 91.f);
  CHECK(outline[0].bounds.x + outline[0].bounds.width >= 189.f);

  const auto shadowed = flattened([](RenderCommandBuffer &b) {
    b.add_text({100, 100, 120, 24}, "shadow", UIComponent::DEFAULT_FONT, 18.f,
               Color{255, 255, 255, 255}, TextAlignment::Left, 0, -1,
               std::nullopt,
               TextShadow{Color{0, 0, 0, 255}, 30.f, 24.f});
  });
  const auto unshadowed = flattened([](RenderCommandBuffer &b) {
    b.add_text({100, 100, 120, 24}, "shadow", UIComponent::DEFAULT_FONT, 18.f,
               Color{255, 255, 255, 255}, TextAlignment::Left, 0);
  });
  CHECK(shadowed[0].bounds.x + shadowed[0].bounds.width >=
        unshadowed[0].bounds.x + unshadowed[0].bounds.width + 29.f);
  CHECK(shadowed[0].bounds.y + shadowed[0].bounds.height >=
        unshadowed[0].bounds.y + unshadowed[0].bounds.height + 23.f);

  const auto ring = flattened([](RenderCommandBuffer &b) {
    b.add_ring(256, 192, 30.f, 48.f, 32, Color{255, 0, 0, 255}, 0);
  });
  CHECK(ring[0].bounds.x <= 208.f && ring[0].bounds.width >= 96.f);

  // The image quad lands up-left of dest_rect; bounds follow the quad.
  const auto image = flattened([](RenderCommandBuffer &b) {
    TextureType texture{};
    texture.id = 7;
    texture.width = 64;
    texture.height = 32;
    b.add_image({200, 150, 64, 32}, {0, 0, 64, 32}, texture,
                Color{255, 255, 255, 255}, 0);
  });
  CHECK(image[0].bounds.x <= 136.f);
  CHECK(image[0].bounds.y <= 118.f);
}

TEST(static_scene_matches_and_repaints_nothing) {
  TileCachedRenderer cache;
  const auto want = uncached([](RenderCommandBuffer &b) { scene(b); });
  check_same(want, cached(cache, [](RenderCommandBuffer &b) { scene(b); }),
             "first cached frame");
  CHECK(cache.stats().cached);
  CHECK(cache.stats().tiles_total == 12);
  CHECK(cache.stats().tiles_changed == 12);
  check_same(want, cached(cache, [](RenderCommandBuffer &b) { scene(b); }),
             "static cached frame");
  CHECK(cache.stats().tiles_changed == 0);
  CHECK(cache.stats().repainted_primitives == 0);
  CHECK(cache.stats().primitives == 48);
}

TEST(moved_element_erases_its_old_tiles) {
  TileCachedRenderer cache;
  const auto before = [](RenderCommandBuffer &b) {
    card(b, 16, 16, 90, 60, Color{200, 80, 60, 255}, "move me");
  };
  const auto after = [](RenderCommandBuffer &b) {
    card(b, 380, 280, 90, 60, Color{200, 80, 60, 255}, "move me");
  };
  cached(cache, before);
  const auto got = cached(cache, after);
  // Old tiles and new tiles both have to be dirty, or the card ghosts.
  CHECK(cache.stats().tiles_changed >= 2);
  CHECK(cache.stats().tiles_changed < cache.stats().tiles_total);
  check_same(uncached(after), got, "moved");
}

TEST(text_change_and_tile_borders) {
  TileCachedRenderer cache;
  const auto make = [](const char *label, Color fill) {
    return [label, fill](RenderCommandBuffer &b) {
      scene(b);
      // Straddles the vertical and horizontal tile borders at once.
      card(b, 92, 96, 120, 72, fill, label);
    };
  };
  cached(cache, make("before", Color{40, 120, 90, 255}));
  const auto retexted = make("after!", Color{40, 120, 90, 255});
  const auto got = cached(cache, retexted);
  CHECK(cache.stats().tiles_changed > 0);
  CHECK(cache.stats().tiles_changed <= 4);
  check_same(uncached(retexted), got, "retexted across borders");
  const auto recoloured = make("after!", Color{170, 60, 120, 255});
  check_same(uncached(recoloured), cached(cache, recoloured),
             "recoloured across borders");
}

TEST(translucent_overlap_is_not_multiplied_twice) {
  TileCachedRenderer cache;
  const auto make = [](unsigned char shift) {
    return [shift](RenderCommandBuffer &b) {
      b.add_rectangle({30, 30, 300, 220}, Color{210, 90, 60, 110}, 0);
      b.add_rounded_rectangle({90, 70, 300, 220}, Color{60, 120, 220, 130},
                              .3f, 8, std::bitset<4>().set(), 0);
      b.add_rectangle({150, 110, 220, 160},
                      Color{static_cast<unsigned char>(70 + shift), 200, 120,
                            90},
                      0);
      b.add_scissor_start(150, 150, 200, 40, 0);
      b.add_text({158, 150, 184, 40}, "translucent text",
                 UIComponent::DEFAULT_FONT, 20.f, Color{255, 255, 255, 160},
                 TextAlignment::Left, 0);
      b.add_scissor_end(0);
      b.add_blend_start(blend::Mode::AlphaPremultiply, 0);
      b.add_rectangle({330, 250, 140, 90}, Color{120, 70, 30, 128}, 0);
      b.add_blend_end(0);
    };
  };
  const auto plain = uncached(make(0));
  const auto got = cached(cache, make(0));
  check_same(plain, got, "translucent");
  const auto least_alpha = [](const RGBACapture &c) {
    int least = 255;
    for (size_t i = 3; i < c.pixels.size(); i += 4)
      least = std::min(least, static_cast<int>(c.pixels[i]));
    return least;
  };
  CHECK(least_alpha(got) == 255);  // opaque clear stays opaque
  CHECK(least_alpha(plain) < 255); // the raylib alpha hole, pinned
  check_same(uncached(make(0)), cached(cache, make(0)), "translucent static");
  check_same(uncached(make(60)), cached(cache, make(60)), "translucent changed");
}

TEST(clipped_scroll_content) {
  TileCachedRenderer cache;
  const auto make = [](float offset) {
    return [offset](RenderCommandBuffer &b) {
      card(b, 330, 30, 150, 80, Color{70, 90, 140, 255}, "outside");
      b.add_scissor_start(40, 60, 240, 180, 0);
      for (int i = 0; i < 8; ++i)
        card(b, 52, 48.f + i * 44.f - offset, 216, 36,
             Color{static_cast<unsigned char>(60 + i * 20), 100, 160, 255},
             "row " + std::to_string(i));
      b.add_scissor_end(0);
    };
  };
  cached(cache, make(0.f));
  const auto scrolled = make(37.f);
  const auto got = cached(cache, scrolled);
  check_same(uncached(scrolled), got, "scrolled under a clip");
}

TEST(invalidate_resize_and_hidpi) {
  TileCachedRenderer cache;
  cached(cache, [](RenderCommandBuffer &b) { scene(b); });
  cache.invalidate();
  cached(cache, [](RenderCommandBuffer &b) { scene(b); });
  CHECK(cache.stats().tiles_changed == cache.stats().tiles_total);

  // A smaller surface through the real resize path, then back.
  CHECK(graphics::resize_render_target(384, 256, 1));
  const auto small = [](RenderCommandBuffer &b) {
    card(b, 20, 20, 180, 90, Color{60, 130, 170, 255}, "resized");
    card(b, 180, 130, 180, 90, Color{170, 90, 60, 200}, "overlap");
  };
  check_same(uncached(small, 384, 256), cached(cache, small, 384, 256),
             "resized");
  CHECK(cache.stats().tiles_total == 6);
  check_same(uncached(small, 384, 256), cached(cache, small, 384, 256),
             "resized static");
  CHECK(cache.stats().tiles_changed == 0);

  // Same logical size at twice the device pixels: the talk's hi-res case.
  CHECK(graphics::resize_render_target(WIDTH, HEIGHT, 2));
  CHECK(graphics::render_scale() == 2);
  const auto want = uncached([](RenderCommandBuffer &b) { scene(b); });
  CHECK(want.width == WIDTH * 2 && want.height == HEIGHT * 2);
  check_same(want, cached(cache, [](RenderCommandBuffer &b) { scene(b); }),
             "hidpi");
  const auto moved = [](RenderCommandBuffer &b) {
    scene(b);
    card(b, 200, 150, 130, 70, Color{220, 170, 60, 255}, "hidpi change");
  };
  check_same(uncached(moved), cached(cache, moved), "hidpi changed");
  CHECK(graphics::resize_render_target(WIDTH, HEIGHT, 1));
}

TEST(uncacheable_frames_fall_back_whole) {
  TileCachedRenderer cache;
  cached(cache, [](RenderCommandBuffer &b) { scene(b); });

  int callbacks = 0;
  RenderPrimitive::CustomDrawFn draw = [&callbacks](RectangleType rect) {
    ++callbacks;
    draw_rectangle(rect, Color{240, 200, 60, 255});
  };
  const auto custom = [&draw](RenderCommandBuffer &b) {
    scene(b);
    b.add_custom({200, 150, 90, 60}, &draw, 0);
  };
  const auto got = cached(cache, custom);
  CHECK(!cache.stats().cached);
  CHECK(cache.stats().fallback == TileCacheFallback::CustomCallback);
  CHECK(callbacks == 1);
  check_same(uncached(custom), got, "custom fallback");
  // The fallback dirtied the cache, so the next plain frame repaints all.
  cached(cache, [](RenderCommandBuffer &b) { scene(b); });
  CHECK(cache.stats().tiles_changed == cache.stats().tiles_total);

  const auto additive = [](RenderCommandBuffer &b) {
    b.add_blend_start(blend::Mode::Additive, 0);
    b.add_rectangle({40, 40, 160, 120}, Color{120, 80, 40, 255}, 0);
    b.add_blend_end(0);
  };
  check_same(uncached(additive), cached(cache, additive), "additive fallback");
  CHECK(cache.stats().fallback == TileCacheFallback::BlendMode);

  const auto blurred = shoot(
      [](RenderCommandBuffer &b) { scene(b); },
      [&cache](RenderCommandBuffer &b, int w, int h) {
        cache.render(b, test_fonts(), w, h, /*blur_requested=*/true);
      });
  CHECK(cache.stats().fallback == TileCacheFallback::Blur);
  check_same(uncached([](RenderCommandBuffer &b) { scene(b); }), blurred,
             "blur fallback");

  capture::enable();
  cached(cache, [](RenderCommandBuffer &b) { scene(b); });
  CHECK(cache.stats().fallback == TileCacheFallback::Capture);
  CHECK(!capture::calls().empty());
  capture::disable();
  capture::clear();
  CHECK(cache.stats().uncacheable_frames == 4);
  check_same(uncached([](RenderCommandBuffer &b) { scene(b); }),
             cached(cache, [](RenderCommandBuffer &b) { scene(b); }),
             "after fallbacks");
}

TEST(every_primitive_kind) {
  std::vector<std::uint8_t> pixels(32 * 32 * 4);
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 32; ++x) {
      const size_t i = (static_cast<size_t>(y) * 32 + x) * 4;
      pixels[i] = static_cast<std::uint8_t>((x / 8 + y / 8) % 2 ? 230 : 40);
      pixels[i + 1] = static_cast<std::uint8_t>(x * 8);
      pixels[i + 2] = static_cast<std::uint8_t>(y * 8);
      pixels[i + 3] = 255;
    }
  const TextureType texture = load_texture_from_rgba(pixels.data(), 32, 32);
  CHECK(texture.id != 0);
  const TextUnitInstance units[] = {
      {"un", 0.f, 0.f, 20.f, Color{255, 220, 120, 255}, 0.f},
      {"its", 26.f, -6.f, 20.f, Color{120, 220, 255, 255}, 12.f},
  };
  const auto make = [&](float shift) {
    return [&, shift](RenderCommandBuffer &b) {
      b.add_line({20 + shift, 340}, {240, 280}, 7.f, Color{240, 180, 70, 255},
                 0, -1);
      b.add_ring(70 + shift, 80, 26.f, 44.f, 40, Color{90, 190, 220, 255}, 0);
      b.add_ring_segment(190, 80, 20.f, 42.f, -30.f, 210.f, 40,
                         Color{220, 120, 90, 255}, 0);
      b.add_rectangle_outline({270 + shift, 36, 90, 60},
                              Color{200, 220, 255, 255}, 0, -1, 5.f);
      b.add_rounded_rectangle_outline({390, 36, 90, 60},
                                      Color{255, 200, 160, 255}, .4f, 8,
                                      std::bitset<4>(0b1010), 0, -1, 4.f);
      // Dest is a size past the quad, as the collector builds it.
      b.add_image({150 + shift, 210, 72, 72}, {0, 0, 32, 32}, texture,
                  Color{255, 255, 255, 230}, 0);
      b.add_nine_slice({190, 140, 120, 80}, texture, 8, 8, 8, 8,
                       Color{255, 255, 255, 255}, 0);
      b.add_rectangle({350 + shift, 170, 110, 34}, Color{120, 200, 140, 255},
                      0, -1, 28.f);
      b.add_text({40 + shift, 240, 160, 28}, "rotated label",
                 UIComponent::DEFAULT_FONT, 20.f, Color{255, 255, 255, 255},
                 TextAlignment::Left, 0, -1, std::nullopt,
                 TextShadow{Color{0, 0, 0, 180}, 4.f, 4.f}, -18.f, 120.f,
                 254.f);
      b.add_text_units({330 + shift, 250, 140, 30}, units, 2,
                       UIComponent::DEFAULT_FONT, 0);
    };
  };
  TileCachedRenderer cache;
  check_same(uncached(make(0.f)), cached(cache, make(0.f)), "all kinds");
  check_same(uncached(make(9.f)), cached(cache, make(9.f)), "all kinds moved");
}

TEST(real_ui_through_begin_frame) {
  ImmTestHarness h;
  h.context().screen_width = WIDTH;
  h.context().screen_height = HEIGHT;
  h.root().get<UIComponent>().set_desired_width(pixels(WIDTH));
  h.root().get<UIComponent>().set_desired_height(pixels(HEIGHT));
  auto cache = std::make_shared<TileCachedRenderer>();
  RenderBatched<TestInputAction> cached_renderer(cache);
  RenderBatched<TestInputAction> plain_renderer;

  const auto frame = [&](RenderBatched<TestInputAction> &renderer,
                         int changed) {
    h.begin_frame();
    for (int i = 0; i < 12; ++i) {
      div(h.context(), mk(h.root(), i),
          ComponentConfig{}
              .with_size({pixels(150), pixels(70)})
              .with_absolute_position(14.f + (i % 3) * 168.f,
                                      14.f + (i / 3) * 92.f)
              .with_skip_grid_snap(true)
              .with_custom_background(i == changed
                                          ? Color{200, 120, 50, 255}
                                          : Color{55, 75, 115, 255})
              .with_border(Color{215, 225, 240, 255}, pixels(2))
              .with_roundness(.2f)
              .with_label("Panel " + std::to_string(i))
              .with_font(UIComponent::DEFAULT_FONT, pixels(18)));
    }
    h.layout_only(false, {WIDTH, HEIGHT});
    graphics::begin_frame();
    graphics::clear_background(BACKGROUND);
    renderer.for_each_with_derived(h.root(), h.context(), test_fonts(), 0.f);
    // Drawing after the UI proves the frame target was restored.
    draw_rectangle({WIDTH - 18.f, HEIGHT - 18.f, 12.f, 12.f},
                   Color{255, 0, 255, 255});
    graphics::end_frame();
    auto capture = capture_render_texture_rgba(graphics::get_render_texture());
    CHECK(capture.has_value());
    return capture.value_or(RGBACapture{});
  };

  const auto want = frame(plain_renderer, -1);
  check_same(want, frame(cached_renderer, -1), "real UI first frame");
  check_same(want, frame(cached_renderer, -1), "real UI static");
  CHECK(cache->stats().tiles_changed == 0);
  const auto got = frame(cached_renderer, 5);
  CHECK(cache->stats().tiles_changed > 0);
  CHECK(cache->stats().tiles_changed < cache->stats().tiles_total);
  check_same(frame(plain_renderer, 5), got, "real UI one panel changed");
}

TEST(registration_keeps_the_cache_reachable) {
  SystemManager systems;
  auto cache = std::make_shared<TileCachedRenderer>(
      TileCacheConfig{.tile_size = 96});
  register_tile_cached_render_systems<TestInputAction>(systems, cache);
  CHECK(cache->cache_config().tile_size == 96);
  cache->invalidate();
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = WIDTH;
  config.height = HEIGHT;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("tile cache");
  graphics::shutdown();
  return result;
}

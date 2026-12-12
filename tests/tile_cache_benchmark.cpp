// tile_cache_benchmark.cpp
// What a tile hash cache is worth, measured through the real UI: every frame
// rebuilds the elements with imm, lays them out, collects them with
// RenderBatched, then executes. Build, collect and execute are timed apart
// because the cache only removes the last one, and a benchmark that only
// showed execute would be advertising.
//
// Scenes are labelled, bordered, rounded elements over a full-surface panel,
// on screen at every count (cells shrink; nothing is culled for free). Cases
// toggle fills between frames (the 10% scattered, not one lucky column), so
// every measured changed frame really does
// change against the previous one. Execute is submit (batch flushed) and
// submit+glFinish. Nothing is presented and no vsync flag is set, so windowed
// and headless differ only in the GL context. Numbers are best-of-reps, with
// the execute median beside it: a scissor flush is a GPU stall, so on a
// shared machine the median mostly measures other people's work.
//
//   make -C tests tile-cache-benchmark
//   ./output/tile_cache_benchmark mode=windowed counts=100,500,1500
//   ./output/tile_cache_benchmark mode=headless counts=500 scale=2
//   ./output/tile_cache_benchmark mode=headless shot=/tmp/tile-cache.png
//
// 1500 is the largest scene because 2000 labelled elements are 10,001
// commands and segfault the 2 MB render arena in uncached collect on main
// (ArenaVector::grow does not check the allocation). That cap is the
// library's, not the cache's, and this benchmark stays inside it.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <chrono>
#include <cstring>
#if defined(__APPLE__)
#include <OpenGL/gl3.h>
#elif defined(__linux__)
#include <GL/gl.h>
#endif

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
using ui_test::TestInputAction;

static double now_ms() {
  return std::chrono::duration<double, std::milli>(
             std::chrono::steady_clock::now().time_since_epoch())
      .count();
}

static double median(std::vector<double> values) {
  std::sort(values.begin(), values.end());
  return values[values.size() / 2];
}

static double best(const std::vector<double> &values) {
  return *std::min_element(values.begin(), values.end());
}

static FontManager &bench_fonts() {
  static FontManager fonts;
  if (fonts.fonts.empty()) {
    fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
    fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  }
  return fonts;
}

enum struct Case { Uncached, Static, One, TenPercent, Everything };

static const char *case_name(Case c) {
  switch (c) {
  case Case::Uncached: return "uncached";
  case Case::Static: return "cached static";
  case Case::One: return "cached 1 changed";
  case Case::TenPercent: return "cached 10% changed";
  case Case::Everything: return "cached all changed";
  }
  return "?";
}

struct Bench {
  ImmTestHarness h;
  int width = 1280;
  int height = 720;
  std::vector<std::string> labels;

  void setup(int w, int hgt) {
    width = w;
    height = hgt;
    h.context().screen_width = static_cast<float>(w);
    h.context().screen_height = static_cast<float>(hgt);
    h.root().get<UIComponent>().set_desired_width(pixels(w));
    h.root().get<UIComponent>().set_desired_height(pixels(hgt));
  }

  void build(int count, Case c, bool phase) {
    if (static_cast<int>(labels.size()) < count)
      for (int i = static_cast<int>(labels.size()); i < count; ++i)
        labels.push_back("Item " + std::to_string(i));
    h.begin_frame();
    div(h.context(), mk(h.root(), 100000),
        ComponentConfig{}
            .with_size({pixels(width), pixels(height)})
            .with_absolute_position(0, 0)
            .with_skip_grid_snap(true)
            .with_custom_background(Color{30, 34, 44, 255})
            .with_roundness(0.f));
    const int cols = count <= 100    ? 10
                     : count <= 500  ? 20
                     : count <= 1000 ? 32
                                     : 40;
    const int rows = (count + cols - 1) / cols;
    const float cell_w = static_cast<float>(width) / cols;
    const float cell_h = static_cast<float>(height) / rows;
    const float gap = cell_h > 40.f ? 6.f : 3.f;
    const float font = std::clamp(cell_h - 8.f, 9.f, 18.f);
    for (int i = 0; i < count; ++i) {
      const bool changing = c == Case::Everything ||
                            (c == Case::TenPercent && (i * 37) % 100 < 10) ||
                            (c == Case::One && i == count / 2);
      const bool alt = changing && phase;
      div(h.context(), mk(h.root(), i),
          ComponentConfig{}
              .with_size({pixels(cell_w - gap), pixels(cell_h - gap)})
              .with_absolute_position((i % cols) * cell_w + gap / 2.f,
                                      (i / cols) * cell_h + gap / 2.f)
              .with_skip_grid_snap(true)
              .with_custom_background(
                  alt ? Color{205, 130, 55, 255}
                      : Color{static_cast<unsigned char>(45 + (i % 7) * 12),
                              static_cast<unsigned char>(65 + (i % 5) * 14),
                              120, 255})
              .with_border(Color{205, 215, 232, 255}, pixels(2))
              .with_roundness(.25f)
              .with_label(labels[static_cast<size_t>(i)])
              .with_font(UIComponent::DEFAULT_FONT, pixels(font)));
    }
    h.layout_only(false, {width, height});
  }

  // A dashboard for the screenshot, through the same imm path.
  void build_dashboard(bool changed) {
    h.begin_frame();
    const auto panel = [&](int id, float x, float y, float w, float hgt,
                           Color fill, const std::string &label, float font) {
      div(h.context(), mk(h.root(), id),
          ComponentConfig{}
              .with_size({pixels(w), pixels(hgt)})
              .with_absolute_position(x, y)
              .with_skip_grid_snap(true)
              .with_custom_background(fill)
              .with_border(Color{88, 101, 128, 255}, pixels(1))
              .with_roundness(.12f)
              .with_label(label)
              .with_font(UIComponent::DEFAULT_FONT, pixels(font))
              .with_alignment(TextAlignment::Left)
              .with_text_inset(16.f, 0.f));
    };
    panel(100000, 0, 0, static_cast<float>(width), 64, Color{22, 26, 36, 255},
          "Tile hash cache    one card changed, red tiles repainted", 22);
    panel(100001, 0, 64, 216, static_cast<float>(height - 64),
          Color{27, 32, 45, 255}, "", 17);
    const char *items[] = {"Overview", "Creators", "Payouts", "Content",
                           "Audience", "Settings"};
    for (int i = 0; i < 6; ++i)
      panel(100010 + i, 16, 92.f + i * 56.f, 184, 42,
            i == 0 ? Color{52, 84, 140, 255} : Color{34, 40, 56, 255},
            items[i], 17);
    const char *titles[] = {"Subscribers  48,210", "Revenue  $92,410",
                            "Churn  1.8%",         "Trials  3,104",
                            "Renewals  91%",       "Refunds  37",
                            "New posts  128",      "Comments  8,442",
                            "Live now  612"};
    for (int i = 0; i < 9; ++i)
      panel(100100 + i, 248.f + (i % 3) * 340.f, 92.f + (i / 3) * 132.f, 316,
            108,
            changed && i == 4 ? Color{196, 116, 44, 255}
                              : Color{38, 46, 64, 255},
            changed && i == 4 ? "Renewals  93%" : titles[i], 20);
    for (int i = 0; i < 5; ++i)
      panel(100200 + i, 248, 500.f + i * 40.f, 996, 32, Color{32, 38, 53, 255},
            "Recent activity row " + std::to_string(i + 1) +
                "        creator payout settled",
            15);
    h.layout_only(false, {width, height});
  }
};

int main(int argc, char **argv) {
  std::string mode = "headless";
  std::string counts_arg = "100,500,1500";
  std::string shot;
  int reps = 21;
  int width = 1280;
  int height = 720;
  int scale = 1;
  int tile = 128;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    const auto value = arg.substr(arg.find('=') + 1);
    if (arg.starts_with("mode=")) mode = value;
    else if (arg.starts_with("counts=")) counts_arg = value;
    else if (arg.starts_with("shot=")) shot = value;
    else if (arg.starts_with("reps=")) reps = std::stoi(value);
    else if (arg.starts_with("width=")) width = std::stoi(value);
    else if (arg.starts_with("height=")) height = std::stoi(value);
    else if (arg.starts_with("scale=")) scale = std::stoi(value);
    else if (arg.starts_with("tile=")) tile = std::stoi(value);
  }

  graphics::Config config;
  config.display = mode == "windowed" ? graphics::DisplayMode::Windowed
                                      : graphics::DisplayMode::Headless;
  config.width = width;
  config.height = height;
  config.title = "tile cache benchmark";
  config.target_fps = 10000;
  config.enable_msaa = false;
  if (mode == "windowed") config.config_flags = raylib::FLAG_WINDOW_HIDDEN;
  if (!graphics::init(config)) return 1;
  if (scale != 1 && !graphics::resize_render_target(width, height, scale))
    return 1;

  Bench bench;
  bench.setup(width, height);

  if (!shot.empty()) {
    auto cache = std::make_shared<TileCachedRenderer>(
        TileCacheConfig{.tile_size = 128, .debug_overlay = true});
    RenderBatched<TestInputAction> renderer(cache);
    for (bool changed : {false, true}) {
      bench.build_dashboard(changed);
      graphics::begin_frame();
      graphics::clear_background(Color{17, 20, 28, 255});
      renderer.for_each_with_derived(bench.h.root(), bench.h.context(),
                                     bench_fonts(), 0.f);
      graphics::end_frame();
    }
    printf("shot: %zu/%zu tiles changed, %zu primitives repainted\n",
           cache->stats().tiles_changed, cache->stats().tiles_total,
           cache->stats().repainted_primitives);
    graphics::capture_frame(shot);
    graphics::shutdown();
    return 0;
  }

  printf("%s %dx%d scale %d tile %d, raylib %s, GL %s, %d reps (best, execute median too)\n\n",
         mode.c_str(), width, height, scale, tile, RAYLIB_VERSION,
         reinterpret_cast<const char *>(glGetString(GL_VERSION)), reps);
  printf("| elements | case | build+layout | collect | execute submit "
         "(median) | execute+finish | end-to-end | tiles | repainted |\n");
  printf("|---:|---|---:|---:|---:|---:|---:|---:|---:|\n");

  std::vector<int> counts;
  for (size_t at = 0; at < counts_arg.size();) {
    const size_t comma = counts_arg.find(',', at);
    counts.push_back(std::stoi(counts_arg.substr(at, comma - at)));
    at = comma == std::string::npos ? counts_arg.size() : comma + 1;
  }

  for (int count : counts) {
    // Prime entities, measure memos and the font atlas before any case is
    // timed, so the first case does not pay for the scene existing.
    for (int i = 0; i < 3; ++i) {
      bench.build(count, Case::Uncached, i % 2 == 0);
      graphics::begin_frame();
      graphics::clear_background(Color{17, 20, 28, 255});
      Arena &arena = get_render_arena();
      arena.reset();
      RenderCommandBuffer buffer(arena);
      RenderBatched<TestInputAction> plain;
      const bool blur =
          plain.collect_frame(buffer, bench.h.context(), bench_fonts());
      plain.execute_frame(buffer, bench.h.context(), bench_fonts(), blur);
      glFinish();
      graphics::end_frame();
    }
    // Cases interleave a frame at a time: a scissor flush stalls on the GPU
    // process, whose mood drifts over seconds, and running one case to
    // completion would hand that drift to whichever case ran then.
    struct Run {
      Case c;
      std::shared_ptr<TileCachedRenderer> cache;
      RenderBatched<TestInputAction> renderer;
      std::vector<double> build, collect, execute, finish, total;
      size_t commands = 0;
      bool phase = false;
      Run(Case c, int tile)
          : c(c),
            cache(c == Case::Uncached
                      ? nullptr
                      : std::make_shared<TileCachedRenderer>(
                            TileCacheConfig{.tile_size = tile})),
            renderer(cache) {}
    };
    std::vector<std::unique_ptr<Run>> runs;
    for (Case c : {Case::Uncached, Case::Static, Case::One, Case::TenPercent,
                   Case::Everything})
      runs.push_back(std::make_unique<Run>(c, tile));
    for (int rep = -3; rep < reps; ++rep) {
      for (auto &run : runs) {
        run->phase = !run->phase;
        const double t0 = now_ms();
        bench.build(count, run->c, run->phase);
        const double t1 = now_ms();
        graphics::begin_frame();
        graphics::clear_background(Color{17, 20, 28, 255});
        const double t2 = now_ms();
        Arena &arena = get_render_arena();
        arena.reset();
        RenderCommandBuffer buffer(arena);
        const bool blur = run->renderer.collect_frame(
            buffer, bench.h.context(), bench_fonts());
        run->commands = buffer.size();
        const double t3 = now_ms();
        run->renderer.execute_frame(buffer, bench.h.context(), bench_fonts(),
                                    blur);
        raylib::rlDrawRenderBatchActive();
        const double t4 = now_ms();
        glFinish();
        const double t5 = now_ms();
        graphics::end_frame();
        if (rep < 0) continue;
        run->build.push_back(t1 - t0);
        run->collect.push_back(t3 - t2);
        run->execute.push_back(t4 - t3);
        run->finish.push_back(t5 - t3);
        run->total.push_back((t1 - t0) + (t3 - t2) + (t4 - t3));
      }
    }
    for (auto &run : runs) {
      printf("| %d | %s | %.3f | %.3f | %.3f (%.3f) | %.3f | %.3f | ", count,
             case_name(run->c), best(run->build), best(run->collect),
             best(run->execute), median(run->execute), best(run->finish),
             best(run->total));
      if (run->cache)
        printf("%zu/%zu | %zu |\n", run->cache->stats().tiles_changed,
               run->cache->stats().tiles_total,
               run->cache->stats().repainted_primitives);
      else
        printf("- | %zu commands |\n", run->commands);
      std::fflush(stdout);
    }
  }
  graphics::shutdown();
  return 0;
}

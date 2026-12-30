// Window/monitor/cursor/random parity: queries answer on both backends,
// cursor visibility toggles, open_url rejects non-web schemes, and the
// random seed makes the backend sequence repeatable.

#include <cstdio>
#include <filesystem>

#include "../src/drawing_helpers.h"
#include "../src/graphics.h"
#include "../src/plugins/files.h"

namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  afterhours::files::init("graphics_window_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 200;
  cfg.height = 150;
  cfg.title = "window test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  // Headless raylib reports no monitors; windowed/sokol report >= 1.
  if (g::get_monitor_count() > 0) {
    check(g::get_monitor_width(0) > 0, "monitor width positive");
    check(g::get_monitor_height(0) > 0, "monitor height positive");
    check(!g::get_monitor_name(0).empty(), "monitor name present");
  } else {
    check(g::get_monitor_width(0) == 0, "no monitors headless");
  }
  check(g::get_current_monitor() >= 0, "current monitor valid");
  check(g::get_window_scale_dpi().x > 0, "dpi scale positive");
  check(g::get_render_width() == 200, "render width matches config");
  check(g::get_render_height() == 150, "render height matches config");
  check(!g::is_window_hidden(), "headless window not hidden");
  check(!g::is_window_state(0x00000080), "hidden flag unset");
  check(!g::is_window_maximized(), "not maximized headless");

  g::hide_cursor();
  check(g::is_cursor_hidden(), "hide_cursor hides");
  g::show_cursor();
  check(!g::is_cursor_hidden(), "show_cursor shows");
  g::disable_cursor();
  check(g::is_cursor_hidden(), "disable_cursor hides");
  g::enable_cursor();
  check(!g::is_cursor_hidden(), "enable_cursor shows");
  g::set_mouse_cursor(g::MOUSE_CURSOR_POINTING_HAND);
  g::set_mouse_cursor(g::MOUSE_CURSOR_DEFAULT);
  check(true, "cursor shapes set without crash");

  check(!g::open_url("file:///etc/passwd"), "file scheme rejected");
  check(!g::open_url("javascript:alert(1)"), "javascript scheme rejected");
  check(!g::open_url("https://x'; rm -rf /"), "quote injection rejected");
  check(!g::open_url(nullptr), "null url rejected");

#ifdef AFTER_HOURS_SOKOL
  g::set_random_seed(7);
  const int a1 = std::rand(), a2 = std::rand();
  g::set_random_seed(7);
  check(std::rand() == a1 && std::rand() == a2, "seeded rand repeats");
#else
  g::set_random_seed(7);
  const int a1 = raylib::GetRandomValue(0, 1000000);
  const int a2 = raylib::GetRandomValue(0, 1000000);
  g::set_random_seed(7);
  check(raylib::GetRandomValue(0, 1000000) == a1 &&
            raylib::GetRandomValue(0, 1000000) == a2,
        "seeded raylib random repeats");
#endif

#ifndef AFTER_HOURS_SOKOL
  int cps[] = {65, 66, 65, 67};
  int cp_count = 0;
  int *unique = afterhours::remove_duplicate_codepoints(cps, 4, &cp_count);
  check(unique && cp_count == 3 && unique[2] == 67,
        "the shared codepoint deduplication serves raylib too");
  free(unique);

  // Unloads clear every trace of the handle: GL reuses ids, so a stale
  // render texture or a remembered filter would describe the next
  // allocation that happens to share the number.
  auto rt = afterhours::load_render_texture(32, 32);
  check(rt.id != 0, "render texture loads for the unload check");
  afterhours::set_texture_filter(rt.texture, afterhours::TEXTURE_FILTER_BILINEAR);
  const auto rt_tex_id = rt.texture.id;
  afterhours::unload_render_texture(rt);
  TextureType rt_reused{};
  rt_reused.id = rt_tex_id;
  check(afterhours::known_texture_filter(rt_reused) == raylib::TEXTURE_FILTER_POINT,
        "unloading a render texture forgets its texture filter");
  check(rt.id == 0 && rt.texture.id == 0,
        "unloading a render texture clears its handle");
  const unsigned char px[4] = {255, 0, 0, 255};
  auto tex = afterhours::load_texture_from_rgba(px, 1, 1);
  const auto tex_id = tex.id;
  check(afterhours::known_texture_filter(tex) ==
            afterhours::TEXTURE_FILTER_BILINEAR,
        "an rgba texture remembers its filter");
  afterhours::unload_texture(tex);
  TextureType reused{};
  reused.id = tex_id;
  check(afterhours::known_texture_filter(reused) == raylib::TEXTURE_FILTER_POINT,
        "unloading forgets the filter before GL can reuse the id");

  // Sharp and tiny corners reach the segment count too, and neither a
  // zero radius nor a sub-pixel one may turn into UB or no segments.
  check(raylib::CalculateSegments(0.f) == 1, "a sharp corner gets one segment");
  check(raylib::CalculateSegments(0.1f) >= 1,
        "a sub-pixel corner gets segments");
  check(raylib::CalculateSegments(1.f) >= 1, "a 1px corner gets segments");
  check(raylib::CalculateSegments(100.f) == 8,
        "a large corner keeps its segment count");

  // Shutdown with a frame still open drains the texture-mode stack
  // instead of leaving it pointing at the destroyed backend.
  g::begin_frame();
  check(!afterhours::texture_mode_stack().empty(), "a frame opens a texture mode");
  g::shutdown();
  check(afterhours::texture_mode_stack().empty(),
        "shutdown drains the texture-mode stack");
  check(afterhours::detail_lowlevel::active_framebuffer_id() == 0,
        "shutdown clears the active framebuffer");
#endif

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

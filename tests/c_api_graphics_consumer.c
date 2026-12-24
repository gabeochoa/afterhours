/* A scene drawn and captured entirely through the C boundary. */
#include "../src/afterhours_c.h"

#include <stdio.h>
#include <string.h>

static int checks = 0;
static int failures = 0;
#define CHECK(cond)                                                            \
  do {                                                                         \
    checks++;                                                                  \
    if (!(cond)) {                                                             \
      failures++;                                                              \
      printf("  FAIL: %s (line %d) last=%s\n", #cond, __LINE__,               \
             ah_last_error_message());                                         \
    }                                                                          \
  } while (0)

static ah_color rgb(int r, int g, int b) {
  ah_color c = {(unsigned char)r, (unsigned char)g, (unsigned char)b, 255};
  return c;
}

static void pixel(const ah_image *image, int x, int y, int out[4]) {
  const unsigned char *p = image->pixels + (size_t)y * image->stride + x * 4;
  out[0] = p[0]; out[1] = p[1]; out[2] = p[2]; out[3] = p[3];
}

static int near_pixel(const ah_image *image, int x, int y, int r, int g,
                      int b) {
  int p[4];
  pixel(image, x, y, p);
  int dr = p[0] - r, dg = p[1] - g, db = p[2] - b;
  if (dr < 0) dr = -dr;
  if (dg < 0) dg = -dg;
  if (db < 0) db = -db;
  return dr <= 3 && dg <= 3 && db <= 3 && p[3] == 255;
}

/* The same base scene in both shots. Before has no feedback inset,
 * because the boundary this PR adds is what the inset needs. */
static void draw_base(void) {
  ah_draw_clear(rgb(24, 32, 58));
  ah_draw_rectangle_gradient_v((ah_rect){0, 0, 480, 180}, rgb(42, 78, 140),
                               rgb(24, 32, 58));
  ah_draw_circle((ah_vec2){392, 58}, 34, rgb(246, 205, 92));
  ah_draw_triangle((ah_vec2){20, 210}, (ah_vec2){150, 110},
                   (ah_vec2){280, 210}, rgb(38, 92, 76));
  ah_draw_triangle((ah_vec2){190, 220}, (ah_vec2){320, 130},
                   (ah_vec2){470, 220}, rgb(30, 70, 62));
  ah_draw_rectangle((ah_rect){0, 218, 480, 52}, rgb(18, 48, 52));
  ah_draw_line((ah_vec2){0, 218}, (ah_vec2){480, 218}, 3, rgb(140, 210, 220));
}

static void shot(const char *dir, const char *name) {
  if (!dir)
    return;
  char path[1024];
  snprintf(path, sizeof(path), "%s/%s", dir, name);
  CHECK(ah_graphics_capture_frame_to_file(path) == AH_OK);
}

int ah_c_graphics_scenario(const char *shot_dir, int *out_checks) {
  ah_config config;
  CHECK(ah_config_default(&config) == AH_OK);
  CHECK(config.width == 1280 && config.target_fps == 60 && config.enable_msaa);
  ah_rect dest;
  CHECK(ah_graphics_letterbox_dest(480, 270, 800, 600, &dest) == AH_OK);
  printf("  letterbox 480x270 in 800x600: %.0f %.0f %.0fx%.0f\n", dest.x,
         dest.y, dest.width, dest.height);
  CHECK(dest.x == 0 && dest.y == 75 && dest.width == 800 && dest.height == 450);
  CHECK(ah_draw_clear(rgb(0, 0, 0)) == AH_ERROR_INVALID_STATE);

  config.display = AH_DISPLAY_HEADLESS;
  config.width = 480;
  config.height = 270;
  config.title = "c api graphics";
  config.enable_msaa = 1;
  config.msaa_samples = 4;
  config.audio = 0;
  config.window_flags = 1u << 20;
  CHECK(ah_graphics_init(&config) == AH_ERROR_INVALID_ARGUMENT);
  config.window_flags = AH_WINDOW_VSYNC;
  ah_result init = ah_graphics_init(&config);
  if (init == AH_ERROR_BACKEND) {
    printf("SKIP: headless init failed (%s)\n", ah_last_error_message());
    *out_checks = 0;
    return 0;
  }
  CHECK(init == AH_OK);
  CHECK(ah_graphics_init(&config) == AH_ERROR_INVALID_STATE);
  CHECK(ah_graphics_is_headless());
  CHECK(!ah_graphics_should_close());
  ah_graphics_info info;
  memset(&info, 0, sizeof(info));
  info.struct_size = (uint32_t)sizeof(info);
  CHECK(ah_graphics_info_query(&info) == AH_OK);
  CHECK(info.logical_width == 480 && info.screen_width == 480);
  CHECK(info.render_width == 480 && info.render_scale == 1);
  CHECK(info.audio_ready == 0 && info.frame_count == 0);
  uint64_t epoch = info.context_epoch;
  CHECK(ah_graphics_present() == AH_ERROR_UNSUPPORTED);
  CHECK(ah_graphics_set_window_size(100, 100) == AH_ERROR_UNSUPPORTED);
  CHECK(ah_graphics_set_target_fps(30) == AH_ERROR_UNSUPPORTED);
  CHECK(ah_graphics_set_cursor_mode(AH_CURSOR_HIDDEN) == AH_OK);
  CHECK(ah_graphics_cursor_mode() == AH_CURSOR_HIDDEN);
  CHECK(ah_graphics_set_cursor_mode(AH_CURSOR_FREE) == AH_OK);

  /* Before: the base scene, rendered and written through the facade. */
  CHECK(ah_graphics_begin_frame() == AH_OK);
  CHECK(ah_graphics_begin_frame() == AH_ERROR_INVALID_STATE);
  draw_base();
  ah_image frame;
  memset(&frame, 0, sizeof(frame));
  CHECK(ah_graphics_capture_frame(&frame) == AH_ERROR_INVALID_STATE);
  CHECK(ah_graphics_end_frame() == AH_OK);
  CHECK(ah_graphics_end_frame() == AH_ERROR_INVALID_STATE);
  shot(shot_dir, "before.png");
  CHECK(ah_graphics_capture_frame(&frame) == AH_OK);
  CHECK(frame.width == 480 && frame.height == 270 && frame.stride == 1920);
  CHECK(frame.length == (size_t)480 * 270 * 4 &&
        frame.format == AH_PIXELS_RGBA8);
  /* The sun sits near the top. Bottom-up rows would put it at 270-58. */
  CHECK(near_pixel(&frame, 392, 58, 246, 205, 92));
  CHECK(!near_pixel(&frame, 392, 212, 246, 205, 92));
  CHECK(near_pixel(&frame, 240, 250, 18, 48, 52));
  ah_image_free(&frame);
  CHECK(frame.pixels == NULL);

  /* An asymmetric target settles the row order without argument. */
  ah_render_texture *inset = ah_render_texture_create(160, 90);
  CHECK(inset != NULL);
  int32_t w = 0, h = 0;
  CHECK(ah_render_texture_size(inset, &w, &h) == AH_OK && w == 160 && h == 90);
  CHECK(ah_render_texture_begin(inset) == AH_OK);
  CHECK(ah_graphics_begin_frame() == AH_ERROR_INVALID_STATE);
  CHECK(ah_draw_clear(rgb(238, 238, 238)) == AH_OK);
  ah_draw_rectangle((ah_rect){0, 0, 160, 28}, rgb(220, 38, 48));
  ah_draw_rectangle((ah_rect){0, 62, 160, 28}, rgb(28, 70, 220));
  ah_draw_circle((ah_vec2){30, 45}, 14, rgb(250, 190, 30));
  ah_draw_rectangle((ah_rect){118, 38, 28, 14}, rgb(20, 160, 90));
  CHECK(ah_render_texture_end() == AH_OK);
  ah_image target;
  memset(&target, 0, sizeof(target));
  CHECK(ah_render_texture_capture(inset, &target) == AH_OK);
  int top[4], bottom[4];
  pixel(&target, 80, 2, top);
  pixel(&target, 80, 87, bottom);
  printf("  target rows: top %d,%d,%d,%d bottom %d,%d,%d,%d\n", top[0],
         top[1], top[2], top[3], bottom[0], bottom[1], bottom[2], bottom[3]);
  CHECK(near_pixel(&target, 80, 2, 220, 38, 48));
  CHECK(near_pixel(&target, 80, 87, 28, 70, 220));
  CHECK(near_pixel(&target, 30, 45, 250, 190, 30));
  ah_image_free(&target);
  ah_buffer png;
  memset(&png, 0, sizeof(png));
  CHECK(ah_render_texture_capture_png(inset, &png) == AH_OK);
  CHECK(png.length > 100 && png.data[0] == 137 && png.data[1] == 'P' &&
        png.data[2] == 'N' && png.data[3] == 'G');
  printf("  inset png: %zu bytes\n", png.length);
  ah_buffer_free(&png);
  CHECK(ah_render_texture_capture(NULL, &target) ==
        AH_ERROR_INVALID_ARGUMENT);

  /* After: the same scene with the captured target drawn back in. */
  CHECK(ah_graphics_begin_frame() == AH_OK);
  draw_base();
  ah_draw_rectangle((ah_rect){24, 24, 172, 102}, rgb(245, 245, 245));
  CHECK(ah_draw_render_texture(inset, 30, 30, rgb(255, 255, 255)) == AH_OK);
  CHECK(ah_graphics_end_frame() == AH_OK);
  shot(shot_dir, "after.png");
  CHECK(ah_graphics_capture_frame(&frame) == AH_OK);
  /* Red still on top inside the inset, and the base scene unchanged
   * where the inset doesn't cover it. */
  CHECK(near_pixel(&frame, 110, 34, 220, 38, 48));
  CHECK(near_pixel(&frame, 110, 112, 28, 70, 220));
  CHECK(near_pixel(&frame, 392, 58, 246, 205, 92));
  ah_image_free(&frame);
  CHECK(ah_graphics_info_query(&info) == AH_OK && info.frame_count == 2);

  CHECK(ah_graphics_resize_render_target(320, 180, 0) == AH_OK);
  CHECK(ah_graphics_info_query(&info) == AH_OK);
  CHECK(info.logical_width == 320 && info.render_width == 320);
  CHECK(ah_graphics_shutdown() == AH_OK);
  CHECK(ah_graphics_shutdown() == AH_ERROR_INVALID_STATE);
  CHECK(ah_graphics_context_epoch() == epoch + 1);

  /* HiDPI, time scale, and a stale handle from the last session. */
  CHECK(ah_config_default(&config) == AH_OK);
  config.display = AH_DISPLAY_HEADLESS;
  config.width = 64;
  config.height = 32;
  config.hidpi = 1;
  config.hidpi_scale = 2;
  config.target_fps = 50;
  config.time_scale = 2.0f;
  config.uncapped_fps = 1;
  init = ah_graphics_init(&config);
  CHECK(init == AH_OK);
  if (init == AH_OK) {
    CHECK(ah_graphics_info_query(&info) == AH_OK);
    printf("  hidpi: logical %dx%d render %dx%d scale %d dt %.4f\n",
           info.logical_width, info.logical_height, info.render_width,
           info.render_height, info.render_scale, ah_time_delta_seconds());
    CHECK(info.logical_width == 64 && info.screen_width == 64);
    CHECK(info.render_width == 128 && info.render_height == 64);
    CHECK(info.render_scale == 2);
    CHECK(ah_time_delta_seconds() > 0.039f &&
          ah_time_delta_seconds() < 0.041f);
    CHECK(ah_render_texture_capture(inset, &target) ==
          AH_ERROR_INVALID_STATE);
    CHECK(ah_graphics_begin_frame() == AH_OK);
    ah_draw_clear(rgb(10, 20, 30));
    ah_draw_rectangle((ah_rect){0, 0, 64, 8}, rgb(200, 30, 40));
    CHECK(ah_graphics_end_frame() == AH_OK);
    CHECK(ah_time_seconds() > 0.039 && ah_time_seconds() < 0.041);
    CHECK(ah_graphics_capture_frame(&frame) == AH_OK);
    CHECK(frame.width == 128 && frame.height == 64);
    CHECK(near_pixel(&frame, 64, 4, 200, 30, 40));
    CHECK(near_pixel(&frame, 64, 60, 10, 20, 30));
    ah_image_free(&frame);
    CHECK(ah_graphics_shutdown() == AH_OK);
  }
  ah_render_texture_destroy(inset); /* stale: frees the handle only */
  ah_render_texture_destroy(NULL);
  *out_checks = checks;
  return failures;
}

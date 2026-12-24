/* Text, a texture, and a 3D mesh, all from C. */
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
                      int b, int tolerance) {
  int p[4]; pixel(image, x, y, p);
  int d[3] = {p[0] - r, p[1] - g, p[2] - b};
  for (int i = 0; i < 3; i++) if (d[i] < 0) d[i] = -d[i];
  return d[0] <= tolerance && d[1] <= tolerance && d[2] <= tolerance;
}
static int count_not(const ah_image *image, int x0, int y0, int x1, int y1,
                     int r, int g, int b) {
  int count = 0;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++)
      if (!near_pixel(image, x, y, r, g, b, 8)) count++;
  return count;
}
static void shot(const char *dir, const char *name) {
  if (!dir) return;
  char path[1024];
  snprintf(path, sizeof(path), "%s/%s", dir, name);
  CHECK(ah_graphics_capture_frame_to_file(path) == AH_OK);
}

int ah_c_assets_scenario(const char *shot_dir, const char *font_path,
                         const char *tmp_dir, int *out_checks) {
  ah_config config;
  ah_config_default(&config);
  config.display = AH_DISPLAY_HEADLESS;
  config.width = 640;
  config.height = 360;
  ah_result init = ah_graphics_init(&config);
  if (init == AH_ERROR_BACKEND) {
    printf("SKIP: headless init failed (%s)\n", ah_last_error_message());
    *out_checks = 0;
    return 0;
  }
  CHECK(init == AH_OK);
  uint64_t epoch = ah_graphics_context_epoch();

  ah_font *font = ah_font_load(font_path, 64);
  CHECK(font != NULL);
  CHECK(ah_font_load("/nope/missing.ttf", 32) == NULL);
  CHECK(ah_last_error() == AH_ERROR_NOT_FOUND);
  int32_t base = 0, glyphs = 0;
  CHECK(ah_font_info(font, &base, &glyphs) == AH_OK);
  ah_vec2 measured;
  CHECK(ah_font_measure(font, "Afterhours", 44, 1, &measured) == AH_OK);
  ah_vec2 small;
  CHECK(ah_font_measure(font, "i", 44, 1, &small) == AH_OK);
  printf("  font base %d glyphs %d, Afterhours %.1fx%.1f, i %.1f\n", base,
         glyphs, measured.x, measured.y, small.x);
  CHECK(glyphs > 90 && measured.x > 120 && measured.y > 20);
  CHECK(small.x > 0 && small.x < measured.x / 4);
  CHECK(ah_font_has_glyph(font, 'A'));
  CHECK(!ah_font_has_glyph(font, 0x1f600));
  CHECK(ah_font_context_epoch(font) == epoch);
  ah_font *fallback = ah_font_default();
  CHECK(fallback != NULL);
  CHECK(ah_font_measure(fallback, "default", 20, 1, &small) == AH_OK &&
        small.x > 0);
  ah_font_destroy(fallback);

  /* A 4x4 texture whose corners can't be confused. */
  unsigned char pixels[4 * 4 * 4];
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 4; x++) {
      unsigned char *p = pixels + (y * 4 + x) * 4;
      int light = (x + y) % 2 == 0;
      p[0] = light ? 245 : 28;
      p[1] = light ? 200 : 90;
      p[2] = light ? 70 : 140;
      p[3] = 255;
    }
  pixels[0] = 225; pixels[1] = 30; pixels[2] = 40;          /* top-left */
  unsigned char *last = pixels + (3 * 4 + 3) * 4;
  last[0] = 30; last[1] = 60; last[2] = 225;                 /* bottom-right */
  ah_texture *checker = ah_texture_from_rgba(pixels, sizeof(pixels), 4, 4);
  CHECK(checker != NULL);
  CHECK(ah_texture_from_rgba(pixels, 12, 4, 4) == NULL);
  CHECK(ah_texture_set_filter(checker, AH_TEXTURE_POINT) == AH_OK);
  CHECK(ah_texture_set_wrap(checker, AH_TEXTURE_CLAMP) == AH_OK);
  ah_image read;
  memset(&read, 0, sizeof(read));
  CHECK(ah_texture_read_rgba(checker, &read) == AH_OK);
  int tl[4], br[4]; pixel(&read, 0, 0, tl); pixel(&read, 3, 3, br);
  printf("  texture readback top-left %d,%d,%d bottom-right %d,%d,%d\n",
         tl[0], tl[1], tl[2], br[0], br[1], br[2]);
  CHECK(near_pixel(&read, 0, 0, 225, 30, 40, 3));
  CHECK(near_pixel(&read, 3, 3, 30, 60, 225, 3));
  ah_image_free(&read);

  /* Custom geometry, and the index this backend would truncate. */
  float vertices[] = {-1, -1, 0, 1, -1, 0, 1, 1, 0, -1, 1, 0};
  float texcoords[] = {0, 1, 1, 1, 1, 0, 0, 0};
  uint32_t indices[] = {0, 1, 2, 0, 2, 3};
  ah_mesh_desc desc;
  memset(&desc, 0, sizeof(desc));
  desc.struct_size = (uint32_t)sizeof(desc);
  desc.vertices = vertices; desc.texcoords = texcoords;
  desc.vertex_count = 4; desc.indices = indices; desc.index_count = 6;
  ah_mesh *quad = ah_mesh_create(&desc);
  CHECK(quad != NULL);
  uint32_t bad[] = {0, 1, 70000};
  desc.indices = bad; desc.index_count = 3;
  CHECK(ah_mesh_create(&desc) == NULL);
  ah_mesh *cube = ah_mesh_cube(2, 2, 2);
  ah_mesh *sphere = ah_mesh_sphere(1, 8, 12);
  CHECK(cube != NULL && sphere != NULL);
  int32_t verts = 0, triangles = 0;
  CHECK(ah_mesh_counts(cube, &verts, &triangles) == AH_OK);
  CHECK(verts == 24 && triangles == 12);
  CHECK(ah_mesh_counts(sphere, &verts, &triangles) == AH_OK && triangles == 192);
  ah_vec3 mn, mx;
  CHECK(ah_mesh_bounds(cube, &mn, &mx) == AH_OK);
  CHECK(mn.x == -1 && mx.x == 1 && mn.y == -1 && mx.y == 1);
  CHECK(ah_mesh_set_draw_triangles(cube, 13) == AH_ERROR_INVALID_ARGUMENT);

  ah_material *material = ah_material_create();
  CHECK(material != NULL);
  CHECK(ah_material_set_diffuse_color(material, rgb(36, 150, 140)) == AH_OK);

  /* The 3D pass, into its own square target. */
  ah_render_texture *view = ah_render_texture_create(280, 280);
  ah_camera3d camera = {{4, 3, 6}, {0, 0, 0}, {0, 1, 0}, 45, AH_PERSPECTIVE};
  CHECK(ah_draw_set_clip_planes(0.05f, 100) == AH_OK);
  float near_plane = 0, far_plane = 0;
  CHECK(ah_draw_clip_planes(&near_plane, &far_plane) == AH_OK);
  CHECK(near_plane > 0.04f && near_plane < 0.06f && far_plane == 100);
  CHECK(ah_render_texture_begin(view) == AH_OK);
  ah_draw_clear(rgb(16, 22, 38));
  CHECK(ah_draw_mesh(cube, material, ah_mat4_identity()) ==
        AH_ERROR_INVALID_STATE); /* no camera yet */
  CHECK(ah_draw_begin_3d(camera) == AH_OK);
  CHECK(ah_draw_begin_2d((ah_camera2d){{0, 0}, {0, 0}, 0, 1}) ==
        AH_ERROR_INVALID_STATE);
  CHECK(ah_draw_plane((ah_vec3){0, -1.2f, 0}, (ah_vec2){8, 8},
                      rgb(34, 58, 72)) == AH_OK);
  CHECK(ah_draw_grid(8, 1) == AH_OK);
  ah_mat4 placed = ah_mat4_multiply(
      ah_mat4_translate(0, 0.1f, 0),
      ah_mat4_rotate((ah_vec3){0, 1, 0}, 28));
  CHECK(ah_draw_mesh(cube, material, placed) == AH_OK);
  CHECK(ah_draw_sphere((ah_vec3){1.8f, 0.9f, -0.5f}, 0.45f,
                       rgb(240, 170, 60)) == AH_OK);
  CHECK(ah_render_texture_end() == AH_ERROR_INVALID_STATE); /* camera open */
  CHECK(ah_draw_end_3d() == AH_OK);
  CHECK(ah_render_texture_end() == AH_OK);
  ah_image view_image;
  memset(&view_image, 0, sizeof(view_image));
  CHECK(ah_render_texture_capture(view, &view_image) == AH_OK);
  int centre[4]; pixel(&view_image, 140, 140, centre);
  int drawn = count_not(&view_image, 0, 0, 280, 280, 16, 22, 38);
  printf("  3d view centre %d,%d,%d, %d of 78400 pixels drawn\n", centre[0],
         centre[1], centre[2], drawn);
  CHECK(drawn > 8000);
  CHECK(!near_pixel(&view_image, 140, 140, 16, 22, 38, 10));
  ah_image_free(&view_image);

  /* A draw range of zero is a pile that's gone, not a freed mesh. */
  CHECK(ah_mesh_set_draw_triangles(cube, 0) == AH_OK);
  CHECK(ah_mesh_draw_triangles(cube) == 0);
  CHECK(ah_render_texture_begin(view) == AH_OK);
  ah_draw_clear(rgb(16, 22, 38));
  ah_draw_begin_3d(camera);
  ah_draw_mesh(cube, material, placed);
  ah_draw_end_3d();
  ah_render_texture_end();
  CHECK(ah_render_texture_capture(view, &view_image) == AH_OK);
  CHECK(count_not(&view_image, 0, 0, 280, 280, 16, 22, 38) == 0);
  ah_image_free(&view_image);
  CHECK(ah_mesh_set_draw_triangles(cube, 12) == AH_OK);
  /* Redraw the real view for the shot. */
  ah_render_texture_begin(view);
  ah_draw_clear(rgb(16, 22, 38));
  ah_draw_begin_3d(camera);
  ah_draw_plane((ah_vec3){0, -1.2f, 0}, (ah_vec2){8, 8}, rgb(34, 58, 72));
  ah_draw_grid(8, 1);
  ah_draw_mesh(cube, material, placed);
  ah_draw_sphere((ah_vec3){1.8f, 0.9f, -0.5f}, 0.45f, rgb(240, 170, 60));
  ah_draw_end_3d();
  ah_render_texture_end();

  /* Before: the composition with shapes only. */
  ah_graphics_begin_frame();
  ah_draw_clear(rgb(22, 28, 46));
  ah_draw_rectangle((ah_rect){28, 28, 300, 304}, rgb(238, 236, 228));
  ah_draw_rectangle((ah_rect){344, 40, 280, 280}, rgb(16, 22, 38));
  ah_graphics_end_frame();
  shot(shot_dir, "before.png");

  /* After: real text, the texture, and the 3D view. */
  ah_graphics_begin_frame();
  ah_draw_clear(rgb(22, 28, 46));
  ah_draw_rectangle((ah_rect){28, 28, 300, 304}, rgb(238, 236, 228));
  CHECK(ah_draw_text(font, "Afterhours", (ah_vec2){48, 44}, 42, 1,
                     rgb(24, 30, 52)) == AH_OK);
  CHECK(ah_draw_text(font, "drawn from C", (ah_vec2){48, 96}, 24, 1,
                     rgb(90, 100, 130)) == AH_OK);
  CHECK(ah_draw_texture_pro(checker, (ah_rect){0, 0, 4, 4},
                            (ah_rect){48, 150, 160, 160}, (ah_vec2){0, 0}, 0,
                            rgb(255, 255, 255)) == AH_OK);
  /* A scissored strip proves the state, and stays inside its box. */
  CHECK(ah_draw_begin_scissor(228, 150, 40, 160) == AH_OK);
  ah_draw_rectangle((ah_rect){180, 150, 160, 160}, rgb(200, 70, 60));
  CHECK(ah_draw_end_scissor() == AH_OK);
  CHECK(ah_draw_render_texture(view, 344, 40, rgb(255, 255, 255)) == AH_OK);
  ah_graphics_end_frame();
  shot(shot_dir, "after.png");
  ah_image frame;
  memset(&frame, 0, sizeof(frame));
  CHECK(ah_graphics_capture_frame(&frame) == AH_OK);
  int ink = count_not(&frame, 40, 36, 320, 140, 238, 236, 228);
  printf("  text ink %d pixels\n", ink);
  CHECK(ink > 900);
  CHECK(near_pixel(&frame, 68, 170, 225, 30, 40, 4));   /* texture top-left */
  CHECK(near_pixel(&frame, 188, 290, 30, 60, 225, 4));  /* bottom-right */
  CHECK(near_pixel(&frame, 248, 220, 200, 70, 60, 4));  /* in the scissor */
  CHECK(near_pixel(&frame, 292, 220, 238, 236, 228, 4)); /* outside it */
  CHECK(!near_pixel(&frame, 484, 180, 16, 22, 38, 10));
  ah_image_free(&frame);

  /* 2D camera math and an immediate batch. */
  ah_camera2d cam2 = {{100, 50}, {0, 0}, 0, 2};
  ah_vec2 world, screen;
  CHECK(ah_camera2d_screen_to_world(cam2, (ah_vec2){300, 250}, &world) == AH_OK);
  CHECK(world.x == 100 && world.y == 100);
  CHECK(ah_camera2d_world_to_screen(cam2, world, &screen) == AH_OK);
  CHECK(screen.x == 300 && screen.y == 250);
  ah_graphics_begin_frame();
  ah_draw_clear(rgb(0, 0, 0));
  CHECK(ah_draw_begin_2d(cam2) == AH_OK);
  ah_draw_rectangle((ah_rect){0, 0, 10, 10}, rgb(255, 255, 255));
  CHECK(ah_draw_end_2d() == AH_OK);
  CHECK(ah_draw_begin(AH_DRAW_TRIANGLES) == AH_OK);
  ah_draw_vertex_color(rgb(255, 0, 0));
  ah_draw_vertex((ah_vec3){400, 300, 0});
  ah_draw_vertex((ah_vec3){500, 300, 0});
  ah_draw_vertex((ah_vec3){450, 200, 0});
  CHECK(ah_draw_end() == AH_OK);
  CHECK(ah_draw_vertex((ah_vec3){0, 0, 0}) == AH_ERROR_INVALID_STATE);
  CHECK(ah_draw_set_blend_mode(AH_BLEND_ADDITIVE) == AH_OK);
  CHECK(ah_draw_blend_mode() == AH_BLEND_ADDITIVE);
  CHECK(ah_draw_set_blend_mode(AH_BLEND_CUSTOM_SEPARATE) ==
        AH_ERROR_UNSUPPORTED);
  CHECK(ah_draw_set_blend_mode(AH_BLEND_ALPHA) == AH_OK);
  ah_graphics_end_frame();
  CHECK(ah_graphics_capture_frame(&frame) == AH_OK);
  CHECK(near_pixel(&frame, 110, 60, 255, 255, 255, 4));
  CHECK(near_pixel(&frame, 450, 280, 255, 0, 0, 6));
  ah_image_free(&frame);

  /* A texture loaded from a file this test just wrote. */
  char path[1024];
  snprintf(path, sizeof(path), "%s/view.png", tmp_dir);
  CHECK(ah_render_texture_capture_to_file(view, path) == AH_OK);
  ah_texture *loaded = ah_texture_load(path);
  CHECK(loaded != NULL);
  CHECK(ah_texture_size(loaded, &verts, &triangles) == AH_OK &&
        verts == 280 && triangles == 280);
  ah_texture_destroy(loaded);
  CHECK(ah_texture_load("/nope.png") == NULL &&
        ah_last_error() == AH_ERROR_NOT_FOUND);

  /* Destroying a material mustn't take the caller's texture. */
  CHECK(ah_material_set_diffuse_texture(material, checker) == AH_OK);
  ah_material_destroy(material);
  memset(&read, 0, sizeof(read));
  CHECK(ah_texture_read_rgba(checker, &read) == AH_OK);
  CHECK(near_pixel(&read, 0, 0, 225, 30, 40, 3));
  ah_image_free(&read);

  ah_mesh_destroy(quad);
  ah_mesh_destroy(sphere);
  ah_render_texture_destroy(view);
  CHECK(ah_graphics_shutdown() == AH_OK);
  /* Stale handles are refused, and still free cleanly. */
  CHECK(ah_font_measure(font, "x", 20, 1, &small) == AH_ERROR_INVALID_STATE);
  ah_font_destroy(font);
  ah_texture_destroy(checker);
  ah_mesh_destroy(cube);
  *out_checks = checks;
  return failures;
}

// One game, every backend, both modes.
//
// tests/compiled_backend_check.py builds this file against the static
// library and again header-only, for each backend the machine can run,
// and requires the same output from both. The output is pixels where
// there is a GPU and the recorded draw calls where there is not, so a
// body that moved and changed what it paints fails here rather than
// merely failing to link.
//
// The reference table at the bottom is the other half. Taking the address
// of every declaration is what makes a signature the impl spelled
// differently a link error instead of a second, unused overload, which
// is the failure a shared draw API invites and no scene would catch.

#include <array>
#include <cstdint>
#include <filesystem>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "src/config.h"
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "src/graphics.h"
#endif
#include "src/drawing_helpers.h"
#include "src/low_level_state.h"

using namespace afterhours;

namespace {

constexpr int W = 160;
constexpr int H = 120;
int failures = 0;

void check(bool ok, const char *what) {
  if (!ok) {
    std::fprintf(stderr, "  FAIL: %s\n", what);
    failures++;
  }
}

std::vector<const void *> &references() {
  static std::vector<const void *> refs;
  return refs;
}

template <typename F> void ref(F *function) {
  references().push_back(reinterpret_cast<const void *>(function));
}

void reference_every_declaration();

TextureType checker() {
  std::array<std::uint8_t, 4 * 4 * 4> pixels{};
  for (int y = 0; y < 4; y++)
    for (int x = 0; x < 4; x++) {
      const size_t i = static_cast<size_t>(y * 4 + x) * 4;
      const bool light = (x + y) % 2 == 0;
      pixels[i] = light ? 250 : 20;
      pixels[i + 1] = light ? 200 : 40;
      pixels[i + 2] = light ? 30 : 220;
      pixels[i + 3] = 255;
    }
  return load_texture_from_rgba(pixels.data(), 4, 4, TEXTURE_FILTER_BILINEAR);
}

// The same scene on every backend, one loaded font included: the sokol
// font loaders only create their context when the drawing headers say
// the backend is behind them, which is an ordering a move can break
// without changing a signature.
void draw_scene(TextureType tex, Font font) {
  draw_rectangle(RectangleType{0, 0, W, H}, Color{12, 18, 40, 255});
  draw_rectangle(RectangleType{8, 8, 44, 30}, Color{220, 40, 30, 255});
  draw_rectangle_outline(RectangleType{8, 8, 44, 30}, Color{255, 255, 255, 255},
                         2.f);
  draw_rectangle_rounded(RectangleType{60, 8, 42, 30}, 0.5f, 8,
                         Color{30, 200, 90, 255});
  draw_rectangle_rounded_lines(RectangleType{60, 8, 42, 30}, 0.5f, 8,
                               Color{255, 230, 0, 255});
  draw_rectangle_gradient_h(RectangleType{110, 8, 42, 14},
                            Color{255, 0, 0, 255}, Color{0, 0, 255, 255});
  draw_rectangle_gradient_v(RectangleType{110, 24, 42, 14},
                            Color{0, 255, 0, 255}, Color{0, 0, 0, 255});
  const std::array<GradientStop, 3> stops{
      GradientStop{0.2f, Color{255, 128, 0, 255}},
      GradientStop{0.55f, Color{255, 255, 255, 255}},
      GradientStop{0.9f, Color{80, 0, 160, 255}}};
  draw_rectangle_rounded_gradient(RectangleType{8, 46, 64, 24}, 0.4f, 8,
                                  std::bitset<4>().set(), stops, true);
  draw_rectangle_rounded_gradient(RectangleType{80, 46, 30, 24}, 0.f, 8,
                                  std::bitset<4>().set(),
                                  Color{0, 220, 220, 255},
                                  Color{20, 20, 90, 255}, false);
  draw_circle_v(Vector2Type{132, 58}, 13.f, Color{240, 210, 40, 255});
  draw_circle_lines_v(Vector2Type{132, 58}, 16.f, Color{255, 255, 255, 255});
  draw_ellipse(26, 92, 18.f, 10.f, Color{170, 60, 200, 255});
  draw_ring(62, 92, 6.f, 13.f, 24, Color{40, 220, 180, 255});
  draw_triangle(Vector2Type{86, 104}, Vector2Type{104, 78},
                Vector2Type{118, 104}, Color{230, 230, 230, 255});
  draw_poly(Vector2Type{140, 92}, 6, 12.f, 15.f, Color{60, 120, 240, 255});
  draw_line_ex(Vector2Type{4, 114}, Vector2Type{76, 76}, 3.f,
               Color{255, 255, 255, 255});
  const std::array<Vector2Type, 4> strip{Vector2Type{118, 76},
                                         Vector2Type{132, 76},
                                         Vector2Type{118, 84},
                                         Vector2Type{132, 84}};
  draw_triangle_strip(strip.data(), 4, Color{255, 90, 160, 255});
  draw_spline_segment_bezier_cubic(Vector2Type{8, 74}, Vector2Type{30, 62},
                                   Vector2Type{48, 86}, Vector2Type{72, 72},
                                   3.f, Color{255, 180, 0, 255});
  {
    // Translucent over the red rectangle, then additive over that: the
    // blend state has to survive being in another object.
    blend_scope alpha(blend::Mode::Alpha);
    draw_rectangle(RectangleType{18, 14, 24, 18}, Color{0, 0, 255, 128});
    blend_scope additive(blend::Mode::Additive);
    draw_rectangle(RectangleType{24, 14, 12, 18}, Color{0, 90, 0, 255});
  }
  {
    blend_separate_scope separate(
        blend::Separate::multiply_preserving_alpha());
    draw_rectangle(RectangleType{66, 12, 14, 10}, Color{200, 200, 200, 255});
  }
  begin_scissor_mode(104, 40, 20, 12);
  draw_rectangle(RectangleType{96, 36, 44, 20}, Color{255, 0, 255, 255});
  end_scissor_mode();
  push_rotation(140, 30, 30.f);
  draw_rectangle(RectangleType{132, 26, 16, 8}, Color{255, 255, 255, 255});
  pop_rotation();
  draw_texture_pro(tex, RectangleType{0, 0, 4, 4},
                   RectangleType{122, 100, 32, 16}, Vector2Type{0, 0}, 0.f,
                   Color{255, 255, 255, 255});
  draw_texture_npatch(tex, RectangleType{8, 104, 40, 12}, 1, 1, 1, 1);
  draw_text_ex(font, "Ah", Vector2Type{54, 100}, 18.f, 1.f,
               Color{255, 255, 255, 255});
}

void print_calls() {
  std::map<std::string, int> ops;
  for (const auto &call : capture::calls())
    ops[call.op]++;
  std::printf("calls %zu:", capture::calls().size());
  for (const auto &[op, count] : ops)
    std::printf(" %s=%d", op.c_str(), count);
  std::printf("\n");
  for (const auto &call : capture::calls())
    std::printf("  %s %.1f,%.1f %.1fx%.1f %d,%d,%d,%d %s\n", call.op.c_str(),
                call.rect.x, call.rect.y, call.rect.width, call.rect.height,
                call.color.r, call.color.g, call.color.b, call.color.a,
                call.text.c_str());
}

void print_answers() {
  const std::array<GradientStop, 3> stops{
      GradientStop{0.9f, Color{0, 0, 255, 255}},
      GradientStop{0.2f, Color{255, 0, 0, 255}},
      GradientStop{0.2f, Color{0, 255, 0, 255}}};
  std::printf("stops");
  for (const auto &stop : normalized_gradient_stops(stops))
    std::printf(" %.2f:%d,%d,%d", stop.position, stop.color.r, stop.color.g,
                stop.color.b);
  const RectangleType hit = get_collision_rec(RectangleType{0, 0, 30, 20},
                                              RectangleType{10, 5, 30, 20});
  std::printf("\ncollision %d %d %.0f,%.0f %.0fx%.0f %d\n",
              check_collision_recs(RectangleType{0, 0, 10, 10},
                                   RectangleType{9, 9, 10, 10}),
              check_collision_point_line(Vector2Type{5, 6}, Vector2Type{0, 0},
                                         Vector2Type{10, 10}, 2.f),
              hit.x, hit.y, hit.width, hit.height,
              check_collision_point_rec(Vector2Type{10, 10},
                                        RectangleType{0, 0, 10, 10}));
  blend::reset_transition_count();
  set_blend_mode(blend::Mode::Additive);
  set_blend_mode(blend::Mode::Additive);
  set_blend_factors(0x0302, 0x0303, 0);
  set_blend_mode(0);
  std::printf("blend mode=%d transitions=%zu\n",
              static_cast<int>(blend::current()),
              blend::transitions_this_frame());
  const auto presented = graphics::presented_frame(160, 120, 200, 200);
  std::printf("presented %.0f,%.0f %.0fx%.0f scale=%.3f\n", presented.dest_x,
              presented.dest_y, presented.dest_w, presented.dest_h,
              presented.scale);
}

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
void print_pixels(const char *what, const RGBACapture &shot) {
  std::uint64_t hash = 1469598103934665603ull;
  for (const std::uint8_t byte : shot.pixels) {
    hash ^= byte;
    hash *= 1099511628211ull;
  }
  std::printf("%s %dx%d bytes=%zu fnv=%016llx\n", what, shot.width,
              shot.height, shot.pixels.size(),
              static_cast<unsigned long long>(hash));
  const auto pixel = [&](int x, int y) {
    const size_t i = (static_cast<size_t>(y) * shot.width + x) * 4;
    std::printf(" %d,%d:%d,%d,%d,%d", x, y, shot.pixels[i],
                shot.pixels[i + 1], shot.pixels[i + 2], shot.pixels[i + 3]);
  };
  std::printf("samples");
  for (int y = 4; y < shot.height; y += 16)
    for (int x = 4; x < shot.width; x += 18)
      pixel(x, y);
  std::printf("\n");
}

int run() {
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "compiled backend probe";
  graphics::set_trace_log_level(graphics::TraceLogLevel::Error);
  if (!graphics::init(cfg)) {
    std::printf("SKIP no headless GPU\n");
    return 0;
  }
  check(texture_is_usable(), "a texture can be created after init");
  TextureType tex = checker();
  const Font font = load_font_from_file(AFTERHOURS_PROBE_FONT);
  std::printf("font measure=%.2fx%.2f\n", measure_text(font, "Ah", 18.f, 1.f).x,
              measure_text(font, "Ah", 18.f, 1.f).y);
  capture::enable();
  capture::clear();
  graphics::begin_frame();
  draw_scene(tex, font);
  graphics::end_frame();
  const auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  check(shot.has_value(), "the frame reads back");
  if (shot) {
    check(shot->width == W && shot->height == H, "the frame is the size asked");
    print_pixels("frame", *shot);
    // Not a hash comparison: the hash is printed for the other mode to
    // match, and these say the scene is not a blank frame agreeing with
    // itself.
    const size_t corner = (static_cast<size_t>(2) * W + 2) * 4;
    const size_t red = (static_cast<size_t>(10) * W + 10) * 4;
    check(shot->pixels[corner + 2] > shot->pixels[corner],
          "the background is the dark blue it was filled with");
    check(shot->pixels[red] > 150 && shot->pixels[red + 1] < 100,
          "the red rectangle is red");
  }
  print_calls();

  // A render texture of its own, drawn into and read back, plus the
  // texture upload and readback path.
  auto rt = load_render_texture(32, 24);
  begin_texture_mode(rt);
  draw_rectangle(RectangleType{0, 0, 32, 24}, Color{0, 0, 0, 255});
  draw_circle_v(Vector2Type{16, 12}, 8.f, Color{0, 230, 120, 255});
  end_texture_mode();
  const auto target = capture_render_texture_rgba(rt);
  check(target.has_value(), "a render texture reads back");
  if (target)
    print_pixels("target", *target);
  // Whether, not how many bytes: a PNG encoder may stamp its output, and
  // the pixels above are the part that has to agree.
  std::printf("png=%d memory=%d\n", capture_render_texture_png(rt).has_value(),
              !capture_render_texture_to_memory(rt).empty());
  unload_render_texture(rt);
  const std::array<std::uint8_t, 4> one{9, 99, 199, 255};
  std::printf("texture update=%d",
              update_texture_rgba(tex, one, RectangleType{0, 0, 1, 1}));
  if (const auto back = read_texture_rgba(tex))
    std::printf(" readback=%dx%d %d,%d,%d,%d", back->width, back->height,
                back->pixels[0], back->pixels[1], back->pixels[2],
                back->pixels[3]);
  std::printf("\n");
  unload_texture(tex);

  // The graphics surface over the backend: sizes, the common dispatch,
  // a shader load that fails where a test can see it, capture to a file,
  // and a resize the next frame has to believe.
  std::printf("graphics screen=%dx%d render=%dx%d headless=%d frames=%d "
              "delta=%.4f time=%.4f input=%d%d%d mouse=%.1f,%.1f\n",
              graphics::get_screen_width(), graphics::get_screen_height(),
              graphics::get_render_width(), graphics::get_render_height(),
              graphics::is_headless(), graphics::get_frame_count(),
              graphics::get_delta_time(), graphics::get_time(),
              graphics::is_key_down(65), graphics::is_mouse_button_down(0),
              graphics::get_char_pressed(),
              graphics::get_mouse_position().x,
              graphics::get_mouse_position().y);
  const graphics::Camera2D camera{{10, 20}, {30, 40}, 0.f, 2.f};
  const auto world =
      graphics::get_screen_to_world_2d({50, 80}, camera);
  const auto screen =
      graphics::get_world_to_screen_2d(world, camera);
  std::printf("camera world=%.1f,%.1f back=%.1f,%.1f measure=%d\n", world.x,
              world.y, screen.x, screen.y, graphics::measure_text("Ah", 18));
  graphics::clear_shader_failures();
  const auto missing =
      graphics::load_shader_named("probe", nullptr, "no-such-shader.fs");
  std::printf("shader valid=%d failures=%zu", graphics::is_shader_valid(missing),
              graphics::shader_failures().size());
  if (!graphics::shader_failures().empty())
    std::printf(" %s: %s", graphics::shader_failures()[0].name.c_str(),
                graphics::shader_failures()[0].reason.c_str());
  std::printf("\n");
  std::printf("capture frame=%d presented=%d file=%d\n",
              graphics::capture_frame("probe-frame.png"),
              graphics::capture_presented_frame("probe-presented.png", 200,
                                                200),
              std::filesystem::exists("probe-frame.png"));
#ifdef AFTER_HOURS_SOKOL
  graphics::take_screenshot("probe-screenshot.png");
  std::printf("screenshot file=%d\n",
              std::filesystem::exists("probe-screenshot.png"));
#endif
  std::printf("resize=%d\n", graphics::resize_render_target(80, 60, 1));
  graphics::begin_frame();
  draw_rectangle(RectangleType{0, 0, 80, 60}, Color{20, 160, 90, 255});
  draw_circle_v(Vector2Type{40, 30}, 12.f, Color{250, 240, 220, 255});
  graphics::end_frame();
  if (const auto small =
          capture_render_texture_rgba(graphics::get_render_texture()))
    print_pixels("resized", *small);
  std::printf("resized screen=%dx%d frames=%d\n", graphics::get_screen_width(),
              graphics::get_screen_height(), graphics::get_frame_count());

  // In a frame of its own, because blend state on sokol is a pipeline and
  // the scene above should be painted by the state it set itself.
  graphics::begin_frame();
  print_answers();
  graphics::end_frame();
  graphics::shutdown();
  return failures;
}
#else
int run() {
  print_answers();
  TextureType tex = checker();
  const Font font = load_font_from_file(AFTERHOURS_PROBE_FONT);
  capture::clear();
  graphics::clear_background(Color{12, 18, 40, 255});
  draw_scene(tex, font);
  draw_text("probe", 4, 4, 16, Color{255, 255, 255, 255});
  check(!capture::calls().empty(), "the scene recorded something");
  print_calls();
  std::printf("texture %.0fx%.0f calls=%zu\n", tex.width, tex.height,
              draw_calls().size());
#ifdef AFTER_HOURS_USE_PSX
  psx::budget::end_frame();
  const auto report = psx::budget::report();
  std::printf("psx primitives=%zu textures=%zu vram=%zu\n",
              report.primitives_last_frame, report.texture_count,
              report.vram_used_bytes);
#endif
  unload_texture(tex);
  // No backend registers itself here, and the common dispatch says so
  // rather than pretending a frame happened.
  std::printf("common init=%d headless=%d delta=%.4f capture=%d resize=%d\n",
              graphics::init(graphics::Config{}), graphics::is_headless(),
              graphics::get_delta_time(),
              graphics::capture_frame("probe-frame.png"),
              graphics::resize_render_target(80, 60, 1));
  return failures;
}
#endif

} // namespace

int main() {
  reference_every_declaration();
  std::printf("references %zu\n", references().size());
  const int bad = run();
  std::printf("failures %d\n", bad);
  return bad == 0 ? 0 : 1;
}

namespace {

void reference_every_declaration() {
  ref(&draw_text_ex); ref(&draw_text); ref(&draw_text_pro);
  ref(&set_default_font); ref(&clear_default_font); ref(&get_default_font);
  ref(&get_unset_font); ref(&draw_rectangle); ref(&draw_rectangle_rounded);
  ref(&draw_rectangle_rounded_rotated); ref(&draw_rectangle_rounded_lines);
  ref(&draw_rectangle_rounded_lines_ex); ref(&draw_rectangle_gradient_v);
  ref(&draw_rectangle_gradient_h); ref(&draw_rectangle_gradient_ex);
  ref(&draw_rectangle_pro); ref(&draw_line); ref(&draw_line_ex);
  ref(&draw_line_strip); ref(&draw_circle); ref(&draw_circle_v);
  ref(&draw_circle_lines); ref(&draw_circle_lines_v);
  ref(&draw_circle_sector); ref(&draw_circle_sector_lines);
  ref(&draw_circle_gradient); ref(&draw_ellipse); ref(&draw_ellipse_lines);
  ref(&draw_ring_segment); ref(&draw_ring); ref(&draw_ring_lines);
  ref(&draw_quad); ref(&draw_triangle); ref(&draw_triangle_lines);
  ref(&draw_poly); ref(&draw_poly_lines); ref(&draw_poly_lines_ex);
  ref(&draw_fps); ref(&set_blend_mode_separate); ref(&begin_shader_mode);
  ref(&end_shader_mode); ref(&begin_scissor_mode); ref(&end_scissor_mode);
  ref(&push_rotation); ref(&pop_rotation); ref(&set_mouse_cursor);
  ref(&check_collision_point_line); ref(&check_collision_recs);
  ref(&get_collision_rec); ref(&load_render_texture);
  ref(&unload_render_texture); ref(&begin_texture_mode);
  ref(&end_texture_mode); ref(&copy_screen_to_render_texture);
  ref(&draw_render_texture); ref(&capture_render_texture);
  ref(&capture_render_texture_to_memory); ref(&capture_render_texture_rgba);
  ref(&capture_render_texture_png); ref(&capture_screen_to_memory);
  ref(&load_texture); ref(&load_texture_from_rgba);
  ref(&update_texture_rgba); ref(&read_texture_rgba); ref(&unload_texture);
  ref(&gen_texture_mipmaps); ref(&set_texture_filter);
  ref(&set_texture_wrap); ref(&load_texture_with_color_key);
  ref(&draw_texture_rec); ref(&draw_texture_pro); ref(&draw_texture_quad);
  ref(&draw_texture_npatch); ref(&normalized_gradient_stops);
  ref(&set_blend_factors); ref(&set_blend_factors_separate);
  ref(&draw_triangle_strip); ref(&draw_triangle_fan);
  ref(&draw_spline_linear); ref(&draw_spline_segment_bezier_quadratic);
  ref(&draw_spline_segment_bezier_cubic); ref(&draw_spline_segment_basis);
  ref(&draw_spline_segment_catmull_rom);
  ref(&detail::draw_vertex_colored_triangles);
  ref(static_cast<void (*)(RectangleType, Color)>(&draw_rectangle_outline));
  ref(static_cast<void (*)(RectangleType, Color, float)>(
      &draw_rectangle_outline));
  ref(static_cast<void (*)(blend::Mode)>(&set_blend_mode));
  ref(static_cast<void (*)(int)>(&set_blend_mode));
  ref(static_cast<void (*)(RectangleType, float, int, std::bitset<4>,
                           std::span<const GradientStop>, bool)>(
      &draw_rectangle_rounded_gradient));
  ref(static_cast<void (*)(RectangleType, float, int, std::bitset<4>, Color,
                           Color, bool)>(&draw_rectangle_rounded_gradient));
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  ref(&apply_blend_separate);
#endif
#ifndef AFTER_HOURS_USE_PSX
  ref(&load_render_texture_with_samples); ref(&load_msaa_render_texture);
  ref(&texture_is_usable);
  using namespace detail_lowlevel;
  ref(&backend_matrix_mode); ref(&backend_push_matrix);
  ref(&backend_pop_matrix); ref(&backend_load_identity);
  ref(&backend_load_matrix); ref(&backend_mult_matrix);
  ref(&backend_get_matrix_modelview); ref(&backend_get_matrix_projection);
  ref(&backend_get_matrix_transform); ref(&backend_set_clip_planes);
  ref(&backend_set_clear_color); ref(&backend_clear_screen_buffers);
  ref(&backend_begin_draw); ref(&backend_end_draw); ref(&backend_vertex3f);
  ref(&backend_tex_coord2f); ref(&backend_color4ub); ref(&backend_normal3f);
  ref(&backend_set_draw_texture); ref(&backend_flush_draw_batch);
  ref(&backend_check_draw_batch_limit); ref(&backend_set_depth_test);
  ref(&backend_set_depth_mask); ref(&backend_set_culling);
  ref(&backend_enable_texture); ref(&backend_disable_texture);
  ref(&backend_active_texture_slot); ref(&backend_enable_texture_cubemap);
  ref(&backend_disable_texture_cubemap); ref(&backend_enable_shader);
  ref(&backend_disable_shader); ref(&backend_load_vertex_buffer);
  ref(&backend_load_vertex_buffer_element);
  ref(&backend_update_vertex_buffer); ref(&backend_unload_vertex_buffer);
  ref(&backend_load_vertex_array); ref(&backend_unload_vertex_array);
  ref(&backend_enable_vertex_array); ref(&backend_disable_vertex_array);
  ref(&backend_enable_vertex_buffer); ref(&backend_disable_vertex_buffer);
  ref(&backend_enable_vertex_buffer_element);
  ref(&backend_disable_vertex_buffer_element);
  ref(&backend_set_vertex_attribute);
  ref(&backend_set_vertex_attribute_divisor);
  ref(&backend_enable_vertex_attribute);
  ref(&backend_disable_vertex_attribute);
  ref(&backend_draw_vertex_array_instanced);
  ref(&backend_draw_vertex_array_elements_instanced);
  ref(&backend_set_uniform); ref(&backend_set_uniform_matrix);
  ref(&backend_load_framebuffer); ref(&backend_unload_framebuffer);
  ref(&backend_framebuffer_attach); ref(&backend_framebuffer_complete);
  ref(&backend_enable_framebuffer); ref(&backend_disable_framebuffer);
  ref(&backend_get_active_framebuffer); ref(&backend_get_framebuffer_width);
  ref(&backend_get_framebuffer_height); ref(&backend_load_texture_depth);
  ref(&backend_load_render_batch); ref(&backend_unload_render_batch);
  ref(&backend_set_render_batch_active);
  ref(&backend_get_texture_id_default); ref(&backend_get_shader_id_default);
#endif
#ifdef AFTER_HOURS_USE_RAYLIB
  ref(&detail_lowlevel::active_vertex_array_id);
#endif
#if defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
  ref(&graphics::clear_background);
#endif
#ifdef AFTER_HOURS_SOKOL
  ref(&draw_circle_filled); ref(&render_texture_capture_image_id);
  ref(&textured_quad_render_texture); ref(&blur_render_texture);
  ref(&metal_texture_detail::build_mip_chain);
  ref(&metal_texture_detail::load_texture_from_pixels);
#endif
#ifdef AFTER_HOURS_USE_PSX
  ref(&make_budgeted_texture);
#endif
  ref(&graphics::presented_frame); ref(&graphics::init);
  ref(&graphics::shutdown); ref(&graphics::begin_frame);
  ref(&graphics::capture_frame); ref(&graphics::capture_presented_frame);
  ref(&graphics::end_frame); ref(&graphics::capture_every_n_frames);
  ref(&graphics::stop_auto_capture); ref(&graphics::get_delta_time);
  ref(&graphics::is_headless); ref(&graphics::get_render_texture);
  ref(&graphics::resize_render_target);
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  ref(&graphics::init_window); ref(&graphics::close_window);
  ref(&graphics::window_should_close); ref(&graphics::is_window_ready);
  ref(&graphics::is_window_fullscreen);
  ref(&graphics::is_window_borderless_windowed);
  ref(&graphics::is_window_focused); ref(&graphics::is_window_state);
  ref(&graphics::is_window_hidden); ref(&graphics::is_window_maximized);
  ref(&graphics::get_monitor_count); ref(&graphics::get_monitor_width);
  ref(&graphics::get_monitor_height); ref(&graphics::get_monitor_position);
  ref(&graphics::get_monitor_name); ref(&graphics::get_current_monitor);
  ref(&graphics::get_window_scale_dpi); ref(&graphics::get_window_position);
  ref(&graphics::set_window_position); ref(&graphics::get_render_width);
  ref(&graphics::get_render_height); ref(&graphics::hide_cursor);
  ref(&graphics::show_cursor); ref(&graphics::enable_cursor);
  ref(&graphics::disable_cursor); ref(&graphics::is_cursor_hidden);
  ref(&graphics::set_mouse_cursor); ref(&graphics::set_random_seed);
  ref(&graphics::set_shapes_texture); ref(&graphics::open_url);
  ref(&graphics::toggle_fullscreen);
  ref(&graphics::toggle_borderless_windowed);
  ref(&graphics::minimize_window); ref(&graphics::set_window_size);
  ref(&graphics::set_window_min_size); ref(&graphics::window_resize_pending);
  ref(&graphics::set_window_state); ref(&graphics::clear_window_state);
  ref(&graphics::window_state); ref(&graphics::get_cursor_mode);
  ref(&graphics::set_cursor_mode); ref(&graphics::set_config_flags);
  ref(&graphics::set_target_fps); ref(&graphics::set_exit_key);
  ref(&graphics::begin_drawing); ref(&graphics::end_drawing);
  ref(&graphics::get_screen_width); ref(&graphics::get_screen_height);
  ref(&graphics::get_frame_time); ref(&graphics::get_fps);
  ref(&graphics::get_time); ref(&graphics::measure_text);
  ref(&graphics::take_screenshot); ref(&graphics::set_render_texture_filter);
  ref(&graphics::is_shader_valid); ref(&graphics::load_shader_named);
  ref(&graphics::load_shader); ref(&graphics::unload_shader);
  ref(&graphics::get_shader_location); ref(&graphics::set_shader_value);
  ref(&graphics::load_shader_from_memory_named);
  ref(&graphics::load_shader_from_memory);
  ref(&graphics::get_shader_location_attrib);
  ref(&graphics::set_shader_value_matrix);
  ref(&graphics::set_shader_value_texture);
  ref(&graphics::set_shader_value_v); ref(&graphics::begin_shader_mode);
  ref(&graphics::end_shader_mode); ref(&graphics::is_key_pressed);
  ref(&graphics::is_key_down); ref(&graphics::is_key_released);
  ref(&graphics::is_key_pressed_repeat); ref(&graphics::get_key_pressed);
  ref(&graphics::get_char_pressed); ref(&graphics::is_mouse_button_pressed);
  ref(&graphics::is_mouse_button_down);
  ref(&graphics::is_mouse_button_released);
  ref(&graphics::is_mouse_button_up); ref(&graphics::get_mouse_wheel_move);
  ref(&graphics::get_mouse_position); ref(&graphics::get_screen_to_world_2d);
  ref(&graphics::get_world_to_screen_2d); ref(&graphics::begin_mode_2d);
  ref(&graphics::end_mode_2d); ref(&graphics::request_quit);
  ref(&graphics::run); ref(&graphics::route_backend_logs);
  ref(&graphics::clear_backend_log_route);
  ref(static_cast<void (*)(int)>(&graphics::set_trace_log_level));
  ref(static_cast<void (*)(graphics::TraceLogLevel)>(
      &graphics::set_trace_log_level));
  ref(&graphics::PlatformAPI::init_window);
  ref(&graphics::PlatformAPI::close_window);
  ref(&graphics::PlatformAPI::window_should_close);
  ref(&graphics::PlatformAPI::is_window_ready);
  ref(&graphics::PlatformAPI::is_window_fullscreen);
  ref(&graphics::PlatformAPI::is_window_focused);
  ref(&graphics::PlatformAPI::is_window_state);
  ref(&graphics::PlatformAPI::is_window_hidden);
  ref(&graphics::PlatformAPI::is_window_maximized);
  ref(&graphics::PlatformAPI::get_monitor_count);
  ref(&graphics::PlatformAPI::get_monitor_width);
  ref(&graphics::PlatformAPI::get_monitor_height);
  ref(&graphics::PlatformAPI::get_monitor_position);
  ref(&graphics::PlatformAPI::get_monitor_name);
  ref(&graphics::PlatformAPI::get_current_monitor);
  ref(&graphics::PlatformAPI::get_window_scale_dpi);
  ref(&graphics::PlatformAPI::get_window_position);
  ref(&graphics::PlatformAPI::set_window_position);
  ref(&graphics::PlatformAPI::get_render_width);
  ref(&graphics::PlatformAPI::get_render_height);
  ref(&graphics::PlatformAPI::hide_cursor);
  ref(&graphics::PlatformAPI::show_cursor);
  ref(&graphics::PlatformAPI::enable_cursor);
  ref(&graphics::PlatformAPI::disable_cursor);
  ref(&graphics::PlatformAPI::is_cursor_hidden);
  ref(&graphics::PlatformAPI::set_mouse_cursor);
  ref(&graphics::PlatformAPI::set_random_seed);
  ref(&graphics::PlatformAPI::set_shapes_texture);
  ref(&graphics::PlatformAPI::open_url);
  ref(&graphics::PlatformAPI::toggle_fullscreen);
  ref(&graphics::PlatformAPI::toggle_borderless_windowed);
  ref(&graphics::PlatformAPI::is_window_borderless_windowed);
  ref(&graphics::PlatformAPI::minimize_window);
  ref(&graphics::PlatformAPI::set_window_size);
  ref(&graphics::PlatformAPI::set_window_min_size);
  ref(&graphics::PlatformAPI::window_resize_pending);
  ref(&graphics::PlatformAPI::set_window_state);
  ref(&graphics::PlatformAPI::clear_window_state);
  ref(&graphics::PlatformAPI::window_state);
  ref(&graphics::PlatformAPI::set_cursor_mode);
  ref(&graphics::PlatformAPI::set_config_flags);
  ref(&graphics::PlatformAPI::set_target_fps);
  ref(&graphics::PlatformAPI::set_exit_key);
  ref(&graphics::PlatformAPI::begin_drawing);
  ref(&graphics::PlatformAPI::end_drawing);
  ref(&graphics::PlatformAPI::get_screen_width);
  ref(&graphics::PlatformAPI::get_screen_height);
  ref(&graphics::PlatformAPI::get_frame_time);
  ref(&graphics::PlatformAPI::get_fps);
  ref(&graphics::PlatformAPI::get_time);
  ref(&graphics::PlatformAPI::measure_text);
  ref(&graphics::PlatformAPI::take_screenshot);
  ref(&graphics::PlatformAPI::set_render_texture_filter);
  ref(&graphics::PlatformAPI::load_shader);
  ref(&graphics::PlatformAPI::is_shader_valid);
  ref(&graphics::PlatformAPI::unload_shader);
  ref(&graphics::PlatformAPI::get_shader_location);
  ref(&graphics::PlatformAPI::set_shader_value);
  ref(&graphics::PlatformAPI::load_shader_from_memory);
  ref(&graphics::PlatformAPI::get_shader_location_attrib);
  ref(&graphics::PlatformAPI::set_shader_value_v);
  ref(&graphics::PlatformAPI::set_shader_value_matrix);
  ref(&graphics::PlatformAPI::set_shader_value_texture);
  ref(&graphics::PlatformAPI::begin_shader_mode);
  ref(&graphics::PlatformAPI::end_shader_mode);
  ref(&graphics::PlatformAPI::is_key_pressed);
  ref(&graphics::PlatformAPI::is_key_down);
  ref(&graphics::PlatformAPI::is_key_released);
  ref(&graphics::PlatformAPI::is_key_pressed_repeat);
  ref(&graphics::PlatformAPI::get_char_pressed);
  ref(&graphics::PlatformAPI::get_key_pressed);
  ref(&graphics::PlatformAPI::is_mouse_button_pressed);
  ref(&graphics::PlatformAPI::is_mouse_button_down);
  ref(&graphics::PlatformAPI::is_mouse_button_released);
  ref(&graphics::PlatformAPI::is_mouse_button_up);
  ref(&graphics::PlatformAPI::get_mouse_wheel_move);
  ref(&graphics::PlatformAPI::get_mouse_position);
  ref(&graphics::PlatformAPI::get_screen_to_world_2d);
  ref(&graphics::PlatformAPI::get_world_to_screen_2d);
  ref(&graphics::PlatformAPI::begin_mode_2d);
  ref(&graphics::PlatformAPI::end_mode_2d);
  ref(&graphics::PlatformAPI::request_quit);
  ref(&graphics::PlatformAPI::run);
  ref(static_cast<void (*)(int)>(&graphics::PlatformAPI::set_trace_log_level));
  ref(static_cast<void (*)(graphics::TraceLogLevel)>(
      &graphics::PlatformAPI::set_trace_log_level));
  ref(static_cast<void (*)(graphics::PlatformAPI::color_type)>(
      &graphics::PlatformAPI::clear_background));
#endif
#ifdef AFTER_HOURS_USE_RAYLIB
  ref(&graphics::raylib_backend::ensure_registered);
  ref(&graphics::PlatformAPI::quit_flag);
#endif
#ifdef AFTER_HOURS_SOKOL
  ref(&graphics::metal_backend::ensure_registered);
  ref(&graphics::metal_backend::metal_init);
  ref(&graphics::metal_backend::metal_shutdown);
  ref(&graphics::PlatformAPI::get_mouse_delta);
  ref(&graphics::PlatformAPI::get_mouse_wheel_move_v);
  ref(&graphics::PlatformAPI::get_mouse_wheel_precise);
  ref(&graphics::PlatformAPI::run_headless);
  ref(&graphics::metal_detail::ensure_sokol_gl_and_fonts);
  ref(&graphics::metal_detail::to_sg_factor);
  ref(&graphics::metal_detail::to_sg_equation);
  ref(&graphics::metal_detail::separate_pipelines);
  ref(&graphics::metal_detail::separate_key);
  ref(&graphics::metal_detail::input_begin_frame);
  ref(&graphics::metal_detail::sokol_init_cb);
  ref(&graphics::metal_detail::sokol_frame_cb);
  ref(&graphics::metal_detail::sokol_cleanup_cb);
  ref(&graphics::metal_detail::sokol_event_cb);
#endif
}

} // namespace

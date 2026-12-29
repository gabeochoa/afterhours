#define AFTER_HOURS_USE_NONE 1

#include <afterhours/src/plugins/clipboard.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/font_helper.h>
#include <afterhours/src/plugins/camera.h>
#include <afterhours/src/plugins/input_system.h>
#include <afterhours/src/plugins/models.h>
#include <afterhours/src/plugins/texture_manager.h>
#include <afterhours/src/plugins/window_manager.h>

#include <cstdio>
#include <string>

static int checks_run = 0;
static int checks_passed = 0;
static std::string captured;

static void check(bool cond, const char *what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

static void capture_sink(const char *level, const char *message) {
  captured += level;
  captured += " ";
  captured += message;
  captured += "\n";
}

static int count_containing(const std::string &needle) {
  int n = 0;
  size_t pos = 0;
  while ((pos = captured.find(needle, pos)) != std::string::npos) {
    ++n;
    pos += needle.size();
  }
  return n;
}

template <typename F> static void check_once(F &&fn, const char *name) {
  const int before = count_containing(name);
  fn();
  fn();
  check(count_containing(name) == before + 1,
        (std::string("logs @notimplemented once: ") + name).c_str());
  check(count_containing("@notimplemented") >= 1, "message is tagged");
}

int main() {
  const auto previous = log_sink_fn;
  log_sink_fn = capture_sink;

  check_once([] { afterhours::clipboard::set_text("x"); },
             "clipboard::set_text");
  check_once([] { (void)afterhours::clipboard::get_text(); },
             "clipboard::get_text");
  check_once([] { (void)afterhours::clipboard::has_text(); },
             "clipboard::has_text");
  check(afterhours::clipboard::get_text().empty(),
        "clipboard stub still returns empty");

  check_once(
      [] {
        afterhours::graphics::ShaderType s{};
        afterhours::begin_shader_mode(s);
      },
      "begin_shader_mode");
  check_once([] { afterhours::end_shader_mode(); }, "end_shader_mode");
  check_once(
      [] {
        const Vector2Type pts[4]{};
        afterhours::draw_quad(pts, afterhours::Color{});
      },
      "draw_quad");
  check_once([] { afterhours::set_mouse_cursor(0); }, "set_mouse_cursor");
  check_once([] { afterhours::draw_fps(0, 0); }, "draw_fps");
  check_once(
      [] {
        afterhours::graphics::RenderTextureType rt{};
        (void)afterhours::capture_render_texture_rgba(rt);
      },
      "capture_render_texture_rgba");
  check_once(
      [] {
        afterhours::graphics::RenderTextureType rt{};
        (void)afterhours::capture_render_texture_png(rt);
      },
      "capture_render_texture_png");

  check_once([] { (void)afterhours::load_font_from_file("x.ttf"); },
             "load_font_from_file");
  check_once(
      [] {
        (void)afterhours::load_font_from_memory(nullptr, 0, "x");
      },
      "load_font_from_memory");
  check_once(
      [] { (void)afterhours::load_font_for_string("x", "y"); },
      "load_font_for_string");

  check_once([] { (void)afterhours::load_model("x.glb"); }, "load_model");
  check_once(
      [] {
        afterhours::draw_model(afterhours::ModelType{},
                               Vector3Type{}, 0.f,
                               Vector3Type{});
      },
      "draw_model");
  check_once([] { (void)afterhours::load_lit_shader(); }, "load_lit_shader");
  check_once([] { (void)afterhours::load_instancing_shader(); },
             "load_instancing_shader");

  check_once(
      [] {
        afterhours::texture_manager::draw_texture_pro(
            afterhours::texture_manager::Texture{},
            afterhours::texture_manager::Rectangle{},
            afterhours::texture_manager::Rectangle{},
            Vector2Type{}, 0.f,
            afterhours::texture_manager::Color{});
      },
      "texture_manager::draw_texture_pro");

  // The camera keeps real state on the none backend now; only bracketing a
  // draw has nothing to do here.
  {
    afterhours::camera::HasCamera cam;
    cam.set_position(1.f, 2.f);
    cam.set_offset(3.f, 4.f);
    cam.set_zoom(2.f);
    cam.set_rotation(15.f);
    check(cam.camera.target.x == 1.f && cam.camera.target.y == 2.f &&
              cam.camera.offset.x == 3.f && cam.camera.zoom == 2.f &&
              cam.camera.rotation == 15.f,
          "camera state survives on the none backend");
  }
  check_once(
      [] {
        const afterhours::camera::BeginCameraMode begin;
        begin.once(0.f);
      },
      "camera::BeginCameraMode");
  check(afterhours::camera::View2D{}.world_to_screen({0.f, 0.f}).x == 0.f,
        "camera maths works with nothing to draw with");
  check_once([] { afterhours::camera::begin(afterhours::camera::View2D{}); },
             "camera::begin");

  check_once([] { afterhours::window_manager::set_window_size(800, 600); },
             "window_manager::set_window_size");

  check_once([] { (void)afterhours::input::is_key_pressed_repeat(65); },
             "is_key_pressed_repeat");
  check(!afterhours::input::is_key_pressed_repeat(65),
        "input stub still returns false");

  log_sink_fn = previous;
  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

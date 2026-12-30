#include <afterhours/src/graphics.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/backends/sokol/font_helper.h>

#include "ui_test_harness.h"

#include <bitset>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>
#include <cmath>

namespace g = afterhours::graphics;
using afterhours::Color;
// The developer.h fallback types live in the global namespace.
using ::RectangleType;
using ::TextureType;
using ::Vector2Type;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const char *what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what);
  }
}

static bool has_op(const char *op) {
  for (const auto &c : afterhours::capture::calls())
    if (c.op == op)
      return true;
  return false;
}

int main() {
  printf("=== sokol capture tests ===\n\n");

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 800;
  cfg.height = 600;
  cfg.title = "capture test";
  if (!g::init(cfg)) {
    // No GPU (CI container, remote session). Skip rather than fail: a red
    // suite for "this machine has no Metal device" teaches nothing.
    printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }

  afterhours::capture::enable();

  // Direct draws, one of each primitive the backend records.
  {
    afterhours::capture::clear();
    g::begin_drawing();
    afterhours::draw_rectangle(RectangleType{10, 10, 50, 40},
                               Color{255, 0, 0, 255});
    afterhours::draw_rectangle_outline(RectangleType{10, 10, 50, 40},
                                       Color{0, 255, 0, 255});
    afterhours::draw_rectangle_rounded(RectangleType{10, 10, 50, 40}, 0.5f, 8,
                                       Color{0, 0, 255, 255},
                                       std::bitset<4>().set());
    afterhours::draw_rectangle_rounded_lines(RectangleType{10, 10, 50, 40}, 0.5f, 8,
                                             Color{255, 255, 0, 255},
                                             std::bitset<4>().set());
    afterhours::draw_line_ex(Vector2Type{0, 0}, Vector2Type{100, 100}, 2.0f,
                             Color{0, 255, 255, 255});
    afterhours::draw_circle_v(Vector2Type{50, 50}, 10, Color{255, 0, 255, 255});
    afterhours::draw_triangle(Vector2Type{0, 0}, Vector2Type{10, 0},
                              Vector2Type{0, 10}, Color{128, 128, 128, 255});
    const Vector2Type quad[4] = {{0, 0}, {10, 0}, {10, 10}, {0, 10}};
    afterhours::draw_quad(quad, Color{64, 64, 64, 255});
    TextureType tex{};
    afterhours::draw_texture_quad(tex, quad, Color{255, 255, 255, 255});
    g::end_drawing();
    check(has_op("rectangle"), "rectangle recorded");
    check(has_op("rectangle_outline"), "rectangle_outline recorded");
    check(has_op("rectangle_rounded"), "rectangle_rounded recorded");
    check(has_op("rectangle_rounded_lines"), "rectangle_rounded_lines recorded");
    check(has_op("line"), "line recorded");
    check(has_op("circle"), "circle recorded");
    check(has_op("triangle"), "triangle recorded");
    check(has_op("quad"), "quad recorded");
    check(has_op("texture_quad"), "texture_quad recorded");
  }

  {
    afterhours::capture::clear();
    g::begin_drawing();
    afterhours::draw_rectangle_outline(RectangleType{10, 10, 50, 40},
                                       Color{0, 255, 0, 255});
    g::end_drawing();
    int outlines = 0, rectangles = 0;
    for (const auto &c : afterhours::capture::calls()) {
      if (c.op == "rectangle_outline")
        outlines++;
      if (c.op == "rectangle")
        rectangles++;
    }
    check(outlines == 1, "outline recorded exactly once");
    check(rectangles == 0, "outline edges are not recorded as rectangles");
  }

  {
    afterhours::capture::clear();
    g::begin_drawing();
    afterhours::Font no_font{};
    afterhours::draw_text_ex(no_font, "nofont", Vector2Type{10, 10}, 16, 0,
                             Color{255, 255, 255, 255});
    afterhours::draw_text("alsonofont", 10, 30, 16,
                          Color{255, 255, 255, 255});
    g::end_drawing();
    bool saw_ex = false, saw_plain = false;
    for (const auto &c : afterhours::capture::calls()) {
      if (c.op == "text" && c.text == "nofont")
        saw_ex = true;
      if (c.op == "text" && c.text == "alsonofont")
        saw_plain = true;
    }
    check(saw_ex, "draw_text_ex recorded without a font");
    check(saw_plain, "draw_text recorded without a font");
  }

  {
    afterhours::capture::clear();
    g::begin_frame();
    g::begin_drawing();
    afterhours::draw_rectangle(RectangleType{1, 2, 3, 4},
                               Color{255, 0, 0, 255});
    g::end_drawing();
    g::begin_frame();
    check(has_op("rectangle"),
          "world draw survives the frame boundary until first redraw");
    g::begin_drawing();
    afterhours::draw_circle_v(Vector2Type{50, 50}, 10,
                              Color{255, 0, 255, 255});
    g::end_drawing();
    check(has_op("circle") && !has_op("rectangle"),
          "first draw of the new frame flushes the old frame");
  }

  // Text goes through the font path: load a face so the backend has a font
  // context, then draw through both text entry points.
  {
    const auto path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                      "AtkinsonHyperlegible-Regular.ttf";
    const afterhours::Font font = afterhours::load_font_from_file(path.c_str());
    check(font.id != FONS_INVALID, "fixture font loads");
    afterhours::capture::clear();
    g::begin_drawing();
    afterhours::draw_text_ex(font, "hello", Vector2Type{10, 10}, 16, 0,
                             Color{255, 255, 255, 255});
    afterhours::draw_text("world", 10, 30, 16, Color{255, 255, 255, 255});
    g::end_drawing();
    bool saw_hello = false, saw_world = false;
    for (const auto &c : afterhours::capture::calls()) {
      if (c.op == "text" && c.text == "hello")
        saw_hello = true;
      if (c.op == "text" && c.text == "world")
        saw_world = true;
    }
    check(saw_hello, "text records draw_text_ex content");
    check(saw_world, "text records draw_text content");
  }

  // File and memory PNGs carry the same straight alpha. The file path
  // used to declare the pixels premultiplied, so ImageIO brightened
  // translucent texels on the way out.
  {
    std::vector<unsigned char> rgba;
    for (int i = 0; i < 16; i++) { rgba.insert(rgba.end(), {200, 100, 50, 128}); }
    TextureType tex = afterhours::load_texture_from_rgba(rgba.data(), 4, 4);
    g::RenderTextureType rt{};
    rt.color_img_id = tex.img_id;
    rt.width = 4;
    rt.height = 4;
    const auto path = std::filesystem::temp_directory_path() / "ah_sokol_capture_alpha.png";
    check(afterhours::capture_render_texture(rt, path), "capture writes a PNG file");
    int w = 0, h = 0, comp = 0;
    unsigned char *from_file = stbi_load(path.c_str(), &w, &h, &comp, 4);
    auto png = afterhours::capture_render_texture_png(rt);
    int w2 = 0, h2 = 0, comp2 = 0;
    unsigned char *from_memory = png ? stbi_load_from_memory(
        png->bytes.data(), static_cast<int>(png->bytes.size()), &w2, &h2, &comp2, 4) : nullptr;
    check(from_file && from_memory, "both PNGs decode");
    if (from_file && from_memory) {
      printf("  png file rgba(%d,%d,%d,%d) memory rgba(%d,%d,%d,%d)\n",
             from_file[0], from_file[1], from_file[2], from_file[3],
             from_memory[0], from_memory[1], from_memory[2], from_memory[3]);
      check(std::abs(from_file[0] - 200) <= 2 && std::abs(from_file[3] - 128) <= 2,
            "file PNG keeps straight alpha");
      check(std::abs(from_file[0] - from_memory[0]) <= 2,
            "file and memory PNGs agree");
    }
    stbi_image_free(from_file);
    stbi_image_free(from_memory);
    std::filesystem::remove(path);
    afterhours::unload_texture(tex);
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}

#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/backends/sokol/font_helper.h>

#include "ui_test_harness.h"

#include <bitset>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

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

  // The public call a game makes. It used to reference an undefined
  // metal_take_screenshot, so this binary did not link at all.
  {
    const auto path = std::filesystem::temp_directory_path() /
                      "afterhours-sokol-take-screenshot.png";
    std::filesystem::remove(path);
    const auto font_path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                           "AtkinsonHyperlegible-Regular.ttf";
    const afterhours::Font font =
        afterhours::load_font_from_file(font_path.c_str());
    g::begin_drawing();
    g::clear_background(Color{24, 28, 38, 255});
    afterhours::draw_rectangle_rounded(RectangleType{120, 110, 560, 380},
                                       0.08f, 12, Color{238, 240, 244, 255},
                                       std::bitset<4>().set());
    afterhours::draw_rectangle(RectangleType{120, 110, 560, 84},
                               Color{28, 110, 104, 255});
    afterhours::draw_circle_v(Vector2Type{210, 340}, 58,
                              Color{232, 122, 63, 255});
    afterhours::draw_rectangle_rounded(RectangleType{310, 282, 300, 116},
                                       0.18f, 12, Color{52, 84, 150, 255},
                                       std::bitset<4>().set());
    afterhours::draw_text_ex(font, "take_screenshot", Vector2Type{156, 138},
                             34, 0, Color{255, 255, 255, 255});
    afterhours::draw_text_ex(font, "headless sokol canvas",
                             Vector2Type{156, 224}, 24, 0,
                             Color{40, 46, 60, 255});
    g::end_drawing();

    g::take_screenshot(path.string().c_str());
    check(std::filesystem::exists(path), "take_screenshot writes a file");
    const auto image = afterhours::load_image(path);
    check(image.has_value(), "and it is a PNG that decodes");
    if (image) {
      check(image->width == 800 && image->height == 600,
            "at the canvas size");
      const auto near = [](Color a, Color b) {
        const auto close = [](int x, int y) { return std::abs(x - y) <= 3; };
        return close(a.r, b.r) && close(a.g, b.g) && close(a.b, b.b);
      };
      check(near(image->pixel(20, 20), Color{24, 28, 38, 255}),
            "with the cleared background");
      check(near(image->pixel(210, 340), Color{232, 122, 63, 255}),
            "the circle where it was drawn, not flipped");
      check(near(image->pixel(460, 340), Color{52, 84, 150, 255}),
            "and the card beside it");
      check(near(image->pixel(640, 150), Color{28, 110, 104, 255}),
            "under the header band");
    }
  }

  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  printf("All checks passed!\n");
  return 0;
}

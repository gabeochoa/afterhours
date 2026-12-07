// CPU image operations: pixel ops, flips, color ops, crop/resize,
// generators, format conversions, and the texture bridges. Pure CPU
// checks run anywhere; text-into-image and bridges need the GPU init.

#include <cstdio>
#include <filesystem>

#include "../src/graphics.h"
#include "../src/image.h"
#include "../src/plugins/files.h"

using namespace afterhours;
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

static bool is(const Image &img, int x, int y, int r, int g, int b) {
  auto p = try_pixel(img, x, y);
  return p && p->r == r && p->g == g && p->b == b;
}

static bool is(const Image &img, int x, int y, Color c) {
  auto p = try_pixel(img, x, y);
  return p && p->r == c.r && p->g == c.g && p->b == c.b && p->a == c.a;
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("cpu_image_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  cfg.title = "cpu image test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  auto img = make_image(10, 10, Color{0, 0, 0, 255});
  check(img.has_value(), "make_image creates");
  draw_pixel(*img, 3, 4, Color{255, 0, 0, 255});
  check(is(*img, 3, 4, 255, 0, 0), "draw_pixel lands");
  draw_pixel(*img, -1, 99, Color{255, 255, 255, 255});
  check(is(*img, 0, 0, 0, 0, 0), "out-of-bounds draw_pixel clips");

  draw_circle(*img, 5, 5, 2, Color{0, 255, 0, 255});
  check(is(*img, 5, 5, 0, 255, 0), "circle centre filled");
  draw_circle_lines(*img, 5, 5, 4, Color{0, 0, 255, 255});
  check(is(*img, 9, 5, 0, 0, 255), "circle rim painted");

  draw_rectangle_lines(*img, RectangleType{1, 1, 8, 8}, 1, Color{255, 255, 0, 255});
  check(is(*img, 1, 1, 255, 255, 0), "rect outline corner painted");
  check(is(*img, 5, 5, 0, 255, 0), "rect outline leaves interior");

  draw_line_ex(*img, Vector2Type{0, 9}, Vector2Type{9, 9}, 1,
               Color{255, 255, 255, 255});
  check(is(*img, 5, 9, 255, 255, 255), "line paints its row");

  flip_vertical(*img);
  check(is(*img, 5, 0, 255, 255, 255), "flip_vertical moves bottom row up");
  flip_horizontal(*img);
  check(is(*img, 4, 0, 255, 255, 255), "flip_horizontal mirrors");

  color_replace(*img, Color{0, 255, 0, 255}, Color{0, 255, 255, 255});
  check(is(*img, 5, 4, 0, 255, 255), "color_replace swaps exact matches");
  color_invert(*img);
  check(is(*img, 5, 4, 255, 0, 0), "color_invert flips rgb");
  color_grayscale(*img);
  auto gp = try_pixel(*img, 5, 4);
  check(gp && gp->r == gp->g && gp->g == gp->b, "grayscale equalizes channels");
  color_brightness(*img, 10);
  auto bp = try_pixel(*img, 5, 4);
  check(bp && gp && bp->r == gp->r + 10, "brightness shifts channels");

  check(crop(*img, RectangleType{2, 2, 4, 3}), "crop succeeds");
  check(img->width == 4 && img->height == 3, "crop dims applied");
  check(!crop(*img, RectangleType{90, 90, 4, 4}), "outside crop rejected");

  auto sub = from_image(*img, RectangleType{1, 1, 2, 2});
  check(sub && sub->width == 2, "from_image extracts subimage");

  check(resize_nn(*img, 8, 6), "resize_nn succeeds");
  check(img->width == 8 && img->height == 6, "resize_nn dims applied");
  check(resize(*img, 4, 3), "bilinear resize succeeds");
  check(img->width == 4, "bilinear dims applied");

  auto checked = gen_image_checked(8, 8, 2, 2, Color{255, 0, 0, 255},
                                   Color{0, 0, 255, 255});
  check(checked && is(*checked, 0, 0, 255, 0, 0) && is(*checked, 6, 0, 0, 0, 255),
        "checked pattern alternates");
  auto radial = gen_image_gradient_radial(32, 32, 1.f, Color{255, 255, 255, 255},
                                          Color{0, 0, 0, 255});
  auto centre = radial ? try_pixel(*radial, 16, 16) : std::nullopt;
  auto corner = radial ? try_pixel(*radial, 0, 0) : std::nullopt;
  check(centre && corner && centre->r > corner->r,
        "radial gradient brightens centre");
  auto noise1 = gen_image_value_noise(16, 16, 0, 0, 1.f);
  auto noise2 = gen_image_value_noise(16, 16, 0, 0, 1.f);
  check(noise1 && noise2 && noise1->rgba == noise2->rgba,
        "value noise is deterministic");

  auto gray = convert_format(*checked, PixelFormat::Grayscale);
  check(gray && gray->bytes.size() == 64, "grayscale packs 1 byte/px");
  auto back = gray ? image_from_formatted(*gray) : std::nullopt;
  auto rp = back ? try_pixel(*back, 0, 0) : std::nullopt;
  check(rp && rp->r == 76 && rp->g == 76, "grayscale round-trips luma");
  auto rgb = convert_format(*checked, PixelFormat::RGB8);
  check(rgb && rgb->bytes.size() == 8 * 8 * 3, "rgb8 packs 3 bytes/px");

  // Texture bridges round-trip through the GPU.
  auto tex = texture_from_image(*checked);
  check(tex.valid(), "texture_from_image uploads");
  auto round = image_from_texture(tex.handle);
  check(round && is(*round, 0, 0, 255, 0, 0), "image_from_texture reads back");

  // Text into image via scratch render target.
  auto canvas = make_image(120, 40, Color{0, 0, 0, 255});
  const auto font_path = std::filesystem::path("tests/fixtures") /
                         "AtkinsonHyperlegible-Regular.ttf";
  Font font = load_font_from_file(font_path.string().c_str());
  const bool drew = canvas && draw_text_ex(*canvas, font, "Hi",
                                           Vector2Type{4, 4}, 24.f, 1.f,
                                           Color{255, 255, 255, 255});
  check(drew, "draw_text_ex into image succeeds");
  int lit = 0;
  if (canvas)
    for (int y = 0; y < canvas->height; y++)
      for (int x = 0; x < canvas->width; x++)
        if (auto p = try_pixel(*canvas, x, y); p && p->r > 127)
          lit++;
  check(lit > 10, "text rasterized pixels into the image");

  g::begin_drawing();
  draw_rectangle(RectangleType{0, 0, 64, 64}, Color{0, 0, 255, 255});
  g::end_drawing();
  auto screen = image_from_screen();
  check(screen.has_value(), "image_from_screen captures the frame");

  auto solid = gen_image_color(4, 3, Color{10, 20, 30, 40});
  check(solid.has_value(), "gen_image_color builds");
  check(solid && is(*solid, 3, 2, Color{10, 20, 30, 40}),
        "gen_image_color fills every pixel");

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

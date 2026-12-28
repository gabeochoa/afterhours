// Colour-vision simulation and contrast over a real frame, headless.
// The same checks run on raylib (resources/shaders/accessibility.fs) and
// sokol (the Metal colour-matrix pipeline); expected pixels come from the
// published Machado et al. (2009) severity-1.0 matrices in linear sRGB,
// computed outside this code, so a transposed row or a skipped decode
// fails here rather than agreeing with itself.
//
// PUZ_SHOT_DIR=<dir> also writes the raylib contact sheet: the same board
// before the pass and under every mode, composed from the transformed
// render textures themselves.

#define FMT_HEADER_ONLY
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/accessibility_post.h>
#include <afterhours/src/plugins/files.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

using namespace afterhours;
namespace acc = afterhours::accessibility;

static int checks = 0;
static int failures = 0;
static void check(bool ok, const std::string &what) {
  checks++;
  if (!ok) {
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
    failures++;
  }
}

static constexpr int W = 360, H = 260;
static const Color TILE_RED{220, 40, 40, 255};
static const Color TILE_GREEN{40, 190, 70, 255};
static const Color TILE_BLUE{40, 90, 220, 255};
static const Color TILE_YELLOW{240, 200, 40, 255};
static const Color TILE_GREY{128, 128, 128, 255};
static const Color TILE_DIM{70, 80, 95, 255};
static const Color TILE_PALE{180, 190, 200, 255};

static void draw_board() {
  graphics::clear_background(Color{28, 32, 42, 255});
  const Font font = get_default_font();
  draw_text_ex(font, "Puzzle board", Vector2Type{20.f, 14.f}, 26.f, 1.f,
               Color{238, 240, 245, 255});
  const std::array<Color, 4> tiles = {TILE_RED, TILE_GREEN, TILE_BLUE, TILE_YELLOW};
  const std::array<const char *, 4> keys = {"R", "G", "B", "Y"};
  for (int i = 0; i < 4; i++) {
    const float x = 20.f + static_cast<float>(i) * 84.f;
    draw_rectangle_rounded_px(RectangleType{x, 56.f, 72.f, 72.f}, 10.f,
                              tiles[static_cast<size_t>(i)]);
    draw_text_centered(font, keys[static_cast<size_t>(i)], x + 36.f, 78.f,
                       30.f, Color{255, 255, 255, 255});
  }
  draw_rectangle(RectangleType{20.f, 146.f, 72.f, 40.f}, TILE_GREY);
  draw_rectangle(RectangleType{104.f, 146.f, 72.f, 40.f}, TILE_DIM);
  draw_rectangle(RectangleType{188.f, 146.f, 72.f, 40.f}, TILE_PALE);
  draw_rectangle(RectangleType{272.f, 146.f, 72.f, 40.f},
                 Color{150, 70, 180, 255});
  draw_text_ex(font, "Red key opens the green door",
               Vector2Type{20.f, 202.f}, 19.f, 1.f,
               Color{220, 225, 235, 255});
  draw_rectangle(RectangleType{20.f, 232.f, 150.f, 12.f}, TILE_GREEN);
  draw_rectangle(RectangleType{170.f, 232.f, 80.f, 12.f}, TILE_RED);
}

static graphics::RenderTextureType board_frame(int w = W, int h = H) {
  auto rt = load_render_texture(w, h);
  begin_texture_mode(rt);
  draw_board();
  end_texture_mode();
  return rt;
}

static std::array<int, 3> pixel(const RGBACapture &c, int x, int y) {
  const size_t o =
      (static_cast<size_t>(y) * static_cast<size_t>(c.width) +
       static_cast<size_t>(x)) *
      4;
  return {c.pixels[o], c.pixels[o + 1], c.pixels[o + 2]};
}

static bool near_pixel(std::array<int, 3> got, Color want, int tolerance = 3) {
  return std::abs(got[0] - want.r) <= tolerance &&
         std::abs(got[1] - want.g) <= tolerance &&
         std::abs(got[2] - want.b) <= tolerance;
}

static void describe(const char *what, std::array<int, 3> got) {
  std::printf("    %-28s %3d %3d %3d\n", what, got[0], got[1], got[2]);
}

struct ModeCase {
  const char *name;
  acc::Settings settings;
  Color red;
  Color green;
  Color blue;
  Color yellow;
};

int main() {
  if (std::filesystem::exists("../resources/shaders/accessibility.fs"))
    std::filesystem::current_path("..");
  check(std::filesystem::exists("resources/shaders/accessibility.fs"),
        "shipped accessibility.fs exists");

  // CPU mirror against values worked out from the published matrices.
  check(near_pixel({acc::transform_color(TILE_RED, {acc::Vision::Deuteranopia, 1.f}).r,
                    acc::transform_color(TILE_RED, {acc::Vision::Deuteranopia, 1.f}).g,
                    acc::transform_color(TILE_RED, {acc::Vision::Deuteranopia, 1.f}).b},
                   Color{143, 128, 30, 255}, 2),
        "transform_color deutan red");
  check(acc::transform_color(TILE_GREY, {acc::Vision::Tritanopia, 1.f}).r == 128,
        "a neutral grey stays neutral");
  check(acc::transform_color(TILE_DIM, acc::Settings::high_contrast()).r == 36,
        "high contrast pushes a dim red channel down");
  check(acc::transform_color(TILE_RED, {}).r == TILE_RED.r &&
            acc::transform_color(TILE_RED, {}).g == TILE_RED.g,
        "default settings are the identity");
  // Red and green are far apart typically and close under deuteranopia,
  // which is the whole point of checking a board this way.
  const auto distance = [](Color a, Color b) {
    const int r = a.r - b.r, g = a.g - b.g, bl = a.b - b.b;
    return std::sqrt(static_cast<double>(r * r + g * g + bl * bl));
  };
  check(distance(acc::transform_color(TILE_RED, {acc::Vision::Deuteranopia, 1.f}),
                 acc::transform_color(TILE_GREEN, {acc::Vision::Deuteranopia, 1.f})) <
            distance(TILE_RED, TILE_GREEN) / 3.0,
        "red and green converge under deuteranopia");

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 640;
  config.height = 480;
  config.title = "accessibility post test";
  files::init("accessibility_post_test");
  if (!graphics::init(config)) {
    std::printf("SKIP: headless init failed\n");
    return failures ? 1 : 0;
  }
  files::init("accessibility_post_test");

  {
    acc::PostProcess post;
    auto frame = board_frame();
    auto before = capture_render_texture_rgba(frame);
    check(before.has_value(), "capture the board");
    check(post.apply(frame), "off apply succeeds");
    check(!post.has_resources(), "off allocates no scratch target");
    auto after = capture_render_texture_rgba(frame);
    check(before && after && before->pixels == after->pixels,
          "off leaves every pixel alone");
    unload_render_texture(frame);
  }

  const std::array<ModeCase, 4> modes = {{
      {"protanopia",
       {acc::Vision::Protanopia, 1.f},
       {100, 89, 37, 255},
       {193, 172, 56, 255},
       {0, 109, 224, 255},
       {223, 197, 0, 255}},
      {"deuteranopia",
       {acc::Vision::Deuteranopia, 1.f},
       {143, 128, 30, 255},
       {177, 161, 80, 255},
       {0, 93, 218, 255},
       {233, 208, 53, 255}},
      {"tritanopia",
       {acc::Vision::Tritanopia, 1.f},
       {243, 0, 43, 255},
       {0, 185, 165, 255},
       {0, 123, 146, 255},
       {255, 183, 172, 255}},
      {"high contrast",
       acc::Settings::high_contrast(),
       {255, 0, 0, 255},
       {0, 228, 36, 255},
       {0, 68, 255, 255},
       {255, 243, 0, 255}},
  }};

  acc::PostProcess post;
  for (const ModeCase &mode : modes) {
    auto frame = board_frame();
    post.settings = mode.settings;
    check(post.apply(frame), std::string(mode.name) + " applies");
    auto shot = capture_render_texture_rgba(frame);
    check(shot.has_value(), std::string(mode.name) + " captures");
    if (shot) {
      std::printf("  %s\n", mode.name);
      describe("red tile", pixel(*shot, 30, 66));
      describe("green tile", pixel(*shot, 114, 66));
      describe("blue tile", pixel(*shot, 198, 66));
      describe("yellow tile", pixel(*shot, 282, 66));
      describe("grey", pixel(*shot, 50, 165));
      check(near_pixel(pixel(*shot, 30, 66), mode.red),
            std::string(mode.name) + " red matches the published matrix");
      check(near_pixel(pixel(*shot, 114, 66), mode.green),
            std::string(mode.name) + " green matches");
      check(near_pixel(pixel(*shot, 198, 66), mode.blue),
            std::string(mode.name) + " blue matches");
      check(near_pixel(pixel(*shot, 282, 66), mode.yellow),
            std::string(mode.name) + " yellow matches");
      check(near_pixel(pixel(*shot, 50, 165), TILE_GREY),
            std::string(mode.name) + " keeps neutral grey neutral");
      // Asymmetric corners: a flipped blit would put the health bar on top
      // of the title and fail the tile checks too, but this says it plainly.
      check(!near_pixel(pixel(*shot, 30, 66), acc::transform_color(TILE_GREEN, mode.settings), 8) ||
                mode.settings.vision == acc::Vision::Deuteranopia,
            std::string(mode.name) + " isn't mirrored");
      check(near_pixel(pixel(*shot, 50, 165),
                       acc::transform_color(TILE_GREY, mode.settings)),
            std::string(mode.name) + " shader agrees with transform_color");
    }
    unload_render_texture(frame);
  }
  check(post.has_resources(), "an enabled pass owns its scratch target");

  // Dim and pale patches move apart only under contrast, and a simulation
  // plus contrast composes in that order.
  {
    auto frame = board_frame();
    post.settings = acc::Settings::high_contrast();
    check(post.apply(frame), "high contrast applies again");
    auto shot = capture_render_texture_rgba(frame);
    check(shot && near_pixel(pixel(*shot, 130, 165), Color{36, 52, 76, 255}),
          "dim patch darkens to the contrast value");
    check(shot && near_pixel(pixel(*shot, 214, 165), Color{212, 228, 243, 255}),
          "pale patch brightens to the contrast value");
    unload_render_texture(frame);

    auto both = board_frame();
    post.settings = {acc::Vision::Deuteranopia, 1.6f};
    check(post.apply(both), "deuteranopia plus contrast applies");
    auto both_shot = capture_render_texture_rgba(both);
    check(both_shot &&
              near_pixel(pixel(*both_shot, 30, 66),
                         acc::transform_color(TILE_RED, post.settings)),
          "simulation and contrast compose");
    unload_render_texture(both);
  }

  // A smaller frame after a larger one resizes the scratch instead of
  // sampling a corner of it.
  {
    auto small = board_frame(180, 130);
    post.settings = {acc::Vision::Tritanopia, 1.f};
    check(post.apply(small), "a resized frame applies");
    auto shot = capture_render_texture_rgba(small);
    check(shot && shot->width == 180 &&
              near_pixel(pixel(*shot, 30, 66), Color{243, 0, 43, 255}),
          "resized frame still maps the red tile in place");
    unload_render_texture(small);
  }

#ifdef AFTER_HOURS_USE_RAYLIB
  if (const char *dir = std::getenv("PUZ_SHOT_DIR")) {
    std::filesystem::create_directories(dir);
    const std::array<std::pair<const char *, acc::Settings>, 5> panels = {{
        {"Before: typical vision", {}},
        {"Protanopia", {acc::Vision::Protanopia, 1.f}},
        {"Deuteranopia", {acc::Vision::Deuteranopia, 1.f}},
        {"Tritanopia", {acc::Vision::Tritanopia, 1.f}},
        {"High contrast", acc::Settings::high_contrast()},
    }};
    std::array<graphics::RenderTextureType, 5> frames{};
    for (size_t i = 0; i < panels.size(); i++) {
      frames[i] = board_frame();
      post.settings = panels[i].second;
      check(post.apply(frames[i]), "contact sheet panel applies");
    }
    const int sheet_w = 3 * W + 48, sheet_h = 2 * (H + 38) + 24;
    auto sheet = load_render_texture(sheet_w, sheet_h);
    begin_texture_mode(sheet);
    graphics::clear_background(Color{16, 18, 24, 255});
    const Font font = get_default_font();
    for (size_t i = 0; i < panels.size(); i++) {
      const float x = 12.f + static_cast<float>(i % 3) * (W + 12.f);
      const float y = 12.f + static_cast<float>(i / 3) * (H + 38.f);
      draw_text_ex(font, panels[i].first, Vector2Type{x, y}, 24.f, 1.f,
                   Color{240, 242, 248, 255});
      draw_texture_pro(frames[i].texture,
                       RectangleType{0.f, 0.f, static_cast<float>(W),
                                     -static_cast<float>(H)},
                       RectangleType{x, y + 36.f, static_cast<float>(W),
                                     static_cast<float>(H)},
                       Vector2Type{0.f, 0.f}, 0.f, Color{255, 255, 255, 255});
    }
    draw_text_ex(font, "Machado et al. (2009), severity 1.0,",
                 Vector2Type{12.f + 2 * (W + 12.f), 12.f + H + 70.f}, 21.f,
                 1.f, Color{190, 198, 212, 255});
    draw_text_ex(font, "in linear sRGB. Off costs nothing.",
                 Vector2Type{12.f + 2 * (W + 12.f), 12.f + H + 100.f}, 21.f,
                 1.f, Color{190, 198, 212, 255});
    end_texture_mode();
    auto shot = capture_render_texture_rgba(sheet);
    check(shot.has_value(), "contact sheet captures");
    if (shot) {
      raylib::Image img{const_cast<uint8_t *>(shot->pixels.data()), shot->width,
                        shot->height, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      const auto path =
          (std::filesystem::path(dir) / "puzzle-accessibility.png").string();
      check(raylib::ExportImage(img, path.c_str()), "contact sheet written");
      img.data = nullptr;
    }
    unload_render_texture(sheet);
    for (auto &frame : frames)
      unload_render_texture(frame);
  }
#endif

  graphics::shutdown();
  std::printf("accessibility_post_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}

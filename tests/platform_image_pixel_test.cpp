#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

using namespace afterhours;

// image.h must not bring MacTypes.h with it: its global Size broke WM
// screens that spell ui::Size unqualified. Defining our own here fails to
// compile the moment that include comes back.
struct Size {
  float width = 0.f;
  float height = 0.f;
};

namespace {
int run = 0;
int passed = 0;
void check(bool ok, const char *what) {
  ++run;
  if (ok)
    ++passed;
  else
    std::fprintf(stderr, "  FAIL: %s\n", what);
}

std::vector<std::uint8_t> read(const std::string &name) {
  std::ifstream file(std::filesystem::path(AFTERHOURS_TEST_FIXTURES) / name,
                     std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
}

bool near(Color got, Color want, int tolerance = 24) {
  return std::abs(got.r - want.r) <= tolerance &&
         std::abs(got.g - want.g) <= tolerance &&
         std::abs(got.b - want.b) <= tolerance && got.a > 240;
}
} // namespace

int main() {
#ifndef __APPLE__
  std::printf("SKIP: platform image decode is macOS first\n");
  return 0;
#else
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 760;
  config.height = 360;
  if (!graphics::init(config))
    return 1;

  const std::vector<std::string> names = {"quadrants.webp", "quadrants.avif",
                                          "quadrants.ico"};
  std::vector<Image> images;
  for (const auto &name : names) {
    const auto bytes = read(name);
    check(!bytes.empty(), "fixture exists");
    const auto size = image_size(bytes);
    check(size && size->width > 0 && size->height > 0,
          "image_size reads the platform header");
    auto image = decode_image(bytes);
    check(image.has_value(), "platform format decodes");
    if (!image)
      return 1;
    check(near(image->pixel(image->width / 5, image->height / 5),
               Color{45, 212, 191, 255}),
          "top-left quadrant is teal");
    check(near(image->pixel(image->width * 4 / 5, image->height * 4 / 5),
               Color{239, 68, 68, 255}),
          "bottom-right quadrant is red");
    images.push_back(std::move(*image));
  }
  check(images[0].width == 120 && images[0].height == 80, "WebP is 120x80");
  check(images[1].width == 120 && images[1].height == 80, "AVIF is 120x80");
  check(images[2].width == 64 && images[2].height == 64, "ICO is 64x64");

  const auto webp = read(names[0]);
  auto budget = std::make_shared<DecodedByteBudget>(120 * 80 * 4);
  auto first = decode_image(webp, ImageDecodeOptions{.budget = budget});
  check(first.ok() && budget->reserved_bytes() == 120u * 80 * 4,
        "decoded bytes stay reserved while the image lives");
  auto second = decode_image(webp, ImageDecodeOptions{.budget = budget});
  check(second.status == ImageDecodeStatus::BudgetExhausted &&
            !second.decoded,
        "a concurrent decode past the shared budget is refused");
  first.decoded->reset();
  check(budget->reserved_bytes() == 0, "reset returns the reservation");
  check(decode_image(webp, ImageDecodeOptions{.budget = budget}).ok(),
        "the budget is usable again");

  std::stop_source stop;
  stop.request_stop();
  check(decode_image(webp, ImageDecodeOptions{.stop = stop.get_token()})
                .status == ImageDecodeStatus::Cancelled,
        "a cancelled decode does not start");
  check(decode_image(webp, ImageDecodeOptions{.limits = {.max_encoded_bytes = 16}})
                .status == ImageDecodeStatus::TooLarge,
        "encoded size is limited before the header");
  check(decode_image(webp, ImageDecodeOptions{.limits = {.max_dimension = 64}})
                .status == ImageDecodeStatus::TooLarge,
        "platform dimensions take the same limits as stb");
  const std::vector<std::uint8_t> junk = {1, 2, 3, 4, 5};
  check(decode_image(junk, ImageDecodeOptions{}).status ==
            ImageDecodeStatus::Invalid,
        "junk is invalid, not too large");

  graphics::begin_frame();
  graphics::clear_background(Color{13, 17, 23, 255});
  const char *labels[] = {"WebP", "AVIF", "ICO"};
  for (int i = 0; i < 3; ++i) {
    const float x = 36.f + static_cast<float>(i) * 244.f;
    draw_rectangle_rounded(RectangleType{x, 36, 220, 260}, 0.08f, 8,
                           Color{27, 33, 45, 255});
    draw_text_ex(get_default_font(), labels[i], Vector2Type{x + 20, 56}, 24,
                 1.f, Color{226, 232, 240, 255});
    TextureType texture = load_texture_from_rgba(
        images[i].rgba.data(), images[i].width, images[i].height);
    const float w = i == 2 ? 150.f : 180.f;
    const float h = i == 2 ? 150.f : 120.f;
    draw_texture_pro(
        texture,
        RectangleType{0, 0, static_cast<float>(images[i].width),
                      static_cast<float>(images[i].height)},
        RectangleType{x + (220 - w) / 2, 112, w, h}, Vector2Type{0, 0}, 0,
        Color{255, 255, 255, 255});
    draw_text_ex(get_default_font(),
                 i == 2 ? "64 x 64" : "120 x 80", Vector2Type{x + 20, 272},
                 16, 1.f, Color{148, 163, 184, 255});
  }
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  check(capture.has_value(), "format grid readback");
  if (capture) {
    int teal = 0;
    for (size_t o = 0; o + 3 < capture->pixels.size(); o += 4)
      if (capture->pixels[o] < 100 && capture->pixels[o + 1] > 160 &&
          capture->pixels[o + 2] > 140)
        ++teal;
    check(teal > 5000, "all three formats uploaded and drew");
    raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                      capture->width, capture->height, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    check(raylib::ExportImage(img, "/tmp/fh-080.png"), "screenshot written");
    img.data = nullptr;
  }
  graphics::shutdown();
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
#endif
}

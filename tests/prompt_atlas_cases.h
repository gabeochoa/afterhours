// Prompt atlas resolution and the procedural sheet, headless. Raylib and
// sokol run the same pixel checks on generated art; the none variant keeps
// the caller-registered resolver and every text fallback, and expects
// generation to refuse rather than hand back blank keycaps.

#define FMT_HEADER_ONLY
#include <afterhours/src/drawing_helpers.h>
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include <afterhours/src/graphics.h>
#endif
#include <afterhours/src/plugins/prompt_atlas.h>

#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

using namespace afterhours;
namespace pa = afterhours::prompt_atlas;

static int checks = 0;
static int failures = 0;
static void check(bool ok, const std::string &what) {
  checks++;
  if (!ok) {
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
    failures++;
  }
}

static bool same_rect(RectangleType a, RectangleType b) {
  return a.x == b.x && a.y == b.y && a.width == b.width &&
         a.height == b.height;
}

int main() {
  if (std::filesystem::exists("../src/assets/fonts/Roboto-Regular.ttf"))
    std::filesystem::current_path("..");
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 640;
  config.height = 480;
  config.title = "prompt atlas test";
  if (!graphics::init(config)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }
#endif

  // A caller sheet: two coloured regions registered the way a manifest
  // loader would, one by code and one by icon name.
  {
    TextureType sheet{};
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
    std::vector<uint8_t> pixels(64 * 32 * 4, 0);
    for (int y = 0; y < 32; y++)
      for (int x = 0; x < 64; x++) {
        uint8_t *p = pixels.data() + (static_cast<size_t>(y) * 64 + x) * 4;
        p[0] = x < 32 ? 220 : 30;
        p[1] = x < 32 ? 40 : 180;
        p[2] = 60;
        p[3] = 255;
      }
    sheet = load_texture_from_rgba(pixels.data(), 64, 32, 0);
#else
    sheet.width = 64;
    sheet.height = 32;
#endif
    pa::Atlas atlas(sheet);
    check(atlas.valid(), "caller sheet is valid");
    check(atlas.add_key(keys::Q, {0, 0, 32, 32}), "code entry registers");
    check(!atlas.add_key(keys::Q, {32, 0, 32, 32}),
          "a duplicate code doesn't silently replace art");
    check(atlas.add_name("keyboard_w", {32, 0, 32, 32}),
          "name entry registers");
    check(atlas.add_name("playstation_cross", {0, 0, 16, 16}),
          "a family name this library doesn't know still registers");
    check(!atlas.add_key(keys::E, {48, 0, 32, 32}),
          "a region past the sheet edge is refused");
    check(!atlas.add_key(keys::E, {0, 0, 0, 32}),
          "an empty region is refused");
    check(!atlas.add_name("", {0, 0, 8, 8}), "an empty name is refused");
    check(atlas.size() == 3, "only the accepted regions are in the atlas");

    const auto q = atlas.key(keys::Q);
    check(q.sprite && same_rect(q.sprite->source, {0, 0, 32, 32}),
          "code resolution returns its region");
    check(q.text == "Q", "a sprite still carries its text");
#ifdef AFTER_HOURS_USE_RAYLIB
    const auto w = atlas.key(keys::W);
    check(w.sprite && same_rect(w.sprite->source, {32, 0, 32, 32}),
          "icon_for_key reaches a name-registered region");
#endif
    const auto cross = atlas.name("playstation_cross", "Cross");
    check(cross.sprite && cross.text == "Cross",
          "name resolution keeps the caller's fallback text");
    check(!atlas.name("no_such_icon").sprite, "an unknown name has no sprite");

    const auto missing = atlas.key(keys::F9);
    check(!missing.sprite && missing.text == "F9",
          "a missing key falls back to text");
    const auto button = atlas.button(gamepad_buttons::RIGHT_FACE_DOWN);
    check(!button.sprite && button.text == "Face down",
          "a missing button falls back to its positional name");
    const auto chord = atlas.binding(input::AnyInput{input::KeyChord{
        keys::Q, input::KeyChord::MOD_CTRL}});
    check(!chord.sprite && chord.text == "Ctrl+Q",
          "a chord doesn't borrow the bare key's sprite");
    const auto bare = atlas.binding(input::AnyInput{input::KeyChord{keys::Q}});
    check(bare.sprite.has_value(), "a bare key binding resolves");
    const auto axis = atlas.binding(input::AnyInput{input::GamepadAxisWithDir{
        static_cast<input::GamepadAxis>(0), 1}});
    check(!axis.sprite && axis.text == "Left stick X +",
          "a stick axis stays text");
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
    unload_texture(sheet);
#endif
  }

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  pa::Style style;
#ifdef AFTER_HOURS_SOKOL
  style.font = load_font_from_file("src/assets/fonts/Roboto-Regular.ttf");
#endif
  auto generated = pa::generate(style);
  check(generated.has_value(), "the procedural atlas generates");
  if (generated) {
    check(generated->size() == 122,
          "105 keys and 17 buttons, which is key_codes.h plus the pad");
    const auto w = generated->key(keys::W);
    const auto enter = generated->key(keys::ENTER);
    const auto space = generated->key(keys::SPACE);
    const auto f12 = generated->key(keys::F12);
    const auto super = generated->key(keys::LEFT_SUPER);
    const auto face = generated->button(gamepad_buttons::RIGHT_FACE_DOWN);
    const auto dpad = generated->button(gamepad_buttons::LEFT_FACE_UP);
    const auto shoulder = generated->button(gamepad_buttons::LEFT_TRIGGER_1);
    const auto stick = generated->button(gamepad_buttons::RIGHT_THUMB);
    check(w.sprite && enter.sprite && space.sprite && f12.sprite &&
              super.sprite,
          "keys icon_for_key never named still have art");
    check(face.sprite && dpad.sprite && shoulder.sprite && stick.sprite,
          "every button family has art");
    check(enter.sprite->source.width > w.sprite->source.width,
          "source rects trim to the art, so Enter is wider than W");
    check(face.text == "Face down" && shoulder.text == "Left shoulder",
          "generated buttons keep positional text");
    check(!generated->button(0).sprite, "the unknown button isn't drawn");
    check(!same_rect(w.sprite->source, enter.sprite->source),
          "keys don't share a cell");

    // Real pixels: draw a few regions into a frame and read them back.
    auto frame = load_render_texture(400, 120);
    begin_texture_mode(frame);
    graphics::clear_background(Color{18, 22, 32, 255});
    draw_rectangle(RectangleType{0, 0, 400, 120}, Color{18, 22, 32, 255});
    const auto blit = [](const pa::Resolved &r, float x, float y, float h) {
      const float wdt = h * r.sprite->source.width / r.sprite->source.height;
      draw_texture_pro(r.sprite->texture, r.sprite->source,
                       RectangleType{x, y, wdt, h}, Vector2Type{0, 0}, 0.f,
                       Color{255, 255, 255, 255});
      return wdt;
    };
    blit(w, 10, 10, 68);
    blit(face, 120, 10, 72);
    blit(dpad, 220, 10, 72);
    blit(shoulder, 310, 10, 52);
    end_texture_mode();
    auto shot = capture_render_texture_rgba(frame);
    check(shot.has_value(), "generated art captures");
    if (shot) {
      const auto pixel = [&](int x, int y) {
        const size_t o = (static_cast<size_t>(y) * shot->width + x) * 4;
        return std::array<int, 4>{shot->pixels[o], shot->pixels[o + 1],
                                  shot->pixels[o + 2], shot->pixels[o + 3]};
      };
      const auto near = [](std::array<int, 4> got, Color want, int tol = 12) {
        return std::abs(got[0] - want.r) <= tol &&
               std::abs(got[1] - want.g) <= tol &&
               std::abs(got[2] - want.b) <= tol;
      };
      // Keycap fill near its top edge, away from the letter.
      check(near(pixel(18, 16), style.cap), "the W keycap is light");
      // Face-down highlight sits below the cluster centre; the quiet
      // position above it must not be accent, or nothing is highlighted.
      check(near(pixel(156, 68), style.accent),
            "face down highlights the lower position");
      check(!near(pixel(156, 24), style.accent, 30),
            "the upper face position stays quiet");
      check(near(pixel(256, 24), style.accent, 40) ||
                near(pixel(250, 24), style.accent, 40),
            "d-pad up highlights the upper arm");
      check(near(pixel(395, 115), Color{18, 22, 32, 255}),
            "the sheet's empty space is transparent, not a box");
      // The letter itself: somewhere inside the W cap there's dark ink that
      // the cap colour alone can't explain.
      int ink = 0;
      for (int y = 14; y < 74; y++)
        for (int x = 12; x < 78; x++)
          if (near(pixel(x, y), style.text, 40))
            ink++;
      check(ink > 40, "the W cap carries a rendered letter");
      std::printf("  ink pixels in W cap: %d\n", ink);
    }
    unload_render_texture(frame);
  }
#else
  check(!pa::generate().has_value(),
        "generation refuses where there's no render texture");
#endif

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  graphics::shutdown();
#endif
  std::printf("prompt_atlas_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}

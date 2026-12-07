
#define AFTER_HOURS_USE_PSX
#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#define FMT_HEADER_ONLY
#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/font_helper.h>
#include <afterhours/src/plugins/ui/ui_core_components.h>
#include <afterhours/src/plugins/ui/render_primitives.h>
#include <afterhours/src/plugins/ui.h>

// Compile smoke for the UI renderers on PSX: instantiating both forces
// every rounded-rect caller in rendering.h (fill, border, shadow, glow,
// focus ring) through the PSX drawing helpers, chamfer masks included.
enum struct PsxTestInputAction {
  None, WidgetMod, WidgetNext, WidgetBack, WidgetPress, WidgetUp, WidgetDown,
  WidgetLeft, WidgetRight, TextBackspace, TextDelete, TextHome, TextEnd,
  TextSelectAll, TextCopy, TextCut, TextPaste, TextUndo, TextRedo,
  TextSelectLeft, TextSelectRight, TextWordLeft, TextWordRight,
  TextDeleteWordBack, TextDeleteWordForward, MenuBack
};
template struct afterhours::ui::RenderImm<PsxTestInputAction>;
template struct afterhours::ui::RenderBatched<PsxTestInputAction>;

#include <cstdio>
#include <string>

using namespace afterhours;
namespace budget = psx::budget;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static int recorded(const char *op) {
  int n = 0;
  for (const auto &c : draw_calls())
    if (c.op == op)
      ++n;
  return n;
}

int main() {
  budget::configure({.console = psx::Console::PS1});
  clear_draw_calls();

  draw_rectangle(RectangleType{1, 2, 30, 40}, Color{255, 0, 0, 255});
  draw_text("hello", 5, 6, 20, Color{255, 255, 255, 255});
  check(recorded("rectangle") == 1, "rectangle recorded");
  check(recorded("text") == 1, "text recorded");

  budget::end_frame();
  check(budget::report().primitives_last_frame == 1 + 5,
        "rect is 1 primitive, 'hello' is 5 glyphs");

  // Chamfered corners (R-115): the PSX helpers take the same trailing
  // chamfer mask as the other backends. PSX records, so the mask does not
  // change the primitive count, but the 6/7-arg calls must compile and
  // record like the 5-arg forms did.
  {
    std::bitset<4> corners;
    corners.set(2);
    std::bitset<4> chamfer;
    chamfer.set(3);
    draw_rectangle_rounded(RectangleType{1, 2, 30, 40}, 0.5f, 8,
                           Color{255, 0, 0, 255}, corners, chamfer);
    draw_rectangle_rounded_rotated(RectangleType{1, 2, 30, 40}, 0.5f, 8,
                                   Color{255, 0, 0, 255}, corners, 45.f,
                                   chamfer);
    draw_rectangle_rounded_lines(RectangleType{1, 2, 30, 40}, 0.5f, 8,
                                 Color{255, 0, 0, 255}, corners, chamfer);
    check(recorded("rectangle_rounded") == 2,
          "chamfered rounded fills record on PSX");
    check(recorded("rectangle_rounded_lines") == 1,
          "chamfered rounded outline records on PSX");
    budget::end_frame();
    check(budget::report().primitives_last_frame == 3,
          "each chamfered rounded draw is 1 primitive on PSX");

    // The batched path must compile and run on PSX too: it forwards the
    // chamfer mask to the same helpers (fill, border, outline).
    Arena arena(Arena::DEFAULT_CAPACITY);
    afterhours::ui::RenderCommandBuffer buffer(arena);
    buffer.add_rounded_rectangle(RectangleType{1, 2, 30, 40},
                                 Color{255, 0, 0, 255}, 0.5f, 8, corners, 0,
                                 -1, 0.f, 0.f, 0.f, chamfer);
    buffer.add_border(RectangleType{1, 2, 30, 40}, Color{255, 0, 0, 255},
                      0.5f, 8, corners, 2.f, 0, -1,
                      afterhours::ui::BorderEdge::All, chamfer);
    buffer.add_rounded_rectangle_outline(RectangleType{1, 2, 30, 40},
                                         Color{255, 0, 0, 255}, 0.5f, 8,
                                         corners, 0, -1, 0.f, 0.f, 0.f, 0.f,
                                         chamfer);
    afterhours::ui::FontManager fonts;
    afterhours::ui::BatchedRenderer{}.render(buffer, fonts);
    check(recorded("rectangle_rounded") == 3,
          "batched chamfered fill records on PSX");
    check(recorded("rectangle_rounded_lines") == 2,
          "batched chamfered outline records on PSX");
    check(recorded("triangle") > 0,
          "batched chamfered border triangulates on PSX");
    budget::end_frame();
    // Fill and outline are 1 primitive each; the border is a triangle fan.
    check(budget::report().primitives_last_frame ==
              2 + static_cast<size_t>(recorded("triangle")),
          "batched chamfered primitives match the recorded draws on PSX");
  }

  const std::size_t before = budget::report().vram_used_bytes;
  TextureType tex = load_texture_from_rgba(nullptr, 256, 256);
  check(tex.width == 256.f && tex.height == 256.f, "texture reports its size");
  check(tex.budget_id != 0, "texture carries a budget allocation");
  check(budget::report().vram_used_bytes > before,
        "loading a texture consumes VRAM");
  check(budget::report().texture_count == 1, "texture counted");

  draw_texture_rec(tex, RectangleType{0, 0, 256, 256}, Vector2Type{9, 9},
                   Color{255, 255, 255, 255});
  check(recorded("texture") == 1, "sprite draw recorded");

  unload_texture(tex);
  check(tex.budget_id == 0 && tex.width == 0.f, "unload clears the handle");
  check(budget::report().vram_used_bytes == before,
        "unloading returns the VRAM");

  graphics::RenderTextureType rt = load_render_texture(320, 240);
  check(rt.budget_id != 0, "render texture carries a budget allocation");
  check(budget::report().render_target_count == 1, "render target counted");
  unload_render_texture(rt);
  check(budget::report().render_target_count == 0,
        "render target freed on unload");

  const std::size_t font_before = budget::report().texture_count;
  Font font = load_font_from_file("ui.ttf");
  (void)font;
  check(budget::report().texture_count == font_before + 1,
        "loading a font charges one atlas");

  const Vector2Type m = measure_text(Font{}, "hello", 20.f, 1.f);
  check(m.x == 50.f && m.y == 20.f, "measure_text estimate matches none");

  budget::configure({.console = psx::Console::PS1, .strict = true});
  TextureType wide = load_texture_from_rgba(nullptr, 1024, 128);
  check(wide.width == 0.f && wide.budget_id == 0,
        "strict mode returns an empty texture for 1024-wide on PS1");
  TextureType fits = load_texture_from_rgba(nullptr, 256, 128);
  check(fits.width == 256.f, "strict mode still loads legal textures");
  unload_texture(fits);

  budget::configure({.console = psx::Console::PS2, .strict = true});
  TextureType ps2_tex = load_texture_from_rgba(nullptr, 1024, 128);
  check(ps2_tex.width == 1024.f, "1024-wide texture loads under PS2 profile");
  unload_texture(ps2_tex);

  std::printf("psx_backend_test: %d/%d checks passed\n", checks_passed,
              checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

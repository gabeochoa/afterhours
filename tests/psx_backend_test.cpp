
#define AFTER_HOURS_USE_PSX
#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/font_helper.h>
#include <afterhours/src/plugins/ui/text_effects.h>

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
  check(budget::report().texture_count == font_before + 1,
        "loading a font charges one atlas");
  Font second_font = load_font_from_file("ui2.ttf");
  check(!font_same_face(font, second_font) && font_same_face(font, font),
        "distinct font loads are distinct faces");
  unload_font(font);
  check(budget::report().texture_count == font_before + 1,
        "unloading one font returns only its own atlas");
  unload_font(second_font);
  check(budget::report().texture_count == font_before,
        "unloading the last font returns its atlas");
  unload_font(second_font);
  check(budget::report().texture_count == font_before,
        "a second unload of the same font frees nothing");

  const Vector2Type m = measure_text(Font{}, "hello", 20.f, 1.f);
  check(m.x == 50.f && m.y == 20.f, "measure_text estimate matches none");

  budget::configure({.console = psx::Console::PS1, .strict = true});
  TextureType wide = load_texture_from_rgba(nullptr, 1024, 128);
  check(wide.width == 0.f && wide.budget_id == 0,
        "strict mode returns an empty texture for 1024-wide on PS1");
  TextureType fits = load_texture_from_rgba(nullptr, 256, 128);
  check(fits.width == 256.f, "strict mode still loads legal textures");
  unload_texture(fits);
  graphics::RenderTextureType huge_rt = load_render_texture(1024, 512);
  check(huge_rt.width == 0 && huge_rt.height == 0 && huge_rt.budget_id == 0,
        "strict mode returns an empty render texture that cannot fit");
  graphics::RenderTextureType legal_rt = load_render_texture(320, 240);
  check(legal_rt.width == 320 && legal_rt.budget_id != 0,
        "strict mode still loads a render texture that fits");
  unload_render_texture(legal_rt);
  graphics::RenderTextureType bad_rt = load_render_texture(-4, 32);
  check(bad_rt.width == 0 && bad_rt.height == 0 && bad_rt.budget_id == 0,
        "a render texture with a negative size is empty");

  budget::configure({.console = psx::Console::PS2, .strict = true});
  TextureType ps2_tex = load_texture_from_rgba(nullptr, 1024, 128);
  check(ps2_tex.width == 1024.f, "1024-wide texture loads under PS2 profile");
  unload_texture(ps2_tex);

  // Text effects record here, and that's all they do. This backend has no
  // glyphs and no GPU, so it can't blur, gradient or squeeze anything; it
  // reports the layers and the measured box each would paint, and charges
  // the budget for them rather than pretending they were free.
  clear_draw_calls();
  const auto effects =
      ui::TextEffects{}
          .with_horizontal_scale(0.5f)
          .with_shadow(ui::TextShadow::blurred(Color{0, 0, 0, 200}, 6.f))
          .with_chromatic(Color{0, 255, 255, 200}, Color{255, 0, 0, 200}, 2.f)
          .with_gradient(Color{255, 0, 0, 255}, Color{0, 0, 255, 255});
  check(ui::text_effect::draw_layers(Font{}, "FLIGHT", {10.f, 20.f}, 40.f, 1.f,
                                     Color{255, 255, 255, 255}, std::nullopt,
                                     effects) == 4,
        "four effect layers recorded");
  check(recorded("text_shadow_blur") == 1 && recorded("text_chromatic") == 2 &&
            recorded("text_gradient_h") == 1,
        "each layer records as itself");
  bool squeezed = false;
  for (const auto &c : draw_calls())
    if (c.op == "text_gradient_h")
      squeezed = c.rect.width == 60.f; // six characters at 40px, halved
  check(squeezed, "the recorded box is the squeezed measurement");
  budget::end_frame();
  check(budget::report().primitives_last_frame >= 24,
        "effect layers charge the primitive budget");

  // The budget knows a mesh's triangle count, so drawing one can't
  // cost a single primitive the way a rectangle does.
  budget::configure({.console = psx::Console::PS1});
  MeshType cube = upload_mesh(mesh_cube(1.f, 1.f, 1.f));
  budget::end_frame();
  draw_mesh(cube, MatrixType{}, Color{255, 255, 255, 255});
  budget::end_frame();
  check(budget::report().primitives_last_frame == 12,
        "a cube mesh charges its 12 triangles");
  MeshType empty{};
  draw_mesh(empty, MatrixType{}, Color{255, 255, 255, 255});
  budget::end_frame();
  check(budget::report().primitives_last_frame == 0,
        "an unknown mesh charges no triangles");
  unload_mesh(cube);
  TextureType bad_tex = load_texture_from_rgba(nullptr, -4, 32);
  check(bad_tex.width == 0.f && bad_tex.height == 0.f &&
            bad_tex.budget_id == 0,
        "a texture with a negative size is empty");

  std::printf("psx_backend_test: %d/%d checks passed\n", checks_passed,
              checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

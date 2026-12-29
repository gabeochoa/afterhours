// The same beachball frame with and without juice_2d.h, rendered
// headless through the real backend. This is the PR screenshot's
// source, so it can be regenerated instead of believed:
//
//   juice_2d.exe [output.png]
#include <cstdio>
#include <filesystem>

#include "../../../../src/plugins/juice_2d.h"

#define AFTER_HOURS_EXAMPLE_GRAPHICS
#include "../../../example_helper.h"

using namespace afterhours;
namespace graphics = afterhours::graphics;
using afterhours::examples::Graphics;

namespace {

void panel(RectangleType view, const char *label, bool juice) {
  const float ground = view.y + 324.f;
  draw_rectangle_gradient_v(view, Color{112, 197, 232, 255},
                            Color{205, 238, 250, 255});
  draw_rectangle(RectangleType{view.x, ground, view.width,
                               view.y + view.height - ground},
                 Color{238, 214, 160, 255});
  draw_rectangle(RectangleType{view.x, ground, view.width, 5.f},
                 Color{206, 176, 120, 255});
  // Net
  const float net_x = view.x + view.width * 0.52f;
  draw_rectangle(RectangleType{net_x, ground - 118.f, 6.f, 118.f},
                 Color{70, 80, 96, 255});
  for (int i = 0; i < 6; i++)
    draw_line_ex({net_x - 26.f, ground - 112.f + i * 18.f},
                 {net_x + 32.f, ground - 112.f + i * 18.f}, 2.f,
                 Color{240, 246, 250, 190});

  const Vector2Type ball{view.x + 348.f, view.y + 132.f};
  if (juice)
    draw_altitude_shadow_2d(ball, ground + 8.f, 25.f);

  // The slime who just landed.
  RectangleType body{view.x + 72.f, ground - 78.f, 92.f, 78.f};
  if (juice) {
    draw_altitude_shadow_2d({body.x + body.width * 0.5f, ground},
                            ground + 8.f, 48.f);
    ImpactSquash squash;
    squash.trigger(0.28f, 0.4f);
    body = squash.apply(body);
  }
  draw_rectangle_rounded_px(body, body.height * 0.48f,
                            Color{64, 184, 110, 255});
  const float eye_y = body.y + body.height * 0.36f;
  draw_circle_v({body.x + body.width * 0.68f, eye_y}, 10.f,
                Color{255, 255, 255, 255});
  draw_circle_v({body.x + body.width * 0.71f, eye_y - 2.f}, 5.f,
                Color{24, 34, 42, 255});

  // Airborne ball: without a shadow its height is a guess.
  draw_circle_v(ball, 23.f, Color{250, 128, 54, 255});
  draw_circle_v({ball.x - 7.f, ball.y - 7.f}, 7.f,
                Color{255, 196, 130, 255});

  // And the one that left. Before: nothing at all tells you where.
  if (juice)
    draw_offscreen_edge_marker({view.x + 348.f, view.y - 150.f}, view,
                               Color{224, 58, 48, 255}, 26.f, 20.f);

  draw_text(label, view.x + 18.f, view.y + 14.f, 24.f,
            Color{24, 48, 68, 255});
  draw_rectangle_outline(view, Color{40, 58, 74, 255}, 3.f);
}

} // namespace

int main(int argc, char *argv[]) {
  Graphics gfx(Graphics::headless(960, 420));
  if (!gfx.ok()) {
    std::fprintf(stderr, "no offscreen GL context on this machine\n");
    return 1;
  }
  graphics::begin_frame();
  graphics::clear_background(Color{238, 241, 244, 255});
  panel({16.f, 16.f, 456.f, 388.f}, "before", false);
  panel({488.f, 16.f, 456.f, 388.f}, "after", true);
  graphics::end_frame();

  const std::filesystem::path out =
      argc > 1 ? std::filesystem::path(argv[1])
               : std::filesystem::temp_directory_path() / "juice_2d.png";
  const bool saved = graphics::capture_frame(out);
  std::printf("%s %s\n", saved ? "wrote" : "failed to write",
              out.string().c_str());
  return saved ? 0 : 1;
}

// gradient_line — ComponentConfig::with_gradient / with_line, imm::line
//
// A two-stop gradient fill replaces a widget's flat background (it wins
// over with_custom_background, whichever order they are set in), and a line
// crosses its rect between normalized 0..1 endpoints. imm::line with no
// explicit size fills the parent on each axis its endpoints span and is
// `thickness` thick on the others, so a diagonal gets a box to be diagonal
// in while a horizontal rule stays a thin bar.
//
// Renders to a hidden window, writes a screenshot (argv[1], default
// gradient_line.png), and self-verifies by sampling the frame: gradient
// stops at both ends, both diagonals lit at their midpoints and dark
// off-diagonal, the horizontal rule 3px tall. Build: make (from this dir).

#include <cstdio>
#include <filesystem>

#define AFTER_HOURS_EXAMPLE_UI
#define AFTER_HOURS_EXAMPLE_GRAPHICS
#include "../../../example_helper.h"

using namespace afterhours;
using namespace afterhours::examples;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static constexpr int RENDER_W = 660;
static constexpr int RENDER_H = 320;

// The build pass runs before layout, so stash ids and read rects afterwards.
static EntityID g_default_diag = -1;
static EntityID g_rule = -1;

struct BuildScene : System<UIContext<InputAction>> {
  void for_each_with(Entity &entity, UIContext<InputAction> &ctx,
                     float) override {
    div(ctx, mk(entity, 0),
        ComponentConfig{}
            .with_size({pixels(180.f), pixels(140.f)})
            .with_absolute_position(20, 20)
            .with_custom_background(Color{90, 90, 100, 255})
            .with_alignment(TextAlignment::Center)
            .with_label("flat"));
    // The green custom background is never painted: the gradient wins.
    div(ctx, mk(entity, 1),
        ComponentConfig{}
            .with_size({pixels(180.f), pixels(140.f)})
            .with_absolute_position(220, 20)
            .with_custom_background(Color{0, 255, 0, 255})
            .with_gradient(Color{40, 90, 220, 255}, Color{180, 60, 200, 255})
            .with_alignment(TextAlignment::Center)
            .with_label("gradient"));
    line(ctx, mk(entity, 2), Vector2Type{0.f, 1.f}, Vector2Type{1.f, 0.f},
         Color{255, 220, 60, 255}, 4.f,
         ComponentConfig{}
             .with_size({pixels(180.f), pixels(140.f)})
             .with_absolute_position(420, 20)
             .with_custom_background(Color{30, 30, 40, 255}));

    auto panel = div(ctx, mk(entity, 3),
                     ComponentConfig{}
                         .with_size({pixels(280.f), pixels(120.f)})
                         .with_absolute_position(20, 180)
                         .with_padding(Spacing::lg)
                         .with_custom_background(Color{30, 30, 40, 255}));
    g_default_diag =
        line(ctx, mk(panel.ent(), 0), Vector2Type{0.f, 0.f},
             Vector2Type{1.f, 1.f}, Color{255, 220, 60, 255}, 3.f)
            .ent()
            .id;

    auto rule_panel = div(ctx, mk(entity, 4),
                          ComponentConfig{}
                              .with_size({pixels(280.f), pixels(120.f)})
                              .with_absolute_position(320, 180)
                              .with_custom_background(Color{30, 30, 40, 255})
                              .with_flex_direction(FlexDirection::Column));
    g_rule = line(ctx, mk(rule_panel.ent(), 0), Vector2Type{0.f, 0.5f},
                  Vector2Type{1.f, 0.5f}, Color{255, 255, 255, 255}, 3.f)
                 .ent()
                 .id;
  }
};

int main(int argc, char **argv) {
  const std::filesystem::path out =
      argc > 1 ? argv[1] : "gradient_line.png";
  Checks checks;
  ImmScreenshot<InputAction> shot(RENDER_W, RENDER_H, false,
                                  std::make_unique<BuildScene>());
  checks.check(shot.ok(), "hidden window init");
  if (!shot.ok())
    return checks.finish("gradient_line");
  checks.check(shot.capture(out, Color{25, 25, 32, 255}), "screenshot written");
  printf("screenshot: %s\n", out.c_str());

  auto frame = capture_render_texture_rgba(graphics::get_render_texture());
  checks.check(frame.has_value(), "frame readback");
  if (!frame)
    return checks.finish("gradient_line");
  const auto pixel = [&](int x, int y) {
    const size_t i =
        (static_cast<size_t>(y) * frame->width + static_cast<size_t>(x)) * 4;
    return Color{frame->pixels[i], frame->pixels[i + 1], frame->pixels[i + 2],
                 frame->pixels[i + 3]};
  };

  const Color grad_left = pixel(230, 145);
  const Color grad_right = pixel(390, 145);
  checks.check(grad_left.b > grad_left.r + 80, "gradient left stop is blue");
  checks.check(grad_right.r > 140 && grad_right.g < 100,
               "gradient right stop is magenta, not the green custom fill");

  const Color diag_mid = pixel(510, 90);
  checks.check(diag_mid.r > 200 && diag_mid.g > 180 && diag_mid.b < 100,
               "explicit diagonal lit at midpoint");
  // Top-left corner: the {0,1}->{1,0} diagonal passes near (435, 148).
  const Color diag_off = pixel(435, 35);
  checks.check(diag_off.r < 60 && diag_off.g < 60,
               "explicit diagonal dark off the line");

  const auto rect_of = [](EntityID id) {
    return UICollectionHolder::getEntityForID(id)
        .asE()
        .get<UIComponent>()
        .rect();
  };
  const auto default_rect = rect_of(g_default_diag);
  checks.check(default_rect.height > 40.f,
               "default-size diagonal is not collapsed to its thickness");
  const Color default_mid =
      pixel(static_cast<int>(default_rect.x + default_rect.width / 2.f),
            static_cast<int>(default_rect.y + default_rect.height / 2.f));
  checks.check(default_mid.r > 200 && default_mid.g > 180 &&
                   default_mid.b < 100,
               "default-size diagonal lit at midpoint");

  const auto rule_rect = rect_of(g_rule);
  checks.near(rule_rect.height, 3.f, 1.f, "horizontal rule stays 3px tall");
  const Color rule_mid =
      pixel(static_cast<int>(rule_rect.x + rule_rect.width / 2.f),
            static_cast<int>(rule_rect.y + rule_rect.height / 2.f));
  checks.check(rule_mid.r > 200 && rule_mid.g > 200 && rule_mid.b > 200,
               "horizontal rule lit at midpoint");

  return checks.finish("gradient_line");
}

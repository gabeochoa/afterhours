// The camera plugin through the whole stack: PluginContext installs it,
// the begin system brackets the render stage, and the pixels say whether
// the transform happened. Sokol is the backend that matters most here,
// since it used to get warn-once stubs while graphics::begin_mode_2d sat
// there working; the same source builds for raylib in
// examples/backend_sweep.sh, and collision's vector is checked on the
// way past because it now names the backend's own type.

#include <afterhours/src/graphics.h>
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/plugins/camera.h>
#include <afterhours/src/plugins/collision.h>

#include <cstdio>
#include <type_traits>
#include <vector>

using namespace afterhours;
namespace g = afterhours::graphics;

static_assert(std::is_same_v<::vec2, Vector2Type>,
              "collision speaks the backend's vector");

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const char *what) {
  checks_run++;
  if (cond) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s\n", what);
}

static constexpr int W = 200;
static constexpr int H = 200;

struct World : System<> {
  void once(float) const override {
    draw_rectangle(RectangleType{0, 0, 20, 20}, Color{255, 0, 0, 255});
  }
};
struct Hud : System<> {
  void once(float) const override {
    draw_rectangle(RectangleType{0, 0, 8, 8}, Color{0, 255, 0, 255});
  }
};

static std::vector<unsigned char> render(SystemManager &systems) {
  g::begin_frame();
  draw_rectangle(RectangleType{0, 0, W, H}, Color{0, 0, 255, 255});
  systems.render_all(1.f / 60.f);
  g::end_frame();
  auto rgba = capture_render_texture_rgba(g::get_render_texture());
  return rgba ? rgba->pixels : std::vector<unsigned char>{};
}

static bool is(const std::vector<unsigned char> &px, int x, int y, int r,
               int gg, int b) {
  if (px.size() != static_cast<size_t>(W) * H * 4) return false;
  const auto *p = &px[(static_cast<size_t>(y) * W + x) * 4];
  const auto near = [](int a, int want) { return a > want - 8 && a < want + 8; };
  return near(p[0], r) && near(p[1], gg) && near(p[2], b);
}

int main() {
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "camera plugin";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed (no GPU here)\n");
    return 0;
  }

  SystemManager systems;
  PluginContext ctx(systems);
  ctx.use(CameraPlugin{.target = {0.f, 0.f},
                       .offset = {100.f, 100.f},
                       .rotation = 0.f,
                       .zoom = 2.f,
                       .with_begin_end = true});
  ctx.add_system(Stage::Render, std::make_unique<World>());
  ctx.add_system(Stage::OverlayRender, std::make_unique<Hud>());

  auto &cam = EntityHelper::get_singleton_cmp_enforce<camera::HasCamera>();
  check(cam.camera.zoom == 2.f && cam.camera.offset.x == 100.f,
        "the plugin config lands in the component on this backend");

  // World (0,0,20,20) at zoom 2 about an offset of (100,100) covers
  // screen 100..140. Without a working camera it sits at the origin.
  auto px = render(systems);
  check(is(px, 120, 120, 255, 0, 0), "the world rect moves and scales");
  check(is(px, 30, 30, 0, 0, 255), "and leaves the origin to the backdrop");
  check(is(px, 4, 4, 0, 255, 0),
        "the overlay after the bracket draws in screen space again");

  // Moving the target by hand moves the world the other way: target
  // (20,20) at zoom 2 puts that same rect at screen 60..100.
  cam.set_position(20.f, 20.f);
  px = render(systems);
  check(is(px, 80, 80, 255, 0, 0), "set_position pans the world");
  check(is(px, 130, 130, 0, 0, 255), "and vacates where it was");

  cam.set_zoom(1.f);
  cam.set_position(Vector2Type{0.f, 0.f});
  cam.set_offset(0.f, 0.f);
  px = render(systems);
  check(is(px, 15, 15, 255, 0, 0), "an identity camera changes nothing");

  std::printf("%d/%d checks passed\n", checks_passed, checks_run);
  g::shutdown();
  return checks_passed == checks_run ? 0 : 1;
}

// The 3D camera rig: exact follow lag and impulse decay, hooks that can't
// accumulate, the ECS plugin, and pixels from the same scene through a
// fixed camera and a followed one.

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>

#include "../src/capture_async.h"
#include "../src/drawing_helpers.h"
#include "../src/graphics.h"
#include "../src/plugins/camera3d.h"
#include "../src/plugins/files.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0, failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}
static bool near(float a, float b, float eps = 1e-5f) {
  return std::abs(a - b) <= eps;
}

static constexpr int W = 480, H = 480;
static const Color kBg{16, 22, 38, 255};
static const Color kRed{235, 45, 45, 255};

static Camera3D cam_at(Vector3Type pos, Vector3Type target) {
  Camera3D c{};
  c.position = pos;
  c.target = target;
  c.up = {0, 1, 0};
  c.fovy = 45;
  c.projection = camera::PERSPECTIVE;
  return c;
}

static long count_color(const RGBACapture &c, Color want) {
  long n = 0;
  for (size_t i = 0; i + 3 < c.pixels.size(); i += 4)
    if (std::abs(int(c.pixels[i]) - want.r) <= 14 &&
        std::abs(int(c.pixels[i + 1]) - want.g) <= 14 &&
        std::abs(int(c.pixels[i + 2]) - want.b) <= 14)
      n++;
  return n;
}
static void centroid(const RGBACapture &c, Color want, double &x, double &y) {
  double sx = 0, sy = 0;
  long n = 0;
  for (int py = 0; py < c.height; py++)
    for (int px = 0; px < c.width; px++) {
      const size_t i = (size_t(py) * c.width + px) * 4;
      if (std::abs(int(c.pixels[i]) - want.r) <= 14 &&
          std::abs(int(c.pixels[i + 1]) - want.g) <= 14 &&
          std::abs(int(c.pixels[i + 2]) - want.b) <= 14) {
        sx += px;
        sy += py;
        n++;
      }
    }
  x = n ? sx / n : -1;
  y = n ? sy / n : -1;
}

static RGBACapture scene(Camera3D cam) {
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  g::clear_background(kBg);
  begin_3d(cam);
  draw_plane({0, -1.2f, 0}, {18, 10}, Color{35, 95, 70, 255});
  draw_cube({-3.4f, 0, -1}, 2, 2.4f, 2, Color{45, 100, 220, 255});
  draw_cube({0.2f, -0.3f, -2.4f}, 1.6f, 1.8f, 1.6f, Color{240, 200, 50, 255});
  draw_cube({-0.8f, -0.6f, 1.6f}, 1.2f, 1.2f, 1.2f, Color{140, 80, 220, 255});
  draw_sphere({3.6f, 0, 0}, 0.85f, kRed);
  draw_cube_wires({3.6f, 0, 0}, 2, 2, 2, Color{230, 235, 245, 255});
  end_3d();
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  return shot ? *shot : RGBACapture{};
}

static void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir)
    return;
  std::filesystem::create_directories(dir);
  capture_async::save_png(c, std::filesystem::path(dir) / name);
}

int main() {
  // --- follow lag is exp(-rate*t), whatever the frame rate ---
  {
    Camera3DRig rig(cam_at({0, 0, 10}, {0, 0, 0}));
    rig.follow({4, 0, 0}, {0, 0, 10}, 2.f);
    check(near(rig.lag(), 4.f), "lag starts at the whole gap");
    rig.update(0.5f);
    const float want = 4.f * std::exp(-1.f);
    std::printf("  follow: lag after 0.5s at rate 2 = %.6f (want %.6f)\n",
                rig.lag(), want);
    check(near(rig.lag(), want, 1e-5f), "lag decays as exp(-rate*t)");
    check(near(rig.rest().position.x, 4.f - want, 1e-5f) &&
              near(rig.rest().target.x, 4.f - want, 1e-5f),
          "position and target trail by the same amount");

    Camera3DRig coarse(cam_at({0, 0, 10}, {0, 0, 0}));
    Camera3DRig fine(cam_at({0, 0, 10}, {0, 0, 0}));
    coarse.follow({4, 2, 0}, {0, 1, 6}, 3.f);
    fine.follow({4, 2, 0}, {0, 1, 6}, 3.f);
    for (int i = 0; i < 30; i++)
      coarse.update(1.f / 30);
    for (int i = 0; i < 120; i++)
      fine.update(1.f / 120);
    std::printf("  follow: 30Hz lag %.6f, 120Hz lag %.6f\n", coarse.lag(),
                fine.lag());
    check(near(coarse.lag(), fine.lag(), 1e-4f) &&
              near(coarse.rest().position.y, fine.rest().position.y, 1e-4f),
          "30Hz and 120Hz arrive at the same camera");
    check(coarse.lag() > 0.1f && coarse.lag() < 0.5f,
          "a second of following hasn't secretly snapped");

    Camera3DRig snapped(cam_at({0, 0, 10}, {0, 0, 0}));
    snapped.follow({4, 0, 0}, {0, 0, 10}, 0.f);
    snapped.update(1.f / 60);
    check(snapped.lag() == 0.f && snapped.rest().position.x == 4.f,
          "rate 0 means no lag");
    rig.stop_tracking();
    check(!rig.tracking() && rig.lag() == 0.f, "stopping clears the lag");
    const float x = rig.rest().position.x;
    rig.update(1.f);
    check(rig.rest().position.x == x, "a fixed camera stays fixed");
  }

  // --- gliding carries the field of view, and only that ---
  {
    Camera3DRig rig(cam_at({0, 0, 10}, {0, 0, 0}));
    Camera3D dest = cam_at({0, 4, 5}, {0, 0, 0});
    dest.fovy = 25;
    dest.projection = camera::ORTHOGRAPHIC;
    rig.glide_to(dest, 2.f);
    check(rig.rest().projection == camera::ORTHOGRAPHIC,
          "projection switches at once");
    rig.update(0.5f);
    check(near(rig.rest().fovy, 45.f - 20.f * (1 - std::exp(-1.f)), 1e-4f),
          "field of view approaches on the same curve");
    rig.snap();
    check(rig.rest().fovy == 25.f && rig.rest().position.y == 4.f,
          "snap finishes the move");
  }

  // --- impulses: exact envelopes, deterministic, and they end ---
  {
    Camera3DRig rig(cam_at({0, 0, 10}, {0, 0, 0}));
    rig.shake(0.5f, 6.f);
    check(near(rig.shake_amount(), 0.5f), "shake starts at its amplitude");
    rig.update(0.25f);
    std::printf("  shake: amount at 0.25s = %.6f (want %.6f)\n",
                rig.shake_amount(), 0.5f * std::exp(-1.5f));
    check(near(rig.shake_amount(), 0.5f * std::exp(-1.5f), 1e-6f),
          "shake envelope is amplitude*exp(-decay*t)");
    const Vector3Type off{
        rig.camera().position.x - rig.rest().position.x,
        rig.camera().position.y - rig.rest().position.y,
        rig.camera().position.z - rig.rest().position.z};
    check(std::abs(off.x) <= rig.shake_amount() &&
              std::abs(off.y) <= rig.shake_amount(),
          "the shake never leaves its envelope");
    check(near(rig.camera().target.x - rig.rest().target.x, off.x, 1e-6f),
          "shake translates target with position, so direction holds");
    check(rig.rest().position.x == 0.f, "shake never moves the rest camera");

    Camera3DRig twin(cam_at({0, 0, 10}, {0, 0, 0}));
    twin.shake(0.5f, 6.f);
    twin.update(0.25f);
    check(twin.camera().position.x == rig.camera().position.x &&
              twin.camera().position.y == rig.camera().position.y,
          "the same impulse produces the same frame");
    for (int i = 0; i < 240; i++)
      rig.update(1.f / 60);
    check(rig.shake_amount() == 0.f && !rig.settling() &&
              rig.camera().position.x == rig.rest().position.x,
          "a shake rings out to exactly nothing");

    rig.thud(0.4f, 7.f, 16.f);
    rig.update(0.f);
    check(near(rig.camera().position.y, rig.rest().position.y - 0.4f, 1e-6f),
          "a thud's first frame is the whole dip");
    rig.update(0.1f);
    const float want =
        -0.4f * std::exp(-0.7f) * std::cos(16.f * 0.1f);
    std::printf("  thud: offset at 0.1s = %.6f (want %.6f)\n",
                rig.camera().position.y - rig.rest().position.y, want);
    check(near(rig.camera().position.y - rig.rest().position.y, want, 1e-6f),
          "thud offset follows its damped cosine");
    rig.calm();
    check(!rig.settling(), "calm ends both impulses");
    rig.shake(-1.f);
    rig.thud(0.5f, -2.f);
    check(!rig.settling(), "nonsense impulses are ignored");
  }

  // --- roll and hooks ---
  {
    Camera3DRig rig(cam_at({0, 0, 10}, {0, 0, 0}));
    rig.roll_degrees = 90.f;
    rig.update(1.f / 60);
    check(near(rig.camera().up.x, 1.f, 1e-5f) &&
              near(rig.camera().up.y, 0.f, 1e-5f),
          "90 degrees puts the up vector along the right vector");
    rig.roll_degrees = 0;
    rig.update(1.f / 60);
    check(rig.camera().up.y == 1.f, "no roll leaves the up vector alone");

    int calls = 0;
    const auto id = rig.on_frame([&](Camera3D &c, const Camera3DFrame &f) {
      calls++;
      c.position.x += 1.f;
      if (calls == 1)
        check(near(f.dt, 0.1f) && f.elapsed > 0.1f,
              "a hook sees dt and elapsed time");
    });
    rig.on_frame([](Camera3D &c, const Camera3DFrame &) { c.fovy += 5; });
    check(rig.hook_count() == 2, "hooks register");
    rig.update(0.1f);
    rig.update(0.1f);
    rig.update(0.1f);
    check(rig.camera().position.x == 1.f && rig.camera().fovy == 50.f,
          "three frames of hooks still add one metre and five degrees");
    check(rig.rest().position.x == 0.f && rig.rest().fovy == 45.f,
          "hooks never reach the rest camera");
    check(rig.remove_hook(id) && !rig.remove_hook(id),
          "a hook removes once");
    rig.update(0.1f);
    check(rig.camera().position.x == 0.f && rig.camera().fovy == 50.f,
          "the remaining hook still runs");
    rig.clear_hooks();
    check(rig.hook_count() == 0, "clearing drops the rest");
    const float elapsed = rig.elapsed();
    rig.update(-1.f);
    check(rig.elapsed() == elapsed, "negative time doesn't run backwards");
  }

  // --- the component and plugin ---
  {
    SystemManager systems;
    PluginContext ctx(systems);
    ctx.use(Camera3DPlugin{.initial = cam_at({0, 0, 10}, {0, 0, 0})});
    auto *cam = EntityHelper::get_singleton_cmp<HasCamera3D>();
    check(cam != nullptr && cam->rig.rest().position.z == 10.f,
          "the plugin installs the singleton camera");
    cam->rig.follow({4, 0, 0}, {0, 0, 10}, 2.f);
    systems.tick_all(EntityHelper::get_entities_for_mod(), 0.5f);
    check(near(cam->rig.lag(), 4.f * std::exp(-1.f), 1e-5f),
          "the update system advances the rig once a tick");
  }

  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("camera3d_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "camera3d test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed (%d maths checks ran)\n", checks);
    return failures ? 1 : 0;
  }

  // The same scene twice: the fixed camera a game had, then the rig after
  // a second of following the red ball with a little boot roll left on it.
  const Camera3D fixed = cam_at({0, 3, 13}, {0, 0, 0});
  auto before = scene(fixed);
  Camera3DRig rig(fixed);
  rig.roll_degrees = 6.f;
  for (int i = 0; i < 60; i++) {
    rig.follow({3.6f, 0, 0}, {-1.f, 2.f, 6.5f}, 3.f);
    rig.update(1.f / 60);
  }
  auto after = scene(rig.camera());
  double bx = 0, by = 0, ax = 0, ay = 0;
  centroid(before, kRed, bx, by);
  centroid(after, kRed, ax, ay);
  std::printf("  scene: red before %ld px at %.0f,%.0f; after %ld px at "
              "%.0f,%.0f; lag %.3f\n",
              count_color(before, kRed), bx, by, count_color(after, kRed), ax,
              ay, rig.lag());
  check(count_color(before, kRed) > 500, "the fixed scene has the ball in it");
  check(bx > W / 2 + 40, "the ball starts off to the right");
  check(count_color(after, kRed) > count_color(before, kRed) * 2,
        "following gets the camera measurably closer");
  check(std::hypot(ax - W / 2, ay - H / 2) <
            std::hypot(bx - W / 2, by - H / 2) - 40,
        "the followed ball moves toward the middle");
  check(after.pixels != before.pixels, "the two cameras don't agree");
  write_shot(before, "before.png");
  write_shot(after, "after.png");

  // A thud moves pixels too, and calms back to the same frame.
  rig.thud(0.5f);
  rig.update(0.f);
  auto thudded = scene(rig.camera());
  double tx = 0, ty = 0;
  centroid(thudded, kRed, tx, ty);
  std::printf("  thud frame: red centroid y %.0f -> %.0f\n", ay, ty);
  check(std::abs(ty - ay) > 5, "a thud shifts the frame");
  rig.calm();
  rig.update(0.f);
  check(scene(rig.camera()).pixels == after.pixels,
        "calming returns the exact earlier frame");

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

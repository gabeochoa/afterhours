// LiveTransition has to prove the outgoing scene moved during the fade, not
// just that its alpha maths works. Both scenes carry an update counter and a
// square that travels with their own clock, and the test finds that square in
// the composited pixels at t=0.25 and t=0.75. The frozen ScreenTransition
// renders the same moment for comparison.
#define FMT_HEADER_ONLY
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/screen_transition.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>

using namespace afterhours;
static int checks = 0, failures = 0;
static void check(bool c, const char *w) {
  ++checks;
  if (!c) { ++failures; std::printf("  FAIL: %s\n", w); }
}
static bool near(float a, float b, float eps = 0.001f) {
  return std::fabs(a - b) < eps;
}
static constexpr int W = 640, H = 360;

// A scene whose square travels 300px per second of its own time. The two
// scenes use different lanes and channels so each square stays findable after
// they're blended together.
struct Moving {
  const char *name;
  Color bg, square, ink;
  float lane_y, start_x, speed;
  float time = 0.f;
  int updates = 0, draws = 0;
  float x() const { return start_x + speed * time; }
  void update(float dt) { time += dt; ++updates; }
  void draw() {
    ++draws;
    graphics::clear_background(bg);
    draw_text(name, 40, 30, 26, ink);
    draw_rectangle(RectangleType{40, lane_y + 24, 560, 3},
                   Color{25, 45, 70, 255}); // below the lane thresholds
    draw_rectangle(RectangleType{x(), lane_y, 48, 48}, square);
    char line[64];
    std::snprintf(line, sizeof line, "t=%.2fs  frame %d", time, updates);
    draw_text(line, 40, lane_y + 62, 18, ink);
  }
  LiveTransition::Scene scene() {
    return {[this](float dt) { update(dt); }, [this] { draw(); }};
  }
};
static Moving boot_scene() {
  return {"BOOT - CAMERA LIVE", {8, 12, 38, 255}, {255, 60, 20, 255},
          {130, 170, 240, 255}, 100.f, 80.f, 300.f};
}
static Moving lab_scene() {
  return {"LAB - HUD LIVE", {6, 32, 28, 255}, {20, 255, 120, 255},
          {100, 240, 200, 255}, 230.f, 500.f, -200.f};
}

// Centre of the pixels in a lane whose chosen channel clears the background.
static float lane_centre_x(const RGBACapture &c, int y0, int y1, int channel,
                           int threshold, int &count) {
  double sum = 0;
  count = 0;
  for (int y = y0; y < y1; ++y)
    for (int x = 0; x < c.width; ++x)
      if (c.pixels[(static_cast<size_t>(y) * c.width + x) * 4 + channel] >
          threshold) {
        sum += x;
        ++count;
      }
  return count ? static_cast<float>(sum / count) : -1.f;
}
static void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir) return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img, (std::filesystem::path(dir) / name).string().c_str());
}
static RGBACapture grab(graphics::RenderTextureType &rt) {
  return capture_render_texture_rgba(rt).value_or(RGBACapture{});
}

int main() {
  // Progress reporting needs no targets, so a game applying the fade itself
  // never calls init().
  {
    Moving out = boot_scene(), in = lab_scene();
    LiveTransition t;
    check(near(t.progress(), 0.f) && !t.active(), "nothing running yet");
    check(!t.draw(RectangleType{0, 0, W, H}),
          "draw refuses rather than painting black");
    int finished = 0;
    check(t.begin(out.scene(), in.scene(), 2.f, [&] { ++finished; }),
          "begin starts it");
    check(!t.begin(out.scene(), in.scene(), 2.f),
          "a second begin doesn't drop the running transition");
    t.update(0.5f);
    check(near(t.progress(), 0.25f) && near(t.outgoing_alpha(), 0.75f) &&
              near(t.incoming_alpha(), 0.25f),
          "progress and both alphas at a quarter");
    check(out.updates == 1 && in.updates == 1 && near(out.time, 0.5f),
          "both scenes updated, not just the incoming one");
    check(!t.draw(RectangleType{0, 0, W, H}), "no init(), no targets, no draw");
    t.update(2.f);
    check(!t.active() && finished == 1 && near(t.progress(), 1.f),
          "it finishes once and reports 1");
    check(near(in.time, 2.5f),
          "the incoming scene keeps the part of the frame past the end");

    LiveTransition instant;
    int n = 0;
    check(instant.begin(out.scene(), in.scene(), 0.f, [&] { ++n; }) &&
              n == 1 && !instant.active() && near(instant.progress(), 1.f),
          "a zero duration finishes immediately");
  }

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = W;
  config.height = H;
  if (!graphics::init(config)) {
    std::printf("SKIP: headless init failed (%d checks so far)\n", checks);
    return failures ? 1 : 0;
  }

  // Before: the snapshot. The game keeps running the outgoing scene, and it
  // makes no difference to what's on screen.
  float frozen_x = 0.f;
  {
    Moving out = boot_scene(), in = lab_scene();
    auto frame = load_render_texture(W, H);
    begin_texture_mode(frame);
    out.draw();
    end_texture_mode();
    ScreenTransition frozen;
    frozen.init(W, H);
    frozen.begin(texture_of(frame));
    out.update(0.5f); // the camera really did move
    in.update(0.5f);
    frozen.tick(ScreenTransition::duration_for(TransitionKind::CrossDissolve) *
                0.5f);
    check(near(frozen.progress(), 0.5f), "the snapshot reports progress too");
    begin_texture_mode(frame);
    in.draw();
    frozen.draw(RectangleType{0, 0, W, H});
    end_texture_mode();
    auto shot = grab(frame);
    int count = 0;
    frozen_x = lane_centre_x(shot, 100, 148, 0, 60, count);
    std::printf("  frozen at t=0.50: outgoing square centre x=%.1f (%d px), "
                "scene itself is at %.1f\n",
                frozen_x, count, out.x() + 24.f);
    check(count > 500 && near(frozen_x, 104.f, 3.f),
          "the snapshot's square is still where it started");
    write_shot(shot, "before.png");
    frozen.shutdown();
    unload_render_texture(frame);
  }

  // After: both scenes live, sampled at a quarter and three quarters.
  {
    Moving out = boot_scene(), in = lab_scene();
    LiveTransition t;
    t.init(W, H);
    t.begin(out.scene(), in.scene(), 1.f);
    auto frame = load_render_texture(W, H);
    const auto sample = [&] {
      check(t.draw_to(frame, RectangleType{0, 0, W, H}), "draw_to composites");
      return grab(frame);
    };
    t.update(0.25f);
    auto quarter = sample();
    int out_px = 0, in_px = 0;
    const float out_25 = lane_centre_x(quarter, 100, 148, 0, 60, out_px);
    const float in_25 = lane_centre_x(quarter, 230, 278, 1, 40, in_px);
    t.update(0.5f);
    auto three = sample();
    const float out_75 = lane_centre_x(three, 100, 148, 0, 30, out_px);
    const float in_75 = lane_centre_x(three, 230, 278, 1, 60, in_px);
    std::printf("  live: outgoing centre %.1f -> %.1f, incoming %.1f -> %.1f, "
                "updates %d/%d draws %d/%d\n",
                out_25, out_75, in_25, in_75, out.updates, in.updates,
                out.draws, in.draws);
    check(near(out_25, 80 + 75 + 24, 3.f),
          "at t=0.25 the outgoing square is where its clock puts it");
    check(near(out_75, 80 + 225 + 24, 3.f),
          "at t=0.75 it has travelled another 150px during the fade");
    check(out_75 - out_25 > 140.f,
          "the outgoing scene moved mid-transition, in pixels");
    check(in_25 - in_75 > 90.f, "the incoming scene moved too");
    check(out.updates == 2 && in.updates == 2 && out.draws == 2 &&
              in.draws == 2,
          "every draw renders both scenes fresh");
    check(quarter.pixels != three.pixels, "the frames differ");
    t.shutdown();
    unload_render_texture(frame);
  }

  // The shot: the same halfway moment the snapshot froze.
  {
    Moving out = boot_scene(), in = lab_scene();
    LiveTransition t;
    t.init(W, H);
    t.begin(out.scene(), in.scene(), 1.f);
    t.update(0.5f);
    auto frame = load_render_texture(W, H);
    t.draw_to(frame, RectangleType{0, 0, W, H});
    auto shot = grab(frame);
    int count = 0;
    const float live_x = lane_centre_x(shot, 100, 148, 0, 60, count);
    std::printf("  halfway: frozen %.1f, live %.1f\n", frozen_x, live_x);
    check(near(live_x, 254.f, 3.f) && live_x - frozen_x > 140.f,
          "halfway through, live is 150px past the snapshot");
    write_shot(shot, "after.png");
    t.shutdown();
    unload_render_texture(frame);
  }

  graphics::shutdown();
  std::printf("live_transition_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}

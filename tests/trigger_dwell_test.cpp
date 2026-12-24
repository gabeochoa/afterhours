#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/progress.h>
#include <afterhours/src/plugins/trigger_volume.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
using Dwell = trigger_volume::DwellTrigger;
using Phase = trigger_volume::DwellPhase;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)
static Dwell pad(trigger_volume::DwellConfig config = {}) {
  Dwell d;
  d.volume.bounds = {0, 0, 10, 10};
  d.config = config;
  return d;
}
static std::vector<trigger_volume::Candidate> inside(int n) {
  std::vector<trigger_volume::Candidate> out;
  for (int i = 0; i < n; ++i) out.push_back({i + 1, 5, 5, 0});
  return out;
}

int main() {
  {
    auto d = pad({.fill_seconds = 2.f});
    CHECK(!d.update(inside(1), 1.f));
    CHECK(d.progress() == 0.5f && d.phase() == Phase::Filling);
    CHECK(!d.update({}, 0.5f));
    CHECK(d.progress() == 0.25f);
    CHECK(d.update(inside(1), 1.5f));
    CHECK(d.state.times_fired == 1);
    CHECK(!d.update(inside(1), 10.f));
    CHECK(d.phase() == Phase::Latched);
    CHECK(!d.update({}, 0.1f));
    CHECK(d.phase() == Phase::Idle);
    CHECK(d.update(inside(1), 2.f));
    CHECK(d.state.times_fired == 2);
  }
  {
    auto d = pad({.fill_seconds = 1.f, .cooldown_seconds = 3.f});
    CHECK(d.update(inside(1), 1.f));
    CHECK(d.phase() == Phase::Cooldown);
    CHECK(!d.update({}, 2.f));
    CHECK(d.phase() == Phase::Cooldown);
    CHECK(!d.update(inside(1), 1.f));
    CHECK(d.phase() == Phase::Idle);
  }
  {
    auto all = pad({.fill_seconds = 1.f,
                    .need = trigger_volume::Entrants::All});
    auto two_of_three = inside(2);
    two_of_three.push_back({3, 99, 99, 0});
    CHECK(!all.update(two_of_three, 5.f));
    CHECK(all.progress() == 0.f);
    CHECK(all.update(inside(3), 1.f));
    auto counted = pad({.fill_seconds = 1.f,
                        .need = trigger_volume::Entrants::Count,
                        .required_count = 2});
    CHECK(!counted.update(inside(1), 5.f));
    CHECK(counted.update(inside(2), 1.f));
    CHECK(!pad({.need = trigger_volume::Entrants::All}).update({}, 5.f));
  }
  {
    bool open = false;
    auto d = pad({.fill_seconds = 1.f});
    d.validate = [&] { return open; };
    CHECK(!d.update(inside(1), 5.f));
    CHECK(!d.state.last_validation_result && d.progress() == 0.f);
    const auto snap = d.state;
    Dwell restored = pad({.fill_seconds = 1.f});
    restored.state = snap;
    CHECK(!restored.state.last_validation_result);
    CHECK(!restored.update(inside(1), 5.f));
    open = true;
    CHECK(d.update(inside(1), 1.f));
  }

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 400;
  if (!graphics::init(config)) return 1;
  auto idle = pad({.fill_seconds = 2.f});
  auto filling = pad({.fill_seconds = 2.f});
  filling.update(inside(2), 1.3f);
  auto cooling = pad({.fill_seconds = 1.f, .cooldown_seconds = 3.f});
  cooling.update(inside(1), 1.f);
  graphics::begin_frame();
  graphics::clear_background(Color{24, 28, 40, 255});
  progress::bar_2d({55, 300, 170, 22}, idle.progress());
  progress::bar_2d({315, 300, 170, 22}, filling.progress());
  progress::BarConfig amber;
  amber.fill = Color{240, 180, 80, 255};
  progress::bar_2d({575, 300, 170, 22},
                   cooling.state.cooldown / cooling.config.cooldown_seconds,
                   amber);
  progress::BarConfig charges;
  charges.segments = 5;
  charges.fill = Color{150, 120, 240, 255};
  progress::bar_2d({315, 352, 170, 18}, 0.6f, charges);
  graphics::end_frame();
  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (shot) {
    auto green = [&](int x, int y) {
      return shot->pixels[(static_cast<size_t>(y) * shot->width + x) * 4 + 1];
    };
    CHECK(green(330, 311) > 150);  // filling bar is lit early
    CHECK(green(470, 311) < 80);   // and dark past 65%
    CHECK(green(70, 311) < 80);    // idle bar is empty
  }
  Camera3D cam{};
  cam.position = {0, 2, 6};
  cam.target = {0, 1, 0};
  cam.up = {0, 1, 0};
  cam.fovy = 45.f;
  cam.projection = camera::PERSPECTIVE;
  graphics::begin_frame();
  CHECK(progress::bar_3d(cam, {0, 1.5f, 0}, {120, 16}, 0.5f, 800, 400)
            .has_value());
  CHECK(!progress::bar_3d(cam, {0, 1.5f, 20}, {120, 16}, 0.5f, 800, 400)
             .has_value());
  graphics::end_frame();
  graphics::shutdown();

  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

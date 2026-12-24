// sequence::Sequence: exact time logic (both overshoot policies, the done
// predicate, reset) plus a caller-drawn boot list rendered headlessly. The
// old IntroSequence card is rendered too, since the pair is the point: one
// fading card with alpha pinned at 1, versus a list the caller keeps on
// screen with real per-module progress.
#define FMT_HEADER_ONLY
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/intro_sequence.h>
#include <afterhours/src/plugins/sequence.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

using namespace afterhours;
using sequence::Overshoot;
using sequence::Sequence;

static int checks = 0, failures = 0;
static void check(bool c, const char *w) {
  ++checks;
  if (!c) { ++failures; std::printf("  FAIL: %s\n", w); }
}
static bool near(float a, float b) { return std::fabs(a - b) < 0.0001f; }

enum class Boot { Crt, Camera, Hands, Comms, Scanner };
using BootSeq = Sequence<Boot>;

static constexpr int W = 640, H = 360;
static const Color bg{12, 18, 24, 255}, done_col{40, 220, 120, 255},
    now_col{250, 190, 40, 255}, todo_col{45, 58, 72, 255},
    ink{230, 240, 245, 255}, dim{130, 150, 165, 255};

static void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir) return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(
      img, (std::filesystem::path(dir) / name).string().c_str());
}
static Color px(const RGBACapture &c, int x, int y) {
  const size_t at = (static_cast<size_t>(y) * c.width + x) * 4;
  return Color{c.pixels[at], c.pixels[at + 1], c.pixels[at + 2],
               c.pixels[at + 3]};
}
static bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b;
}

// Bar geometry, shared by the draw and the pixel checks.
static constexpr float bar_x = 250.f, bar_w = 300.f, row0 = 92.f, row_h = 46.f;

static RGBACapture render_boot(const BootSeq &boot) {
  static const char *names[] = {"CRT WARMUP", "CAMERA FEED", "HANDS",
                                "COMMS", "SCANNER"};
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  graphics::clear_background(bg);
  draw_text("TOSS // BOOT", 48, 36, 28, ink);
  for (size_t i = 0; i < boot.steps().size(); ++i) {
    const Boot id = boot.steps()[i].id;
    const float y = row0 + static_cast<float>(i) * row_h;
    const bool is_done = boot.is_complete(id);
    const bool is_now = boot.is_current(id);
    draw_text(names[i], 48, y, 20, is_done || is_now ? ink : dim);
    draw_rectangle(RectangleType{bar_x, y + 2, bar_w, 18}, todo_col);
    const float p = boot.progress(id);
    if (p > 0.f)
      draw_rectangle(RectangleType{bar_x, y + 2, bar_w * p, 18},
                     is_done ? done_col : now_col);
    draw_text(is_done ? "OK" : is_now ? "..." : "--", bar_x + bar_w + 14, y, 20,
              is_done ? done_col : dim);
  }
  char line[64];
  std::snprintf(line, sizeof line, "%.1fs / %.1fs", boot.elapsed(),
                boot.total());
  draw_text(line, 48, H - 38, 18, dim);
  end_texture_mode();
  auto cap = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  return cap.value_or(RGBACapture{});
}

int main() {
  // Carry: one update crosses two boundaries and the leftover lands exactly.
  {
    std::vector<Boot> completed;
    std::vector<std::string> events;
    BootSeq boot({{Boot::Crt, 1.2f, nullptr,
                   [&] { events.push_back("start crt"); },
                   [&] { events.push_back("done crt"); }},
                  {Boot::Camera, 2.4f},
                  {Boot::Hands, 1.0f}});
    boot.on_complete([&](Boot m) { completed.push_back(m); });
    check(boot.current() == Boot::Crt && near(boot.progress(), 0.f),
          "starts on the first step at 0");
    check(near(boot.total(), 4.6f), "total is the sum of durations");
    boot.update(0.6f);
    check(near(boot.progress(), 0.5f) && near(boot.elapsed(), 0.6f),
          "progress is within the step, not the sequence");
    check(events.size() == 1 && events[0] == "start crt",
          "on_start fires on the first update");
    boot.update(3.5f); // 0.6 left of CRT, all 2.4 of camera, 0.5 into hands
    check(boot.current() == Boot::Hands, "carry crosses two boundaries");
    check(near(boot.step_elapsed(), 0.5f) && near(boot.progress(), 0.5f),
          "carry lands the leftover in the next step");
    check(near(boot.elapsed(), 4.1f), "elapsed counts every fed second");
    check(boot.is_complete(Boot::Crt) && boot.is_complete(Boot::Camera) &&
              !boot.is_complete(Boot::Hands),
          "is_complete by id");
    check(completed.size() == 2 && completed[0] == Boot::Crt &&
              completed[1] == Boot::Camera,
          "sequence on_complete fires in order");
    check(events.size() == 2 && events[1] == "done crt",
          "the step's own on_complete fired too");
    check(near(boot.progress(Boot::Crt), 1.f) &&
              near(boot.progress(Boot::Scanner), 0.f),
          "progress(id): done is 1, unknown is 0");
    int finished = 0;
    boot.on_finished([&] { ++finished; });
    boot.update(10.f);
    check(boot.finished() && !boot.current() && finished == 1,
          "finishes, current() empties, callback once");
    check(near(boot.elapsed(), 4.6f),
          "dt past the finish isn't sequence time");
    boot.update(10.f);
    check(finished == 1 && near(boot.overall_progress(), 1.f),
          "stays finished");
  }
  // Discard: the same feed completes one timed step and drops the rest. This
  // is toss's measured difference, so the numbers are pinned, not bounded.
  {
    BootSeq boot({{Boot::Crt, 1.2f}, {Boot::Camera, 2.4f}, {Boot::Hands, 1.f}},
                 Overshoot::Discard);
    boot.update(0.6f);
    boot.update(3.5f);
    check(boot.current() == Boot::Camera && near(boot.step_elapsed(), 0.f),
          "discard completes one timed step and starts the next at 0");
    check(near(boot.elapsed(), 1.2f), "discarded overshoot isn't elapsed");
    // Frame-rate dependence in the small: 0.5s frames over a 1.2s step.
    BootSeq carry({{Boot::Crt, 1.2f}, {Boot::Camera, 1.f}});
    BootSeq drop({{Boot::Crt, 1.2f}, {Boot::Camera, 1.f}},
                 Overshoot::Discard);
    for (int i = 0; i < 3; ++i) { carry.update(0.5f); drop.update(0.5f); }
    check(near(carry.step_elapsed(), 0.3f) && near(drop.step_elapsed(), 0.f),
          "3x0.5s: carry is 0.3s in, discard has just started");
    // A zero-duration step isn't a timed boundary, so it doesn't eat a frame.
    BootSeq instant({{Boot::Crt, 0.f}, {Boot::Camera, 1.f}},
                    Overshoot::Discard);
    instant.update(0.25f);
    check(instant.current() == Boot::Camera &&
              near(instant.step_elapsed(), 0.25f),
          "zero-duration steps chain without eating the update");
  }
  // Done predicate: duration is a minimum, then the work decides.
  {
    bool loaded = false;
    BootSeq boot({{Boot::Crt, 1.0f, [&] { return loaded; }},
                  {Boot::Camera, 1.0f}});
    boot.update(0.5f);
    loaded = true;
    boot.update(0.25f);
    check(boot.current() == Boot::Crt,
          "a true predicate doesn't cut the minimum duration");
    boot.update(0.25f); // duration elapses with the predicate true
    check(boot.current() == Boot::Camera && near(boot.step_elapsed(), 0.f),
          "completes the moment both are satisfied");

    loaded = false;
    BootSeq held({{Boot::Crt, 1.0f, [&] { return loaded; }},
                  {Boot::Camera, 1.0f}});
    held.update(3.0f);
    check(held.current() == Boot::Crt && near(held.progress(), 1.f) &&
              near(held.elapsed(), 3.0f),
          "held past its duration: progress 1, hold counts as elapsed");
    check(near(held.total(), 2.0f), "total stays nominal while held");
    loaded = true;
    held.update(0.5f);
    check(held.current() == Boot::Camera && near(held.step_elapsed(), 0.5f),
          "predicate flip between frames costs no time");
    check(near(held.elapsed(), 3.5f), "the 3s hold is in elapsed");

    bool go = false;
    BootSeq wait({{Boot::Crt, 0.f, [&] { return go; }}, {Boot::Camera, 1.f}});
    wait.update(2.0f);
    check(wait.current() == Boot::Crt && near(wait.progress(), 0.f),
          "zero duration plus predicate is a pure wait");
    go = true;
    wait.update(0.f);
    check(wait.current() == Boot::Camera, "a dt=0 update releases the wait");
  }
  // Reset, empty, and adding after the finish.
  {
    int starts = 0, dones = 0, finished = 0;
    BootSeq boot({{Boot::Crt, 1.f, nullptr, [&] { ++starts; },
                   [&] { ++dones; }},
                  {Boot::Camera, 1.f}});
    boot.on_finished([&] { ++finished; });
    boot.update(5.f);
    check(starts == 1 && dones == 1 && finished == 1, "first run callbacks");
    boot.reset();
    check(boot.current() == Boot::Crt && near(boot.elapsed(), 0.f) &&
              !boot.is_complete(Boot::Crt) && !boot.finished(),
          "reset returns to a clean first step");
    check(starts == 1, "reset itself fires nothing");
    boot.update(0.5f);
    check(starts == 2 && near(boot.progress(), 0.5f),
          "on_start fires again after reset");
    boot.update(5.f);
    check(dones == 2 && finished == 2, "a second run finishes a second time");
    boot.add({Boot::Scanner, 1.f});
    check(boot.current() == Boot::Scanner, "add() revives a finished sequence");

    BootSeq empty;
    int e = 0;
    empty.on_finished([&] { ++e; });
    empty.update(1.f);
    empty.update(1.f);
    check(empty.finished() && e == 1 && near(empty.total(), 0.f),
          "empty finishes once");
    BootSeq negative({{Boot::Crt, 1.f}});
    negative.update(-3.f);
    check(near(negative.elapsed(), 0.f), "negative dt goes nowhere");
  }
  // Int ids and strings work too; nothing here knows about enums.
  {
    Sequence<std::string> s({{"a", 1.f}, {"b", 1.f}});
    s.update(1.5f);
    check(s.is_complete("a") && s.current() == std::string("b"),
          "string ids");
  }

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = W;
  config.height = H;
  if (!graphics::init(config)) {
    std::printf("SKIP: headless init failed (logic %d/%d)\n",
                checks - failures, checks);
    return failures ? 1 : 0;
  }

  // Before: the old path at the same moment of boot. IntroSequence has faded
  // the camera card in and alpha() is 1 for the whole hold, so the caller's
  // draw callback can show a card and nothing that moves.
  {
    IntroSequence old;
    old.add({.fade_in = .25f, .hold = 1.2f, .fade_out = .25f});
    old.add({.fade_in = .25f, .hold = 2.4f, .fade_out = .25f,
             .draw = [](float alpha) {
               const auto a = static_cast<unsigned char>(alpha * 255.f);
               draw_rectangle(RectangleType{120, 110, 400, 140},
                              Color{45, 58, 72, a});
               draw_text("CAMERA FEED", 230, 165, 28, Color{230, 240, 245, a});
             }});
    // Two updates: IntroSequence zeroes phase_time at a step boundary, so
    // one big update would throw away everything past the first card.
    old.update(1.7f);
    old.update(1.44f); // well into the camera hold
    const float a_early = old.alpha();
    check(old.index() == 1 && near(a_early, 1.f),
          "old path: alpha is 1 well into the hold");
    auto rt = load_render_texture(W, H);
    begin_texture_mode(rt);
    graphics::clear_background(bg);
    old.draw();
    end_texture_mode();
    auto cap = capture_render_texture_rgba(rt);
    unload_render_texture(rt);
    check(cap.has_value(), "captured the old card");
    if (cap) {
      check(same(px(*cap, 140, 130), todo_col), "old card is on screen");
      check(same(px(*cap, 60, 100), bg),
            "old path shows no module list, just the card");
      write_shot(*cap, "before.png");
    }
    old.update(0.8f);
    check(near(old.alpha(), a_early),
          "0.8s later alpha hasn't moved: nothing to drive the scene with");
  }

  // After: the caller draws the whole list from is_complete/progress(id).
  // Two moments, so the current bar visibly belongs to a different module.
  BootSeq boot({{Boot::Crt, 1.2f},
                {Boot::Camera, 2.4f},
                {Boot::Hands, 1.6f},
                {Boot::Comms, 2.0f},
                {Boot::Scanner, 1.4f}});
  boot.update(1.2f + 1.44f); // camera at exactly 60%
  check(near(boot.progress(), 0.6f), "camera is at 60% for the shot");
  auto mid = render_boot(boot);
  const int bar_y = static_cast<int>(row0) + 10;
  check(same(px(mid, static_cast<int>(bar_x + bar_w - 4), bar_y), done_col),
        "completed bar is full to its right end");
  const int cam_y = bar_y + static_cast<int>(row_h);
  check(same(px(mid, static_cast<int>(bar_x + bar_w * 0.55f), cam_y), now_col),
        "current bar is filled at 55%");
  check(same(px(mid, static_cast<int>(bar_x + bar_w * 0.65f), cam_y), todo_col),
        "current bar is empty at 65%: the fill really stops at 60%");
  check(same(px(mid, static_cast<int>(bar_x + 4),
                cam_y + static_cast<int>(row_h)),
             todo_col),
        "a future module's bar hasn't started");
  write_shot(mid, "after.png");

  boot.update(0.96f + 1.6f + 0.5f); // finish camera+hands, 0.5 into comms
  check(boot.current() == Boot::Comms && near(boot.progress(), 0.25f),
        "later moment: comms at 25%");
  auto later = render_boot(boot);
  check(same(px(later, static_cast<int>(bar_x + bar_w - 4), cam_y), done_col),
        "the camera bar has completed since the first frame");
  check(mid.pixels != later.pixels, "the two boot frames differ in pixels");
  write_shot(later, "after_later.png");
  std::printf("  boot: camera 0.60 -> comms 0.25, elapsed %.2fs of %.2fs\n",
              boot.elapsed(), boot.total());

  graphics::shutdown();
  std::printf("sequence_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures ? 1 : 0;
}

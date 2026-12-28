// notifications::Queue on its own, then the raw renderer. The queue half
// includes no graphics header and runs before any init, which is the claim
// being tested as much as the arithmetic is.
#include <afterhours/src/plugins/notifications.h>

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours::notifications;

static int checks = 0, failures = 0;
static void check(bool c, const char *w) {
  ++checks;
  if (!c) { ++failures; std::printf("  FAIL: %s\n", w); }
}
static bool near(float a, float b) { return std::fabs(a - b) < 0.0001f; }
static std::vector<std::string> senders(const Queue &q) {
  std::vector<std::string> out;
  for (const Item *i : q.visible()) out.push_back(i->sender());
  return out;
}

static void queue_logic() {
  // Priority, waiting, and the codec replacement.
  {
    Queue q(2);
    const Id comms = q.post({.sender = "COMMS",
                             .lines = {"Signal weak."},
                             .priority = 0,
                             .key = "comms",
                             .duration = 0.f}); // permanent
    q.post("SYSTEM", "Scanner ready", 4.f);
    q.post({.sender = "LAB", .lines = {"Sample logged"}, .priority = 3});
    check(senders(q) == std::vector<std::string>{"LAB", "COMMS"},
          "priority first, then posting order, capped at two");
    q.update(1.f);
    check(near(q.find_key("comms")->elapsed, 1.f), "visible items age");
    check(near(q.items()[1].elapsed, 0.f),
          "a waiting item doesn't age behind the cap");

    const Id again = q.post({.sender = "COMMS",
                             .lines = {"MAYDAY", "Ball loose in the lab."},
                             .priority = 9,
                             .key = "comms",
                             .duration = 0.f});
    check(again == comms && q.size() == 3,
          "a keyed post replaces in place and keeps its id");
    check(q.current()->lines().size() == 2 &&
              q.current()->lines()[0] == "MAYDAY",
          "the replacement's text is what's on screen, at the top");
    check(near(q.current()->elapsed, 0.f),
          "a replacement starts its clock over");
    check(senders(q) == std::vector<std::string>{"COMMS", "LAB"},
          "raising the priority displaced SYSTEM again");
    q.update(100.f);
    check(q.find_key("comms") && q.size() == 2,
          "permanent survives 100s; LAB expired and SYSTEM came back");
    // SYSTEM had never been visible for a whole update, so its 4s are intact
    // even though 101s of queue time passed.
    check(near(q.items()[1].elapsed, 0.f),
          "the returning item kept its unspent time");
    q.update(4.f);
    check(q.size() == 1 && q.current()->sender() == "COMMS",
          "expiry drops only the timed item");
  }
  // Displacement keeps spent time, pause, dismissal, empty keys.
  {
    Queue q(1);
    const Id low = q.post("LOW", "first", 10.f);
    q.update(3.f);
    const Id high = q.post({.sender = "HIGH", .lines = {"now"}, .priority = 5,
                            .duration = 1.f});
    check(q.current()->id == high, "a later high priority takes the screen");
    q.update(1.f); // HIGH expires
    check(q.current()->id == low && near(q.current()->elapsed, 3.f),
          "the displaced item resumes with its 3s, not from zero");
    q.set_paused(low, true);
    q.update(50.f);
    check(near(q.current()->elapsed, 3.f) && near(q.current()->remaining(), 7.f),
          "pause holds elapsed and remaining");
    check(near(q.current()->progress(), 0.3f), "progress runs 0 to 1");
    const Id a = q.post("A", "same");
    const Id b = q.post("A", "same");
    check(a != b, "an empty key never replaces, even for identical text");
    check(q.dismiss(low) && !q.dismiss(low) && q.find(low) == nullptr,
          "dismiss is exact and idempotent");
    check(!q.dismiss_key("") && !q.set_paused(9999, true),
          "unknown ids and keys answer false");
    q.clear();
    check(q.empty() && q.current() == nullptr && q.visible().empty(),
          "clear empties it");
    q.update(-5.f);
    check(q.empty(), "negative dt goes nowhere");
  }
}

#define FMT_HEADER_ONLY
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/notifications_draw.h>
#include <cstdlib>
#include <filesystem>

using namespace afterhours;
static constexpr int W = 640, H = 360;
static void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir) return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img, (std::filesystem::path(dir) / name).string().c_str());
}
static Color px(const RGBACapture &c, int x, int y) {
  const size_t at = (static_cast<size_t>(y) * c.width + x) * 4;
  return Color{c.pixels[at], c.pixels[at + 1], c.pixels[at + 2], c.pixels[at + 3]};
}
static bool same(Color a, Color b) { return a.r == b.r && a.g == b.g && a.b == b.b; }

static RGBACapture render(const Queue &q, const char *title, float &used) {
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  graphics::clear_background(Color{10, 14, 20, 255});
  draw_text(title, 40, 28, 22, Color{230, 240, 245, 255});
  used = draw_queue(q, RectangleType{40, 76, 420, 260});
  end_texture_mode();
  auto cap = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  return cap.value_or(RGBACapture{});
}

int main() {
  queue_logic();
  const int logic_checks = checks;

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = W;
  config.height = H;
  if (!graphics::init(config)) {
    std::printf("SKIP: headless init failed (queue logic %d checks)\n", logic_checks);
    return failures ? 1 : 0;
  }

  // One queue, two moments. No UIContext, no entity and no theme anywhere in
  // this file: that's the non-UI path.
  Queue q(3);
  q.post({.sender = "COMMS", .lines = {"Signal weak. Trying again."},
          .priority = 0, .key = "comms", .duration = 0.f});
  q.post({.sender = "SYSTEM", .lines = {"Scanner ready"}, .priority = 2,
          .duration = 8.f});
  q.post({.sender = "LAB", .lines = {"Sample logged"}, .priority = 1,
          .duration = 8.f});
  q.update(4.f); // timed bars half spent
  float used = 0.f;
  auto before = render(q, "RAW QUEUE  -  COMMS LAST", used);
  const DrawStyle style;
  check(same(px(before, 42, 86), style.accent),
        "the top panel carries the ordinary stripe");
  check(same(px(before, 300, 86), style.panel), "panels are really drawn");
  // SYSTEM's bar: 4 of 8 seconds left, so it ends near the middle.
  const float h0 = item_height(*q.visible()[0], style);
  const int bar_y = static_cast<int>(76 + h0 - 2);
  check(same(px(before, 100, bar_y), style.accent) &&
            same(px(before, 400, bar_y), style.panel),
        "the expiry bar shows 4s of 8s remaining");
  std::printf("  queue: %zu visible, %.0fpx of panels, top %s\n",
              q.visible().size(), used, q.current()->sender().c_str());
  write_shot(before, "before.png");

  q.post({.sender = "COMMS",
          .lines = {"MAYDAY - ball loose in the lab.", "Seal the door."},
          .priority = 9, .key = "comms", .duration = 0.f});
  check(q.size() == 3 && q.current()->priority() == 9,
        "the urgent post replaced COMMS instead of stacking a fourth");
  auto after = render(q, "RAW QUEUE  -  COMMS REPLACED, NOW FIRST", used);
  check(same(px(after, 42, 86), style.urgent),
        "the top stripe turned urgent red");
  check(before.pixels != after.pixels, "the two frames differ in pixels");
  check(used > 150.f && used < 280.f, "draw_queue reports the height it used");
  write_shot(after, "after.png");

  graphics::shutdown();
  std::printf("notification_queue_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures ? 1 : 0;
}

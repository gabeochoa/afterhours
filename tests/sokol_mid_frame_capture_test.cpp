// capture_frame used to deadlock when a game called it between
// begin_drawing() and end_drawing(). Sokol enqueues the frame's Metal
// command buffer when the pass begins and only commits it at frame end,
// while the readback commits a later blit and waits for it -- on a serial
// queue that wait can never finish. The backend now refuses readbacks
// while a pass is open, and it commits an ended-but-uncommitted pass
// (end_texture_mode() without end_drawing()) before reading.
//
// The dangerous calls here run under an alarm watchdog on purpose. If the
// guard ever regresses, this binary exits 124 within seconds instead of
// hanging CI until the job timeout.

#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>
#include <afterhours/src/backends/sokol/drawing_helpers.h>
#include <afterhours/src/backends/sokol/font_helper.h>

#include <bitset>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <vector>

#include <unistd.h>

namespace g = afterhours::graphics;
using afterhours::Color;
using ::RectangleType;
using ::Vector2Type;

static int checks_run = 0;
static int checks_passed = 0;
static std::vector<std::string> log_messages;

static void check(bool cond, const char *what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    std::fprintf(stderr, "  FAIL: %s\n", what);
  }
}

static bool logged(const char *needle) {
  for (const auto &m : log_messages)
    if (m.find(needle) != std::string::npos)
      return true;
  return false;
}

// _exit, not a throw: the deadlock this catches is a kernel wait inside
// Metal, and there is no unwinding out of it worth trusting.
extern "C" void mid_frame_capture_watchdog(int) {
  static const char message[] =
      "FAIL: a capture call did not return -- the mid-frame readback "
      "deadlock is back (watchdog, exit 124)\n";
  ssize_t ignored = ::write(2, message, sizeof(message) - 1);
  (void)ignored;
  _exit(124);
}

struct Watchdog {
  explicit Watchdog(unsigned seconds = 20) {
    std::signal(SIGALRM, mid_frame_capture_watchdog);
    std::fflush(stdout);
    std::fflush(stderr);
    alarm(seconds);
  }
  ~Watchdog() { alarm(0); }
  Watchdog(const Watchdog &) = delete;
  Watchdog &operator=(const Watchdog &) = delete;
};

static bool near(Color a, Color b) {
  const auto close = [](int x, int y) { return std::abs(x - y) <= 3; };
  return close(a.r, b.r) && close(a.g, b.g) && close(a.b, b.b);
}

static Color rgba_pixel(const afterhours::RGBACapture &capture, int x,
                        int y) {
  const size_t i = (static_cast<size_t>(y) *
                        static_cast<size_t>(capture.width) +
                    static_cast<size_t>(x)) *
                   4;
  return Color{capture.pixels[i], capture.pixels[i + 1],
               capture.pixels[i + 2], capture.pixels[i + 3]};
}

// One ended-but-uncommitted pass in a single colour. end_texture_mode()
// closes the pass without sg_commit(), so the command buffer is still
// sitting enqueued on the queue when the readback arrives -- the second
// way into the same deadlock, and the one capture_render_texture_rgba
// already committed its way out of.
static void draw_uncommitted(Color background, Color card) {
  afterhours::begin_texture_mode(g::get_render_texture());
  g::clear_background(background);
  afterhours::draw_rectangle(RectangleType{300, 220, 200, 160}, card);
  afterhours::end_texture_mode();
}

int main() {
  std::printf("=== sokol mid-frame capture tests ===\n\n");

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 800;
  cfg.height = 600;
  cfg.title = "mid-frame capture test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless Metal init failed (no GPU available)\n");
    return 0;
  }
  const auto previous_sink = log_sink_fn;
  log_sink_fn = [](const char *, const char *message) {
    log_messages.emplace_back(message);
  };

  const auto font_path = std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
                         "AtkinsonHyperlegible-Regular.ttf";
  const afterhours::Font font =
      afterhours::load_font_from_file(font_path.c_str());
  check(font.id != FONS_INVALID, "fixture font loads");

  const auto dir = std::filesystem::temp_directory_path();
  const auto mid_frame_png = dir / "afterhours-mid-frame-capture.png";
  const auto mid_frame_rt_png = dir / "afterhours-mid-frame-rt.png";
  std::filesystem::remove(mid_frame_png);
  std::filesystem::remove(mid_frame_rt_png);
  const std::filesystem::path shot = "/tmp/wordproc-wp-fr19-capture-frame.png";

  // The frame in the screenshot: half drawn, a capture attempted and
  // refused, then the rest drawn into the same pass. If the refusal ended
  // or corrupted the pass, one of the two halves goes missing.
  {
    const Color ink{24, 28, 38, 255};
    const Color teal{28, 110, 104, 255};
    const Color orange{232, 122, 63, 255};
    const Color blue{52, 84, 150, 255};
    const Color cream{240, 226, 196, 255};

    // Uploaded before the frame, read back inside it below. A macOS
    // managed texture takes the same blit-and-wait path as a render
    // target, so it hung in exactly the same place.
    std::vector<std::uint8_t> magenta(32 * 32 * 4);
    for (size_t i = 0; i < magenta.size(); i += 4) {
      magenta[i] = 214;
      magenta[i + 1] = 64;
      magenta[i + 2] = 160;
      magenta[i + 3] = 255;
    }
    const auto texture =
        afterhours::load_texture_from_rgba(magenta.data(), 32, 32);

    g::begin_drawing();
    g::clear_background(ink);
    afterhours::draw_text_ex(font, "capture_frame refuses mid-frame",
                             Vector2Type{48, 40}, 38, 0,
                             Color{245, 246, 248, 255});
    afterhours::draw_text_ex(
        font, "The refused call left this pass alone.", Vector2Type{48, 94},
        23, 0, Color{176, 184, 200, 255});
    afterhours::draw_rectangle_rounded(RectangleType{48, 160, 332, 340},
                                       0.06f, 12, teal,
                                       std::bitset<4>().set());
    afterhours::draw_text_ex(font, "drawn before", Vector2Type{80, 190}, 28,
                             0, Color{245, 246, 248, 255});
    afterhours::draw_text_ex(font, "the refused call", Vector2Type{80, 228},
                             22, 0, Color{196, 226, 222, 255});
    afterhours::draw_circle_v(Vector2Type{214, 380}, 68, orange);

    bool frame_captured = true;
    bool texture_captured = true;
    bool got_rgba = true;
    bool got_png = true;
    bool got_memory = true;
    bool got_texture = true;
    {
      Watchdog watchdog;
      frame_captured = g::capture_frame(mid_frame_png);
      texture_captured = afterhours::capture_render_texture(
          g::get_render_texture(), mid_frame_rt_png);
      got_rgba =
          afterhours::capture_render_texture_rgba(g::get_render_texture())
              .has_value();
      got_png =
          afterhours::capture_render_texture_png(g::get_render_texture())
              .has_value();
      got_memory = !afterhours::capture_render_texture_to_memory(
                        g::get_render_texture())
                        .empty();
      got_texture = afterhours::read_texture_rgba(texture).has_value();
    }
    check(!frame_captured, "capture_frame refuses while a pass is open");
    check(!texture_captured,
          "capture_render_texture refuses while a pass is open");
    check(!got_rgba, "capture_render_texture_rgba returns nothing mid-pass");
    check(!got_png, "capture_render_texture_png returns nothing mid-pass");
    check(!got_memory,
          "capture_render_texture_to_memory returns nothing mid-pass");
    check(!got_texture, "read_texture_rgba returns nothing mid-pass");
    check(!std::filesystem::exists(mid_frame_png),
          "the refused capture_frame wrote no file");
    check(!std::filesystem::exists(mid_frame_rt_png),
          "the refused capture_render_texture wrote no file");
#if AFTER_HOURS_HAS_FORMAT && !defined(AFTER_HOURS_LEAN_LOGGING)
    // The diagnostic is the point of refusing rather than deferring: it
    // names the call and where the caller should move it.
    check(logged("capture_frame: a frame is still being drawn"),
          "capture_frame logs why it refused");
    check(logged("capture_render_texture_rgba: a frame is still being drawn"),
          "the rgba readback logs under its own name");
    check(logged("end_drawing()"),
          "the diagnostic says where the call belongs");
#endif

    afterhours::draw_rectangle_rounded(RectangleType{420, 160, 332, 340},
                                       0.06f, 12, blue,
                                       std::bitset<4>().set());
    afterhours::draw_text_ex(font, "drawn after", Vector2Type{452, 190}, 28,
                             0, Color{245, 246, 248, 255});
    afterhours::draw_text_ex(font, "into the same pass",
                             Vector2Type{452, 228}, 22, 0,
                             Color{190, 206, 235, 255});
    afterhours::draw_rectangle_rounded(RectangleType{500, 312, 172, 136},
                                       0.14f, 12, cream,
                                       std::bitset<4>().set());
    afterhours::draw_text_ex(
        font, "captured after end_drawing() — both halves, correct pixels",
        Vector2Type{48, 532}, 23, 0, Color{176, 184, 200, 255});
    g::end_drawing();

    check(g::capture_frame(shot),
          "the same call works once the frame has ended");
    const auto image = afterhours::load_image(shot);
    check(image.has_value(), "and it is a PNG that decodes");
    if (image) {
      check(image->width == 800 && image->height == 600,
            "at the canvas size");
      check(near(image->pixel(20, 20), ink),
            "with the cleared background, not flipped");
      check(near(image->pixel(70, 470), teal),
            "the panel drawn before the refusal");
      check(near(image->pixel(214, 380), orange), "and its circle");
      check(near(image->pixel(730, 470), blue),
            "the panel drawn after the refusal, same pass");
      check(near(image->pixel(586, 380), cream), "and its card");
    }
    // Untouched default path: the readbacks every other sokol test uses.
    const auto rgba =
        afterhours::capture_render_texture_rgba(g::get_render_texture());
    check(rgba.has_value() && near(rgba_pixel(*rgba, 214, 380), orange),
          "a post-frame rgba readback still sees the frame");
    const auto texture_rgba = afterhours::read_texture_rgba(texture);
    check(texture_rgba.has_value() &&
              near(rgba_pixel(*texture_rgba, 16, 16),
                   Color{214, 64, 160, 255}),
          "and the texture reads back fine after the frame");
  }

  // Ended but uncommitted, once per entry point, because the first
  // readback is the one that has to commit. Each pass gets its own
  // colours so a stale frame can't pass for the new one.
  {
    const Color plum{86, 44, 96, 255};
    const Color gold{214, 164, 64, 255};
    draw_uncommitted(plum, gold);
    const auto path = dir / "afterhours-uncommitted-frame.png";
    bool ok = false;
    {
      Watchdog watchdog;
      ok = g::capture_frame(path);
    }
    check(ok, "capture_frame commits an ended pass instead of hanging");
    const auto image = afterhours::load_image(path);
    check(image.has_value() && near(image->pixel(20, 20), plum) &&
              near(image->pixel(400, 300), gold),
          "and reads the pass that had not been committed");
  }
  {
    const Color slate{58, 68, 84, 255};
    const Color rose{204, 96, 110, 255};
    draw_uncommitted(slate, rose);
    const auto path = dir / "afterhours-uncommitted-rt.png";
    bool ok = false;
    {
      Watchdog watchdog;
      ok = afterhours::capture_render_texture(g::get_render_texture(), path);
    }
    check(ok, "capture_render_texture commits an ended pass too");
    const auto image = afterhours::load_image(path);
    check(image.has_value() && near(image->pixel(20, 20), slate) &&
              near(image->pixel(400, 300), rose),
          "with that pass's pixels");
  }
  {
    const Color moss{64, 88, 56, 255};
    const Color sand{226, 204, 160, 255};
    draw_uncommitted(moss, sand);
    std::optional<afterhours::PNGCapture> png;
    {
      Watchdog watchdog;
      png = afterhours::capture_render_texture_png(g::get_render_texture());
    }
    check(png.has_value(), "capture_render_texture_png commits an ended pass");
    const auto image =
        png ? afterhours::decode_image(png->bytes) : std::nullopt;
    check(image.has_value() && near(image->pixel(20, 20), moss) &&
              near(image->pixel(400, 300), sand),
          "with that pass's pixels in the PNG");
  }
  {
    const Color rust{140, 68, 44, 255};
    const Color sky{120, 172, 214, 255};
    draw_uncommitted(rust, sky);
    std::optional<afterhours::RGBACapture> rgba;
    {
      Watchdog watchdog;
      rgba = afterhours::capture_render_texture_rgba(g::get_render_texture());
    }
    check(rgba.has_value() && near(rgba_pixel(*rgba, 20, 20), rust) &&
              near(rgba_pixel(*rgba, 400, 300), sky),
          "the rgba readback still commits an ended pass, as it always did");
  }

  // The capture above committed the frame, so a caller who then ends the
  // frame as usual mustn't commit a command buffer that no longer exists
  // -- sokol asserts on that in a debug build.
  {
    draw_uncommitted(Color{44, 52, 72, 255}, Color{232, 200, 120, 255});
    {
      Watchdog watchdog;
      check(afterhours::capture_render_texture_rgba(g::get_render_texture())
                .has_value(),
            "capturing an ended pass commits it");
    }
    g::end_drawing(); // reaching the next line is the point
    const auto rgba =
        afterhours::capture_render_texture_rgba(g::get_render_texture());
    check(rgba.has_value() &&
              near(rgba_pixel(*rgba, 400, 300), Color{232, 200, 120, 255}),
          "end_drawing after that capture commits nothing twice");
  }

  // A refusal doesn't poison anything: the next ordinary frame renders
  // and captures normally, and an empty texture stays a quiet false.
  {
    g::begin_drawing();
    g::clear_background(Color{16, 20, 28, 255});
    afterhours::draw_rectangle(RectangleType{0, 0, 400, 600},
                               Color{36, 128, 92, 255});
    g::end_drawing();
    const auto rgba =
        afterhours::capture_render_texture_rgba(g::get_render_texture());
    check(rgba.has_value() &&
              near(rgba_pixel(*rgba, 100, 300), Color{36, 128, 92, 255}) &&
              near(rgba_pixel(*rgba, 700, 300), Color{16, 20, 28, 255}),
          "the next frame is unaffected");
    check(!afterhours::capture_render_texture_rgba(
              g::RenderTextureType{}),
          "an empty render texture still reads back as nothing");
    check(!afterhours::capture_render_texture(
              g::RenderTextureType{}, dir / "afterhours-empty-rt.png"),
          "and captures to no file");
  }

  log_sink_fn = previous_sink;
  g::shutdown();
  std::printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  if (checks_passed != checks_run) {
    std::printf("FAILURES: %d\n", checks_run - checks_passed);
    return 1;
  }
  std::printf("All checks passed!\n");
  return 0;
}

// frame_recorder from a game's own loop: real headless frames at a fixed
// dt, a fake ffmpeg that proves the pipe without CI needing the real one,
// the PNG fallback, and a queue that drops instead of growing.
// AH_TEST_FFMPEG=1 also records through the installed ffmpeg, and
// --shot <path> saves a contact sheet of the frames that were recorded.
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/frame_recorder.h>

#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>

using namespace afterhours;
namespace fr = afterhours::frame_recorder;
namespace fs = std::filesystem;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

namespace {
fs::path temp_dir(const char *name) {
  fs::path dir = fs::temp_directory_path() / name;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir;
}

RGBACapture solid(int w, int h, std::uint8_t r) {
  RGBACapture f{w, h, std::vector<std::uint8_t>(
                          static_cast<size_t>(w * h * 4), 255)};
  for (size_t i = 0; i < f.pixels.size(); i += 4)
    f.pixels[i] = r;
  return f;
}

void parse_cases() {
  const char *a[] = {"game", "--record", "clip.mp4", "--record-fps", "30"};
  auto cfg = fr::parse_record_args(5, a);
  check(cfg && cfg->path == "clip.mp4" && cfg->fps == 30, "plain --record");
  const char *b[] = {"game", "--record=out", "--record-frames",
                     "--record-fps=nonsense"};
  cfg = fr::parse_record_args(4, b);
  check(cfg && cfg->prefer_frames && cfg->fps == 60,
        "= spelling, frames, and a bad fps keeps the default");
  const char *c[] = {"game", "--verbose"};
  check(!fr::parse_record_args(2, c), "no --record, no config");
}

void fake_pipe() {
  const fs::path dir = temp_dir("ah_recorder_pipe");
  const fs::path fake = dir / "fake-ffmpeg";
  {
    std::ofstream s(fake);
    s << "#!/bin/sh\n"
      << "printf '%s\\n' \"$@\" > \"" << (dir / "args.txt").string() << "\"\n"
      << "for last; do :; done\ncat > \"$last\"\n";
  }
  fs::permissions(fake, fs::perms::owner_all, fs::perm_options::add);
  fr::FrameRecorder rec;
  check(rec.dt(0.5f) == 0.5f, "wall dt while idle");
  check(rec.start({.path = dir / "clip.mp4", .fps = 30,
                   .ffmpeg = fake.string()}),
        "starts");
  check(rec.dt(0.5f) == 1.f / 30.f, "fixed dt while recording");
  for (int i = 0; i < 5; ++i)
    rec.capture(solid(16, 12, static_cast<std::uint8_t>(i * 40)));
  rec.capture(solid(8, 8, 0)); // wrong size
  const auto stats = rec.finish();
  check(stats.sink == fr::Sink::Ffmpeg, "the pipe sink won");
  check(stats.ok && stats.written == 5 && stats.dropped == 1,
        "five written, the resized frame dropped");
  check(fs::file_size(dir / "clip.mp4") == 5u * 16 * 12 * 4,
        "raw RGBA arrived whole");
  std::ifstream args_file(dir / "args.txt");
  std::stringstream args;
  args << args_file.rdbuf();
  check(args.str().find("rawvideo") != std::string::npos &&
            args.str().find("16x12") != std::string::npos &&
            args.str().find("rgba") != std::string::npos,
        "ffmpeg got the raw format and size");
}

void missing_ffmpeg_falls_back() {
  const fs::path dir = temp_dir("ah_recorder_frames");
  fr::FrameRecorder rec;
  rec.start({.path = dir / "clip.mp4",
             .ffmpeg = "ah-no-such-ffmpeg-executable"});
  for (int i = 0; i < 3; ++i)
    rec.capture(solid(20, 10, 200));
  const auto stats = rec.finish();
  check(stats.sink == fr::Sink::Frames && stats.written == 3 && stats.ok,
        "numbered PNGs instead");
  check(fs::exists(dir / "clip-frames" / "frame_000000.png") &&
            fs::file_size(dir / "clip-frames" / "frame_000002.png") > 50,
        "the PNGs are real files");
}

void queue_drops_instead_of_growing() {
  std::mutex m;
  std::condition_variable cv;
  bool entered = false, release = false;
  fr::FrameRecorder rec;
  rec.start_with_sink({.path = "unused", .queue_frames = 2},
                      [&](const RGBACapture &, std::uint64_t) {
                        std::unique_lock lock(m);
                        entered = true;
                        cv.notify_all();
                        cv.wait(lock, [&] { return release; });
                        return true;
                      });
  rec.capture(solid(8, 8, 1));
  {
    std::unique_lock lock(m);
    cv.wait(lock, [&] { return entered; });
  }
  int accepted = 0;
  for (int i = 0; i < 10; ++i)
    accepted += rec.capture(solid(8, 8, 2)) ? 1 : 0;
  check(accepted == 2, "only the bounded queue accepts more");
  {
    std::lock_guard lock(m);
    release = true;
  }
  cv.notify_all();
  const auto stats = rec.finish();
  check(stats.captured == 11 && stats.written == 3 && stats.dropped == 8,
        "drops are counted, not hidden");
}

// The loop a game already has: it owns presentation, asks the recorder for
// dt, and hands it the frame. Wall dt here is deliberately wrong-sized, so
// the transition only lands on its marks if the fixed step is in charge.
std::vector<RGBACapture> record_transition() {
  std::vector<RGBACapture> frames;
  std::mutex m;
  fr::FrameRecorder rec;
  rec.start_with_sink({.path = "transition", .fps = 60, .queue_frames = 64},
                      [&](const RGBACapture &f, std::uint64_t) {
                        std::lock_guard lock(m);
                        frames.push_back(f);
                        return true;
                      });
  float t = 0.f;
  for (int i = 0; i < 36; ++i) {
    t += rec.dt(0.23f);
    const float k = std::clamp(t / 0.6f, 0.f, 1.f);
    graphics::begin_frame();
    graphics::clear_background(Color{226, 216, 192, 255});
    draw_rectangle(RectangleType{20, 20, 280, 140}, Color{240, 234, 214, 255});
    // A card swinging across the desk, with a one-frame flash at k=0.5
    // that a screenshot would never reliably catch.
    const float x = 30.f + k * 180.f;
    const float lift = std::sin(k * 3.14159f) * 34.f;
    draw_rectangle(RectangleType{x + 6, 120 - lift + 22, 76, 50},
                   Color{190, 175, 145, 255});
    draw_rectangle(RectangleType{x, 96 - lift, 76, 54},
                   i == 17 ? Color{230, 40, 40, 255} : Color{36, 90, 96, 255});
    draw_rectangle(RectangleType{x, 96 - lift, 76, 8}, Color{212, 160, 55, 255});
    draw_text("valley", static_cast<int>(x + 10), static_cast<int>(118 - lift),
              16, Color{240, 220, 170, 255});
    // No end_frame before capture: this is where the missing last batch
    // used to bite, and the recorder flushes it.
    rec.capture();
    graphics::end_frame();
  }
  const auto stats = rec.finish();
  check(stats.written == 36 && stats.dropped == 0, "every real frame kept");
  check(frames.size() == 36 && frames[0].width == 320, "frames are the target");
  const auto pixel = [](const RGBACapture &f, int x, int y) {
    const size_t i = (static_cast<size_t>(y) * f.width + x) * 4;
    return Color{f.pixels[i], f.pixels[i + 1], f.pixels[i + 2], f.pixels[i + 3]};
  };
  // Fixed dt puts the flash in exactly one recorded frame.
  int flashes = 0;
  for (const auto &f : frames) {
    bool red = false;
    for (int y = 40; y < 150 && !red; y += 3)
      for (int x = 20; x < 300; x += 3)
        red = red || (pixel(f, x, y).r > 200 && pixel(f, x, y).g < 80);
    flashes += red ? 1 : 0;
  }
  check(flashes == 1, "the one-frame flash is in one frame");
  return frames;
}

void contact_sheet(const std::vector<RGBACapture> &frames,
                   const std::string &path) {
  std::vector<OwnedTexture> textures;
  for (int i : {0, 6, 12, 17, 18, 24, 30, 35})
    textures.push_back(OwnedTexture::from_rgba(
        frames[i].pixels, frames[i].width, frames[i].height));
  // Drawn into its own target, since the recorded target is frame-sized.
  RenderTarget sheet;
  sheet.ensure(960, 470);
  {
    RenderTarget::Scope scope(sheet);
    graphics::clear_background(Color{226, 216, 192, 255});
    draw_text("frame_recorder: recorded frames, fixed dt (the red one lasted 1/60s)",
              28, 22, 20, Color{46, 38, 28, 255});
    const int picks[] = {0, 6, 12, 17, 18, 24, 30, 35};
    for (int i = 0; i < 8; ++i) {
      const float x = 28.f + (i % 4) * 232.f;
      const float y = 66.f + (i / 4) * 200.f;
      draw_texture_pro(textures[i].handle, RectangleType{0, 0, 320, 180},
                       RectangleType{x, y, 216, 122}, Vector2Type{0, 0}, 0.f,
                       Color{255, 255, 255, 255});
      draw_text(std::format("frame {}", picks[i]).c_str(),
                static_cast<int>(x), static_cast<int>(y + 130), 18,
                Color{80, 68, 50, 255});
    }
  }
  auto png = capture_render_texture_png(sheet.rt);
  check(png.has_value(), "contact sheet encodes");
  if (!path.empty() && png) {
    std::ofstream out(path, std::ios::binary);
    out.write(reinterpret_cast<const char *>(png->bytes.data()),
              static_cast<std::streamsize>(png->bytes.size()));
  }
}

void real_ffmpeg() {
  if (!std::getenv("AH_TEST_FFMPEG"))
    return;
  const fs::path dir = temp_dir("ah_recorder_ffmpeg");
  fr::FrameRecorder rec;
  rec.start({.path = dir / "clip.mp4", .fps = 30, .queue_frames = 64});
  for (int i = 0; i < 20; ++i)
    rec.capture(solid(64, 48, static_cast<std::uint8_t>(i * 10)));
  const auto stats = rec.finish();
  check(stats.sink == fr::Sink::Ffmpeg && stats.ok && stats.written == 20,
        "the installed ffmpeg encoded it");
  check(fs::exists(dir / "clip.mp4") && fs::file_size(dir / "clip.mp4") > 500,
        "a real mp4");
  std::printf("  real ffmpeg: %s (%ju bytes)\n",
              (dir / "clip.mp4").string().c_str(),
              static_cast<std::uintmax_t>(fs::file_size(dir / "clip.mp4")));
}
} // namespace

int main(int argc, char **argv) {
  std::string shot;
  for (int i = 1; i + 1 < argc; i++)
    if (std::strcmp(argv[i], "--shot") == 0)
      shot = argv[i + 1];
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 320;
  config.height = 180;
  if (!graphics::init(config))
    return 1;
  parse_cases();
  fake_pipe();
  missing_ffmpeg_falls_back();
  queue_drops_instead_of_growing();
  contact_sheet(record_transition(), shot);
  real_ffmpeg();
  graphics::shutdown();
  std::printf("\n%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}

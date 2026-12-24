// Recording a playthrough, plus the two registration traps toss hit in
// the same area. The encoder here is a fake script that records its
// arguments and the exact bytes it was fed, so the pipe is tested for
// real without CI needing ffmpeg; the frames themselves come from the
// raylib headless backend.
#define AFTER_HOURS_ENABLE_E2E_TESTING
#include <afterhours/src/drawing_helpers.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/app.h>
#include <afterhours/src/plugins/e2e_testing/draw_commands.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace afterhours;
using namespace afterhours::testing;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond)
    checks_passed++;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static std::filesystem::path temp_dir() {
  auto dir = std::filesystem::temp_directory_path() /
             ("ah-record-video-" +
              std::to_string(std::chrono::steady_clock::now()
                                 .time_since_epoch()
                                 .count()));
  std::filesystem::create_directories(dir);
  return dir;
}

static constexpr int W = 320, H = 180;

static RGBACapture solid(int w, int h) {
  RGBACapture c{w, h, {}};
  c.pixels.assign((std::size_t)w * h * 4, 200);
  return c;
}

static std::filesystem::path make_encoder(const std::filesystem::path &dir,
                                          const char *name,
                                          const std::string &body) {
  const auto path = dir / name;
  std::ofstream(path) << "#!/bin/sh\n" << body;
  std::filesystem::permissions(path, std::filesystem::perms::owner_all);
  return path;
}

static std::string read_text(const std::filesystem::path &path) {
  std::ifstream in(path);
  return {std::istreambuf_iterator<char>(in), {}};
}
static std::vector<std::uint8_t> read_bytes(const std::filesystem::path &path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}

static std::pair<int, int> ball_center(int render) {
  const int x = 30 + render * 11;
  const int hop = render % 6;
  const int y = 122 - (hop <= 3 ? hop * 14 : (6 - hop) * 14);
  return {x, y};
}

// A small playthrough: a ball hopping across the lab while a progress
// bar fills. Shapes only, so the pixels don't depend on a font.
static void render_scene(graphics::RenderTextureType &target, int render) {
  begin_texture_mode(target);
  graphics::clear_background(Color{16, 22, 48, 255});
  for (int i = 0; i < 5; i++)
    draw_rectangle(RectangleType{18.f + i * 66.f, 34.f, 14.f, 112.f},
                   Color{44, 62, 110, 255});
  draw_rectangle(RectangleType{0.f, 146.f, (float)W, 34.f},
                 Color{32, 40, 72, 255});
  draw_rectangle(RectangleType{0.f, 146.f, (float)W, 4.f},
                 Color{90, 200, 220, 255});
  draw_rectangle(RectangleType{14.f, 12.f, 292.f, 10.f},
                 Color{28, 36, 68, 255});
  draw_rectangle(RectangleType{14.f, 12.f, 292.f * (render + 1) / 24.f, 10.f},
                 Color{80, 220, 140, 255});
  const auto [x, y] = ball_center(render);
  draw_circle(x, y + 24, 15.f, Color{10, 14, 32, 255});
  draw_circle(x, y, 16.f, Color{255, 180, 30, 255});
  draw_circle(x - 5, y - 6, 5.f, Color{255, 232, 170, 255});
  end_texture_mode();
}

static bool is_ball(const std::vector<std::uint8_t> &raw, int frame, int x,
                    int y) {
  const std::size_t at =
      ((std::size_t)frame * H + y) * W * 4 + (std::size_t)x * 4;
  return raw[at] > 220 && raw[at + 1] > 130 && raw[at + 1] < 215 &&
         raw[at + 2] < 90;
}

// Before is the old path's single screenshot. After is four of the frames
// the recorder actually wrote to the pipe, read back from the encoder's
// input and tiled here, so the image can't show a scene the recorder
// never saw.
static void write_shots(const PNGCapture &single,
                        const std::vector<std::uint8_t> &raw) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir)
    return;
  std::filesystem::create_directories(dir);
  std::ofstream(std::filesystem::path(dir) / "before.png", std::ios::binary)
      .write(reinterpret_cast<const char *>(single.bytes.data()),
             (std::streamsize)single.bytes.size());
  constexpr int frames[] = {0, 3, 7, 11};
  constexpr int gap = 4;
  const int sheet_w = 4 * W + 3 * gap;
  std::vector<std::uint8_t> sheet((std::size_t)sheet_w * H * 4, 255);
  for (int i = 0; i < 4; i++)
    for (int y = 0; y < H; y++) {
      const auto *src = &raw[((std::size_t)frames[i] * H + y) * W * 4];
      auto *dst = &sheet[((std::size_t)y * sheet_w + i * (W + gap)) * 4];
      std::copy(src, src + W * 4, dst);
    }
  raylib::Image img{sheet.data(), sheet_w, H, 1,
                    raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(img, (std::filesystem::path(dir) / "after.png")
                               .string()
                               .c_str());
  // sheet owns the pixels, so the image isn't unloaded here.
}

int main() {
  const auto dir = temp_dir();
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);

  // Trap: screenshot_fresh with only the runner callback. The unknown
  // handler used to eat it on the first frame, before any render could
  // let the runner resolve it.
  {
    const auto script = dir / "fresh.e2e";
    std::ofstream(script) << "screenshot_fresh menu\n";
    E2ERunner runner;
    int captures = 0;
    runner.set_screenshot_callback([&](const std::string &) {
      captures++;
      return true;
    });
    runner.load_script(script.string());
    SystemManager systems;
    register_all_handlers(systems); // includes unknown + cleanup
    for (int i = 0; i < 5; i++) {
      runner.tick(1.f / 60.f);
      systems.run(1.f / 60.f);
    }
    check(captures == 0 && !runner.is_finished(),
          "screenshot_fresh waits instead of being eaten as unknown");
    VisibleTextRegistry::instance().clear(); // a render lands
    for (int i = 0; i < 60 && !runner.is_finished(); i++) {
      runner.tick(1.f / 60.f);
      systems.run(1.f / 60.f);
    }
    check(captures == 1, "the runner callback captures after the render");
    check(runner.is_finished() && !runner.has_failed(),
          "a runner-callback-only screenshot_fresh passes");
  }

  // Trap: draw_commands.h had five handlers and no pack, so a host
  // registered them by hand and could quietly miss one.
  {
    capture::enable();
    capture::clear();
    capture::record("rectangle", RectangleType{10, 20, 30, 40},
                    ColorType{255, 0, 0, 255});
    capture::record("text", RectangleType{10, 70, 50, 12},
                    ColorType{255, 255, 255, 255}, "Score");
    SystemManager systems;
    draw_commands::register_draw_commands(systems);
    register_unknown_handler(systems);
    register_cleanup(systems);
    const auto run = [&](const char *name, std::vector<std::string> args) {
      Entity &e = collection.createEntity();
      auto &cmd = e.addComponent<PendingE2ECommand>();
      cmd.name = name;
      cmd.args = std::move(args);
      collection.merge_entity_arrays();
      systems.run(1.f / 60.f);
      const bool ok = cmd.is_consumed() && cmd.succeeded();
      e.cleanup = true;
      collection.cleanup();
      return ok;
    };
    check(run("expect_drawn", {"rectangle"}), "expect_drawn registered");
    check(run("expect_not_drawn", {"circle"}), "expect_not_drawn registered");
    check(run("expect_drawn_at", {"rectangle", "x=10", "y=20"}),
          "expect_drawn_at registered");
    check(run("dump_draws", {}), "dump_draws registered");
    check(run("expect_draw_calls_below", {"10"}),
          "expect_draw_calls_below registered");
    capture::clear();
    capture::disable();
  }

  {
    char a0[] = "game", a1[] = "--record-video=out/play.mp4",
         a2[] = "--record-fps", a3[] = "24", a4[] = "--capture-interval=2";
    char *argv[] = {a0, a1, a2, a3, a4};
    const auto args = parse_e2e_args(5, argv);
    check(args.record_video == "out/play.mp4" && args.record_fps == 24 &&
              args.capture_interval == 2 && args.record_encoder == "ffmpeg",
          "record flags parse, with ffmpeg as the encoder");
  }

  // The pipe's failure paths. A fake encoder is a real test of framing
  // and bytes; needing ffmpeg installed would make CI's answer depend
  // on the runner image.
  {
    video::VideoRecorder missing(video::RecordConfig{
        (dir / "never.mp4").string(), 30, (dir / "no-ffmpeg-here").string(), 8});
    check(!missing.record(solid(8, 8)), "an absent encoder refuses the frame");
    check(missing.error().find("couldn't start encoder") != std::string::npos &&
              missing.error().find("Install ffmpeg") != std::string::npos,
          "and says what it looked for");
    check(!missing.finish() && !std::filesystem::exists(dir / "never.mp4"),
          "with no file left behind");

    const auto failing = make_encoder(dir, "failing", "cat > /dev/null\nexit 3\n");
    video::VideoRecorder broken(video::RecordConfig{
        (dir / "broken.mp4").string(), 30, failing.string(), 8});
    check(broken.record(solid(8, 8)), "a failing encoder still takes frames");
    check(!broken.finish(), "but finish reports it");
    check(broken.error().find("exited with status 3") != std::string::npos,
          "with the encoder's status");
    check(!broken.finish(), "finish is safe to call twice");

    const auto sink = make_encoder(dir, "sink", "cat > /dev/null\n");
    video::VideoRecorder resized(video::RecordConfig{
        (dir / "resized.mp4").string(), 30, sink.string(), 8});
    check(resized.record(solid(8, 8)), "first frame fixes the size");
    check(!resized.record(solid(16, 8)), "a resize is rejected, not lied about");
    check(!resized.record(RGBACapture{8, 8, {1, 2, 3}}),
          "bad pixels are rejected too");
    check(!resized.finish(), "and the recording doesn't claim success");
    check(resized.stats().rejected == 2 && resized.stats().written == 1,
          "while the good frame still flushed");

    video::VideoRecorder empty(video::RecordConfig{
        (dir / "empty.mp4").string(), 30, sink.string(), 8});
    check(!empty.finish() && empty.error().find("nothing") != std::string::npos,
          "recording nothing is a failure");
  }

  // A queue that fills drops and counts, rather than growing or blocking
  // the game on an encoder that fell behind.
  {
    const auto raw = dir / "slow.raw";
    const auto slow = make_encoder(
        dir, "slow", "sleep 1\ncat > '" + raw.string() + "'\n");
    video::VideoRecorder recorder(video::RecordConfig{
        (dir / "slow.mp4").string(), 30, slow.string(), 1, true});
    int taken = 0;
    for (int i = 0; i < 10; i++)
      taken += recorder.record(solid(256, 256)) ? 1 : 0;
    check(recorder.finish(), "shutdown flushes a slow encoder");
    const auto stats = recorder.stats();
    printf("  slow encoder: accepted=%llu written=%llu dropped=%llu\n",
           (unsigned long long)stats.accepted,
           (unsigned long long)stats.written,
           (unsigned long long)stats.dropped);
    check(stats.dropped > 0 && stats.accepted == (std::uint64_t)taken,
          "frames the queue couldn't hold were dropped and counted");
    check(stats.accepted + stats.dropped == 10,
          "every submitted frame is accounted for");
    check(stats.written == stats.accepted,
          "everything accepted reached the encoder");
    check(std::filesystem::file_size(raw) ==
              stats.accepted * 256 * 256 * 4,
          "the encoder received exactly the accepted bytes");
    check(!recorder.record(solid(256, 256)), "recording after finish refuses");
  }

  {
    // An encoder that dies at once must not leave record() waiting for
    // queue space nobody will make.
    const auto dead = make_encoder(dir, "dead", "exit 2\n");
    video::VideoRecorder recorder(video::RecordConfig{
        (dir / "dead.mp4").string(), 30, dead.string(), 1});
    for (int i = 0; i < 20; i++)
      recorder.record(solid(256, 256));
    check(!recorder.finish(), "a dead encoder fails instead of hanging");
  }

  // Real frames, through E2EApp the way a game records them.
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = W;
  config.height = H;
  if (!graphics::init(config)) {
    printf("SKIP: headless graphics unavailable, traps and pipe only\n");
    std::filesystem::remove_all(dir);
    EntityHelper::set_default_collection(nullptr);
    printf("\n%d/%d checks passed\n", checks_passed, checks_run);
    return checks_passed == checks_run ? 0 : 1;
  }
  {
    auto target = load_render_texture(W, H);
    render_scene(target, 0);
    const auto single = capture_render_texture_png(target);
    check(single.has_value() && single->bytes.size() > 1000,
          "the old single-screenshot path captures frame 0");

    const auto raw = dir / "play.raw";
    const auto argfile = dir / "play.args";
    const auto encoder = make_encoder(
        dir, "fake-ffmpeg",
        "printf '%s\\n' \"$@\" > '" + argfile.string() + "'\ncat > '" +
            raw.string() + "'\n");
    const auto script = dir / "play.e2e";
    std::ofstream(script) << "wait_frames 40\n";
    std::string script_path = script.string();
    std::string out = (dir / "nested" / "play.mp4").string();
    std::string encoder_path = encoder.string();
    char a0[] = "game", a1[] = "--test-script", a3[] = "--record-video",
         a5[] = "--record-encoder", a7[] = "--record-fps", a8[] = "30",
         a9[] = "--capture-interval", a10[] = "2";
    char *argv[] = {a0, a1, script_path.data(), a3, out.data(), a5,
                    encoder_path.data(), a7, a8, a9, a10};
    auto app = E2EApp::create(11, argv);
    check(app != nullptr, "a recording run creates an app");
    if (app) {
      for (int render = 0; render < 24; render++) {
        render_scene(target, render);
        app->post_render(target);
        app->tick(1.f / 60.f);
      }
      for (int i = 0; i < 200 && !app->finished(); i++)
        app->tick(1.f / 60.f);
      check(app->finish() == 0, "the script and the recording both pass");
      const auto stats = app->recording_stats();
      printf("  playthrough: %llu frames %dx%d %dfps, %llu bytes, "
             "dropped=%llu rejected=%llu\n",
             (unsigned long long)stats.written, stats.width, stats.height,
             stats.fps, (unsigned long long)stats.bytes_written,
             (unsigned long long)stats.dropped,
             (unsigned long long)stats.rejected);
      check(stats.written == 12 && stats.accepted == 12,
            "24 renders at capture-interval 2 record 12 frames");
      check(stats.width == W && stats.height == H && stats.fps == 30,
            "at the rendered size and the stated fps");
      check(stats.dropped == 0 && stats.rejected == 0,
            "with nothing dropped or rejected");
      const std::size_t frame_bytes = (std::size_t)W * H * 4;
      check(stats.bytes_written == 12 * frame_bytes &&
                std::filesystem::file_size(raw) == 12 * frame_bytes,
            "the encoder received exactly 12 RGBA frames");

      const std::string encoder_args = read_text(argfile);
      for (const char *want : {"rawvideo", "rgba", "320x180", "30",
                               "libx264", "yuv420p"})
        check(encoder_args.find(want) != std::string::npos,
              std::string("the encoder was told ") + want);
      check(encoder_args.find(out) != std::string::npos,
            "and where to write the video");

      const auto bytes = read_bytes(raw);
      const auto ball0 = ball_center(0);
      const auto ball11 = ball_center(22);
      check(is_ball(bytes, 0, ball0.first, ball0.second),
            "frame 0 has the ball where render 0 drew it");
      check(is_ball(bytes, 11, ball11.first, ball11.second),
            "frame 11 has the ball where render 22 drew it");
      check(!is_ball(bytes, 11, ball0.first, ball0.second),
            "and the ball has left its first spot");
      std::size_t different = 0;
      for (std::size_t i = 0; i < frame_bytes; i++)
        different += bytes[i] != bytes[11 * frame_bytes + i] ? 1 : 0;
      printf("  frame 0 vs 11: %zu of %zu bytes differ\n", different,
             frame_bytes);
      check(different > 5000, "the recorded scene really moved");
      write_shots(*single, bytes);
    }
    unload_render_texture(target);
  }
  graphics::shutdown();

  std::filesystem::remove_all(dir);
  EntityHelper::set_default_collection(nullptr);
  printf("\n%d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

#include <afterhours/src/graphics.h>
#include <afterhours/src/image.h>
#include <afterhours/src/plugins/e2e_testing/audio_commands.h>

#include <cstdio>
#include <string>
#include <vector>

using namespace afterhours;
namespace cc = afterhours::closed_captions;

static int checks = 0;
static int failures = 0;
static float fake_now = 0.f;

static void check(bool cond, const std::string &what) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

static cc::Queue fake_queue(cc::Config config = {}) {
  cc::Queue q(config);
  q.set_clock([] { return fake_now; });
  return q;
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 960;
  cfg.height = 540;
  if (!graphics::init(cfg))
    return 1;
  sound_system::set_audio_enabled(false);

  fake_now = 0.f;
  auto q = fake_queue();
  q.push("bird", "[birdsong]", std::nullopt, 2.6f);
  fake_now = 1.f;
  q.push("bird", "[birdsong]", std::nullopt, 2.6f);
  q.push("bird", "[birdsong]", std::nullopt, 2.6f);
  check(q.size() == 1 && q.visible()[0].display_text() == "[birdsong] x3",
        "repeats merge into a count");
  q.push("bird", "[wings flutter]", std::nullopt, 2.6f);
  check(q.size() == 1 && q.visible()[0].display_text() == "[wings flutter]",
        "a new sound on one channel replaces the line");
  q.clear();
  q.push("blip", "[blip]", std::nullopt, 0.05f);
  fake_now = 2.f;
  check(q.size() == 1, "minimum duration keeps a blip readable");
  fake_now = 2.3f;
  check(q.size() == 0, "and then it goes");
  q.push("hum", "[hum]", std::nullopt, 99.f);
  fake_now = 8.2f;
  check(q.size() == 1, "long caption lives to the cap");
  fake_now = 8.4f;
  check(q.size() == 0, "maximum duration cuts it off");
  q.push("bird", "[birdsong]", std::nullopt, 6.f);
  for (int i = 0; i < 20; i++) {
    fake_now += 0.5f;
    q.push("bird", "[birdsong]", std::nullopt, 6.f);
  }
  check(q.visible()[0].expires_at <= fake_now + 6.f + 0.001f,
        "merging never banks more than the maximum");

  fake_now = 100.f;
  auto small = fake_queue({.max_visible = 2, .max_queued = 3});
  small.push("wind", "[wind]", std::nullopt, 4.f, 0.2f);
  small.push("music", "[soft music]", std::nullopt, 4.f, 0.3f);
  small.push("stream", "[stream]", std::nullopt, 4.f, 0.4f);
  check(!small.push("leaves", "[leaves]", std::nullopt, 4.f, 0.1f),
        "a full queue drops what it already outranks");
  check(small.push("gate", "[gate creaks]", std::nullopt, 4.f, 2.f),
        "an important sound preempts");
  check(small.size() == 3 && !small.contains("[wind]") &&
            small.visible()[0].text == "[gate creaks]" &&
            small.visible().size() == 2,
        "the weakest line went and the gate leads the stack");
  small.enabled = false;
  check(!small.push("x", "[x]"), "captions off means off");

  const sound_system::Listener listener{{0, 1.7f, 0}, {0, 0, -1}};
  const auto direction = [&](Vector3Type p) {
    return cc::direction_of(q, listener, p);
  };
  check(direction({-6, 3, -4}) == cc::Direction::Left, "left");
  check(direction({6, 0, -2}) == cc::Direction::Right, "right");
  check(direction({0, 1, -8}) == cc::Direction::Ahead, "ahead");
  check(direction({0, 1, 8}) == cc::Direction::Behind, "behind");
  check(direction({0.3f, 1.7f, -0.3f}) == cc::Direction::None,
        "too close to call");
  check(cc::direction_of(q, listener, std::nullopt) == cc::Direction::None,
        "no position, no chevron");
  check(sound_system::spatial_gain(listener, {-6, 3, -4}, 50.f).pan < 0.5f,
        "chevron and pan point the same way");

  fake_now = 200.f;
  auto &shared = cc::queue();
  shared.clear();
  shared.enabled = true;
  shared.set_clock([] { return fake_now; });
  cc::attach();
  auto &sounds = sound_system::SoundLibrary::get();
  sounds.set_caption_clock([] { return fake_now; });
  sound_system::set_listener(listener);
  for (const char *name : {"chirp", "stream", "gate", "steps", "rope"})
    sounds.add(name, SoundType{});
  sounds.set_caption("chirp", "[birdsong]", 2.6f, 1.f);
  sounds.set_caption("stream", "[stream babbling]", 4.f, 0.4f);
  sounds.set_caption("gate", "[gate creaks open]", 3.f, 2.f);
  sounds.set_caption("steps", "[footsteps on gravel]", 2.f, 0.8f);
  check(sound_system::play_at("chirp", {-6, 3, -4}), "chirp plays left");
  sound_system::play_at("chirp", {-6, 3, -4});
  sound_system::play_at("chirp", {-6, 3, -4});
  check(shared.visible()[0].display_text() == "[birdsong] x3" &&
            shared.visible()[0].position.has_value(),
        "positional plays arrive merged, with a position");
  check(sounds.last_caption().has_value(),
        "the old last_caption stamp still works");
  sounds.play("rope");
  check(shared.size() == 1, "uncaptioned sounds stay silent here too");

  {
    using testing::PendingE2ECommand;
    EntityCollection collection;
    Entity &entity = collection.createEntity();
    PendingE2ECommand cmd;
    cmd.name = "expect_caption";
    cmd.args = {"[gate", "creaks", "open]"};
    testing::audio_commands::HandleExpectCaptionCommand handler;
    handler.for_each_with(entity, cmd, 0.f);
    check(cmd.is_retry() && cmd.last_mismatch.find("birdsong") != std::string::npos,
          "expect_caption retries and names what's live");
    cmd.reset_retry();
    sound_system::play_at("gate", {0, 1, -8});
    handler.for_each_with(entity, cmd, 0.f);
    check(cmd.is_consumed() && cmd.succeeded(),
          "expect_caption passes once the gate creaks");
    PendingE2ECommand bare;
    bare.name = "expect_caption";
    handler.for_each_with(entity, bare, 0.f);
    check(!bare.succeeded(), "expect_caption without text fails");
  }
  sound_system::play_at("stream", {6, 0, -2});
  sounds.play("steps");
  check(shared.visible().size() == 4, "four live captions for the frame");

  graphics::begin_frame();
  graphics::clear_background(Color{135, 190, 230, 255});
  cc::draw(960.f, 540.f);
  graphics::end_frame();

  const auto capture =
      capture_render_texture_rgba(graphics::get_render_texture());
  check(capture.has_value(), "frame captures");
  if (capture) {
    int pills = 0, chevrons = 0;
    for (int y = 0; y < capture->height; y++)
      for (int x = 0; x < capture->width; x++) {
        const std::size_t p =
            (static_cast<std::size_t>(y) * capture->width + x) * 4;
        const int r = capture->pixels[p], g = capture->pixels[p + 1],
                  b = capture->pixels[p + 2];
        if (y > 300 && r < 60 && g > 30 && g < 90 && b < 80)
          pills++;
        if (y > 300 && r > 200 && g > 170 && b < 160)
          chevrons++;
      }
    check(pills > 8000, "caption pills drew");
    check(chevrons > 30, "direction chevrons drew");
  }

  sounds.set_caption_sink({});
  std::printf("%s: %d/%d checks passed\n", failures ? "FAIL" : "PASS",
              checks - failures, checks);
  return failures ? 1 : 0;
}

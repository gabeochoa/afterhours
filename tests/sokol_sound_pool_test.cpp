#include <afterhours/src/plugins/sound_system.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <vector>

using namespace afterhours;
using Audio = sound_system;
static int run = 0, passed = 0;
static void check(bool ok, const char *what) {
  run++;
  if (ok) passed++; else std::fprintf(stderr, "  FAIL: %s\n", what);
}
static bool near(float a, float b, float tol = 0.01f) { return std::abs(a - b) <= tol; }

static std::pair<float, float> mix(int frames = 64) {
  std::vector<float> buf(static_cast<std::size_t>(frames) * 2, 0.f);
  audio_detail::stream_cb(buf.data(), frames, 2);
  float l = 0, r = 0;
  for (int i = 0; i < frames; i++) {
    l = std::max(l, std::abs(buf[i * 2]));
    r = std::max(r, std::abs(buf[i * 2 + 1]));
  }
  return {l, r};
}

int main() {
  check(!IsAudioDeviceReady(), "no audio device was opened for this test");
  auto &sounds = Audio::SoundLibrary::get();
  auto &music = Audio::MusicLibrary::get();
  Audio::set_recording(true);
  Audio::clear_play_log();

  namespace fs = std::filesystem;
  const fs::path dir = fs::temp_directory_path() / "afh_sokol_sound_pool";
  fs::remove_all(dir); fs::create_directories(dir);
  const std::vector<float> flat(44100, 0.5f);
  const fs::path wav = dir / "pluck.wav";
  check(export_wav(wav.string().c_str(), flat, 44100, 1), "fixture WAV writes");

  sounds.load((dir / "nope.wav").string().c_str(), "missing");
  check(!sounds.contains("missing"), "a failed load registers nothing");
  music.load((dir / "nope.ogg").string().c_str(), "missing_song");
  check(!music.contains("missing_song"), "a failed music load registers nothing");

  sounds.load_pool(wav.string().c_str(), "pluck", 3, "effects");
  check(sounds.contains("pluck") && sounds.contains("pluck_a0") &&
            sounds.contains("pluck_a1") && sounds.contains("pluck_a2"),
        "load_pool makes aliases on sokol");
  check(sounds.get("pluck_a0").id != sounds.get("pluck").id,
        "an alias is its own mixer voice, not the base again");

  sounds.set_bus_volume("effects", 0.5f);
  sounds.play("pluck");
  const auto first = mix();
  std::printf("mixer: bus 0.5 -> L=%.4f R=%.4f\n", first.first, first.second);
  check(near(first.first, 0.1768f) && near(first.second, 0.1768f),
        "one pooled play reaches the sokol mixer at the bus gain");
  check(sounds.is_playing("pluck_a0"), "the first pooled voice is playing");

  sounds.play("pluck");
  sounds.play("pluck");
  sounds.play("pluck");
  check(sounds.is_playing("pluck_a1") && sounds.is_playing("pluck_a2") &&
            sounds.is_playing("pluck"),
        "four retriggers hold four voices at once");
  const auto &log = Audio::play_log();
  check(log.size() == 4 && log[0].name == "pluck_a0" && log[1].name == "pluck_a1" &&
            log[2].name == "pluck_a2" && log[3].name == "pluck",
        "rotation runs alias, alias, alias, base");
  const auto four = mix();
  std::printf("mixer: four voices -> L=%.4f\n", four.first);
  check(four.first > first.first * 3.5f, "four voices really do sum in the mixer");

  sounds.play("pluck");
  check(Audio::play_log().back().name == "pluck_a0",
        "a fifth play wraps to the oldest voice");

  for (const char *n : {"pluck", "pluck_a0", "pluck_a1", "pluck_a2"})
    sounds.stop(n);
  check(near(mix().first, 0.f, 0.0001f), "stopping the pool silences the mixer");

  sounds.set_fade_level("pluck_a1", 0.5f);
  sounds.play_loaded("pluck_a1");
  const auto faded = mix();
  std::printf("mixer: bus 0.5 * fade 0.5 -> L=%.4f\n", faded.first);
  check(near(faded.first, first.first * 0.5f), "a fade halves what the mixer gets");
  sounds.stop("pluck_a1");

  check(sounds.add_samples("synth", flat, 44100, 1, "effects"), "synth sound registers");
  check(sounds.make_pool("synth", 2) == 2, "make_pool pools an in-memory sound");
  check(sounds.play_pooled("synth") == "synth_a0", "play_pooled names the voice it chose");
  check(sounds.is_playing("synth_a0"), "the synth voice plays");
  sounds.stop("synth_a0");

  check(sounds.add_samples("call", flat, 44100, 1, "effects"), "call registers");
  auto voice = Audio::play_voice_at("call", {5.f, 0.f, 0.f});
  check(voice.valid() && voice.is_playing(), "a spatial voice actually plays on sokol");
  const auto spatial = mix();
  std::printf("mixer: voice 5m to the right -> L=%.4f R=%.4f\n", spatial.first, spatial.second);
  check(spatial.second > 0.01f && spatial.first < spatial.second * 0.25f,
        "and it arrives mostly in the right channel");
  voice.stop();
  check(near(mix().second, 0.f, 0.0001f), "stopping the voice silences it");

  music.load(wav.string().c_str(), "song");
  music.play("song");
  check(music.is_playing("song"), "music plays on sokol");
  check(mix().first > 0.1f, "and reaches the mixer");
  music.stop("song");

  sounds.unload_all();
  music.unload_all();
  fs::remove_all(dir);
  std::printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

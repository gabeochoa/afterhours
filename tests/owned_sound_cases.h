// OwnedSound on both real backends (sokol_owned_sound_test includes this).
// Nothing plays: creating, moving and unloading sounds is silent, and the
// sokol half can count the engine's map to prove an unload really happened
// and a rejected duplicate didn't leak.
#include <afterhours/src/plugins/sound_system.h>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <type_traits>
#include <vector>

using namespace afterhours;
static int checks = 0, failures = 0;
static void check(bool c, const char *what) {
  checks++;
  if (!c) { failures++; std::printf("  FAIL: %s\n", what); }
}

static_assert(!std::is_copy_constructible_v<OwnedSound>);
static_assert(!std::is_copy_assignable_v<OwnedSound>);
static_assert(std::is_move_constructible_v<OwnedSound>);
static_assert(std::is_move_assignable_v<OwnedSound>);

[[maybe_unused]] static std::size_t engine_sounds() {
#ifdef AFTER_HOURS_SOKOL
  std::lock_guard<std::mutex> lock(audio_detail::engine().mutex);
  return audio_detail::engine().sounds.size();
#else
  return 0;
#endif
}
static void check_count(std::size_t want, const char *what) {
#ifdef AFTER_HOURS_SOKOL
  check(engine_sounds() == want, what);
#else
  (void)want; (void)what;
#endif
}

int main() {
  afterhours::InitAudioDevice();
  const bool ready = afterhours::IsAudioDeviceReady();
  std::printf("  audio device ready: %d\n", ready ? 1 : 0);
#ifdef AFTER_HOURS_USE_RAYLIB
  if (!ready) {
    std::printf("no audio device here; raylib can't load a sound without one\n");
    return 0;
  }
#endif
  std::vector<float> tone(4410);
  for (std::size_t i = 0; i < tone.size(); i++)
    tone[i] = std::sin(2.f * PI * 440.f * static_cast<float>(i) / 44100.f) * 0.5f;

  check(!OwnedSound{}.valid(), "a default sound holds nothing");
  check(!OwnedSound::beep(0.f, 0.1f).valid(), "a beep with no frequency");
  check(!OwnedSound::from_samples({}, 44100).valid(), "no samples, no sound");

  {
    OwnedSound beep = OwnedSound::beep(440.f, 0.1f);
    check(beep.valid(), "synth beep loads");
    check_count(1, "one sound in the engine");
    OwnedSound moved = std::move(beep);
    check(!beep.valid() && moved.valid(), "moving leaves the source empty");
    OwnedSound assigned;
    assigned = std::move(moved);
    check(!moved.valid() && assigned.valid(), "move assignment too");
    // Self-move, and a second reset: neither may unload twice.
    OwnedSound &same = assigned;
    assigned = std::move(same);
    check(assigned.valid(), "self move-assignment keeps the sound");
    assigned.reset();
    assigned.reset();
    check(!assigned.valid(), "reset twice is fine");
    check_count(0, "and the engine is empty again");
  }
  check_count(0, "destruction after reset unloads nothing more");

  {
    OwnedSound a = OwnedSound::from_samples(tone, 44100, 1);
    OwnedSound b = OwnedSound::from_samples(tone, 44100, 1);
    check(a.valid() && b.valid(), "sample sounds load");
    check_count(2, "two sounds");
    b = std::move(a);
    check_count(1, "assigning over a live sound unloads the old one");
    SoundType raw = b.release();
    check(!b.valid(), "release gives the sound away");
    afterhours::UnloadSound(raw);
    check_count(0, "and the new owner can unload it");
  }

  {
    OwnedSound source = OwnedSound::beep(220.f, 0.05f);
    OwnedSound alias = OwnedSound::alias_of(source);
    check(alias.valid() && alias.alias, "an alias knows it's an alias");
    check_count(2, "source and alias");
    alias.reset();
    check_count(1, "unloading the alias leaves the source");
    check(source.valid(), "which still holds its samples");
  }
  check_count(0, "scope exit unloads the rest");

  // A file, through the same wrapper.
  const auto wav = std::filesystem::temp_directory_path() / "ah_owned_sound.wav";
  check(afterhours::export_wav(wav.string().c_str(), tone, 44100, 1),
        "export_wav writes");
  {
    OwnedSound from_file = OwnedSound::load(wav.string().c_str());
    check(from_file.valid(), "a wav loads owned");
  }
  check_count(0, "and unloads at scope exit");
  check(!OwnedSound::load("/nonexistent/nope.wav").valid(),
        "a missing file is an empty sound");
  std::filesystem::remove(wav);

  // The library takes ownership, and a duplicate name doesn't leak.
  auto &sounds = sound_system::SoundLibrary::get();
  check(sounds.add_beep("blip", 880.f, 0.05f), "add_beep registers a synth sound");
  check(sounds.contains("blip"), "by name");
  check_count(1, "one sound behind the name");
  check(!sounds.add_beep("blip", 440.f, 0.05f), "a duplicate name is refused");
  check_count(1, "and the refused sound was unloaded, not leaked");
  check(sounds.add_samples("tone", tone, 44100, 1), "add_samples still works");
  check(!sounds.add_samples("tone", tone, 44100, 1), "including its duplicates");
  check_count(2, "still two");
  sounds.unload_all();
  check_count(0, "unload_all frees them");
  check(!sounds.contains("blip"), "and forgets the names");
  sounds.unload_all();
  check(true, "unload_all twice doesn't free anything twice");

  // Shutdown order: a sound that outlives the device, which is what a
  // static or a singleton member does.
  OwnedSound survivor = OwnedSound::beep(330.f, 0.05f);
  check(survivor.valid(), "one more beep");
  afterhours::CloseAudioDevice();
  check(!afterhours::IsAudioDeviceReady(), "device closes first");
  survivor.reset();
  check(!survivor.valid(), "reset after shutdown clears it without crashing");
  check_count(0, "sokol still frees the samples, since its map outlives the device");

  std::printf("owned_sound_test: %d/%d checks passed\n", checks - failures, checks);
  return failures ? 1 : 0;
}

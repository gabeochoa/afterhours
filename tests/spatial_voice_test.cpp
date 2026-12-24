#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/sound_system.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace {
std::map<unsigned int, float> gains;
std::map<unsigned int, float> pans;  // raw backend pan, as raylib receives it
std::map<unsigned int, float> pitches;
std::map<unsigned int, int> play_calls;
std::set<unsigned int> playing;
unsigned int next_id = 1;
int checks = 0;
int failures = 0;

void check(bool cond, const char *what) {
    ++checks;
    if (!cond) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", what);
    }
}
void check_near(float actual, float expected, const char *what) {
    ++checks;
    if (std::abs(actual - expected) > 0.0001f) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s: expected %.4f got %.4f\n", what,
                     expected, actual);
    }
}

// Raylib 5.5's MixAudioFrames, which sets left = pan. Keeping the law
// here lets the test talk about channel energy instead of trusting that
// a raw pan value means the side its name suggests.
struct Channels {
    float left;
    float right;
};
Channels raylib_channels(unsigned int id) {
    const float pan = pans.at(id);
    const float left = pan;
    const float right = 1.f - left;
    const auto level = [](float x) { return 0.5f * x * (3.f - x * x); };
    return {gains.at(id) * level(left), gains.at(id) * level(right)};
}
}  // namespace

namespace raylib {
Sound LoadSound(const char *) {
    Sound s{};
    s.frameCount = next_id++;
    gains[s.frameCount] = 1.f;
    pans[s.frameCount] = 0.5f;
    return s;
}
Sound LoadSoundFromWave(Wave) { return LoadSound(""); }
Sound LoadSoundAlias(Sound) { return LoadSound(""); }
void UnloadSoundAlias(Sound) {}
bool IsSoundValid(Sound s) { return s.frameCount != 0; }
void UnloadSound(Sound) {}
void SetSoundVolume(Sound s, float v) { gains[s.frameCount] = v; }
void SetSoundPan(Sound s, float p) { pans[s.frameCount] = p; }
void SetSoundPitch(Sound s, float p) { pitches[s.frameCount] = p; }
void PlaySound(Sound s) {
    playing.insert(s.frameCount);
    ++play_calls[s.frameCount];
}
void StopSound(Sound s) { playing.erase(s.frameCount); }
void PauseSound(Sound s) { playing.erase(s.frameCount); }
void ResumeSound(Sound s) { playing.insert(s.frameCount); }
bool IsSoundPlaying(Sound s) { return playing.contains(s.frameCount); }

Music LoadMusicStream(const char *) {
    Music m{};
    m.frameCount = next_id++;
    gains[m.frameCount] = 1.f;
    pans[m.frameCount] = 0.5f;
    return m;
}
void SetMusicVolume(Music m, float v) { gains[m.frameCount] = v; }
void SetMusicPan(Music m, float p) { pans[m.frameCount] = p; }
void SetMusicPitch(Music m, float p) { pitches[m.frameCount] = p; }
bool IsMusicValid(Music m) { return m.frameCount != 0; }
void UnloadMusicStream(Music) {}
void PlayMusicStream(Music m) {
    playing.insert(m.frameCount);
    ++play_calls[m.frameCount];
}
void StopMusicStream(Music m) { playing.erase(m.frameCount); }
void PauseMusicStream(Music m) { playing.erase(m.frameCount); }
void ResumeMusicStream(Music m) { playing.insert(m.frameCount); }
bool IsMusicStreamPlaying(Music m) { return playing.contains(m.frameCount); }
void UpdateMusicStream(Music) {}
}  // namespace raylib

int main() {
    using Audio = afterhours::sound_system;
    auto &sounds = Audio::SoundLibrary::get();
    auto &music = Audio::MusicLibrary::get();
    afterhours::SystemManager systems;
    Audio::register_update_systems(systems);
    auto tick = [&] { systems.run(0.016f); };
    auto sound_id = [&](const std::string &n) {
        return sounds.get(n).frameCount;
    };
    auto music_id = [&](const std::string &n) {
        return music.get(n).frameCount;
    };
    auto reset_listener = [] {
        Audio::set_listener(Audio::Listener{{0.f, 0.f, 0.f},
                                            {0.f, 0.f, -1.f},
                                            {0.f, 1.f, 0.f}});
    };
    reset_listener();
    Audio::set_recording(true);

    // The backends disagree about pan, so the library keeps one logical
    // convention and converts at the mixer. A source on the right must
    // put its energy in raylib's right channel, where raw pan 1 is left.
    sounds.load_on_bus("blip.wav", "blip", "effects");
    sounds.set_range("blip", 10.f);
    Audio::clear_play_log();
    check(Audio::play_at("blip", {5.f, 0.f, 0.f}), "one-shot play_at stays");
    check_near(Audio::play_log().back().pan, 1.f,
               "record keeps logical pan for a right source");
    auto channels = raylib_channels(sound_id("blip"));
    check(channels.right > 0.f && channels.left < 0.0001f,
          "right source reaches raylib's right channel only");
    check(!Audio::play_at("blip", {0.f, 0.f, -20.f}),
          "one-shot out of range still plays nothing");

    // Two overlapping instances of the same sample. Moving one across
    // the listener swaps its channels without touching the other, and
    // neither instance is played again to make that happen.
    sounds.load_pool("chirp.wav", "chirp", 2, "ambience");
    sounds.set_range("chirp", 10.f);
    auto moving = Audio::play_voice_at("chirp", {5.f, 0.f, 0.f});
    auto other = Audio::play_voice_at("chirp", {-5.f, 0.f, 0.f});
    check(moving.valid() && other.valid(), "overlapping voices are valid");
    check(moving.instance_name() != other.instance_name(),
          "overlapping voices choose distinct pool aliases");
    const unsigned int moving_id = sound_id(moving.instance_name());
    const unsigned int other_id = sound_id(other.instance_name());
    const Channels before = raylib_channels(moving_id);
    const float other_gain = gains.at(other_id);
    const float other_pan = pans.at(other_id);
    moving.set_position({-5.f, 0.f, 0.f});
    const Channels after = raylib_channels(moving_id);
    check_near(after.left, before.right, "moving left moves energy left");
    check_near(after.right, before.left, "moving left empties the right");
    check_near(gains.at(other_id), other_gain, "the other voice keeps gain");
    check_near(pans.at(other_id), other_pan, "the other voice keeps pan");
    check(play_calls[moving_id] == 1 && play_calls[other_id] == 1,
          "movement doesn't restart either instance");

    // A listener turn lands immediately, with no tick in between.
    Audio::set_listener(Audio::Listener{{0.f, 0.f, 0.f},
                                        {0.f, 0.f, 1.f},
                                        {0.f, 1.f, 0.f}});
    check_near(moving.gain().pan, 1.f,
               "turning the listener around flips the voice to the right");
    check(raylib_channels(moving_id).right > 0.f,
          "the backend heard about the listener turn too");
    reset_listener();

    // Bus and fade changes compose under the spatial scale.
    Audio::set_bus_volume("ambience", 0.5f);
    check_near(gains.at(moving_id), 0.1f,
               "bus change keeps distance (0.5 bus x 0.2 falloff)");
    sounds.set_fade_level(moving.instance_name(), 0.5f);
    check_near(gains.at(moving_id), 0.05f, "fade composes with distance");
    moving.set_position({-2.f, 0.f, 0.f});
    check_near(gains.at(moving_id), 0.125f,
               "movement composes with bus and fade");
    Audio::set_bus_volume("ambience", 1.f);
    moving.stop();
    other.stop();
    check(!moving.valid() && !other.valid(), "stopped handles go stale");
    moving.stop();  // twice is fine

    // A game's curve stays the game's curve. This one has no cliff at
    // the default range and a narrower pan than the library's, and the
    // library adds neither its cutoff nor its spread on top.
    sounds.load("call.wav", "call");
    Audio::VoiceConfig tuned;
    tuned.default_max_distance = 10.f;
    tuned.pan_spread = 1.f;
    tuned.attenuation = [](float d, float, float) {
        return 1.f / (1.f + (d / 10.f) * (d / 10.f));
    };
    tuned.pan = [](float side, float) { return 0.5f + 0.25f * side; };
    auto distant = Audio::play_voice_at("call", {20.f, 0.f, 0.f}, tuned);
    check_near(gains.at(sound_id("call")), 0.2f,
               "custom attenuation has no library cutoff past max");
    check_near(distant.gain().pan, 0.75f, "custom pan law isn't respread");
    distant.stop();
    tuned.pan = {};
    tuned.pan_spread = 0.5f;
    distant = Audio::play_voice_at("call", {5.f, 0.f, 0.f}, tuned);
    check_near(distant.gain().pan, 0.75f,
               "pan_spread narrows the default pan");
    distant.stop();

    // Staleness on reuse, in each form it can take. First the slot
    // itself is reused after a stop, which is the case a bare index
    // would get wrong.
    sounds.load("solo.wav", "solo");
    auto first = Audio::play_voice_at("solo", {0.f, 0.f, -2.f});
    first.stop();
    auto second = Audio::play_voice_at("solo", {0.f, 0.f, -4.f});
    check(first.slot == second.slot && first.generation != second.generation,
          "the slot is reused under a new generation");
    first.set_position({0.f, 0.f, -1.f});
    first.stop();
    check(second.valid(), "a stale handle can't stop its successor");
    check_near(second.gain().distance, 4.f,
               "a stale handle can't move its successor");
    // Then the instance is reused while it's still playing, because
    // this sound has no aliases to overlap with.
    auto third = Audio::play_voice_at("solo", {0.f, 0.f, -2.f});
    check(!second.valid() && third.valid(),
          "reusing a busy instance stales the earlier voice");
    sounds.play("solo");
    check(!third.valid(), "a direct play stales the voice holding it");
    check_near(gains.at(sound_id("solo")), 1.f,
               "a plain play drops the old spatial gain");
    check_near(pans.at(sound_id("solo")), 0.5f,
               "a plain play drops the old pan");

    check(!Audio::play_voice_at("missing", {0.f, 0.f, 0.f}).valid(),
          "an unknown voice starts nothing");
    Audio::VoiceConfig bad_layer;
    bad_layer.layers.push_back({"missing_layer", {}});
    check(!Audio::play_voice_at("solo", {0.f, 0.f, -2.f}, bad_layer).valid(),
          "an unknown layer starts nothing");
    check(sounds.is_playing("solo"),
          "a voice that can't start stops nothing that was playing");
    Audio::VoiceConfig same_layer;
    same_layer.layers.push_back({"solo", {}});
    check(!Audio::play_voice_at("solo", {0.f, 0.f, -2.f}, same_layer).valid(),
          "one instance can't be both the voice and its layer");

    // A phrase that ends on its own retires on the tick, while a paused
    // one only looks finished and must survive.
    auto phrase = Audio::play_voice_at("solo", {0.f, 0.f, -2.f});
    phrase.pause();
    tick();
    check(phrase.valid(), "a paused voice isn't retired as finished");
    phrase.resume();
    tick();
    check(phrase.valid() && phrase.is_playing(), "resume keeps the voice");
    playing.erase(sound_id("solo"));  // the phrase ended in the mixer
    tick();
    check(!phrase.valid(), "a finished phrase retires its handle");

    // Ambient music from a point. It starts silent out of range rather
    // than refusing, and the stream loops in the backend.
    music.load_on_bus("torch.ogg", "torch", "ambience");
    Audio::VoiceConfig torch_config;
    torch_config.default_max_distance = 10.f;
    auto torch = Audio::start_ambient_loop("torch", {0.f, 0.f, -30.f},
                                           torch_config);
    check(torch.valid() && music.get("torch").looping,
          "a distant ambient stream starts and loops");
    check_near(gains.at(music_id("torch")), 0.f, "it starts silent");
    torch.set_position({2.f, 0.f, 0.f});
    check_near(gains.at(music_id("torch")), 0.5f,
               "the loop is heard once it's in range");
    check(raylib_channels(music_id("torch")).right > 0.f,
          "music pan gets the same backend conversion as sounds");
    torch.stop();
    torch.stop();
    check(!music.is_playing("torch"), "stopping a loop is safe twice");

    // An extended source whose policy belongs to the game. The library
    // only asks where the loop is heard from, so this callback can pick
    // the strongest reachable sample rather than the nearest one, and
    // it can also say that nothing should be heard right now.
    music.load_on_bus("river.ogg", "river", "ambience");
    bool river_audible = true;
    float far_strength = 1.f;
    auto river = Audio::start_ambient_loop(
        "river",
        [&](const Audio::Listener &listener)
            -> std::optional<afterhours::Vector3Type> {
            if (!river_audible) return std::nullopt;
            const std::vector<std::pair<afterhours::Vector3Type, float>>
                samples{{{0.f, 0.f, -2.f}, 0.1f},
                        {{0.f, 0.f, -5.f}, far_strength}};
            std::optional<afterhours::Vector3Type> best;
            float best_strength = -1.f;
            for (const auto &[point, strength] : samples) {
                const float d = Audio::spatial_gain(listener, point, 100.f)
                                    .distance;
                const float heard = strength / std::max(d, 0.001f);
                if (heard > best_strength) {
                    best_strength = heard;
                    best = point;
                }
            }
            return best;
        },
        torch_config);
    check(river.position() && river.position()->z == -5.f,
          "the game picks the strongest sample, not the nearest");
    const int river_plays = play_calls[music_id("river")];
    far_strength = 0.01f;
    tick();
    check(river.position() && river.position()->z == -2.f,
          "the tick re-asks the game and the sample can change");
    river_audible = false;
    tick();
    check(river.valid() && gains.at(music_id("river")) == 0.f,
          "no sample silences the loop without ending it");
    river_audible = true;
    tick();
    check(gains.at(music_id("river")) > 0.f,
          "the loop comes back when a sample returns");
    check(play_calls[music_id("river")] == river_plays,
          "sample changes never restart the stream");
    river.stop();

    // Synchronized layers are the distant-blending seam. The game gives
    // each recording its own curve of distance, the library starts them
    // together, and crossing the blend only moves gains.
    sounds.load("near.wav", "phrase_near");
    sounds.load("far.wav", "phrase_far");
    Audio::VoiceConfig blended;
    blended.attenuation = [](float, float, float) { return 1.f; };
    blended.gain = [](float d) { return std::clamp(1.f - d / 20.f, 0.f, 1.f); };
    blended.layers.push_back(
        {"phrase_far",
         [](float d) { return std::clamp(d / 20.f, 0.f, 1.f); }});
    Audio::clear_play_log();
    auto phrase_blend =
        Audio::play_voice_at("phrase_near", {0.f, 0.f, 0.f}, blended);
    check_near(gains.at(sound_id("phrase_near")), 1.f, "near layer up close");
    check_near(gains.at(sound_id("phrase_far")), 0.f, "far layer down close");
    phrase_blend.set_position({0.f, 0.f, -10.f});
    check_near(gains.at(sound_id("phrase_near")), 0.5f, "layers meet midway");
    check_near(gains.at(sound_id("phrase_far")), 0.5f, "far layer meets too");
    phrase_blend.set_position({0.f, 0.f, -20.f});
    tick();
    check_near(gains.at(sound_id("phrase_near")), 0.f, "near layer done far");
    check_near(gains.at(sound_id("phrase_far")), 1.f, "far layer carries it");
    check(play_calls[sound_id("phrase_near")] == 1 &&
              play_calls[sound_id("phrase_far")] == 1,
          "the blend never restarts the phrase");
    check(Audio::play_log().size() == 2,
          "one record per layer, and movement adds none");
    // Pausing or stopping by one instance's name must keep the layers
    // together, because they're one phrase to everything above this.
    sounds.pause("phrase_far");
    check(!sounds.is_playing("phrase_near"), "a layer pause pauses the voice");
    tick();
    check(phrase_blend.valid(), "the paused blend survives the tick");
    phrase_blend.resume();
    sounds.stop("phrase_far");
    check(!phrase_blend.valid() && !sounds.is_playing("phrase_near"),
          "stopping a layer stops the whole voice");

    // A looping sound restarts its layers with it, and the restart
    // isn't a new play in the log.
    sounds.load("wind.wav", "wind");
    sounds.load("wind_far.wav", "wind_far");
    Audio::VoiceConfig wind_config;
    wind_config.layers.push_back({"wind_far", {}});
    Audio::clear_play_log();
    auto wind = Audio::start_ambient_loop("wind", {0.f, 0.f, -2.f},
                                          wind_config);
    playing.erase(sound_id("wind"));
    tick();
    check(sounds.is_playing("wind") && sounds.is_playing("wind_far"),
          "a sound loop restarts");
    check(play_calls[sound_id("wind")] == 2 &&
              play_calls[sound_id("wind_far")] == 2,
          "its layers restart with it, in step");
    check(Audio::play_log().size() == 2, "loop restarts add no records");
    wind.stop();

    // Every play path gets a timestamp from the same clock.
    float fake_now = 12.5f;
    Audio::set_play_clock([&] { return fake_now; });
    Audio::clear_play_log();
    sounds.play("blip");
    fake_now = 13.f;
    music.play("torch");
    fake_now = 14.25f;
    auto timed = Audio::play_voice_at("solo", {0.f, 0.f, -2.f});
    check(Audio::play_log().size() == 3, "three plays recorded");
    if (Audio::play_log().size() == 3) {
        check_near(Audio::play_log()[0].time, 12.5f, "sound timestamped");
        check_near(Audio::play_log()[1].time, 13.f, "music timestamped");
        check_near(Audio::play_log()[2].time, 14.25f, "voice timestamped");
    }
    timed.stop();
    music.stop("torch");
    Audio::set_play_clock({});
    Audio::clear_play_log();
    sounds.play("blip");
    sounds.play("blip");
    check(Audio::play_log().size() == 2 &&
              Audio::play_log()[0].time >= 0.f &&
              Audio::play_log()[1].time >= Audio::play_log()[0].time,
          "the default clock is monotonic and starts near zero");

    // Headless audio is one library switch. Whatever was playing
    // stops, and after that no play path reaches the backend, while
    // recording and voices keep answering a test's questions.
    auto headless_loop = Audio::start_ambient_loop("river", {0.f, 0.f, -2.f});
    check(music.is_playing("river"), "the loop plays before the switch");
    Audio::set_audio_enabled(false);
    check(!Audio::audio_enabled() && !music.is_playing("river"),
          "turning audio off stops what's playing");
    Audio::clear_play_log();
    const std::map<unsigned int, int> plays_before = play_calls;
    sounds.play("blip");
    Audio::play_at("blip", {0.f, 0.f, -2.f});
    music.play("torch");
    auto silent = Audio::play_voice_at("solo", {0.f, 0.f, -2.f});
    tick();
    check(play_calls == plays_before,
          "no sound, stream, one-shot, or voice reaches the backend");
    check(Audio::play_log().size() == 4,
          "a test can still see what would have played");
    check(silent.valid() && headless_loop.valid(),
          "silent voices aren't retired as finished");
    silent.set_position({5.f, 0.f, 0.f});
    check_near(silent.gain().pan, 1.f, "silent voices still evaluate");
    Audio::set_audio_enabled(true);
    tick();
    check(silent.is_playing() && music.is_playing("river"),
          "live voices and loops start when audio returns");
    check(play_calls[sound_id("blip")] == plays_before.at(sound_id("blip")),
          "a missed one-shot isn't replayed");
    silent.stop();
    headless_loop.stop();

    // The older machinery around a voice has to keep its meaning. A
    // stop-fade on the instance ends the voice, a paused alias doesn't
    // look available to the prefix policy, and an exact-name voice
    // doesn't wander into the pool.
    auto fading = Audio::play_voice_at("solo", {0.f, 0.f, -2.f});
    Audio::stop_with_fade("solo", 0.1f);
    systems.run(0.2f);
    check(!fading.valid(), "a stop-fade ends the voice it fades");
    Audio::VoiceConfig exact;
    exact.prefer_alias = false;
    auto held = Audio::play_voice_at("chirp", {0.f, 0.f, -2.f}, exact);
    held.pause();
    sounds.play_first_available_match("chirp");
    check(held.valid(), "a paused voice isn't available to a prefix play");
    held.stop();
    auto exact_voice = Audio::play_voice_at("chirp", {0.f, 0.f, -2.f}, exact);
    check(exact_voice.instance_name() == "chirp",
          "prefer_alias off addresses the exact name");
    exact_voice.stop();

    sounds.unload_all();
    music.unload_all();
    std::printf("%d/%d spatial voice checks passed\n", checks - failures,
                checks);
    return failures ? 1 : 0;
}

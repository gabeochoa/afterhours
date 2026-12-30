#define FMT_HEADER_ONLY
#include <afterhours/src/plugins/sound_system.h>

#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <vector>

namespace {
std::map<unsigned int, float> sound_gains;
std::map<unsigned int, float> sound_pans;
std::map<unsigned int, float> sound_pitches;
std::map<unsigned int, float> music_gains;
std::set<unsigned int> playing;
std::set<unsigned int> music_playing;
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
}

namespace raylib {
Sound LoadSound(const char *) {
    Sound s{};
    s.frameCount = next_id++;
    sound_gains[s.frameCount] = 1.f;
    return s;
}
Sound LoadSoundFromWave(Wave) {
    Sound s{};
    s.frameCount = next_id++;
    sound_gains[s.frameCount] = 1.f;
    return s;
}
Sound LoadSoundAlias(Sound src) {
    Sound s{};
    s.frameCount = next_id++;
    sound_gains[s.frameCount] = sound_gains[src.frameCount];
    return s;
}
void UnloadSoundAlias(Sound) {}
void UnloadSound(Sound) {}
void SetSoundVolume(Sound s, float v) { sound_gains[s.frameCount] = v; }
void SetSoundPan(Sound s, float p) { sound_pans[s.frameCount] = p; }
void SetSoundPitch(Sound s, float p) { sound_pitches[s.frameCount] = p; }
void PlaySound(Sound s) { playing.insert(s.frameCount); }
void StopSound(Sound s) { playing.erase(s.frameCount); }
void PauseSound(Sound s) { playing.erase(s.frameCount); }
void ResumeSound(Sound s) { playing.insert(s.frameCount); }
bool IsSoundPlaying(Sound s) { return playing.contains(s.frameCount); }

Music LoadMusicStream(const char *) {
    Music m{};
    m.frameCount = next_id++;
    music_gains[m.frameCount] = 1.f;
    return m;
}
void SetMusicVolume(Music m, float v) { music_gains[m.frameCount] = v; }
void UnloadMusicStream(Music) {}
void PlayMusicStream(Music m) { music_playing.insert(m.frameCount); }
void StopMusicStream(Music m) { music_playing.erase(m.frameCount); }
bool IsMusicStreamPlaying(Music m) {
    return music_playing.contains(m.frameCount);
}
void UpdateMusicStream(Music) {}
void SetMusicPan(Music, float) {}
void SetMusicPitch(Music, float) {}
void PauseMusicStream(Music m) { music_playing.erase(m.frameCount); }
void ResumeMusicStream(Music m) { music_playing.insert(m.frameCount); }
}

int main() {
    using Audio = afterhours::sound_system;
    auto &sounds = Audio::SoundLibrary::get();
    auto &music = Audio::MusicLibrary::get();

    Audio::set_master_volume(1.f);
    Audio::set_sound_volume(1.f);
    Audio::set_music_volume(1.f);
    Audio::set_recording(true);
    Audio::clear_play_log();

    sounds.load_on_bus("bird.wav", "bird", "ambience");
    music.load_on_bus("song.ogg", "song", "music");
    Audio::set_master_volume(0.5f);
    Audio::set_sound_volume(0.8f);
    Audio::set_bus_volume("ambience", 0.5f);
    check_near(sound_gains.at(sounds.get("bird").frameCount), 0.2f,
               "bus gain = master 0.5 * effects 0.8 * ambience 0.5");
    check_near(Audio::get_bus_volume("ambience"), 0.5f, "bus volume reads back");
    check_near(music_gains.at(music.get("song").frameCount), 0.5f,
               "music unaffected by ambience bus (master only)");
    Audio::set_bus_volume("music", 0.25f);
    check_near(music_gains.at(music.get("song").frameCount), 0.125f,
               "music bus composes with master");
    Audio::set_master_volume(1.f);
    Audio::set_bus_volume("ambience", 1.f);
    Audio::set_bus_volume("music", 1.f);

    Audio::Listener listener;
    listener.position = {0.f, 0.f, 0.f};
    listener.forward = {0.f, 0.f, -1.f};
    listener.up = {0.f, 1.f, 0.f};
    auto ahead = Audio::spatial_gain(listener, {0.f, 0.f, -2.f}, 10.f);
    check_near(ahead.volume, 0.5f, "inverse falloff at 2m (ref 1m)");
    check_near(ahead.pan, 0.5f, "ahead pans centre");
    auto right = Audio::spatial_gain(listener, {5.f, 0.f, 0.f}, 10.f);
    check_near(right.volume, 0.2f, "inverse falloff at 5m");
    check_near(right.pan, 1.f, "hard right pans to 1");
    auto left = Audio::spatial_gain(listener, {-5.f, 0.f, 0.f}, 10.f);
    check_near(left.pan, 0.f, "hard left pans to 0");
    auto far = Audio::spatial_gain(listener, {0.f, 0.f, -20.f}, 10.f);
    check_near(far.volume, 0.f, "silent beyond max distance");
    auto near = Audio::spatial_gain(listener, {0.f, 0.f, -0.5f}, 10.f);
    check_near(near.volume, 1.f, "full volume inside reference distance");

    Audio::set_listener(listener);
    sounds.set_range("bird", 10.f);
    check(Audio::play_at("bird", {0.f, 0.f, -2.f}), "play_at in range plays");
    check_near(sound_gains.at(sounds.get("bird").frameCount), 0.4f,
               "play_at volume = effects 0.8 * falloff 0.5");
    check_near(sound_pans.at(sounds.get("bird").frameCount), 0.5f,
               "backend received pan");
    check(sounds.is_playing("bird"), "play_at sound is playing");
    check(Audio::play_log().size() == 1, "play_at logged one record");
    if (Audio::play_log().size() == 1) {
        const auto &rec = Audio::play_log().front();
        check(rec.name == "bird" && rec.bus == "ambience", "record names sound+bus");
        check_near(rec.volume, 0.4f, "record volume = effects 0.8 * falloff 0.5");
        check_near(rec.pan, 0.5f, "record pan centred ahead");
        check(rec.position.has_value(), "play_at record position is set");
        if (rec.position) {
            check_near(rec.position->x, 0.f, "record position x round-trips");
            check_near(rec.position->y, 0.f, "record position y round-trips");
            check_near(rec.position->z, -2.f, "record position z round-trips");
        }
    }
    check(!Audio::play_at("bird", {0.f, 0.f, -20.f}),
          "play_at out of range plays nothing");
    check(!Audio::play_at("missing", {0.f, 0.f, 0.f}),
          "play_at unknown sound returns false");
    check(Audio::play_log().size() == 1, "out-of-range play not logged as played");

    sounds.load_pool("chirp.wav", "chirp", 3, "ambience");
    check(sounds.contains("chirp"), "pool base registered");
    check(sounds.contains("chirp_a0") && sounds.contains("chirp_a1") &&
              sounds.contains("chirp_a2"),
          "pool aliases registered");
    Audio::clear_play_log();
    sounds.play_loaded("chirp_a1");
    check(sounds.is_playing("chirp_a1"), "pool alias play is playing");
    check(Audio::expect_sound_played("chirp_a1"), "pool alias play logged");
    check(Audio::play_log().size() == 1 &&
              !Audio::play_log().front().position.has_value(),
          "plain play record position is unset");

    Audio::clear_play_log();
    music.play("song");
    check(Audio::play_log().size() == 1 &&
              !Audio::play_log().front().position.has_value(),
          "music play record position is unset");

    // Prefix-policy plays must record too (they bypass play()).
    Audio::clear_play_log();
    sounds.play_random_match("chirp");
    check(Audio::play_log().size() == 1 &&
              Audio::play_log().front().name.rfind("chirp", 0) == 0,
          "play_random_match logged with prefix name");
    Audio::clear_play_log();
    sounds.play_first_available_match("chirp");
    check(Audio::play_log().size() == 1 &&
              Audio::play_log().front().name.rfind("chirp", 0) == 0,
          "play_first_available_match logged with prefix name");
    Audio::clear_play_log();
    sounds.play_if_none_playing("chirp");
    check(Audio::play_log().size() <= 1, "play_if_none_playing logs at most once");
    if (Audio::play_log().size() == 1) {
        check(Audio::play_log().front().name.rfind("chirp", 0) == 0,
              "play_if_none_playing logged with prefix name");
    }
    Audio::clear_play_log();
    sounds.play_random_match("no_such_prefix");
    check(Audio::play_log().empty(), "no-match policy play logs nothing");

    const std::vector<float> samples(441, 0.25f);
    check(sounds.add_samples("beep_gen", samples, 44100, 1, "effects"),
          "add_samples registers generated sound");
    check(sounds.contains("beep_gen"), "generated sound is in the library");
    check(!sounds.add_samples("beep_gen", samples, 44100),
          "duplicate generated registration rejected");
    check_near(sound_gains.at(sounds.get("beep_gen").frameCount), 0.8f,
               "generated sound got category gain at registration");
    auto direct = afterhours::load_sound_from_samples(samples, 44100, 1);
    check(sounds.add("beep_direct", direct), "load_sound_from_samples + add");
    check(afterhours::load_sound_from_samples({}, 44100).frameCount == 0,
          "empty samples return an empty sound");
    Audio::clear_play_log();
    sounds.play("beep_gen");
    check(sounds.is_playing("beep_gen"), "generated sound play is playing");
    check(Audio::play_count("beep_gen") == 1, "generated sound play logged");

    check(sounds.is_playing("beep_gen"), "played generated sound is playing");
    sounds.pause("beep_gen");
    check(!sounds.is_playing("beep_gen"), "pause stops playback state");
    sounds.resume("beep_gen");
    check(sounds.is_playing("beep_gen"), "resume restarts playback state");
    sounds.stop("beep_gen");
    check(!sounds.is_playing("beep_gen"), "stop ends playback state");

    Audio::set_recording(false);
    Audio::clear_play_log();
    sounds.play("beep_gen");
    check(Audio::play_log().empty(), "no logging while recording is off");
    Audio::set_recording(true);

    const char *wav_path = "/tmp/afterhours_audio_plugin_test.wav";
    check(afterhours::export_wav(wav_path, samples, 44100, 1),
          "export_wav writes a file");
    if (std::FILE *f = std::fopen(wav_path, "rb")) {
        char header[4] = {};
        const size_t read = std::fread(header, 1, 4, f);
        check(read == 4 && header[0] == 'R' && header[1] == 'I',
              "exported file starts with RIFF");
        std::fclose(f);
    } else {
        check(false, "exported wav opens");
    }
    check(!afterhours::export_wav(wav_path, {}, 44100),
          "export_wav rejects empty samples");

    Audio::set_master_volume(1.f);
    Audio::set_sound_volume(1.f);
    Audio::set_music_volume(1.f);
    Audio::set_bus_volume("ambience", 1.f);
    Audio::set_bus_volume("music", 1.f);
    sounds.load_on_bus("loop.wav", "amb_loop", "ambience");
    music.load_on_bus("loop.ogg", "amb_song", "music");
    // Fades advance only through the registered systems, like a real host:
    // no hand-pumped library update in this section.
    afterhours::SystemManager fade_systems;
    Audio::register_update_systems(fade_systems);
    auto tick_fades = [&](float dt) { fade_systems.run(dt); };
    const unsigned int amb_id = sounds.get("amb_loop").frameCount;
    const unsigned int song_id = music.get("amb_song").frameCount;

    sounds.play("amb_loop");
    check(sounds.is_playing("amb_loop"), "loop sound is playing");
    sounds.set_fade_level("amb_loop", 0.f);
    check_near(sound_gains.at(amb_id), 0.f, "set_fade_level 0 silences the loop");
    sounds.fade_to("amb_loop", 1.f, 2.f);
    tick_fades(1.f);
    check_near(sounds.fade_level("amb_loop"), 0.5f, "fade up mid-value (level)");
    check_near(sound_gains.at(amb_id), 0.5f, "fade up mid-value (gain)");
    tick_fades(1.f);
    check_near(sounds.fade_level("amb_loop"), 1.f, "fade up completes");
    check_near(sound_gains.at(amb_id), 1.f, "fade up gain reaches bus volume");

    sounds.fade_to("amb_loop", 0.25f, 1.f);
    tick_fades(0.5f);
    check_near(sounds.fade_level("amb_loop"), 0.625f, "fade down mid-value");
    check_near(sound_gains.at(amb_id), 0.625f, "fade down gain tracks level");
    tick_fades(0.5f);
    check_near(sounds.fade_level("amb_loop"), 0.25f, "fade down completes");

    sounds.fade_to("amb_loop", 0.75f, 0.f);
    check_near(sounds.fade_level("amb_loop"), 0.75f,
               "zero-duration fade applies instantly");
    check_near(sound_gains.at(amb_id), 0.75f, "instant fade gain applied");

    Audio::set_bus_volume("ambience", 0.5f);
    check_near(sound_gains.at(amb_id), 0.375f,
               "bus change re-applies under the fade gain");
    sounds.fade_to("amb_loop", 0.5f, 1.f);
    tick_fades(1.f);
    check_near(sound_gains.at(amb_id), 0.25f,
               "fade completes under bus gain (0.5 bus x 0.5 fade)");
    Audio::set_bus_volume("ambience", 1.f);
    check_near(sound_gains.at(amb_id), 0.5f, "bus restore keeps the fade gain");

    sounds.stop_with_fade("amb_loop", 1.f);
    tick_fades(0.5f);
    check(sounds.is_playing("amb_loop"), "voice keeps playing mid stop-fade");
    check_near(sounds.fade_level("amb_loop"), 0.25f, "stop-fade mid-value");
    tick_fades(0.5f);
    check(!sounds.is_playing("amb_loop"), "stop_with_fade stops the voice at 0");
    check_near(sounds.fade_level("amb_loop"), 1.f, "fade resets after stop");

    sounds.play("amb_loop");
    sounds.stop_with_fade("amb_loop", 0.f);
    check(!sounds.is_playing("amb_loop"),
          "zero-duration stop_with_fade stops immediately");

    sounds.fade_to("missing_loop", 0.f, 1.f);
    check_near(sounds.fade_level("missing_loop"), 1.f,
               "fade on unknown name is a no-op");

    sounds.play("amb_loop");
    Audio::fade_to("amb_loop", 0.5f, 1.f);
    tick_fades(1.f);
    check_near(Audio::fade_level("amb_loop"), 0.5f,
               "sound_system::fade_to routes to the sound library");
    Audio::stop_with_fade("amb_loop", 0.f);
    check(!sounds.is_playing("amb_loop"), "routed stop_with_fade stops sound");

    music.play("amb_song");
    check(music.is_playing("amb_song"), "music loop is playing");
    music.set_fade_level("amb_song", 0.f);
    check_near(music_gains.at(song_id), 0.f, "music set_fade_level 0 silences");
    music.fade_to("amb_song", 1.f, 2.f);
    tick_fades(1.f);
    check_near(music.fade_level("amb_song"), 0.5f,
               "music fade up mid-value (level)");
    check_near(music_gains.at(song_id), 0.5f, "music fade up mid-value (gain)");
    tick_fades(1.f);
    check_near(music_gains.at(song_id), 1.f, "music fade up completes");
    Audio::set_bus_volume("music", 0.5f);
    music.fade_to("amb_song", 0.5f, 1.f);
    tick_fades(1.f);
    check_near(music_gains.at(song_id), 0.25f,
               "music fade composes with bus gain");
    Audio::set_bus_volume("music", 1.f);
    Audio::fade_to("amb_song", 1.f, 0.f);
    check_near(Audio::fade_level("amb_song"), 1.f,
               "sound_system::fade_to routes to the music library");
    Audio::stop_with_fade("amb_song", 1.f);
    tick_fades(1.f);
    check(!music.is_playing("amb_song"), "music stop_with_fade stops the stream");
    check_near(music.fade_level("amb_song"), 1.f, "music fade resets after stop");

    // The mixer hears a clamped pan, so the record a headless test reads
    // has to carry the same value rather than the caller's 2 or -1.
    Audio::clear_play_log();
    sounds.play_loaded("bird", 1.f, 2.f);
    check(Audio::play_log().size() == 1, "hard-right play logged");
    if (Audio::play_log().size() == 1)
        check_near(Audio::play_log().front().pan, 1.f,
                   "record pan clamps to hard right");
    check_near(sound_pans.at(sounds.get("bird").frameCount), 0.f,
               "backend heard hard right in its own convention");
    Audio::clear_play_log();
    sounds.play_loaded("bird", 1.f, -1.f);
    if (Audio::play_log().size() == 1)
        check_near(Audio::play_log().front().pan, 0.f,
                   "record pan clamps to hard left");

    sounds.unload_all();
    music.unload_all();
    std::printf("%d/%d audio plugin checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}

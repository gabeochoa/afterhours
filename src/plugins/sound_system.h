#pragma once

#include "../config.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../ecs.h"
#include "../library.h"
#include "../singleton.h"
#include "audio_helpers.h"

// The types and the calls, with the libraries, fades, spatial voices
// and systems themselves in sound_system_impl.h. What stays inline is
// what a caller touches constantly and a compiler would not thank us
// for hiding: library lookups, bus and volume reads, the voice handle's
// forwards, the thin play and fade overloads, and <chrono>, which the
// caption clock's default lambda still names in a field initializer.

namespace afterhours {

struct sound_system : developer::Plugin {
    struct PlayRecord {
        std::string name;
        std::string bus;
        float volume = 1.f;
        // Logical pan throughout sound_system: 0 is left, 0.5 is center,
        // and 1 is right. The backend conversion happens only when the
        // library sends the value to the mixer (see backend_pan).
        float pan = 0.5f;
        float pitch = 1.f;
        std::optional<Vector3Type> position;
        // Seconds on the play clock (set_play_clock), stamped by
        // record_play so every play path gets one. The default clock
        // starts near zero when it's first read.
        float time = 0.f;
    };

    struct Listener {
        Vector3Type position;
        Vector3Type forward;
        Vector3Type up;
        Listener()
            : position{0.f, 0.f, 0.f}, forward{0.f, 0.f, -1.f}, up{0.f, 1.f, 0.f} {}
        Listener(Vector3Type pos, Vector3Type fwd,
                 Vector3Type up_vec = Vector3Type{0.f, 1.f, 0.f})
            : position(pos), forward(fwd), up(up_vec) {}
    };

    struct SpatialGain {
        float volume = 0.f;
        float pan = 0.5f;  // logical: 0 left, 0.5 center, 1 right
        float distance = 0.f;
        // Signed position along the listener's right vector: -1 is hard
        // left, 0 is straight ahead or behind, +1 is hard right. Games
        // that bring their own pan law read this instead of undoing pan.
        float side = 0.f;
    };

    // Convert a logical pan (0 left, 1 right) to the mixer's own
    // convention. The two real backends disagree, which is why this
    // exists at all. Raylib 5.5's MixAudioFrames sets `left = pan` and
    // `right = 1 - pan`, so a raw 1 is full left there, while the sokol
    // mixer in audio_helpers.h uses cos(pan*pi/2) for the left channel,
    // making 1 full right. The thin SetSoundPan-style wrappers keep
    // their backend-native meaning. Only sound_system converts, so a
    // game that already compensated at the wrapper layer isn't flipped
    // a second time.
    static float backend_pan(float logical_pan);

    static SpatialGain spatial_gain(const Listener &listener,
                                    const Vector3Type &source,
                                    float max_distance,
                                    float reference_distance = 1.f);

    // One extra sample that plays in step with a voice's main instance.
    // The library starts every layer in the same call and after that
    // only moves gains, so a game can crossfade between recordings as
    // distance changes without restarting the phrase. Which samples to
    // layer and what curve to give each one stays sound design, which
    // is why gain is the game's function of distance. An empty gain
    // means 1. This is the uniform seam on purpose: raylib processors
    // take no user data, so there's no honest per-voice filter to offer
    // across backends.
    struct VoiceLayer {
        std::string name;
        std::function<float(float distance)> gain;
    };

    struct VoiceConfig {
        float base_volume = 1.f;
        // A per-sound set_range wins over this, the same as play_at.
        float default_max_distance = 50.f;
        float reference_distance = 1.f;
        float pitch = 1.f;
        float pan_spread = 1.f;  // 0 keeps it centered, 1 allows hard pan
        // When either callback is set, it's authoritative. The library
        // doesn't apply its own cutoff or spread on top, because a game
        // that tuned 1/(1+(d/falloff)^2) shouldn't silently get
        // reference/distance with a cliff at max_distance instead.
        // attenuation returns a gain, pan returns a logical pan.
        std::function<float(float distance, float max_distance,
                            float reference_distance)>
            attenuation;
        std::function<float(float side, float distance)> pan;
        // Distance weight for the main instance, for layer crossfades.
        std::function<float(float distance)> gain;
        std::vector<VoiceLayer> layers;
        // Pick a free pool alias (name_a0, ...) when one exists. Turning
        // this off addresses the exact name, reusing it if it's busy.
        bool prefer_alias = true;
    };

    // The game supplies the point an extended source is heard from.
    // The callback gets the listener and can return the nearest point,
    // the strongest reachable sample, or nothing when no sample should
    // be heard right now, which silences the voice without ending it.
    using SpatialSample =
        std::function<std::optional<Vector3Type>(const Listener &)>;

    // A playing spatial voice: one main instance plus its layers. The
    // handle names a slot and a generation, and reusing the slot or
    // the underlying instance bumps past it. An old handle then reports
    // invalid and every call on it does nothing, rather than moving
    // whatever voice took its place.
    struct VoiceHandle {
        std::uint64_t slot = 0;
        std::uint64_t generation = 0;

        [[nodiscard]] bool valid() const {
            return sound_system::voice_valid(*this);
        }
        [[nodiscard]] explicit operator bool() const { return valid(); }
        [[nodiscard]] bool is_playing() const {
            return sound_system::voice_is_playing(*this);
        }
        // The actual instance chosen for the main sample, such as
        // "chirp_a1". Empty once the handle is stale.
        [[nodiscard]] std::string instance_name() const {
            return sound_system::voice_instance_name(*this);
        }
        [[nodiscard]] std::optional<Vector3Type> position() const {
            return sound_system::voice_position(*this);
        }
        // The last evaluation: attenuation before base volume and layer
        // weights, logical pan, distance, and side.
        [[nodiscard]] SpatialGain gain() const {
            return sound_system::voice_gain(*this);
        }
        // Move the source and re-apply gain and pan now. On a voice
        // driven by a sample callback this detaches the callback, so
        // the manual point isn't overwritten on the next frame.
        void set_position(Vector3Type position) const {
            sound_system::voice_set_position(*this, position);
        }
        void pause() const { sound_system::voice_pause(*this, true); }
        void resume() const { sound_system::voice_pause(*this, false); }
        // Safe on a stale handle and safe to call twice.
        void stop() const { sound_system::voice_stop(*this); }
        bool operator==(const VoiceHandle &) const = default;
    };

    struct FadeUpdateSystem;

    SINGLETON_CLASS_FWD(SoundLibrary)
    struct SoundLibrary {
        SINGLETON(SoundLibrary)

        [[nodiscard]] SoundType &get(const std::string &name) {
            return impl.get(name);
        }
        [[nodiscard]] const SoundType &get(const std::string &name) const {
            return impl.get(name);
        }
        using Handle = Library<SoundType>::Handle;
        [[nodiscard]] Handle intern(const std::string &name) {
            return impl.intern(name);
        }
        [[nodiscard]] SoundType &get(Handle handle) {
            return impl.get(handle);
        }
        [[nodiscard]] const SoundType &get(Handle handle) const {
            return impl.get(handle);
        }
        [[nodiscard]] bool contains(Handle handle) const {
            return impl.contains(handle);
        }
        [[nodiscard]] bool contains(const std::string &name) const {
            return impl.contains(name);
        }

        [[nodiscard]] std::string bus_of(const std::string &name) const {
            auto it = bus_by_name.find(name);
            return it == bus_by_name.end() ? std::string{"effects"}
                                           : it->second;
        }
        void set_bus(const std::string &name, const std::string &bus);
        void set_bus_volume(const std::string &bus, float volume);
        [[nodiscard]] float get_bus_volume(const std::string &bus) const {
            auto it = bus_volumes.find(bus);
            return it == bus_volumes.end() ? 1.f : it->second;
        }
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        [[nodiscard]] std::vector<std::string> known_buses() const;
#endif
        [[nodiscard]] float effective_volume(const std::string &name) const {
            return current_volume * get_master_volume() *
                   get_bus_volume(bus_of(name));
        }
        void apply_volume(const std::string &name);

        void load(const char *filename, const char *name) {
            load_on_bus(filename, name, bus_of(name));
        }
        void load_on_bus(const char *filename, const char *name,
                         const std::string &bus);
        bool add(const std::string &name, SoundType sound,
                 const std::string &bus = "effects");
        bool add_samples(const std::string &name,
                         std::span<const float> samples, int sample_rate,
                         int channels = 1,
                         const std::string &bus = "effects") {
            return add(name,
                       load_sound_from_samples(samples, sample_rate, channels),
                       bus);
        }
        void load_pool(const char *filename, const char *name, int copies,
                       const std::string &bus = "effects");

        void set_range(const std::string &name, float max_distance) {
            range_by_name[name] = max_distance;
        }
        [[nodiscard]] float range_of(const std::string &name,
                                     float fallback) const {
            auto it = range_by_name.find(name);
            return it == range_by_name.end() ? fallback : it->second;
        }

        // Closed captions: a sound name maps to accessibility text. Playing
        // the sound stamps the caption; last_caption() is the query UI uses.
        // No rendering here by design.
        static constexpr float DEFAULT_CAPTION_DURATION = 4.f;

        struct Caption {
            std::string text;
            float started_at = 0.f;
            float duration = DEFAULT_CAPTION_DURATION;
        };

        void set_caption(const std::string &name, const std::string &text,
                         float duration = DEFAULT_CAPTION_DURATION) {
            captions_[name] = Caption{text, 0.f, duration};
        }

        void clear_caption(const std::string &name) { captions_.erase(name); }

        [[nodiscard]] bool has_caption(const std::string &name) const {
            return captions_.contains(name);
        }

        // Seconds, for caption timestamps; tests inject a fake clock.
        void set_caption_clock(std::function<float()> clock) {
            caption_clock_ = std::move(clock);
        }

        [[nodiscard]] std::optional<Caption> last_caption() const;

        void note_played(const std::string &name);

        void play(const char *const name) { play_loaded(name); }

        void play_loaded(const std::string &name, float volume_scale = 1.f,
                         float pan = 0.5f, float pitch = 1.f,
                         bool positional = false,
                         Vector3Type position = Vector3Type{0.f, 0.f, 0.f});

        void stop(const std::string &name);
        void pause(const std::string &name);
        void resume(const std::string &name);
        [[nodiscard]] bool is_playing(const std::string &name);

        void fade_to(const std::string &name, float target, float seconds) {
            begin_fade(name, target, seconds, false);
        }
        void stop_with_fade(const std::string &name, float seconds) {
            begin_fade(name, 0.f, seconds, true);
        }
        void set_fade_level(const std::string &name, float level);
        [[nodiscard]] float fade_level(const std::string &name) const {
            return fade_gain(name);
        }

        void play_random_match(const std::string &prefix);

        void play_if_none_playing(const std::string &prefix);

        void play_first_available_match(const std::string &prefix);

        void update_volume(const float new_v);

        void unload_all();

        [[nodiscard]] float get_volume() const { return current_volume; }

       private:
        friend struct FadeUpdateSystem;
        friend struct sound_system;

        struct Fade {
            float level = 1.f;
            float from = 1.f;
            float to = 1.f;
            float duration = 0.f;
            float elapsed = 0.f;
            bool active = false;
            bool stop_at_end = false;
        };

        // Fade state only; advancement is FadeUpdateSystem's job (it calls
        // this once per frame when registered). No host should pump this.
        void advance_fades(float dt);

        [[nodiscard]] float fade_gain(const std::string &name) const {
            auto it = fades.find(name);
            return it == fades.end() ? 1.f : it->second.level;
        }
        void begin_fade(const std::string &name, float target, float seconds,
                        bool stop_at_end);

        float current_volume = 1.f;
        std::map<std::string, std::string> bus_by_name;
        std::map<std::string, float> bus_volumes;
        std::map<std::string, float> range_by_name;
        std::map<std::string, Fade> fades;
        std::map<std::string, Caption> captions_;
        std::optional<Caption> last_;
        std::function<float()> caption_clock_ = [] {
            return std::chrono::duration<float>(
                       std::chrono::steady_clock::now().time_since_epoch())
                .count();
        };

        [[nodiscard]] float now() const { return caption_clock_(); }

        struct SoundLibraryImpl : Library<SoundType> {
            virtual SoundType convert_filename_to_object(
                const char *, const char *filename) override;
            virtual void unload(SoundType sound) override;
        } impl;
    };

    SINGLETON_CLASS_FWD(MusicLibrary)
    struct MusicLibrary {
        SINGLETON(MusicLibrary)

        [[nodiscard]] MusicType &get(const std::string &name) {
            return impl.get(name);
        }
        [[nodiscard]] const MusicType &get(const std::string &name) const {
            return impl.get(name);
        }
        using Handle = Library<MusicType>::Handle;
        [[nodiscard]] Handle intern(const std::string &name) {
            return impl.intern(name);
        }
        [[nodiscard]] MusicType &get(Handle handle) {
            return impl.get(handle);
        }
        [[nodiscard]] const MusicType &get(Handle handle) const {
            return impl.get(handle);
        }
        [[nodiscard]] bool contains(Handle handle) const {
            return impl.contains(handle);
        }
        [[nodiscard]] bool contains(const std::string &name) const {
            return impl.contains(name);
        }
        [[nodiscard]] std::string bus_of(const std::string &name) const {
            auto it = bus_by_name.find(name);
            return it == bus_by_name.end() ? std::string{"music"} : it->second;
        }
        void set_bus_volume(const std::string &bus, float volume);
        [[nodiscard]] float get_bus_volume(const std::string &bus) const {
            auto it = bus_volumes.find(bus);
            return it == bus_volumes.end() ? 1.f : it->second;
        }
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        [[nodiscard]] std::vector<std::string> known_buses() const;
#endif
        [[nodiscard]] float effective_volume(const std::string &name) const {
            return current_volume * get_master_volume() *
                   get_bus_volume(bus_of(name));
        }
        void apply_volume(const std::string &name);
        void load(const char *filename, const char *name) {
            load_on_bus(filename, name, bus_of(name));
        }
        void load_on_bus(const char *filename, const char *name,
                         const std::string &bus);
        bool add(const std::string &name, MusicType music,
                 const std::string &bus = "music");

        void play(const std::string &name);
        void stop(const std::string &name);
        void pause(const std::string &name);
        void resume(const std::string &name);
        [[nodiscard]] bool is_playing(const std::string &name);

        void fade_to(const std::string &name, float target, float seconds) {
            begin_fade(name, target, seconds, false);
        }
        void stop_with_fade(const std::string &name, float seconds) {
            begin_fade(name, 0.f, seconds, true);
        }
        void set_fade_level(const std::string &name, float level);
        [[nodiscard]] float fade_level(const std::string &name) const {
            return fade_gain(name);
        }

        void update_volume(const float new_v);

        void unload_all();

        [[nodiscard]] float get_volume() const { return current_volume; }

        // Stream pumping only. Fade advancement is FadeUpdateSystem's job,
        // not this method's (it used to take a dt just to tick fades).
        void update();

       private:
        friend struct FadeUpdateSystem;
        friend struct sound_system;

        struct Fade {
            float level = 1.f;
            float from = 1.f;
            float to = 1.f;
            float duration = 0.f;
            float elapsed = 0.f;
            bool active = false;
            bool stop_at_end = false;
        };

        // Fade state only; advancement is FadeUpdateSystem's job.
        void advance_fades(float dt);

        [[nodiscard]] float fade_gain(const std::string &name) const {
            auto it = fades.find(name);
            return it == fades.end() ? 1.f : it->second.level;
        }
        void begin_fade(const std::string &name, float target, float seconds,
                        bool stop_at_end);

        float current_volume = 1.f;
        std::map<std::string, std::string> bus_by_name;
        std::map<std::string, float> bus_volumes;
        std::map<std::string, Fade> fades;

        struct MusicLibraryImpl : Library<MusicType> {
            virtual MusicType convert_filename_to_object(
                const char *, const char *filename) override;
            virtual void unload(MusicType music) override;
        } impl;
    };

    struct SoundEmitter : BaseComponent {
        int default_alias_copies = 4;
        struct AliasState {
            std::vector<std::string> names;
            size_t next_index = 0;
        };
        std::map<std::string, AliasState> alias_state_by_base;
    };

    struct PlaySoundRequest : BaseComponent {
        enum class Policy {
            Name,
            PrefixRandom,
            PrefixFirstAvailable,
            PrefixIfNonePlaying
        };

        Policy policy{Policy::Name};
        std::string name;
        std::string prefix;
        bool prefer_alias{true};

        PlaySoundRequest() = default;
        explicit PlaySoundRequest(const std::string &sound_name)
            : policy(Policy::Name), name(sound_name), prefer_alias(true) {}
        explicit PlaySoundRequest(const std::string &prefix, Policy policy_type)
            : policy(policy_type), prefix(prefix), prefer_alias(true) {}
    };

    struct SoundPlaybackSystem : System<PlaySoundRequest> {
        virtual void for_each_with(Entity &entity, PlaySoundRequest &req,
                                   float) override;

        static void ensure_alias_names(SoundEmitter *emitter,
                                       const std::string &base, int copies);

        static bool library_contains(const std::string &name) {
            return SoundLibrary::get().contains(name);
        }

        static void play_with_alias_or_name(SoundEmitter *emitter,
                                            const char *name,
                                            bool prefer_alias);
    };

    // Advances every in-flight fade on both libraries once per frame.
    // Libraries hold fade state + gain application only; this system is
    // the tick. Hosts get fades by registering update systems (below),
    // never by pumping a library update method by hand.
    struct FadeUpdateSystem : System<> {
        bool should_iterate() const override { return false; }
        void once(float dt) override;
    };

    // Re-evaluates every spatial voice once per frame. Listener moves
    // also re-evaluate immediately in the setters; this tick covers the
    // rest, meaning game sample callbacks whose world moved, layer
    // curves, sound loops that finished, and phrases that ended on
    // their own. It runs after fades so spatial gain composes with the
    // fade level for this frame.
    struct VoiceUpdateSystem : System<> {
        bool should_iterate() const override { return false; }
        void once(float) override;
    };

    // Pumps music streams once per frame. Fade advancement used to ride
    // along here (and inside MusicLibrary::update(dt)); it now lives in
    // FadeUpdateSystem so this system's one job is stream upkeep.
    struct MusicUpdateSystem : System<> {
        bool should_iterate() const override { return false; }
        void once(float) override;
    };

    static void add_singleton_components(Entity &entity);

    static void enforce_singletons(SystemManager &sm);

    static void register_update_systems(SystemManager &sm);

    template<typename SoundFileEnum>
    static void play_sound(SoundFileEnum sound_file,
                           const char *(*sound_to_str)(SoundFileEnum)) {
        const char *name = sound_to_str(sound_file);
        SoundLibrary::get().play(name);
    }

    template<typename SoundFileEnum>
    static void request_sound(Entity &entity, SoundFileEnum sound_file,
                              const char *(*sound_to_str)(SoundFileEnum)) {
        const char *name = sound_to_str(sound_file);
        entity.addComponent<PlaySoundRequest>(name);
    }

    // Moving the listener re-evaluates every live voice right away, so
    // a camera that turns between ticks doesn't leave yesterday's pan
    // on a playing call.
    static void set_listener(const Listener &listener);
    static void set_listener_position(Vector3Type position,
                                      Vector3Type forward = Vector3Type{0.f, 0.f, -1.f});
    [[nodiscard]] static const Listener &listener() { return listener_; }

    static bool play_at(const char *name, Vector3Type position,
                        float base_volume = 1.f,
                        float default_max_distance = 50.f,
                        float pitch = 1.f);

    // Start a sound or stream as a spatial voice the game can keep moving. Unlike
    // play_at, a voice starts even out of range, at zero gain, because
    // its source or the listener may bring it into range mid-phrase. The
    // library picks a free pool alias when the sound has aliases, so
    // the same sample can overlap with itself. When every instance is
    // busy it reuses the voice that started earliest, and that voice's
    // handle goes stale. A name in neither library, or a layer that
    // doesn't exist, starts nothing and returns a stale handle.
    static VoiceHandle play_voice_at(const char *name, Vector3Type position) {
        return play_voice_at(name, position, VoiceConfig{});
    }
    static VoiceHandle play_voice_at(const char *name, Vector3Type position,
                                     VoiceConfig config) {
        return start_voice(name, position, {}, std::move(config), false);
    }

    // An ambient loop on a voice handle, from a fixed point or from a
    // game sample callback. Sounds win over music on a name clash, the
    // same as the fade helpers. Music streams loop in the backend and
    // are the seamless choice for a river or a town. A sound loop
    // restarts on the tick after the backend reports it finished, which
    // can leave a small gap, and its layers restart with it so layered
    // recordings stay in step. Loop restarts aren't new plays, so they
    // don't add play records.
    static VoiceHandle start_ambient_loop(const char *name,
                                          Vector3Type position) {
        return start_ambient_loop(name, position, VoiceConfig{});
    }
    static VoiceHandle start_ambient_loop(const char *name,
                                          SpatialSample sample) {
        return start_ambient_loop(name, std::move(sample), VoiceConfig{});
    }
    static VoiceHandle start_ambient_loop(const char *name,
                                          Vector3Type position,
                                          VoiceConfig config) {
        return start_voice(name, position, {}, std::move(config), true);
    }
    static VoiceHandle start_ambient_loop(const char *name,
                                          SpatialSample sample,
                                          VoiceConfig config) {
        return start_voice(name, std::nullopt, std::move(sample),
                           std::move(config), true);
    }

    static void fade_to(const std::string &name, float target, float seconds);
    static void stop_with_fade(const std::string &name, float seconds);
    static void set_fade_level(const std::string &name, float level);
    [[nodiscard]] static float fade_level(const std::string &name);

    static void set_bus_volume(const std::string &bus, float volume) {
        SoundLibrary::get().set_bus_volume(bus, volume);
        MusicLibrary::get().set_bus_volume(bus, volume);
    }
    [[nodiscard]] static float get_bus_volume(const std::string &bus) {
        return SoundLibrary::get().get_bus_volume(bus);
    }
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
    // Bus enumeration exists only for the e2e set_volume/expect_volume
    // commands; it compiles out with the rest of the e2e surface.
    [[nodiscard]] static std::vector<std::string> known_buses();
    [[nodiscard]] static bool has_bus(const std::string &bus);
#endif

    static void set_recording(bool on) { recording_ = on; }
    [[nodiscard]] static bool recording() { return recording_; }
    [[nodiscard]] static const std::vector<PlayRecord> &play_log() {
        return play_log_;
    }
    static void clear_play_log() { play_log_.clear(); }
    [[nodiscard]] static int play_count(const std::string &name);
    [[nodiscard]] static bool expect_sound_played(const std::string &name) {
        return play_count(name) > 0;
    }
    static void record_play(PlayRecord rec);
    // Seconds, for play-record timestamps. Tests inject a fake clock,
    // and clearing it with {} restores the monotonic default.
    static void set_play_clock(std::function<float()> clock) {
        play_clock_ = std::move(clock);
    }

    // The library's audio switch, meant for headless and test runs:
    // set_audio_enabled(false) before the run and no play reaches a
    // backend, wherever the device happened to be opened. Recording,
    // captions, buses, fades, and voice evaluation all keep working, so
    // a test can still assert what would have played and where. Turning
    // audio off also stops whatever is playing. Turning it back on
    // doesn't replay missed one-shots, although live voices and loops
    // start on the next tick because they still exist.
    static void set_audio_enabled(bool enabled);
    [[nodiscard]] static bool audio_enabled() { return audio_enabled_; }

    // Volumes are independent preferences; backend gains are master * category.
    static void set_master_volume(float volume);

    static void set_sound_volume(float volume) {
        SoundLibrary::get().update_volume(volume);
    }

    static void set_music_volume(float volume) {
        MusicLibrary::get().update_volume(volume);
    }

    static float get_sound_volume() { return SoundLibrary::get().get_volume(); }

    static float get_music_volume() { return MusicLibrary::get().get_volume(); }

    static float get_master_volume() { return master_volume; }

   private:
    enum struct VoiceKind { Sound, Music };

    struct VoiceInstance {
        VoiceKind kind = VoiceKind::Sound;
        std::string name;
        std::function<float(float distance)> gain;
        float scale = 1.f;  // base * attenuation * layer weight
        bool seen_playing = false;
    };

    struct VoiceState {
        std::vector<VoiceInstance> instances;  // main first, then layers
        VoiceConfig config;                    // layers live in instances
        SpatialSample sample;
        std::optional<Vector3Type> position;
        SpatialGain last_gain;
        float max_distance = 50.f;
        std::uint64_t sequence = 0;
        bool looping = false;
        bool paused = false;
        bool backend_started = false;
    };

    struct VoiceSlot {
        std::uint64_t generation = 0;
        std::optional<VoiceState> voice;
    };

    static float monotonic_seconds();

    static std::string instance_key(VoiceKind kind, const std::string &name) {
        return (kind == VoiceKind::Sound ? "sound:" : "music:") + name;
    }
    static bool voice_owns(VoiceKind kind, const std::string &name) {
        return voice_owners_.contains(instance_key(kind, name));
    }
    static float voice_scale_for(VoiceKind kind, const std::string &name);

    static VoiceState *find_voice(VoiceHandle handle);
    static VoiceState *voice_at(size_t index, std::uint64_t generation);
    static bool voice_valid(VoiceHandle handle) {
        return find_voice(handle) != nullptr;
    }
    static bool instance_contains(VoiceKind kind, const std::string &name);
    static bool instance_is_playing(VoiceKind kind, const std::string &name);
    static bool voice_is_playing(VoiceHandle handle);
    static std::string voice_instance_name(VoiceHandle handle);
    static std::optional<Vector3Type> voice_position(VoiceHandle handle);
    static SpatialGain voice_gain(VoiceHandle handle);
    static void voice_set_position(VoiceHandle handle, Vector3Type position);
    static void voice_stop(VoiceHandle handle);

    static void backend_stop(VoiceKind kind, const std::string &name);
    static void backend_play(VoiceKind kind, const std::string &name);
    static void backend_pause(VoiceKind kind, const std::string &name,
                              bool paused);
    static void apply_instance(const VoiceInstance &inst, float pan,
                               float pitch);

    static void start_backend(VoiceState &voice);
    static void voice_pause(VoiceHandle handle, bool paused);
    static bool pause_voice_for(VoiceKind kind, const std::string &name,
                                bool paused);

    static void retire_voice(size_t index);
    static void retire_voice_for(VoiceKind kind, const std::string &name);
    static void retire_voices_of_kind(VoiceKind kind);

    static void evaluate_voice(size_t index);
    static void evaluate_voices() {
        for (size_t i = 0; i < voice_slots_.size(); ++i) evaluate_voice(i);
    }
    static void update_voices();

    // Free pool aliases first, then the base, matching the request
    // system. Streams have no aliases, so they address their own name.
    static std::vector<std::string> sound_candidates(
        const std::string &base, bool prefer_alias);

    struct ResolvedInstance {
        VoiceKind kind = VoiceKind::Sound;
        std::string base;
        std::vector<std::string> candidates;
        std::function<float(float distance)> gain;
    };
    static std::optional<ResolvedInstance> resolve_instance(
        const std::string &name, bool prefer_alias,
        std::function<float(float)> gain);

    static std::string allocate_instance(
        const ResolvedInstance &resolved, const std::set<std::string> &reserved);

    static VoiceHandle start_voice(const char *name,
                                   std::optional<Vector3Type> position,
                                   SpatialSample sample, VoiceConfig config,
                                   bool looping);

    inline static float master_volume = 1.f;
    inline static Listener listener_{};
    inline static bool recording_ = false;
    inline static bool audio_enabled_ = true;
    inline static std::function<float()> play_clock_{};
    inline static std::vector<PlayRecord> play_log_{};
    inline static std::vector<VoiceSlot> voice_slots_{};
    inline static std::map<std::string, size_t> voice_owners_{};
    inline static std::uint64_t voice_sequence_ = 0;
};

// Compile-time verification that sound_system satisfies the PluginCore concept
static_assert(developer::PluginCore<sound_system>,
              "sound_system must implement the core plugin interface");

struct SoundPlugin {
    int default_alias_copies = 4;

    void install(PluginContext &ctx) const;
};
static_assert(InstallablePlugin<SoundPlugin>);

}  // namespace afterhours

#ifndef AH_COMPILED
#include "sound_system_impl.h"
#endif

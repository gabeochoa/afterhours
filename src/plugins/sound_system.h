#pragma once

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../ecs.h"
#include "../library.h"
#include "../singleton.h"
#include "audio_helpers.h"

// Everything here talks to the thin wrappers in audio_helpers.h, and only
// to them. That used to come with a raylib gate around nearly every call,
// which left sokol with a working mixer and a silent plugin: no aliases,
// bus volumes that moved nothing, spatial voices that evaluated gains for
// a backend nobody started (plant G4). The wrappers already answer safely
// on the stub backend, so the gates bought nothing. backend_pan is the one
// conditional left, because the mixers genuinely disagree about pan.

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
    static float backend_pan(float logical_pan) {
        const float pan = std::clamp(logical_pan, 0.f, 1.f);
#ifdef AFTER_HOURS_USE_RAYLIB
        return 1.f - pan;
#else
        return pan;
#endif
    }

    static SpatialGain spatial_gain(const Listener &listener,
                                    const Vector3Type &source,
                                    float max_distance,
                                    float reference_distance = 1.f) {
        SpatialGain out;
        const float dx = source.x - listener.position.x;
        const float dy = source.y - listener.position.y;
        const float dz = source.z - listener.position.z;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        out.distance = dist;
        if (max_distance <= 0.f || dist >= max_distance) {
            out.volume = 0.f;
        } else if (dist <= reference_distance) {
            out.volume = 1.f;
        } else {
            out.volume = reference_distance / dist;
        }
        float rx = listener.forward.y * listener.up.z -
                   listener.forward.z * listener.up.y;
        float ry = listener.forward.z * listener.up.x -
                   listener.forward.x * listener.up.z;
        float rz = listener.forward.x * listener.up.y -
                   listener.forward.y * listener.up.x;
        const float rlen = std::sqrt(rx * rx + ry * ry + rz * rz);
        if (dist > 0.f && rlen > 0.f) {
            rx /= rlen; ry /= rlen; rz /= rlen;
            out.side = std::clamp((dx * rx + dy * ry + dz * rz) / dist,
                                  -1.f, 1.f);
            out.pan = std::clamp(0.5f + 0.5f * out.side, 0.f, 1.f);
        }
        return out;
    }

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
        void set_bus(const std::string &name, const std::string &bus) {
            bus_by_name[name] = bus;
            if (contains(name)) apply_volume(name);
        }
        void set_bus_volume(const std::string &bus, float volume) {
            bus_volumes[bus] = std::max(0.f, volume);
            for (const auto &[name, b] : bus_by_name)
                if (b == bus && contains(name)) apply_volume(name);
            if (bus == "effects") {
                for (const auto &kv : impl.storage)
                    if (!bus_by_name.contains(kv.first)) apply_volume(kv.first);
            }
        }
        [[nodiscard]] float get_bus_volume(const std::string &bus) const {
            auto it = bus_volumes.find(bus);
            return it == bus_volumes.end() ? 1.f : it->second;
        }
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        [[nodiscard]] std::vector<std::string> known_buses() const {
            std::set<std::string> out{"effects"};
            for (const auto &kv : bus_volumes) out.insert(kv.first);
            for (const auto &kv : bus_by_name) out.insert(kv.second);
            return {out.begin(), out.end()};
        }
#endif
        [[nodiscard]] float effective_volume(const std::string &name) const {
            return current_volume * get_master_volume() *
                   get_bus_volume(bus_of(name));
        }
        void apply_volume(const std::string &name) {
            // A spatial voice owns its instance's gain, so bus, master,
            // and fade changes compose under the spatial scale instead
            // of resetting a distant voice to full volume.
            ::afterhours::SetSoundVolume(
                get(name), effective_volume(name) * fade_gain(name) *
                               voice_scale_for(VoiceKind::Sound, name));
        }

        // A load that fails registers nothing and says which file let
        // you down. It used to register the empty handle anyway, so
        // contains() said yes, play said nothing, and the diagnostic
        // was gone by the time anyone wondered (toss).
        bool load(const char *filename, const char *name) {
            return load_on_bus(filename, name, bus_of(name));
        }
        bool load_on_bus(const char *filename, const char *name,
                         const std::string &bus) {
            if (contains(name)) {
                log_warn("SoundLibrary::load: '{}' is already loaded, "
                         "skipping {}",
                         name, filename ? filename : "");
                apply_volume(name);
                return true;
            }
            SoundType sound =
                impl.convert_filename_to_object(name, filename);
            if (::afterhours::sound_load_failed(sound)) {
                log_error("SoundLibrary::load: '{}' didn't load from '{}'; "
                          "nothing registered",
                          name, filename ? filename : "");
                return false;
            }
            impl.add(name, sound);
            bus_by_name[name] = bus;
            apply_volume(name);
            return true;
        }
        bool add(const std::string &name, SoundType sound,
                 const std::string &bus = "effects") {
            if (::afterhours::sound_load_failed(sound)) {
                log_warn("SoundLibrary::add: '{}' isn't a playable sound; "
                         "nothing registered",
                         name.c_str());
                return false;
            }
            auto res = impl.add(name.c_str(), sound);
            if (!res) {
                log_warn("SoundLibrary::add: '{}' is already registered",
                         name.c_str());
                return false;
            }
            bus_by_name[name] = bus;
            apply_volume(name);
            return true;
        }
        bool add_samples(const std::string &name,
                         std::span<const float> samples, int sample_rate,
                         int channels = 1,
                         const std::string &bus = "effects") {
            return add(name,
                       load_sound_from_samples(samples, sample_rate, channels),
                       bus);
        }
        bool load_pool(const char *filename, const char *name, int copies,
                       const std::string &bus = "effects") {
            if (!load_on_bus(filename, name, bus)) return false;
            make_pool(name, copies);
            return true;
        }

        // Give a sound it already has `copies` alias voices, then
        // remember the rotation. Separate from load_pool because the
        // sounds that retrigger fastest are often synthesized, and a
        // pool you can only get from a file doesn't help those. Returns
        // how many aliases the pool holds.
        int make_pool(const std::string &name, int copies) {
            if (!contains(name)) {
                log_warn("SoundLibrary::make_pool: no sound loaded named "
                         "'{}'",
                         name.c_str());
                return 0;
            }
            std::vector<std::string> voices;
            for (int i = 0; i < copies; ++i) {
                const std::string alias = name + "_a" + std::to_string(i);
                if (!contains(alias)) {
                    SoundType voice =
                        ::afterhours::LoadSoundAlias(get(name));
                    if (::afterhours::sound_load_failed(voice)) continue;
                    if (!impl.add(alias.c_str(), voice)) continue;
                    bus_by_name[alias] = bus_of(name);
                    apply_volume(alias);
                }
                voices.push_back(alias);
            }
            const int aliases = static_cast<int>(voices.size());
            voices.push_back(name);  // aliases first, like the request system
            Pool &pool = pools_[name];
            pool.voices = std::move(voices);
            pool.next = std::min(pool.next, pool.voices.size() - 1);
            return aliases;
        }
        [[nodiscard]] bool has_pool(const std::string &name) const {
            return pools_.contains(name);
        }

        // Play the rotation's next free voice, and name it. When every
        // voice is busy this reuses the one the rotation reached, which
        // is the oldest, rather than dropping the sound. An unpooled
        // name just plays itself, so callers don't have to know.
        std::string play_pooled(const std::string &name,
                                float volume_scale = 1.f, float pan = 0.5f,
                                float pitch = 1.f) {
            auto it = pools_.find(name);
            if (it == pools_.end()) {
                if (!contains(name)) {
                    log_warn("SoundLibrary::play: no sound loaded named "
                             "'{}'",
                             name.c_str());
                    return {};
                }
                play_loaded(name, volume_scale, pan, pitch);
                return name;
            }
            Pool &pool = it->second;
            size_t chosen = pool.next % pool.voices.size();
            for (size_t i = 0; i < pool.voices.size(); ++i) {
                const size_t at = (pool.next + i) % pool.voices.size();
                const std::string &voice = pool.voices[at];
                if (contains(voice) && !voice_owns(VoiceKind::Sound, voice) &&
                    !::afterhours::IsSoundPlaying(get(voice))) {
                    chosen = at;
                    break;
                }
            }
            const std::string voice = pool.voices[chosen];
            pool.next = (chosen + 1) % pool.voices.size();
            if (!contains(voice)) return {};
            play_loaded(voice, volume_scale, pan, pitch);
            if (voice != name) note_played(name);
            return voice;
        }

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

        [[nodiscard]] std::optional<Caption> last_caption() const {
            if (!last_) return std::nullopt;
            if (now() - last_->started_at >= last_->duration)
                return std::nullopt;
            return last_;
        }

        void note_played(const std::string &name) {
            auto it = captions_.find(name);
            if (it == captions_.end()) return;
            last_ = it->second;
            last_->started_at = now();
        }

        // A pooled sound rotates its voices here, which is the whole
        // point of pooling it. play_loaded stays exact: name an alias
        // there and you get that alias, restarting it if it was playing.
        void play(const char *const name) {
            if (pools_.contains(name)) play_pooled(name);
            else play_loaded(name);
        }

        void play_loaded(const std::string &name, float volume_scale = 1.f,
                         float pan = 0.5f, float pitch = 1.f,
                         bool positional = false,
                         Vector3Type position = Vector3Type{0.f, 0.f, 0.f}) {
            if (!contains(name)) {
                log_warn("SoundLibrary::play: no sound loaded named '{}'",
                         name.c_str());
                return;
            }
            // Playing an instance directly reuses it, so any spatial
            // voice holding it ends and its handle goes stale.
            retire_voice_for(VoiceKind::Sound, name);
            auto &sound = get(name);
            // Always send volume, pan, and pitch. A plain play after a
            // positional one used to inherit the old distance and side.
            ::afterhours::SetSoundVolume(
                sound, effective_volume(name) * volume_scale * fade_gain(name));
            ::afterhours::SetSoundPan(sound, backend_pan(pan));
            ::afterhours::SetSoundPitch(sound, pitch);
            if (audio_enabled_) ::afterhours::PlaySound(sound);
            record_play(PlayRecord{name, bus_of(name),
                                   effective_volume(name) * volume_scale *
                                       fade_gain(name),
                                   pan, pitch,
                                   positional ? std::optional<Vector3Type>(position)
                                              : std::nullopt});
            note_played(name);
        }

        void stop(const std::string &name) {
            fades.erase(name);
            retire_voice_for(VoiceKind::Sound, name);
            if (contains(name)) {
                ::afterhours::StopSound(get(name));
                apply_volume(name);
            }
        }
        void pause(const std::string &name) {
            // A paused voice must not look finished to the voice tick,
            // and its layers pause with it so they stay in step.
            if (pause_voice_for(VoiceKind::Sound, name, true)) return;
            if (contains(name)) ::afterhours::PauseSound(get(name));
        }
        void resume(const std::string &name) {
            if (pause_voice_for(VoiceKind::Sound, name, false)) return;
            if (contains(name)) ::afterhours::ResumeSound(get(name));
        }
        [[nodiscard]] bool is_playing(const std::string &name) {
            return contains(name) && ::afterhours::IsSoundPlaying(get(name));
        }

        void fade_to(const std::string &name, float target, float seconds) {
            begin_fade(name, target, seconds, false);
        }
        void stop_with_fade(const std::string &name, float seconds) {
            begin_fade(name, 0.f, seconds, true);
        }
        void set_fade_level(const std::string &name, float level) {
            if (!contains(name)) {
                log_warn("SoundLibrary::set_fade_level: no sound loaded "
                         "named '{}'",
                         name.c_str());
                return;
            }
            Fade &fade = fades[name];
            fade.level = std::clamp(level, 0.f, 1.f);
            fade.active = false;
            fade.stop_at_end = false;
            apply_volume(name);
        }
        [[nodiscard]] float fade_level(const std::string &name) const {
            return fade_gain(name);
        }

        void play_random_match(const std::string &prefix) {
            auto matches = impl.lookup(prefix);
            const auto num = static_cast<size_t>(
                std::distance(matches.first, matches.second));
            if (num == 0) return;
            size_t idx = 0;
#if AFTER_HOURS_RANDOM_ENABLED
            if (num > 1) {
                idx = static_cast<size_t>(afterhours::RandomEngine::get().get_int(
                    0, static_cast<int>(num) - 1));
            }
#endif
            auto it = matches.first;
            std::advance(it, idx);
            play_loaded(it->first);
        }

        void play_if_none_playing(const std::string &prefix) {
            auto matches = impl.lookup(prefix);
            if (matches.first == matches.second) {
                log_warn("got no matches for your prefix search: {}", prefix);
                return;
            }
            for (auto it = matches.first; it != matches.second; ++it) {
                if (voice_owns(VoiceKind::Sound, it->first) ||
                    ::afterhours::IsSoundPlaying(it->second)) {
                    return;
                }
            }
            play_loaded(matches.first->first);
        }

        void play_first_available_match(const std::string &prefix) {
            auto matches = impl.lookup(prefix);
            if (matches.first == matches.second) {
                log_warn("got no matches for your prefix search: {}", prefix);
                return;
            }
            for (auto it = matches.first; it != matches.second; ++it) {
                if (!voice_owns(VoiceKind::Sound, it->first) &&
                    !::afterhours::IsSoundPlaying(it->second)) {
                    play_loaded(it->first);
                    return;
                }
            }
            // Nothing was available, and a spatial voice isn't the
            // consolation prize for a prefix play.
            if (voice_owns(VoiceKind::Sound, matches.first->first)) return;
            play_loaded(matches.first->first);
        }

        void update_volume(const float new_v) {
            current_volume = new_v;
            for (const auto &kv : impl.storage) apply_volume(kv.first);
        }

        void unload_all() {
            retire_voices_of_kind(VoiceKind::Sound);
            impl.unload_all();
            bus_by_name.clear();
            range_by_name.clear();
            fades.clear();
            pools_.clear();
        }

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
        void advance_fades(float dt) {
            if (dt <= 0.f) return;
            std::vector<std::string> finished;
            for (auto &[name, fade] : fades) {
                if (!fade.active) continue;
                fade.elapsed += dt;
                const float t = fade.duration <= 0.f
                                    ? 1.f
                                    : std::clamp(fade.elapsed / fade.duration,
                                                 0.f, 1.f);
                fade.level = fade.from + (fade.to - fade.from) * t;
                apply_volume(name);
                if (t >= 1.f) {
                    fade.active = false;
                    if (fade.stop_at_end && fade.to <= 0.f)
                        finished.push_back(name);
                }
            }
            for (const auto &name : finished) stop(name);
        }

        [[nodiscard]] float fade_gain(const std::string &name) const {
            auto it = fades.find(name);
            return it == fades.end() ? 1.f : it->second.level;
        }
        void begin_fade(const std::string &name, float target, float seconds,
                        bool stop_at_end) {
            if (!contains(name)) {
                log_warn("SoundLibrary::fade_to: no sound loaded named '{}'",
                         name.c_str());
                return;
            }
            Fade &fade = fades[name];
            fade.from = fade.level;
            fade.to = std::clamp(target, 0.f, 1.f);
            fade.duration = std::max(0.f, seconds);
            fade.elapsed = 0.f;
            fade.stop_at_end = stop_at_end;
            if (fade.duration <= 0.f) {
                fade.level = fade.to;
                fade.active = false;
                if (stop_at_end && fade.to <= 0.f) {
                    stop(name);
                    return;
                }
                apply_volume(name);
                return;
            }
            fade.active = true;
        }

        float current_volume = 1.f;
        std::map<std::string, std::string> bus_by_name;
        std::map<std::string, float> bus_volumes;
        std::map<std::string, float> range_by_name;
        std::map<std::string, Fade> fades;
        struct Pool {
            std::vector<std::string> voices;  // aliases, then the base
            size_t next = 0;
        };
        std::map<std::string, Pool> pools_;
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
                const char *, const char *filename) override {
                return ::afterhours::LoadSound(filename);
            }
            virtual void unload(SoundType sound) override {
                ::afterhours::UnloadSound(sound);
            }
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
        void set_bus_volume(const std::string &bus, float volume) {
            bus_volumes[bus] = std::max(0.f, volume);
            for (const auto &kv : impl.storage)
                if (bus_of(kv.first) == bus) apply_volume(kv.first);
        }
        [[nodiscard]] float get_bus_volume(const std::string &bus) const {
            auto it = bus_volumes.find(bus);
            return it == bus_volumes.end() ? 1.f : it->second;
        }
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING
        [[nodiscard]] std::vector<std::string> known_buses() const {
            std::set<std::string> out{"music"};
            for (const auto &kv : bus_volumes) out.insert(kv.first);
            for (const auto &kv : bus_by_name) out.insert(kv.second);
            return {out.begin(), out.end()};
        }
#endif
        [[nodiscard]] float effective_volume(const std::string &name) const {
            return current_volume * get_master_volume() *
                   get_bus_volume(bus_of(name));
        }
        void apply_volume(const std::string &name) {
            ::afterhours::SetMusicVolume(
                get(name), effective_volume(name) * fade_gain(name) *
                               voice_scale_for(VoiceKind::Music, name));
        }
        bool load(const char *filename, const char *name) {
            return load_on_bus(filename, name, bus_of(name));
        }
        bool load_on_bus(const char *filename, const char *name,
                         const std::string &bus) {
            if (contains(name)) {
                log_warn("MusicLibrary::load: '{}' is already loaded, "
                         "skipping {}",
                         name, filename ? filename : "");
                apply_volume(name);
                return true;
            }
            MusicType music =
                impl.convert_filename_to_object(name, filename);
            if (::afterhours::music_load_failed(music)) {
                log_error("MusicLibrary::load: '{}' didn't load from '{}'; "
                          "nothing registered",
                          name, filename ? filename : "");
                return false;
            }
            impl.add(name, music);
            bus_by_name[name] = bus;
            apply_volume(name);
            return true;
        }
        bool add(const std::string &name, MusicType music,
                 const std::string &bus = "music") {
            if (::afterhours::music_load_failed(music)) {
                log_warn("MusicLibrary::add: '{}' isn't playable music; "
                         "nothing registered",
                         name.c_str());
                return false;
            }
            auto res = impl.add(name.c_str(), music);
            if (!res) {
                log_warn("MusicLibrary::add: '{}' is already registered",
                         name.c_str());
                return false;
            }
            bus_by_name[name] = bus;
            apply_volume(name);
            return true;
        }

        void play(const std::string &name) {
            if (!contains(name)) {
                log_warn("MusicLibrary::play: no music loaded named '{}'",
                         name.c_str());
                return;
            }
            retire_voice_for(VoiceKind::Music, name);
            auto &music = get(name);
            apply_volume(name);
            ::afterhours::SetMusicPan(music, backend_pan(0.5f));
            ::afterhours::SetMusicPitch(music, 1.f);
            if (audio_enabled_) ::afterhours::PlayMusicStream(music);
            record_play(PlayRecord{name, bus_of(name),
                                   effective_volume(name) * fade_gain(name),
                                   0.5f, 1.f, std::nullopt});
        }
        void stop(const std::string &name) {
            fades.erase(name);
            retire_voice_for(VoiceKind::Music, name);
            if (contains(name)) {
                ::afterhours::StopMusicStream(get(name));
                apply_volume(name);
            }
        }
        void pause(const std::string &name) {
            if (pause_voice_for(VoiceKind::Music, name, true)) return;
            if (contains(name)) ::afterhours::PauseMusicStream(get(name));
        }
        void resume(const std::string &name) {
            if (pause_voice_for(VoiceKind::Music, name, false)) return;
            if (contains(name)) ::afterhours::ResumeMusicStream(get(name));
        }
        [[nodiscard]] bool is_playing(const std::string &name) {
            return contains(name) &&
                   ::afterhours::IsMusicStreamPlaying(get(name));
        }

        void fade_to(const std::string &name, float target, float seconds) {
            begin_fade(name, target, seconds, false);
        }
        void stop_with_fade(const std::string &name, float seconds) {
            begin_fade(name, 0.f, seconds, true);
        }
        void set_fade_level(const std::string &name, float level) {
            if (!contains(name)) {
                log_warn("MusicLibrary::set_fade_level: no music loaded "
                         "named '{}'",
                         name.c_str());
                return;
            }
            Fade &fade = fades[name];
            fade.level = std::clamp(level, 0.f, 1.f);
            fade.active = false;
            fade.stop_at_end = false;
            apply_volume(name);
        }
        [[nodiscard]] float fade_level(const std::string &name) const {
            return fade_gain(name);
        }

        void update_volume(const float new_v) {
            current_volume = new_v;
            for (const auto &kv : impl.storage) apply_volume(kv.first);
        }

        void unload_all() {
            retire_voices_of_kind(VoiceKind::Music);
            impl.unload_all();
            bus_by_name.clear();
            fades.clear();
        }

        [[nodiscard]] float get_volume() const { return current_volume; }

        // Stream pumping only. Fade advancement is FadeUpdateSystem's job,
        // not this method's (it used to take a dt just to tick fades).
        void update() {
            for (const auto &kv : impl.storage) {
                ::afterhours::UpdateMusicStream(kv.second);
            }
        }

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
        void advance_fades(float dt) {
            if (dt <= 0.f) return;
            std::vector<std::string> finished;
            for (auto &[name, fade] : fades) {
                if (!fade.active) continue;
                fade.elapsed += dt;
                const float t = fade.duration <= 0.f
                                    ? 1.f
                                    : std::clamp(fade.elapsed / fade.duration,
                                                 0.f, 1.f);
                fade.level = fade.from + (fade.to - fade.from) * t;
                apply_volume(name);
                if (t >= 1.f) {
                    fade.active = false;
                    if (fade.stop_at_end && fade.to <= 0.f)
                        finished.push_back(name);
                }
            }
            for (const auto &name : finished) stop(name);
        }

        [[nodiscard]] float fade_gain(const std::string &name) const {
            auto it = fades.find(name);
            return it == fades.end() ? 1.f : it->second.level;
        }
        void begin_fade(const std::string &name, float target, float seconds,
                        bool stop_at_end) {
            if (!contains(name)) {
                log_warn("MusicLibrary::fade_to: no music loaded named '{}'",
                         name.c_str());
                return;
            }
            Fade &fade = fades[name];
            fade.from = fade.level;
            fade.to = std::clamp(target, 0.f, 1.f);
            fade.duration = std::max(0.f, seconds);
            fade.elapsed = 0.f;
            fade.stop_at_end = stop_at_end;
            if (fade.duration <= 0.f) {
                fade.level = fade.to;
                fade.active = false;
                if (stop_at_end && fade.to <= 0.f) {
                    stop(name);
                    return;
                }
                apply_volume(name);
                return;
            }
            fade.active = true;
        }

        float current_volume = 1.f;
        std::map<std::string, std::string> bus_by_name;
        std::map<std::string, float> bus_volumes;
        std::map<std::string, Fade> fades;

        struct MusicLibraryImpl : Library<MusicType> {
            virtual MusicType convert_filename_to_object(
                const char *, const char *filename) override {
                return ::afterhours::LoadMusicStream(filename);
            }
            virtual void unload(MusicType music) override {
                ::afterhours::UnloadMusicStream(music);
            }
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
                                   float) override {
            SoundEmitter *emitter =
                EntityHelper::get_singleton_cmp<SoundEmitter>();
            switch (req.policy) {
                case PlaySoundRequest::Policy::Name: {
                    play_with_alias_or_name(emitter, req.name.c_str(),
                                            req.prefer_alias);
                } break;
                case PlaySoundRequest::Policy::PrefixRandom: {
                    SoundLibrary::get().play_random_match(req.prefix);
                } break;
                case PlaySoundRequest::Policy::PrefixFirstAvailable: {
                    SoundLibrary::get().play_first_available_match(req.prefix);
                } break;
                case PlaySoundRequest::Policy::PrefixIfNonePlaying: {
                    SoundLibrary::get().play_if_none_playing(req.prefix);
                } break;
            }

            entity.removeComponent<PlaySoundRequest>();
        }

        static void ensure_alias_names(SoundEmitter *emitter,
                                       const std::string &base, int copies) {
            if (!emitter) return;
            if (emitter->alias_state_by_base.contains(base)) return;
            SoundEmitter::AliasState state;
            state.names.reserve(static_cast<size_t>(copies));
            for (int i = 0; i < copies; ++i) {
                state.names.push_back(base + std::string("_a") +
                                      std::to_string(i));
            }
            emitter->alias_state_by_base[base] = std::move(state);
        }

        static bool library_contains(const std::string &name) {
            return SoundLibrary::get().contains(name);
        }

        static void play_with_alias_or_name(SoundEmitter *emitter,
                                            const char *name,
                                            bool prefer_alias) {
            SoundLibrary &lib = SoundLibrary::get();
            const std::string base{name};

            if (prefer_alias && emitter) {
                ensure_alias_names(emitter, base,
                                   emitter->default_alias_copies);
                SoundEmitter::AliasState &state =
                    emitter->alias_state_by_base[base];
                auto &names = state.names;
                auto &idx = state.next_index;

                for (size_t i = 0; i < names.size(); ++i) {
                    size_t try_index = (idx + i) % names.size();
                    const std::string &alias_name = names[try_index];
                    if (lib.contains(alias_name) &&
                        !voice_owns(VoiceKind::Sound, alias_name)) {
                        auto &s = lib.get(alias_name);
                        if (!::afterhours::IsSoundPlaying(s)) {
                            lib.play_loaded(alias_name);
                            lib.note_played(base);
                            idx = (try_index + 1) % names.size();
                            return;
                        }
                    }
                }
                if (lib.contains(base)) {
                    lib.play_loaded(base);
                } else {
                    lib.play(name);
                }
                idx = (idx + 1) % names.size();
                return;
            }

            if (lib.contains(base)) {
                lib.play_loaded(base);
            } else {
                lib.play(name);
            }
        }
    };

    // Advances every in-flight fade on both libraries once per frame.
    // Libraries hold fade state + gain application only; this system is
    // the tick. Hosts get fades by registering update systems (below),
    // never by pumping a library update method by hand.
    struct FadeUpdateSystem : System<> {
        bool should_iterate() const override { return false; }
        void once(float dt) override {
            SoundLibrary::get().advance_fades(dt);
            MusicLibrary::get().advance_fades(dt);
        }
    };

    // Re-evaluates every spatial voice once per frame. Listener moves
    // also re-evaluate immediately in the setters; this tick covers the
    // rest, meaning game sample callbacks whose world moved, layer
    // curves, sound loops that finished, and phrases that ended on
    // their own. It runs after fades so spatial gain composes with the
    // fade level for this frame.
    struct VoiceUpdateSystem : System<> {
        bool should_iterate() const override { return false; }
        void once(float) override { update_voices(); }
    };

    // Pumps music streams once per frame. Fade advancement used to ride
    // along here (and inside MusicLibrary::update(dt)); it now lives in
    // FadeUpdateSystem so this system's one job is stream upkeep.
    struct MusicUpdateSystem : System<> {
        bool should_iterate() const override { return false; }
        void once(float) override { MusicLibrary::get().update(); }
    };

    static void add_singleton_components(Entity &entity) {
        entity.addComponent<SoundEmitter>();
        EntityHelper::registerSingleton<SoundEmitter>(entity);
    }

    static void enforce_singletons(SystemManager &sm) {
        sm.register_update_system(
            std::make_unique<developer::EnforceSingleton<SoundEmitter>>());
    }

    static void register_update_systems(SystemManager &sm) {
        sm.register_update_system(std::make_unique<SoundPlaybackSystem>());
        sm.register_update_system(std::make_unique<FadeUpdateSystem>());
        sm.register_update_system(std::make_unique<VoiceUpdateSystem>());
        sm.register_update_system(std::make_unique<MusicUpdateSystem>());
    }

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
    static void set_listener(const Listener &listener) {
        listener_ = listener;
        evaluate_voices();
    }
    static void set_listener_position(Vector3Type position,
                                      Vector3Type forward = Vector3Type{0.f, 0.f, -1.f}) {
        listener_.position = position;
        listener_.forward = forward;
        evaluate_voices();
    }
    [[nodiscard]] static const Listener &listener() { return listener_; }

    static bool play_at(const char *name, Vector3Type position,
                        float base_volume = 1.f,
                        float default_max_distance = 50.f,
                        float pitch = 1.f) {
        auto &lib = SoundLibrary::get();
        if (!lib.contains(name)) {
            log_warn("sound_system::play_at: no sound loaded named '{}'", name);
            return false;
        }
        const float max_dist = lib.range_of(name, default_max_distance);
        const SpatialGain g = spatial_gain(listener_, position, max_dist);
        if (g.volume <= 0.f) return false;
        lib.play_loaded(name, base_volume * g.volume, g.pan, pitch, true,
                        position);
        return true;
    }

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

    static void fade_to(const std::string &name, float target, float seconds) {
        if (SoundLibrary::get().contains(name)) {
            SoundLibrary::get().fade_to(name, target, seconds);
            return;
        }
        if (MusicLibrary::get().contains(name)) {
            MusicLibrary::get().fade_to(name, target, seconds);
            return;
        }
        log_warn("sound_system::fade_to: no sound or music loaded named '{}'",
                 name.c_str());
    }
    static void stop_with_fade(const std::string &name, float seconds) {
        if (SoundLibrary::get().contains(name)) {
            SoundLibrary::get().stop_with_fade(name, seconds);
            return;
        }
        if (MusicLibrary::get().contains(name)) {
            MusicLibrary::get().stop_with_fade(name, seconds);
            return;
        }
        log_warn("sound_system::stop_with_fade: no sound or music loaded "
                 "named '{}'",
                 name.c_str());
    }
    static void set_fade_level(const std::string &name, float level) {
        if (SoundLibrary::get().contains(name)) {
            SoundLibrary::get().set_fade_level(name, level);
            return;
        }
        if (MusicLibrary::get().contains(name)) {
            MusicLibrary::get().set_fade_level(name, level);
            return;
        }
        log_warn("sound_system::set_fade_level: no sound or music loaded "
                 "named '{}'",
                 name.c_str());
    }
    [[nodiscard]] static float fade_level(const std::string &name) {
        if (SoundLibrary::get().contains(name))
            return SoundLibrary::get().fade_level(name);
        if (MusicLibrary::get().contains(name))
            return MusicLibrary::get().fade_level(name);
        return 1.f;
    }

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
    [[nodiscard]] static std::vector<std::string> known_buses() {
        std::set<std::string> out{"effects", "music"};
        for (const auto &bus : SoundLibrary::get().known_buses())
            out.insert(bus);
        for (const auto &bus : MusicLibrary::get().known_buses())
            out.insert(bus);
        return {out.begin(), out.end()};
    }
    [[nodiscard]] static bool has_bus(const std::string &bus) {
        for (const auto &known : known_buses())
            if (known == bus) return true;
        return false;
    }
#endif

    static void set_recording(bool on) { recording_ = on; }
    [[nodiscard]] static bool recording() { return recording_; }
    [[nodiscard]] static const std::vector<PlayRecord> &play_log() {
        return play_log_;
    }
    static void clear_play_log() { play_log_.clear(); }
    [[nodiscard]] static int play_count(const std::string &name) {
        int n = 0;
        for (const auto &r : play_log_)
            if (r.name == name) ++n;
        return n;
    }
    [[nodiscard]] static bool expect_sound_played(const std::string &name) {
        return play_count(name) > 0;
    }
    static void record_play(PlayRecord rec) {
        if (!recording_) return;
        rec.time = play_clock_ ? play_clock_() : monotonic_seconds();
        play_log_.push_back(std::move(rec));
    }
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
    static void set_audio_enabled(bool enabled) {
        if (audio_enabled_ == enabled) return;
        audio_enabled_ = enabled;
        if (enabled) return;
        for (auto &slot : voice_slots_)
            if (slot.voice) slot.voice->backend_started = false;
        auto &sounds = SoundLibrary::get();
        for (const auto &kv : sounds.impl.storage)
            ::afterhours::StopSound(kv.second);
        auto &music = MusicLibrary::get();
        for (const auto &kv : music.impl.storage)
            ::afterhours::StopMusicStream(kv.second);
    }
    [[nodiscard]] static bool audio_enabled() { return audio_enabled_; }

    // Volumes are independent preferences; backend gains are master * category.
    static void set_master_volume(float volume) {
        master_volume = volume;
        auto &sounds = SoundLibrary::get();
        auto &music = MusicLibrary::get();
        sounds.update_volume(sounds.get_volume());
        music.update_volume(music.get_volume());
    }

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

    static float monotonic_seconds() {
        static const auto start = std::chrono::steady_clock::now();
        return std::chrono::duration<float>(
                   std::chrono::steady_clock::now() - start)
            .count();
    }

    static std::string instance_key(VoiceKind kind, const std::string &name) {
        return (kind == VoiceKind::Sound ? "sound:" : "music:") + name;
    }
    static bool voice_owns(VoiceKind kind, const std::string &name) {
        return voice_owners_.contains(instance_key(kind, name));
    }
    static float voice_scale_for(VoiceKind kind, const std::string &name) {
        auto it = voice_owners_.find(instance_key(kind, name));
        if (it == voice_owners_.end() || it->second >= voice_slots_.size())
            return 1.f;
        const auto &voice = voice_slots_[it->second].voice;
        if (!voice) return 1.f;
        for (const auto &inst : voice->instances)
            if (inst.kind == kind && inst.name == name) return inst.scale;
        return 1.f;
    }

    static VoiceState *find_voice(VoiceHandle handle) {
        if (handle.slot == 0 || handle.slot > voice_slots_.size())
            return nullptr;
        VoiceSlot &slot = voice_slots_[handle.slot - 1];
        if (!slot.voice || slot.generation != handle.generation) return nullptr;
        return &*slot.voice;
    }
    static VoiceState *voice_at(size_t index, std::uint64_t generation) {
        if (index >= voice_slots_.size()) return nullptr;
        VoiceSlot &slot = voice_slots_[index];
        if (!slot.voice || slot.generation != generation) return nullptr;
        return &*slot.voice;
    }
    static bool voice_valid(VoiceHandle handle) {
        return find_voice(handle) != nullptr;
    }
    static bool instance_contains(VoiceKind kind, const std::string &name) {
        return kind == VoiceKind::Sound
                   ? SoundLibrary::get().contains(name)
                   : MusicLibrary::get().contains(name);
    }
    static bool instance_is_playing(VoiceKind kind, const std::string &name) {
        if (!instance_contains(kind, name)) return false;
        return kind == VoiceKind::Sound
                   ? ::afterhours::IsSoundPlaying(SoundLibrary::get().get(name))
                   : ::afterhours::IsMusicStreamPlaying(
                         MusicLibrary::get().get(name));
    }
    static bool voice_is_playing(VoiceHandle handle) {
        const VoiceState *voice = find_voice(handle);
        if (!voice || voice->paused || !voice->backend_started) return false;
        for (const auto &inst : voice->instances)
            if (instance_is_playing(inst.kind, inst.name)) return true;
        return false;
    }
    static std::string voice_instance_name(VoiceHandle handle) {
        const VoiceState *voice = find_voice(handle);
        return voice && !voice->instances.empty() ? voice->instances[0].name
                                                   : std::string{};
    }
    static std::optional<Vector3Type> voice_position(VoiceHandle handle) {
        const VoiceState *voice = find_voice(handle);
        return voice ? voice->position : std::nullopt;
    }
    static SpatialGain voice_gain(VoiceHandle handle) {
        const VoiceState *voice = find_voice(handle);
        return voice ? voice->last_gain : SpatialGain{};
    }
    static void voice_set_position(VoiceHandle handle, Vector3Type position) {
        VoiceState *voice = find_voice(handle);
        if (!voice) return;
        voice->sample = {};
        voice->position = position;
        evaluate_voice(static_cast<size_t>(handle.slot - 1));
    }
    static void voice_stop(VoiceHandle handle) {
        if (find_voice(handle)) retire_voice(static_cast<size_t>(handle.slot - 1));
    }

    static void backend_stop(VoiceKind kind, const std::string &name) {
        if (!instance_contains(kind, name)) return;
        if (kind == VoiceKind::Sound)
            ::afterhours::StopSound(SoundLibrary::get().get(name));
        else
            ::afterhours::StopMusicStream(MusicLibrary::get().get(name));
    }
    static void backend_play(VoiceKind kind, const std::string &name) {
        if (!instance_contains(kind, name)) return;
        if (kind == VoiceKind::Sound)
            ::afterhours::PlaySound(SoundLibrary::get().get(name));
        else
            ::afterhours::PlayMusicStream(MusicLibrary::get().get(name));
    }
    static void backend_pause(VoiceKind kind, const std::string &name,
                              bool paused) {
        if (!instance_contains(kind, name)) return;
        if (kind == VoiceKind::Sound) {
            if (paused) ::afterhours::PauseSound(SoundLibrary::get().get(name));
            else ::afterhours::ResumeSound(SoundLibrary::get().get(name));
        } else {
            if (paused) ::afterhours::PauseMusicStream(MusicLibrary::get().get(name));
            else ::afterhours::ResumeMusicStream(MusicLibrary::get().get(name));
        }
    }
    static void apply_instance(const VoiceInstance &inst, float pan,
                               float pitch) {
        if (!instance_contains(inst.kind, inst.name)) return;
        if (inst.kind == VoiceKind::Sound) {
            SoundLibrary::get().apply_volume(inst.name);
            ::afterhours::SetSoundPan(SoundLibrary::get().get(inst.name),
                                      backend_pan(pan));
            ::afterhours::SetSoundPitch(SoundLibrary::get().get(inst.name),
                                        pitch);
        } else {
            MusicLibrary::get().apply_volume(inst.name);
            ::afterhours::SetMusicPan(MusicLibrary::get().get(inst.name),
                                      backend_pan(pan));
            ::afterhours::SetMusicPitch(MusicLibrary::get().get(inst.name),
                                        pitch);
        }
    }

    static void start_backend(VoiceState &voice) {
        // One loop, no evaluation in between. Layers that are meant to
        // sound like one phrase have to begin together.
        for (const auto &inst : voice.instances)
            backend_play(inst.kind, inst.name);
        voice.backend_started = true;
        for (auto &inst : voice.instances)
            inst.seen_playing =
                inst.seen_playing || instance_is_playing(inst.kind, inst.name);
    }
    static void voice_pause(VoiceHandle handle, bool paused) {
        VoiceState *voice = find_voice(handle);
        if (!voice || voice->paused == paused) return;
        voice->paused = paused;
        if (!audio_enabled_) return;
        if (!paused && !voice->backend_started) {
            start_backend(*voice);
            return;
        }
        if (voice->backend_started)
            for (const auto &inst : voice->instances)
                backend_pause(inst.kind, inst.name, paused);
    }
    static bool pause_voice_for(VoiceKind kind, const std::string &name,
                                bool paused) {
        auto it = voice_owners_.find(instance_key(kind, name));
        if (it == voice_owners_.end() || it->second >= voice_slots_.size())
            return false;
        voice_pause(VoiceHandle{it->second + 1,
                                voice_slots_[it->second].generation},
                    paused);
        return true;
    }

    static void retire_voice(size_t index) {
        if (index >= voice_slots_.size() || !voice_slots_[index].voice)
            return;
        VoiceState voice = std::move(*voice_slots_[index].voice);
        voice_slots_[index].voice.reset();
        for (const auto &inst : voice.instances)
            voice_owners_.erase(instance_key(inst.kind, inst.name));
        for (const auto &inst : voice.instances) {
            backend_stop(inst.kind, inst.name);
            if (!instance_contains(inst.kind, inst.name)) continue;
            if (inst.kind == VoiceKind::Sound)
                SoundLibrary::get().apply_volume(inst.name);
            else
                MusicLibrary::get().apply_volume(inst.name);
        }
    }
    static void retire_voice_for(VoiceKind kind, const std::string &name) {
        auto it = voice_owners_.find(instance_key(kind, name));
        if (it != voice_owners_.end()) retire_voice(it->second);
    }
    static void retire_voices_of_kind(VoiceKind kind) {
        for (size_t i = 0; i < voice_slots_.size(); ++i) {
            const auto &voice = voice_slots_[i].voice;
            if (!voice) continue;
            for (const auto &inst : voice->instances)
                if (inst.kind == kind) {
                    retire_voice(i);
                    break;
                }
        }
    }

    static void evaluate_voice(size_t index) {
        if (index >= voice_slots_.size() || !voice_slots_[index].voice)
            return;
        const std::uint64_t generation = voice_slots_[index].generation;
        // Game callbacks run in here and may start or stop voices, so
        // nothing below holds a reference across one of them.
        VoiceState *voice = voice_at(index, generation);
        SpatialSample sample = voice->sample;
        std::optional<Vector3Type> position = voice->position;
        if (sample) {
            position = sample(listener_);
            voice = voice_at(index, generation);
            if (!voice) return;
            voice->position = position;
        }
        const VoiceConfig config = voice->config;
        const float max_distance = voice->max_distance;
        const float previous_distance = voice->last_gain.distance;
        std::vector<std::function<float(float)>> weights;
        for (const auto &inst : voice->instances) weights.push_back(inst.gain);

        SpatialGain gain;
        gain.distance = previous_distance;
        if (position) {
            gain = spatial_gain(listener_, *position, max_distance,
                                config.reference_distance);
            if (config.attenuation)
                gain.volume = std::max(
                    0.f, config.attenuation(gain.distance, max_distance,
                                            config.reference_distance));
            gain.pan = config.pan
                           ? std::clamp(config.pan(gain.side, gain.distance),
                                        0.f, 1.f)
                           : std::clamp(0.5f + 0.5f * config.pan_spread *
                                                   gain.side,
                                        0.f, 1.f);
        }
        std::vector<float> scales;
        for (const auto &weight : weights) {
            const float w = weight ? std::max(0.f, weight(gain.distance))
                                   : 1.f;
            scales.push_back(std::max(0.f, config.base_volume) * gain.volume *
                             w);
        }

        voice = voice_at(index, generation);
        if (!voice || voice->instances.size() != scales.size()) return;
        voice->last_gain = gain;
        for (size_t i = 0; i < scales.size(); ++i)
            voice->instances[i].scale = position ? scales[i] : 0.f;
        // Gain, pan, and pitch only. Moving a voice never calls play,
        // which is what keeps a phrase from restarting as it crosses
        // the listener or a layer threshold.
        for (const auto &inst : voice->instances)
            apply_instance(inst, gain.pan, config.pitch);
    }
    static void evaluate_voices() {
        for (size_t i = 0; i < voice_slots_.size(); ++i) evaluate_voice(i);
    }
    static void update_voices() {
        for (size_t i = 0; i < voice_slots_.size(); ++i) {
            if (!voice_slots_[i].voice) continue;
            const std::uint64_t generation = voice_slots_[i].generation;
            evaluate_voice(i);
            VoiceState *voice = voice_at(i, generation);
            if (!voice || !audio_enabled_ || voice->paused) continue;
            if (!voice->backend_started) {
                start_backend(*voice);
                continue;
            }
            // A voice is only finished if the backend was once seen
            // playing it. Stub backends and sounds loaded without a
            // device never report playing, and retiring those on the
            // first tick would make headless voices useless.
            bool any_seen = false;
            bool any_playing = false;
            bool any_finished = false;
            for (auto &inst : voice->instances) {
                const bool playing = instance_is_playing(inst.kind, inst.name);
                inst.seen_playing = inst.seen_playing || playing;
                any_seen = any_seen || inst.seen_playing;
                any_playing = any_playing || playing;
                any_finished = any_finished || (inst.seen_playing && !playing);
            }
            if (voice->looping) {
                if (any_finished) {
                    for (const auto &inst : voice->instances)
                        backend_stop(inst.kind, inst.name);
                    start_backend(*voice);
                }
            } else if (any_seen && !any_playing) {
                retire_voice(i);
            }
        }
    }

    // Free pool aliases first, then the base, matching the request
    // system. Streams have no aliases, so they address their own name.
    static std::vector<std::string> sound_candidates(
        const std::string &base, bool prefer_alias) {
        auto &sounds = SoundLibrary::get();
        std::vector<std::string> out;
        if (prefer_alias) {
            std::vector<std::pair<long, std::string>> aliases;
            const std::string prefix = base + "_a";
            for (const auto &kv : sounds.impl.storage) {
                if (!kv.first.starts_with(prefix)) continue;
                const std::string rest = kv.first.substr(prefix.size());
                if (rest.empty() ||
                    rest.find_first_not_of("0123456789") != std::string::npos)
                    continue;
                aliases.emplace_back(std::stol(rest), kv.first);
            }
            std::sort(aliases.begin(), aliases.end());
            for (auto &alias : aliases) out.push_back(std::move(alias.second));
        }
        if (sounds.contains(base)) out.push_back(base);
        return out;
    }

    struct ResolvedInstance {
        VoiceKind kind = VoiceKind::Sound;
        std::string base;
        std::vector<std::string> candidates;
        std::function<float(float distance)> gain;
    };
    static std::optional<ResolvedInstance> resolve_instance(
        const std::string &name, bool prefer_alias,
        std::function<float(float)> gain) {
        std::vector<std::string> candidates =
            sound_candidates(name, prefer_alias);
        if (!candidates.empty())
            return ResolvedInstance{VoiceKind::Sound, name,
                                    std::move(candidates), std::move(gain)};
        if (MusicLibrary::get().contains(name))
            return ResolvedInstance{VoiceKind::Music, name, {name},
                                    std::move(gain)};
        return std::nullopt;
    }

    static std::string allocate_instance(
        const ResolvedInstance &resolved, const std::set<std::string> &reserved) {
        for (const auto &name : resolved.candidates) {
            if (reserved.contains(instance_key(resolved.kind, name)))
                continue;
            if (!voice_owns(resolved.kind, name) &&
                !instance_is_playing(resolved.kind, name))
                return name;
        }
        // Everything is busy. Reuse the earliest voice, and let a plain
        // one-shot with no voice go before any of them.
        std::string victim;
        std::uint64_t victim_sequence = 0;
        bool have_victim = false;
        for (const auto &name : resolved.candidates) {
            if (reserved.contains(instance_key(resolved.kind, name)))
                continue;
            std::uint64_t sequence = 0;
            auto it = voice_owners_.find(instance_key(resolved.kind, name));
            if (it != voice_owners_.end() && it->second < voice_slots_.size() &&
                voice_slots_[it->second].voice)
                sequence = voice_slots_[it->second].voice->sequence;
            if (!have_victim || sequence < victim_sequence) {
                victim = name;
                victim_sequence = sequence;
                have_victim = true;
            }
        }
        // Planning only. The caller retires victims once every layer
        // has a distinct instance, so a voice that can't start doesn't
        // stop one that's playing.
        return have_victim ? victim : std::string{};
    }

    static VoiceHandle start_voice(const char *name,
                                   std::optional<Vector3Type> position,
                                   SpatialSample sample, VoiceConfig config,
                                   bool looping) {
        if (!name) return {};
        std::vector<ResolvedInstance> resolved;
        auto main = resolve_instance(name, config.prefer_alias, config.gain);
        if (!main) {
            log_warn("sound_system voice: nothing loaded named '{}'", name);
            return {};
        }
        resolved.push_back(std::move(*main));
        for (const auto &layer : config.layers) {
            auto inst =
                resolve_instance(layer.name, config.prefer_alias, layer.gain);
            if (!inst) {
                log_warn("sound_system voice: no layer loaded named '{}'",
                         layer.name.c_str());
                return {};
            }
            resolved.push_back(std::move(*inst));
        }

        std::set<std::string> reserved;
        std::vector<VoiceInstance> instances;
        for (auto &entry : resolved) {
            const std::string chosen = allocate_instance(entry, reserved);
            if (chosen.empty()) {
                log_warn("sound_system voice: '{}' has no instance left for "
                         "another layer",
                         entry.base.c_str());
                return {};
            }
            reserved.insert(instance_key(entry.kind, chosen));
            instances.push_back(
                VoiceInstance{entry.kind, chosen, entry.gain, 1.f, false});
        }
        for (const auto &inst : instances) {
            retire_voice_for(inst.kind, inst.name);
            backend_stop(inst.kind, inst.name);
            if (inst.kind == VoiceKind::Music)
                MusicLibrary::get().get(inst.name).looping = looping;
        }

        float max_distance = config.default_max_distance;
        if (resolved[0].kind == VoiceKind::Sound) {
            auto &sounds = SoundLibrary::get();
            max_distance = sounds.range_of(
                instances[0].name,
                sounds.range_of(resolved[0].base, config.default_max_distance));
        }
        config.layers.clear();
        config.gain = {};

        size_t index = voice_slots_.size();
        for (size_t i = 0; i < voice_slots_.size(); ++i)
            if (!voice_slots_[i].voice) {
                index = i;
                break;
            }
        if (index == voice_slots_.size()) voice_slots_.emplace_back();
        VoiceSlot &slot = voice_slots_[index];
        ++slot.generation;
        slot.voice = VoiceState{instances, config, std::move(sample),
                                position, SpatialGain{}, max_distance,
                                ++voice_sequence_, looping, false, false};
        for (const auto &inst : slot.voice->instances)
            voice_owners_[instance_key(inst.kind, inst.name)] = index;
        const VoiceHandle handle{index + 1, slot.generation};

        evaluate_voice(index);
        VoiceState *voice = find_voice(handle);
        if (!voice) return {};
        // One record per instance, at the gain it actually started at.
        // Later movement isn't a play and doesn't add records.
        for (const auto &inst : voice->instances) {
            const float volume =
                inst.kind == VoiceKind::Sound
                    ? SoundLibrary::get().effective_volume(inst.name) *
                          SoundLibrary::get().fade_gain(inst.name) * inst.scale
                    : MusicLibrary::get().effective_volume(inst.name) *
                          MusicLibrary::get().fade_gain(inst.name) * inst.scale;
            const std::string bus = inst.kind == VoiceKind::Sound
                                        ? SoundLibrary::get().bus_of(inst.name)
                                        : MusicLibrary::get().bus_of(inst.name);
            record_play(PlayRecord{inst.name, bus, volume,
                                   voice->last_gain.pan, config.pitch,
                                   voice->position});
        }
        if (voice->instances[0].kind == VoiceKind::Sound) {
            SoundLibrary::get().note_played(voice->instances[0].name);
            if (voice->instances[0].name != resolved[0].base)
                SoundLibrary::get().note_played(resolved[0].base);
        }
        if (audio_enabled_) start_backend(*voice);
        return handle;
    }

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

    void install(PluginContext &ctx) const {
        const bool existed =
            ctx.collection.has_singleton<sound_system::SoundEmitter>();
        auto &emitter = ctx.ensure_singleton<sound_system::SoundEmitter>();
        if (!existed) emitter.default_alias_copies = default_alias_copies;
        ctx.add_system(Stage::Update,
                       std::make_unique<sound_system::SoundPlaybackSystem>());
        ctx.add_system(Stage::Update,
                       std::make_unique<sound_system::FadeUpdateSystem>());
        ctx.add_system(Stage::Update,
                       std::make_unique<sound_system::VoiceUpdateSystem>());
        ctx.add_system(Stage::Update,
                       std::make_unique<sound_system::MusicUpdateSystem>());
    }
};
static_assert(InstallablePlugin<SoundPlugin>);

}  // namespace afterhours

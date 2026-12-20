#pragma once

// The sound and music libraries, fades, spatial voice evaluation and
// allocation, the playback, fade, voice and music systems, and plugin
// installation. Included by sound_system.h in header-only mode, and by
// src/lib/sound_system.cpp in compiled mode. The bodies are the ones
// that were in the header, in the same order, including the raylib arms
// inside them: the other backends keep recording, captioning and
// evaluating voices without sending a play anywhere, as before.

#include "sound_system.h"

#include <algorithm>
#include <cmath>

#include "../logging.h"

namespace afterhours {

AH_DEF float sound_system::backend_pan(float logical_pan) {
    const float pan = std::clamp(logical_pan, 0.f, 1.f);
#ifdef AFTER_HOURS_USE_RAYLIB
    return 1.f - pan;
#else
    return pan;
#endif
}

AH_DEF sound_system::SpatialGain sound_system::spatial_gain(const Listener &listener,
                                const Vector3Type &source,
                                float max_distance,
                                float reference_distance) {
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

AH_DEF void sound_system::SoundLibrary::set_bus(const std::string &name, const std::string &bus) {
    bus_by_name[name] = bus;
    if (contains(name)) apply_volume(name);
}

AH_DEF void sound_system::SoundLibrary::set_bus_volume(const std::string &bus, float volume) {
    bus_volumes[bus] = std::max(0.f, volume);
    for (const auto &[name, b] : bus_by_name)
        if (b == bus && contains(name)) apply_volume(name);
    if (bus == "effects") {
        for (const auto &kv : impl.storage)
            if (!bus_by_name.contains(kv.first)) apply_volume(kv.first);
    }
}

} // namespace afterhours
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING

namespace afterhours {

AH_DEF std::vector<std::string> sound_system::SoundLibrary::known_buses() const {
    std::set<std::string> out{"effects"};
    for (const auto &kv : bus_volumes) out.insert(kv.first);
    for (const auto &kv : bus_by_name) out.insert(kv.second);
    return {out.begin(), out.end()};
}

} // namespace afterhours
#endif

namespace afterhours {

AH_DEF void sound_system::SoundLibrary::apply_volume(const std::string &name) {
#ifdef AFTER_HOURS_USE_RAYLIB
    // A spatial voice owns its instance's gain, so bus, master,
    // and fade changes compose under the spatial scale instead
    // of resetting a distant voice to full volume.
    ::afterhours::SetSoundVolume(
        get(name), effective_volume(name) * fade_gain(name) *
                       voice_scale_for(VoiceKind::Sound, name));
#else
    (void)name;
#endif
}

AH_DEF void sound_system::SoundLibrary::load_on_bus(const char *filename, const char *name,
                 const std::string &bus) {
    const bool was_present = contains(name);
    impl.load(filename, name);
    if (!was_present && contains(name)) bus_by_name[name] = bus;
    if (contains(name)) apply_volume(name);
}

AH_DEF bool sound_system::SoundLibrary::add(const std::string &name, SoundType sound,
         const std::string &bus) {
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

AH_DEF void sound_system::SoundLibrary::load_pool(const char *filename, const char *name, int copies,
               const std::string &bus) {
    load_on_bus(filename, name, bus);
    if (!contains(name)) return;
#ifdef AFTER_HOURS_USE_RAYLIB
    for (int i = 0; i < copies; ++i) {
        const std::string alias =
            std::string{name} + "_a" + std::to_string(i);
        if (contains(alias)) continue;
        auto res = impl.add(alias.c_str(),
                            ::afterhours::LoadSoundAlias(get(name)));
        if (res) {
            bus_by_name[alias] = bus;
            apply_volume(alias);
        }
    }
#else
    (void)copies;
#endif
}

AH_DEF std::optional<sound_system::SoundLibrary::Caption> sound_system::SoundLibrary::last_caption() const {
    if (!last_) return std::nullopt;
    if (now() - last_->started_at >= last_->duration)
        return std::nullopt;
    return last_;
}

AH_DEF void sound_system::SoundLibrary::note_played(const std::string &name) {
    auto it = captions_.find(name);
    if (it == captions_.end()) return;
    last_ = it->second;
    last_->started_at = now();
}

AH_DEF void sound_system::SoundLibrary::play_loaded(const std::string &name, float volume_scale,
                 float pan, float pitch,
                 bool positional,
                 Vector3Type position) {
    if (!contains(name)) {
        log_warn("SoundLibrary::play: no sound loaded named '{}'",
                 name.c_str());
        return;
    }
    // Playing an instance directly reuses it, so any spatial
    // voice holding it ends and its handle goes stale.
    retire_voice_for(VoiceKind::Sound, name);
#ifdef AFTER_HOURS_USE_RAYLIB
    auto &sound = get(name);
    // Always send volume, pan, and pitch. A plain play after a
    // positional one used to inherit the old distance and side.
    ::afterhours::SetSoundVolume(
        sound, effective_volume(name) * volume_scale * fade_gain(name));
    ::afterhours::SetSoundPan(sound, backend_pan(pan));
    ::afterhours::SetSoundPitch(sound, pitch);
    if (audio_enabled_) ::afterhours::PlaySound(sound);
#endif
    record_play(PlayRecord{name, bus_of(name),
                           effective_volume(name) * volume_scale *
                               fade_gain(name),
                           pan, pitch,
                           positional ? std::optional<Vector3Type>(position)
                                      : std::nullopt});
    note_played(name);
}

AH_DEF void sound_system::SoundLibrary::stop(const std::string &name) {
    fades.erase(name);
    retire_voice_for(VoiceKind::Sound, name);
#ifdef AFTER_HOURS_USE_RAYLIB
    if (contains(name)) {
        ::afterhours::StopSound(get(name));
        apply_volume(name);
    }
#endif
}

AH_DEF void sound_system::SoundLibrary::pause(const std::string &name) {
    // A paused voice must not look finished to the voice tick,
    // and its layers pause with it so they stay in step.
    if (pause_voice_for(VoiceKind::Sound, name, true)) return;
#ifdef AFTER_HOURS_USE_RAYLIB
    if (contains(name)) ::afterhours::PauseSound(get(name));
#endif
}

AH_DEF void sound_system::SoundLibrary::resume(const std::string &name) {
    if (pause_voice_for(VoiceKind::Sound, name, false)) return;
#ifdef AFTER_HOURS_USE_RAYLIB
    if (contains(name)) ::afterhours::ResumeSound(get(name));
#endif
}

AH_DEF bool sound_system::SoundLibrary::is_playing(const std::string &name) {
#ifdef AFTER_HOURS_USE_RAYLIB
    return contains(name) && ::afterhours::IsSoundPlaying(get(name));
#else
    (void)name;
    return false;
#endif
}

AH_DEF void sound_system::SoundLibrary::set_fade_level(const std::string &name, float level) {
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

AH_DEF void sound_system::SoundLibrary::play_random_match(const std::string &prefix) {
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

AH_DEF void sound_system::SoundLibrary::play_if_none_playing(const std::string &prefix) {
    auto matches = impl.lookup(prefix);
    if (matches.first == matches.second) {
        log_warn("got no matches for your prefix search: {}", prefix);
        return;
    }
#ifdef AFTER_HOURS_USE_RAYLIB
    for (auto it = matches.first; it != matches.second; ++it) {
        if (voice_owns(VoiceKind::Sound, it->first) ||
            ::afterhours::IsSoundPlaying(it->second)) {
            return;
        }
    }
#endif
    play_loaded(matches.first->first);
}

AH_DEF void sound_system::SoundLibrary::play_first_available_match(const std::string &prefix) {
    auto matches = impl.lookup(prefix);
    if (matches.first == matches.second) {
        log_warn("got no matches for your prefix search: {}", prefix);
        return;
    }
#ifdef AFTER_HOURS_USE_RAYLIB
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
#endif
    play_loaded(matches.first->first);
}

AH_DEF void sound_system::SoundLibrary::update_volume(const float new_v) {
    current_volume = new_v;
    for (const auto &kv : impl.storage) apply_volume(kv.first);
}

AH_DEF void sound_system::SoundLibrary::unload_all() {
    retire_voices_of_kind(VoiceKind::Sound);
    impl.unload_all();
    bus_by_name.clear();
    range_by_name.clear();
    fades.clear();
}

AH_DEF void sound_system::SoundLibrary::advance_fades(float dt) {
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

AH_DEF void sound_system::SoundLibrary::begin_fade(const std::string &name, float target, float seconds,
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

AH_DEF SoundType sound_system::SoundLibrary::SoundLibraryImpl::convert_filename_to_object(
    const char *, const char *filename) {
#ifdef AFTER_HOURS_USE_RAYLIB
    return ::afterhours::LoadSound(filename);
#else
    (void)filename;
    return SoundType{};
#endif
}

AH_DEF void sound_system::SoundLibrary::SoundLibraryImpl::unload(SoundType sound) {
#ifdef AFTER_HOURS_USE_RAYLIB
    ::afterhours::UnloadSound(sound);
#else
    (void)sound;
#endif
}

AH_DEF void sound_system::MusicLibrary::set_bus_volume(const std::string &bus, float volume) {
    bus_volumes[bus] = std::max(0.f, volume);
    for (const auto &kv : impl.storage)
        if (bus_of(kv.first) == bus) apply_volume(kv.first);
}

} // namespace afterhours
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING

namespace afterhours {

AH_DEF std::vector<std::string> sound_system::MusicLibrary::known_buses() const {
    std::set<std::string> out{"music"};
    for (const auto &kv : bus_volumes) out.insert(kv.first);
    for (const auto &kv : bus_by_name) out.insert(kv.second);
    return {out.begin(), out.end()};
}

} // namespace afterhours
#endif

namespace afterhours {

AH_DEF void sound_system::MusicLibrary::apply_volume(const std::string &name) {
#ifdef AFTER_HOURS_USE_RAYLIB
    ::afterhours::SetMusicVolume(
        get(name), effective_volume(name) * fade_gain(name) *
                       voice_scale_for(VoiceKind::Music, name));
#else
    (void)name;
#endif
}

AH_DEF void sound_system::MusicLibrary::load_on_bus(const char *filename, const char *name,
                 const std::string &bus) {
    const bool was_present = contains(name);
    impl.load(filename, name);
    if (!was_present && contains(name)) bus_by_name[name] = bus;
    if (contains(name)) apply_volume(name);
}

AH_DEF bool sound_system::MusicLibrary::add(const std::string &name, MusicType music,
         const std::string &bus) {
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

AH_DEF void sound_system::MusicLibrary::play(const std::string &name) {
    if (!contains(name)) {
        log_warn("MusicLibrary::play: no music loaded named '{}'",
                 name.c_str());
        return;
    }
    retire_voice_for(VoiceKind::Music, name);
#ifdef AFTER_HOURS_USE_RAYLIB
    auto &music = get(name);
    apply_volume(name);
    ::afterhours::SetMusicPan(music, backend_pan(0.5f));
    ::afterhours::SetMusicPitch(music, 1.f);
    if (audio_enabled_) ::afterhours::PlayMusicStream(music);
#endif
    record_play(PlayRecord{name, bus_of(name),
                           effective_volume(name) * fade_gain(name),
                           0.5f, 1.f, std::nullopt});
}

AH_DEF void sound_system::MusicLibrary::stop(const std::string &name) {
    fades.erase(name);
    retire_voice_for(VoiceKind::Music, name);
#ifdef AFTER_HOURS_USE_RAYLIB
    if (contains(name)) {
        ::afterhours::StopMusicStream(get(name));
        apply_volume(name);
    }
#endif
}

AH_DEF void sound_system::MusicLibrary::pause(const std::string &name) {
    if (pause_voice_for(VoiceKind::Music, name, true)) return;
#ifdef AFTER_HOURS_USE_RAYLIB
    if (contains(name)) ::afterhours::PauseMusicStream(get(name));
#endif
}

AH_DEF void sound_system::MusicLibrary::resume(const std::string &name) {
    if (pause_voice_for(VoiceKind::Music, name, false)) return;
#ifdef AFTER_HOURS_USE_RAYLIB
    if (contains(name)) ::afterhours::ResumeMusicStream(get(name));
#endif
}

AH_DEF bool sound_system::MusicLibrary::is_playing(const std::string &name) {
#ifdef AFTER_HOURS_USE_RAYLIB
    return contains(name) &&
           ::afterhours::IsMusicStreamPlaying(get(name));
#else
    (void)name;
    return false;
#endif
}

AH_DEF void sound_system::MusicLibrary::set_fade_level(const std::string &name, float level) {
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

AH_DEF void sound_system::MusicLibrary::update_volume(const float new_v) {
    current_volume = new_v;
    for (const auto &kv : impl.storage) apply_volume(kv.first);
}

AH_DEF void sound_system::MusicLibrary::unload_all() {
    retire_voices_of_kind(VoiceKind::Music);
    impl.unload_all();
    bus_by_name.clear();
    fades.clear();
}

AH_DEF void sound_system::MusicLibrary::update() {
    for (const auto &kv : impl.storage) {
#ifdef AFTER_HOURS_USE_RAYLIB
        ::afterhours::UpdateMusicStream(kv.second);
#else
        (void)kv;
#endif
    }
}

AH_DEF void sound_system::MusicLibrary::advance_fades(float dt) {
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

AH_DEF void sound_system::MusicLibrary::begin_fade(const std::string &name, float target, float seconds,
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

AH_DEF MusicType sound_system::MusicLibrary::MusicLibraryImpl::convert_filename_to_object(
    const char *, const char *filename) {
#ifdef AFTER_HOURS_USE_RAYLIB
    return ::afterhours::LoadMusicStream(filename);
#else
    (void)filename;
    return MusicType{};
#endif
}

AH_DEF void sound_system::MusicLibrary::MusicLibraryImpl::unload(MusicType music) {
#ifdef AFTER_HOURS_USE_RAYLIB
    ::afterhours::UnloadMusicStream(music);
#else
    (void)music;
#endif
}

AH_DEF void sound_system::SoundPlaybackSystem::for_each_with(Entity &entity, PlaySoundRequest &req,
                           float) {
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

AH_DEF void sound_system::SoundPlaybackSystem::ensure_alias_names(SoundEmitter *emitter,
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

AH_DEF void sound_system::SoundPlaybackSystem::play_with_alias_or_name(SoundEmitter *emitter,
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
#ifdef AFTER_HOURS_USE_RAYLIB
                if (!::afterhours::IsSoundPlaying(s)) {
#else
                if (true) {
                    (void)s;
#endif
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

AH_DEF void sound_system::FadeUpdateSystem::once(float dt) {
    SoundLibrary::get().advance_fades(dt);
    MusicLibrary::get().advance_fades(dt);
}

AH_DEF void sound_system::VoiceUpdateSystem::once(float) { update_voices(); }

AH_DEF void sound_system::MusicUpdateSystem::once(float) { MusicLibrary::get().update(); }

AH_DEF void sound_system::add_singleton_components(Entity &entity) {
    entity.addComponent<SoundEmitter>();
    EntityHelper::registerSingleton<SoundEmitter>(entity);
}

AH_DEF void sound_system::enforce_singletons(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<developer::EnforceSingleton<SoundEmitter>>());
}

AH_DEF void sound_system::register_update_systems(SystemManager &sm) {
    sm.register_update_system(std::make_unique<SoundPlaybackSystem>());
    sm.register_update_system(std::make_unique<FadeUpdateSystem>());
    sm.register_update_system(std::make_unique<VoiceUpdateSystem>());
    sm.register_update_system(std::make_unique<MusicUpdateSystem>());
}

AH_DEF void sound_system::set_listener(const Listener &listener) {
    listener_ = listener;
    evaluate_voices();
}

AH_DEF void sound_system::set_listener_position(Vector3Type position,
                                  Vector3Type forward) {
    listener_.position = position;
    listener_.forward = forward;
    evaluate_voices();
}

AH_DEF bool sound_system::play_at(const char *name, Vector3Type position,
                    float base_volume,
                    float default_max_distance,
                    float pitch) {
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

AH_DEF void sound_system::fade_to(const std::string &name, float target, float seconds) {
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

AH_DEF void sound_system::stop_with_fade(const std::string &name, float seconds) {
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

AH_DEF void sound_system::set_fade_level(const std::string &name, float level) {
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

AH_DEF float sound_system::fade_level(const std::string &name) {
    if (SoundLibrary::get().contains(name))
        return SoundLibrary::get().fade_level(name);
    if (MusicLibrary::get().contains(name))
        return MusicLibrary::get().fade_level(name);
    return 1.f;
}

} // namespace afterhours
#ifdef AFTER_HOURS_ENABLE_E2E_TESTING

namespace afterhours {

AH_DEF std::vector<std::string> sound_system::known_buses() {
    std::set<std::string> out{"effects", "music"};
    for (const auto &bus : SoundLibrary::get().known_buses())
        out.insert(bus);
    for (const auto &bus : MusicLibrary::get().known_buses())
        out.insert(bus);
    return {out.begin(), out.end()};
}

AH_DEF bool sound_system::has_bus(const std::string &bus) {
    for (const auto &known : known_buses())
        if (known == bus) return true;
    return false;
}

} // namespace afterhours
#endif

namespace afterhours {

AH_DEF int sound_system::play_count(const std::string &name) {
    int n = 0;
    for (const auto &r : play_log_)
        if (r.name == name) ++n;
    return n;
}

AH_DEF void sound_system::record_play(PlayRecord rec) {
    if (!recording_) return;
    rec.time = play_clock_ ? play_clock_() : monotonic_seconds();
    play_log_.push_back(std::move(rec));
}

AH_DEF void sound_system::set_audio_enabled(bool enabled) {
    if (audio_enabled_ == enabled) return;
    audio_enabled_ = enabled;
    if (enabled) return;
    for (auto &slot : voice_slots_)
        if (slot.voice) slot.voice->backend_started = false;
#ifdef AFTER_HOURS_USE_RAYLIB
    auto &sounds = SoundLibrary::get();
    for (const auto &kv : sounds.impl.storage)
        ::afterhours::StopSound(kv.second);
    auto &music = MusicLibrary::get();
    for (const auto &kv : music.impl.storage)
        ::afterhours::StopMusicStream(kv.second);
#endif
}

AH_DEF void sound_system::set_master_volume(float volume) {
    master_volume = volume;
    auto &sounds = SoundLibrary::get();
    auto &music = MusicLibrary::get();
    sounds.update_volume(sounds.get_volume());
    music.update_volume(music.get_volume());
}

AH_DEF float sound_system::monotonic_seconds() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<float>(
               std::chrono::steady_clock::now() - start)
        .count();
}

AH_DEF float sound_system::voice_scale_for(VoiceKind kind, const std::string &name) {
    auto it = voice_owners_.find(instance_key(kind, name));
    if (it == voice_owners_.end() || it->second >= voice_slots_.size())
        return 1.f;
    const auto &voice = voice_slots_[it->second].voice;
    if (!voice) return 1.f;
    for (const auto &inst : voice->instances)
        if (inst.kind == kind && inst.name == name) return inst.scale;
    return 1.f;
}

AH_DEF sound_system::VoiceState *sound_system::find_voice(VoiceHandle handle) {
    if (handle.slot == 0 || handle.slot > voice_slots_.size())
        return nullptr;
    VoiceSlot &slot = voice_slots_[handle.slot - 1];
    if (!slot.voice || slot.generation != handle.generation) return nullptr;
    return &*slot.voice;
}

AH_DEF sound_system::VoiceState *sound_system::voice_at(size_t index, std::uint64_t generation) {
    if (index >= voice_slots_.size()) return nullptr;
    VoiceSlot &slot = voice_slots_[index];
    if (!slot.voice || slot.generation != generation) return nullptr;
    return &*slot.voice;
}

AH_DEF bool sound_system::instance_contains(VoiceKind kind, const std::string &name) {
    return kind == VoiceKind::Sound
               ? SoundLibrary::get().contains(name)
               : MusicLibrary::get().contains(name);
}

AH_DEF bool sound_system::instance_is_playing(VoiceKind kind, const std::string &name) {
#ifdef AFTER_HOURS_USE_RAYLIB
    if (!instance_contains(kind, name)) return false;
    return kind == VoiceKind::Sound
               ? ::afterhours::IsSoundPlaying(SoundLibrary::get().get(name))
               : ::afterhours::IsMusicStreamPlaying(
                     MusicLibrary::get().get(name));
#else
    (void)kind; (void)name;
    return false;
#endif
}

AH_DEF bool sound_system::voice_is_playing(VoiceHandle handle) {
    const VoiceState *voice = find_voice(handle);
    if (!voice || voice->paused || !voice->backend_started) return false;
    for (const auto &inst : voice->instances)
        if (instance_is_playing(inst.kind, inst.name)) return true;
    return false;
}

AH_DEF std::string sound_system::voice_instance_name(VoiceHandle handle) {
    const VoiceState *voice = find_voice(handle);
    return voice && !voice->instances.empty() ? voice->instances[0].name
                                               : std::string{};
}

AH_DEF std::optional<Vector3Type> sound_system::voice_position(VoiceHandle handle) {
    const VoiceState *voice = find_voice(handle);
    return voice ? voice->position : std::nullopt;
}

AH_DEF sound_system::SpatialGain sound_system::voice_gain(VoiceHandle handle) {
    const VoiceState *voice = find_voice(handle);
    return voice ? voice->last_gain : SpatialGain{};
}

AH_DEF void sound_system::voice_set_position(VoiceHandle handle, Vector3Type position) {
    VoiceState *voice = find_voice(handle);
    if (!voice) return;
    voice->sample = {};
    voice->position = position;
    evaluate_voice(static_cast<size_t>(handle.slot - 1));
}

AH_DEF void sound_system::voice_stop(VoiceHandle handle) {
    if (find_voice(handle)) retire_voice(static_cast<size_t>(handle.slot - 1));
}

AH_DEF void sound_system::backend_stop(VoiceKind kind, const std::string &name) {
#ifdef AFTER_HOURS_USE_RAYLIB
    if (!instance_contains(kind, name)) return;
    if (kind == VoiceKind::Sound)
        ::afterhours::StopSound(SoundLibrary::get().get(name));
    else
        ::afterhours::StopMusicStream(MusicLibrary::get().get(name));
#else
    (void)kind; (void)name;
#endif
}

AH_DEF void sound_system::backend_play(VoiceKind kind, const std::string &name) {
#ifdef AFTER_HOURS_USE_RAYLIB
    if (!instance_contains(kind, name)) return;
    if (kind == VoiceKind::Sound)
        ::afterhours::PlaySound(SoundLibrary::get().get(name));
    else
        ::afterhours::PlayMusicStream(MusicLibrary::get().get(name));
#else
    (void)kind; (void)name;
#endif
}

AH_DEF void sound_system::backend_pause(VoiceKind kind, const std::string &name,
                          bool paused) {
#ifdef AFTER_HOURS_USE_RAYLIB
    if (!instance_contains(kind, name)) return;
    if (kind == VoiceKind::Sound) {
        if (paused) ::afterhours::PauseSound(SoundLibrary::get().get(name));
        else ::afterhours::ResumeSound(SoundLibrary::get().get(name));
    } else {
        if (paused) ::afterhours::PauseMusicStream(MusicLibrary::get().get(name));
        else ::afterhours::ResumeMusicStream(MusicLibrary::get().get(name));
    }
#else
    (void)kind; (void)name; (void)paused;
#endif
}

AH_DEF void sound_system::apply_instance(const VoiceInstance &inst, float pan,
                           float pitch) {
#ifdef AFTER_HOURS_USE_RAYLIB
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
#else
    (void)inst; (void)pan; (void)pitch;
#endif
}

AH_DEF void sound_system::start_backend(VoiceState &voice) {
    // One loop, no evaluation in between. Layers that are meant to
    // sound like one phrase have to begin together.
    for (const auto &inst : voice.instances)
        backend_play(inst.kind, inst.name);
    voice.backend_started = true;
    for (auto &inst : voice.instances)
        inst.seen_playing =
            inst.seen_playing || instance_is_playing(inst.kind, inst.name);
}

AH_DEF void sound_system::voice_pause(VoiceHandle handle, bool paused) {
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

AH_DEF bool sound_system::pause_voice_for(VoiceKind kind, const std::string &name,
                            bool paused) {
    auto it = voice_owners_.find(instance_key(kind, name));
    if (it == voice_owners_.end() || it->second >= voice_slots_.size())
        return false;
    voice_pause(VoiceHandle{it->second + 1,
                            voice_slots_[it->second].generation},
                paused);
    return true;
}

AH_DEF void sound_system::retire_voice(size_t index) {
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

AH_DEF void sound_system::retire_voice_for(VoiceKind kind, const std::string &name) {
    auto it = voice_owners_.find(instance_key(kind, name));
    if (it != voice_owners_.end()) retire_voice(it->second);
}

AH_DEF void sound_system::retire_voices_of_kind(VoiceKind kind) {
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

AH_DEF void sound_system::evaluate_voice(size_t index) {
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

AH_DEF void sound_system::update_voices() {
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

AH_DEF std::vector<std::string> sound_system::sound_candidates(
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

AH_DEF std::optional<sound_system::ResolvedInstance> sound_system::resolve_instance(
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

AH_DEF std::string sound_system::allocate_instance(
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

AH_DEF sound_system::VoiceHandle sound_system::start_voice(const char *name,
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

AH_DEF void SoundPlugin::install(PluginContext &ctx) const {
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

} // namespace afterhours

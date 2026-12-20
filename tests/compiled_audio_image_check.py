#!/usr/bin/env python3
"""Play, decode and encode the same things compiled and header-only.

The subsystem tests own what the answers should be. This owns the move:
three small games built through tools/afterhours_lib.mk, their own units
at -O0 calling the moved bodies, and the same sources header-only, with
the output required to match byte for byte.

None carries the whole sound system, the CPU image operations and capture
encoding, pixels included. Raylib carries the device forwards and the
GPU texture bridges on a headless frame. Sokol, on Apple, drives the
mixer callback directly so WAV decoding and mixing are checked without
an audio device, and a psx game takes only core and backend, which is
where its decoder now lives. Each game also proves who implemented stb on its
backend, from the objects rather than from a comment: the library unit
on none, raylib's library on raylib, the SOKOL_IMPL unit on sokol, and
nowhere else.

    python3 tests/compiled_audio_image_check.py [--cxx clang++]
        [--brew-include /opt/homebrew/include]
        [--raylib-prefix /opt/homebrew/opt/raylib]
"""

import argparse
import platform
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
failures = []

# One source for the CPU work, shared by the none and sokol games where
# it fits, and spelled out where a backend has a device of its own.
PIXELS = r'''
std::uint64_t hash_bytes(std::span<const std::uint8_t> bytes) {
  std::uint64_t h = 1469598103934665603ull;
  for (std::uint8_t b : bytes) {
    h ^= b;
    h *= 1099511628211ull;
  }
  return h;
}

void show_image(const char *what, const Image &image) {
  std::printf("%-12s %dx%d hash %llu", what, image.width, image.height,
              static_cast<unsigned long long>(hash_bytes(image.rgba)));
  for (auto [x, y] : {std::pair{0, 0}, {image.width / 2, image.height / 2},
                      {image.width - 1, image.height - 1}}) {
    Color c = image.pixel(x, y);
    std::printf(" %d,%d,%d,%d", c.r, c.g, c.b, c.a);
  }
  std::printf("\n");
}
'''

NONE_MAIN = r'''
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <utility>
#include <vector>

// The header-only spelling, carried into compiled mode on purpose: the
// compiled game must ignore it and take stb from the library unit, not
// grow a second decoder in this file.
#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include "src/capture_async.h"
#include "src/image.h"
#include "src/plugins/sound_system.h"

using namespace afterhours;
''' + PIXELS + r'''
int main(int argc, char **argv) {
  const std::filesystem::path dir = argc > 1 ? argv[1] : ".";
  using Audio = sound_system;
  auto &sounds = Audio::SoundLibrary::get();
  auto &music = Audio::MusicLibrary::get();

  std::vector<float> tone(4410);
  for (size_t i = 0; i < tone.size(); i++)
    tone[i] = static_cast<float>(static_cast<int>(i % 97) - 48) / 96.f;
  const auto wav = dir / "tone.wav";
  std::printf("wav exported %d size %ju bad %d\n",
              export_wav(wav.string().c_str(), tone, 44100, 1),
              static_cast<std::uintmax_t>(std::filesystem::file_size(wav)),
              export_wav(nullptr, tone, 44100, 1));
  (void)load_sound_from_samples(tone, 44100, 1);
  (void)synth::beep(440.f, 0.1f);

  Audio::Listener listener;
  for (Vector3Type at : {Vector3Type{0.f, 0.f, -2.f}, {5.f, 0.f, 0.f},
                         {-5.f, 0.f, 0.f}, {0.f, 0.f, -20.f}}) {
    auto g = Audio::spatial_gain(listener, at, 10.f);
    std::printf("spatial %.3f %.3f %.3f %.3f pan %.3f\n", g.volume, g.pan,
                g.distance, g.side, Audio::backend_pan(g.pan));
  }

  float now = 100.f;
  sounds.set_caption_clock([&] { return now; });
  Audio::set_play_clock([&] { return now; });
  Audio::set_recording(true);
  sounds.load_on_bus("bird.wav", "bird", "ambience");
  sounds.load("wind.wav", "wind");
  sounds.load_pool("chirp.wav", "chirp", 2);
  sounds.add_samples("beep", tone, 44100, 1, "effects");
  sounds.set_range("bird", 10.f);
  sounds.set_caption("bird", "[bird chirps]", 3.f);
  music.load("song.ogg", "song");
  Audio::set_master_volume(0.5f);
  Audio::set_sound_volume(0.8f);
  Audio::set_bus_volume("ambience", 0.5f);
  std::printf("volumes %.3f %.3f %.3f bus %s range %.1f\n",
              sounds.effective_volume("bird"), music.effective_volume("song"),
              Audio::get_bus_volume("ambience"), sounds.bus_of("bird").c_str(),
              sounds.range_of("bird", 50.f));
  Audio::set_listener(listener);
  std::printf("play_at %d %d caption %s %.1f\n",
              Audio::play_at("bird", {0.f, 0.f, -2.f}),
              Audio::play_at("bird", {0.f, 0.f, -40.f}),
              sounds.last_caption()->text.c_str(),
              sounds.last_caption()->started_at);
  sounds.play_first_available_match("wi");
  sounds.play_if_none_playing("be");
  sounds.play_random_match("chirp");
  music.play("song");
  Audio::fade_to("bird", 0.25f, 1.f);
  Audio::FadeUpdateSystem{}.once(0.5f);
  std::printf("fade %.3f ", Audio::fade_level("bird"));
  Audio::FadeUpdateSystem{}.once(0.5f);
  std::printf("%.3f music %.3f\n", Audio::fade_level("bird"),
              Audio::fade_level("song"));
  Audio::set_fade_level("song", 0.4f);
  Audio::stop_with_fade("wind", 0.f);

  Audio::VoiceConfig config;
  config.default_max_distance = 20.f;
  config.layers.push_back(
      {"wind", [](float distance) { return distance / 20.f; }});
  auto voice = Audio::play_voice_at("bird", {3.f, 0.f, -4.f}, config);
  std::printf("voice %d %s gain %.3f %.3f %.3f pos %.1f %.1f\n",
              voice.valid(), voice.instance_name().c_str(), voice.gain().volume,
              voice.gain().pan, voice.gain().distance, voice.position()->x,
              voice.position()->z);
  voice.set_position({-6.f, 0.f, 0.f});
  std::printf("moved gain %.3f %.3f playing %d\n", voice.gain().volume,
              voice.gain().pan, voice.is_playing());
  voice.pause();
  voice.resume();
  Audio::VoiceUpdateSystem{}.once(0.016f);
  auto loop = Audio::start_ambient_loop(
      "chirp", [](const Audio::Listener &) {
        return std::optional<Vector3Type>{{0.f, 0.f, -3.f}};
      });
  std::printf("loop %d %s %.3f\n", loop.valid(), loop.instance_name().c_str(),
              loop.gain().volume);
  voice.stop();
  std::printf("stopped %d log %zu count %d expected %d\n", voice.valid(),
              Audio::play_log().size(), Audio::play_count("bird"),
              Audio::expect_sound_played("song"));
  for (const auto &r : Audio::play_log())
    std::printf("  played %-6s %-9s %.3f %.3f %.3f %.1f\n", r.name.c_str(),
                r.bus.c_str(), r.volume, r.pan, r.pitch, r.time);
  std::printf("buses %zu %d %d\n", Audio::known_buses().size(),
              Audio::has_bus("ambience"), Audio::has_bus("nope"));
  music.update();
  music.pause("song");
  music.resume("song");
  music.stop("song");
  sounds.stop("bird");
  Audio::set_audio_enabled(false);
  std::printf("audio enabled %d sizeof %zu %zu\n", Audio::audio_enabled(),
              sizeof(Audio::SoundLibrary), sizeof(Audio::VoiceHandle));

  // A playback request through the system, and the singleton wiring.
  Entity entity;
  Audio::add_singleton_components(entity);
  entity.addComponent<Audio::PlaySoundRequest>("wind");
  Audio::SoundPlaybackSystem{}.for_each_with(
      entity, entity.get<Audio::PlaySoundRequest>(), 0.016f);
  SystemManager systems;
  Audio::enforce_singletons(systems);
  Audio::register_update_systems(systems);
  std::printf("request log %zu emitter %d\n", Audio::play_log().size(),
              entity.has<Audio::SoundEmitter>());

  auto image = make_image(24, 18, Color{10, 20, 30, 255});
  draw_rectangle(*image, RectangleType{2, 2, 12, 8}, Color{255, 0, 0, 255});
  draw_rectangle(*image, 16, 12, 20, 20, Color{0, 0, 255, 255});
  draw_circle(*image, 8, 6, 3, Color{0, 255, 0, 255});
  draw_circle_lines(*image, 8, 6, 5, Color{255, 255, 0, 255});
  draw_rectangle_lines(*image, RectangleType{1, 1, 22, 16}, 1,
                       Color{255, 255, 255, 255});
  draw_line_ex(*image, {0, 17}, {23, 12}, 2, Color{0, 255, 255, 255});
  show_image("drawn", *image);
  const auto png = encode_image(*image);
  const auto size = png ? image_size(*png) : std::nullopt;
  std::printf("png %zu header %d %d %dx%d bad %d limits %d\n", png->size(),
              (*png)[1], (*png)[2], size->width, size->height,
              decode_image(std::vector<std::uint8_t>{9, 9, 9}).has_value(),
              decode_image(*png, ImageLimits{4, 1 << 20}).has_value());
  show_image("decoded", *decode_image(*png));
  const auto file = dir / "card.png";
  std::printf("export %d size %dx%d\n", export_image(*image, file),
              image_size(file)->width, image_size(file)->height);
  show_image("loaded", *load_image(file));
  for (const char *format : {".png", ".bmp", ".tga", ".qoi"}) {
    auto bytes = export_image_to_memory(*image, format);
    std::printf("format %s %zu %llu\n", format, bytes->size(),
                static_cast<unsigned long long>(hash_bytes(*bytes)));
  }
  std::printf("jpg %zu unknown %d data size %d %d %d\n",
              export_image_to_memory(*image, ".jpg")->size(),
              export_image_to_memory(*image, ".nope").has_value(),
              pixel_data_size(7, 5, 7), pixel_data_size(7, 5, 14),
              pixel_data_size(7, 5, 99));

  Image ops = *image;
  flip_vertical(ops);
  flip_horizontal(ops);
  color_replace(ops, Color{255, 0, 0, 255}, Color{1, 2, 3, 255});
  show_image("flipped", ops);
  color_invert(ops);
  color_tint(ops, Color{200, 220, 255, 255});
  color_contrast(ops, 25.f);
  color_brightness(ops, -7);
  show_image("colours", ops);
  color_grayscale(ops);
  show_image("gray", *from_image(ops, RectangleType{3, 2, 9, 7}));
  std::printf("crop %d %d resize %d ", crop(ops, RectangleType{2, 2, 12, 9}),
              crop(ops, RectangleType{90, 90, 4, 4}), resize(ops, 31, 17));
  show_image("resized", ops);
  resize_nn(ops, 11, 6);
  show_image("nearest", ops);
  show_image("checked", *gen_image_checked(16, 12, 4, 3, Color{255, 0, 0, 255},
                                           Color{0, 0, 255, 255}));
  show_image("radial", *gen_image_gradient_radial(
                           17, 13, 0.7f, Color{255, 240, 200, 255},
                           Color{0, 0, 40, 255}));
  show_image("noise", *gen_image_value_noise(16, 16, 0, 0, 1.f));
  show_image("perlin", *gen_image_perlin_noise(16, 16, 0, 0, 1.f));
  for (PixelFormat format : {PixelFormat::RGBA8, PixelFormat::RGB8,
                             PixelFormat::Grayscale, PixelFormat::GrayAlpha}) {
    auto packed = convert_format(*image, format);
    std::printf("packed %d %zu %llu ", pixel_format_channels(format),
                packed->bytes.size(),
                static_cast<unsigned long long>(hash_bytes(packed->bytes)));
    show_image("unpacked", *image_from_formatted(*packed));
  }

  RGBACapture capture{16, 12, {}};
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 16; x++) {
      capture.pixels.insert(capture.pixels.end(),
                            {static_cast<std::uint8_t>(x * 16),
                             static_cast<std::uint8_t>(y * 20), 99, 255});
    }
  const auto encoded = capture_async::encode_png(capture);
  show_image("capture", *decode_image(encoded->bytes));
  auto future = capture_async::encode_async(capture);
  auto job = capture_async::save_async(capture, dir / "capture.png");
  std::printf("capture png %zu async %d job %d %d bad %d saved %d\n",
              encoded->bytes.size(), future.get()->bytes == encoded->bytes,
              job.valid(), job.wait(),
              capture_async::encode_png(RGBACapture{4, 4, {1}}).has_value(),
              capture_async::save_png(capture, dir / "capture2.png"));
  return 0;
}
'''

RAYLIB_MAIN = r'''
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <span>
#include <utility>
#include <vector>

#include "src/capture_async.h"
#include "src/graphics.h"
#include "src/image.h"
#include "src/plugins/audio_helpers.h"

using namespace afterhours;
''' + PIXELS + r'''
static int stream_calls = 0;
static void fill_tone(void *buffer, unsigned int frames) {
  stream_calls++;
  float *out = static_cast<float *>(buffer);
  for (unsigned int i = 0; i < frames; i++)
    out[i] = 0.25f;
}

int main(int argc, char **argv) {
  const std::filesystem::path dir = argc > 1 ? argv[1] : ".";
  raylib::SetTraceLogLevel(raylib::LOG_NONE);
  afterhours::InitAudioDevice();
  std::vector<float> tone(4410);
  for (size_t i = 0; i < tone.size(); i++)
    tone[i] = static_cast<float>(static_cast<int>(i % 97) - 48) / 96.f;
  const auto wav = dir / "tone.wav";
  export_wav(wav.string().c_str(), tone, 44100, 1);
  WaveType wave = afterhours::LoadWave(wav.string().c_str());
  std::printf("wave %u %u %u exported %d\n", wave.frameCount, wave.sampleRate,
              wave.channels, afterhours::ExportWave(wave, (dir / "again.wav").string().c_str()));
  SoundType from_wave = afterhours::LoadSoundFromWave(wave);
  afterhours::UnloadWave(wave);
  SoundType sound = afterhours::LoadSound(wav.string().c_str());
  SoundType alias = afterhours::LoadSoundAlias(sound);
  afterhours::SetMasterVolume(0.5f);
  afterhours::SetAudioStreamBufferSizeDefault(1024);
  std::printf("sound %d master %.3f device %d\n", sound.stream.buffer != nullptr,
              afterhours::GetMasterVolume(), afterhours::IsAudioDeviceReady());
  afterhours::PlaySound(sound);
  afterhours::PauseSound(sound);
  afterhours::ResumeSound(sound);
  afterhours::SetSoundVolume(sound, 0.5f);
  afterhours::SetSoundPitch(sound, 1.5f);
  afterhours::SetSoundPan(sound, 0.25f);
  afterhours::StopSound(sound);
  std::printf("stopped playing %d\n", afterhours::IsSoundPlaying(sound));
  afterhours::UnloadSoundAlias(alias);
  afterhours::UnloadSound(sound);
  afterhours::UnloadSound(from_wave);
  SoundType samples = load_sound_from_samples(tone, 44100, 1);
  SoundType beep = synth::beep(440.f, 0.05f);
  std::printf("samples %d beep %d bad %d\n", samples.stream.buffer != nullptr,
              beep.stream.buffer != nullptr,
              synth::beep(0.f, 1.f).stream.buffer != nullptr);
  afterhours::UnloadSound(samples);
  afterhours::UnloadSound(beep);

  MusicType music = afterhours::LoadMusicStream(wav.string().c_str());
  std::printf("music length %.3f\n", afterhours::GetMusicTimeLength(music));
  afterhours::PlayMusicStream(music);
  afterhours::SeekMusicStream(music, 0.05f);
  afterhours::UpdateMusicStream(music);
  afterhours::SetMusicVolume(music, 0.5f);
  afterhours::SetMusicPitch(music, 1.25f);
  afterhours::SetMusicPan(music, 0.75f);
  afterhours::PauseMusicStream(music);
  afterhours::ResumeMusicStream(music);
  afterhours::StopMusicStream(music);
  std::printf("music stopped %d played %.3f\n", afterhours::IsMusicStreamPlaying(music),
              afterhours::GetMusicTimePlayed(music));
  afterhours::UnloadMusicStream(music);
  std::vector<std::uint8_t> bytes(64, 0);
  (void)afterhours::LoadMusicStreamFromMemory(".wav", bytes);

  afterhours::AudioStream stream(44100, 1, &fill_tone);
  std::printf("stream %d %d %d ", stream.valid(), stream.sample_rate(),
              stream.channels());
  stream.start();
  stream.pause();
  stream.resume();
  stream.stop();
  stream.close();
  std::printf("closed %d\n", stream.valid());
  AudioStreamType raw = afterhours::LoadAudioStream(44100, 32, 1);
  afterhours::SetAudioStreamCallback(raw, &fill_tone);
  afterhours::SetAudioStreamVolume(raw, 0.5f);
  afterhours::SetAudioStreamPitch(raw, 1.1f);
  afterhours::SetAudioStreamPan(raw, 0.5f);
  afterhours::PlayAudioStream(raw);
  afterhours::PauseAudioStream(raw);
  afterhours::ResumeAudioStream(raw);
  afterhours::StopAudioStream(raw);
  std::printf("raw stream %d playing %d\n", afterhours::IsAudioStreamValid(raw),
              afterhours::IsAudioStreamPlaying(raw));
  afterhours::UnloadAudioStream(raw);
  afterhours::AttachAudioMixedProcessor(&fill_tone);
  afterhours::DetachAudioMixedProcessor(&fill_tone);
  afterhours::CloseAudioDevice();

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 64;
  config.height = 64;
  if (!graphics::init(config)) {
    std::printf("headless init failed\n");
    return 0;
  }
  auto checked = gen_image_checked(8, 8, 2, 2, Color{255, 0, 0, 255},
                                   Color{0, 0, 255, 255});
  auto texture = texture_from_image(*checked);
  std::printf("texture %d\n", texture.valid());
  show_image("gpu round", *image_from_texture(texture.handle));
  auto pixels = load_texture_from_pixels(checked->rgba, 8, 8, 7);
  std::printf("pixels texture %d\n", pixels.valid());
  auto canvas = make_image(120, 40, Color{0, 0, 0, 255});
  afterhours::Font font = load_font_from_file(
      (std::filesystem::path(argv[2]) / "tests/fixtures" /
       "AtkinsonHyperlegible-Regular.ttf").string().c_str());
  const bool drew = draw_text_ex(*canvas, font, "Hi", Vector2Type{4, 4}, 24.f,
                                 1.f, Color{255, 255, 255, 255});
  int lit = 0;
  for (size_t i = 0; i + 3 < canvas->rgba.size(); i += 4)
    lit += canvas->rgba[i] > 127;
  std::printf("text into image %d lit %d\n", drew, lit);
  raylib::SetTraceLogLevel(raylib::LOG_NONE);
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 255, 255});
  draw_rectangle(RectangleType{8, 8, 20, 12}, Color{255, 0, 0, 255});
  graphics::end_frame();
  auto screen = image_from_screen();
  std::printf("screen %d ", screen.has_value());
  if (screen) {
    Color in = screen->pixel(12, 12), out = screen->pixel(50, 50);
    std::printf("%dx%d in %d,%d,%d out %d,%d,%d\n", screen->width,
                screen->height, in.r, in.g, in.b, out.r, out.g, out.b);
    RGBACapture capture{screen->width, screen->height, screen->rgba};
    std::printf("screen png %zu\n", capture_async::encode_png(capture)->bytes.size());
  }
  graphics::shutdown();
  return 0;
}
'''

SOKOL_MAIN = r'''
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <span>
#include <utility>
#include <vector>

#include "src/capture_async.h"
#include "src/image.h"
#include "src/plugins/audio_helpers.h"

using namespace afterhours;
''' + PIXELS + r'''
static int stream_calls = 0;
static void fill_tone(void *buffer, unsigned int frames) {
  stream_calls++;
  float *out = static_cast<float *>(buffer);
  for (unsigned int i = 0; i < frames; i++)
    out[i] = 0.25f;
}

int main(int argc, char **argv) {
  const std::filesystem::path dir = argc > 1 ? argv[1] : ".";
  std::vector<float> tone(4410);
  for (size_t i = 0; i < tone.size(); i++)
    tone[i] = static_cast<float>(static_cast<int>(i % 97) - 48) / 96.f;
  const auto wav = dir / "tone.wav";
  export_wav(wav.string().c_str(), tone, 44100, 1);
  WaveType wave = LoadWave(wav.string().c_str());
  std::printf("wave %u %u %u samples %zu first %.4f exported %d\n",
              wave.frameCount, wave.sampleRate, wave.channels,
              wave.samples.size(), wave.samples[10],
              ExportWave(wave, (dir / "again.wav").string().c_str()));
  SoundType from_wave = LoadSoundFromWave(wave);
  UnloadWave(wave);
  SoundType sound = LoadSound(wav.string().c_str());
  SoundType alias = LoadSoundAlias(sound);
  SoundType missing = LoadSound("/nonexistent/nope.wav");
  SetMasterVolume(0.5f);
  SetAudioStreamBufferSizeDefault(1024);
  std::printf("sound %u %u missing %u master %.3f device %d\n", sound.id,
              alias.id, missing.id, GetMasterVolume(), IsAudioDeviceReady());
  PlaySound(sound);
  std::vector<float> mixed(128 * 2, 0.f);
  audio_detail::stream_cb(mixed.data(), 128, 2);
  float peak = 0.f, sum = 0.f;
  for (float v : mixed) {
    peak = std::max(peak, std::abs(v));
    sum += v;
  }
  std::printf("mixer peak %.5f sum %.5f playing %d\n", peak, sum,
              IsSoundPlaying(sound));
  PauseSound(sound);
  std::printf("paused %d ", IsSoundPlaying(sound));
  ResumeSound(sound);
  SetSoundVolume(sound, 0.5f);
  SetSoundPitch(sound, 1.5f);
  SetSoundPan(sound, 0.25f);
  StopSound(sound);
  std::printf("stopped %d\n", IsSoundPlaying(sound));
  UnloadSoundAlias(alias);
  UnloadSound(sound);
  UnloadSound(from_wave);
  SoundType samples = load_sound_from_samples(tone, 44100, 1);
  SoundType beep = synth::beep(440.f, 0.05f);
  std::printf("samples %u beep %u bad %u\n", samples.id, beep.id,
              synth::beep(0.f, 1.f).id);
  UnloadSound(samples);
  UnloadSound(beep);

  MusicType music = LoadMusicStream(wav.string().c_str());
  std::printf("music %u length %.3f ", music.id, GetMusicTimeLength(music));
  PlayMusicStream(music);
  SeekMusicStream(music, 0.05f);
  UpdateMusicStream(music);
  std::printf("played %.3f playing %d\n", GetMusicTimePlayed(music),
              IsMusicStreamPlaying(music));
  SetMusicVolume(music, 0.5f);
  SetMusicPitch(music, 1.25f);
  SetMusicPan(music, 0.75f);
  PauseMusicStream(music);
  ResumeMusicStream(music);
  StopMusicStream(music);
  UnloadMusicStream(music);
  std::printf("memory music bad %u\n",
              LoadMusicStreamFromMemory(".wav", std::vector<std::uint8_t>{1, 2}).id);

  AudioStream stream(44100, 1, &fill_tone);
  stream.start();
  std::vector<float> streamed(64 * 2, 0.f);
  audio_detail::stream_cb(streamed.data(), 64, 2);
  std::printf("stream %d %d %d calls %d first %.5f playing %d ", stream.valid(),
              stream.sample_rate(), stream.channels(), stream_calls, streamed[0],
              stream.is_playing());
  stream.pause();
  stream.resume();
  stream.stop();
  stream.close();
  std::printf("closed %d\n", stream.valid());
  AudioStreamType raw = LoadAudioStream(44100, 32, 1);
  SetAudioStreamCallback(raw, &fill_tone);
  SetAudioStreamVolume(raw, 0.5f);
  SetAudioStreamPitch(raw, 1.1f);
  SetAudioStreamPan(raw, 0.5f);
  PlayAudioStream(raw);
  PauseAudioStream(raw);
  ResumeAudioStream(raw);
  StopAudioStream(raw);
  std::printf("raw stream %d playing %d\n", IsAudioStreamValid(raw),
              IsAudioStreamPlaying(raw));
  UnloadAudioStream(raw);
  AttachAudioMixedProcessor(&fill_tone);
  DetachAudioMixedProcessor(&fill_tone);
  InitAudioDevice();
  CloseAudioDevice();

  auto image = gen_image_checked(16, 12, 4, 3, Color{255, 0, 0, 255},
                                 Color{0, 0, 255, 255});
  const auto png = encode_image(*image);
  show_image("decoded", *decode_image(*png));
  RGBACapture capture{image->width, image->height, image->rgba};
  auto future = capture_async::encode_async(capture);
  std::printf("capture png %zu async %zu text %d\n",
              capture_async::encode_png(capture)->bytes.size(),
              future.get()->bytes.size(),
              draw_text_ex(*image, Font{}, "Hi", {0, 0}, 12.f, 1.f,
                           Color{255, 255, 255, 255}));
  return 0;
}
'''

PSX_MAIN = r'''
#include <cstdint>
#include <cstdio>
#include <span>
#include <utility>
#include <vector>

#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include "src/capture_async.h"
#include "src/image.h"

using namespace afterhours;
''' + PIXELS + r'''
int main() {
  auto image = gen_image_checked(16, 12, 4, 3, Color{255, 0, 0, 255},
                                 Color{0, 0, 255, 255});
  const auto png = encode_image(*image);
  show_image("decoded", *decode_image(*png));
  RGBACapture capture{image->width, image->height, image->rgba};
  draw_rectangle(RectangleType{1, 2, 30, 40}, Color{255, 0, 0, 255});
  std::printf("capture png %zu recorded %zu\n",
              capture_async::encode_png(capture)->bytes.size(),
              draw_calls().size());
  return 0;
}
'''

MAKEFILE = """
AH_ROOT := {root}
AH_CONFIG := afterhours_config.h
AH_BUILD_DIR := build/afterhours
AH_COMMON_FLAGS := -I$(AH_ROOT) -isystem {include} -isystem $(AH_ROOT)/vendor -isystem {brew} -DFMT_HEADER_ONLY {extra_include}
{groups}
CXX := {cxx}
all: game
include $(AH_ROOT)/tools/afterhours_lib.mk
game.o: main.cpp
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -g -MD -MP -MF $@.d -c $< -o $@
{extra_rules}
game: game.o $(AH_CONFIG_CHECK_OBJ) {extra_objects} $(AH_LIB)
\t$(CXX) $^ {link} -o $@
-include game.o.d
"""

SOKOL_RULE = """
sokol_impl.o: $(AH_ROOT)/examples/web/sokol_impl.cc
\t$(CXX) $(AH_COMMON_FLAGS) $(AH_CXXFLAGS) $(AH_COMPILED_FLAGS) -O0 -x objective-c++ -c $< -o $@
"""


def check(ok, what, detail=""):
    print(("  ok   " if ok else "  FAIL ") + what)
    if not ok:
        failures.append(what)
        if detail:
            print(detail[-6000:])


def run(args, cwd=None):
    return subprocess.run(args, cwd=cwd, capture_output=True, text=True)


def symbols(obj):
    undefined, defined = set(), set()
    for line in run(["nm", str(obj)]).stdout.splitlines():
        parts = line.split()
        if len(parts) < 2:
            continue
        kind, name = parts[-2], parts[-1]
        (undefined if kind == "U" else defined).add(name)
    return undefined, defined


def has(names, needle):
    return any(needle in name for name in names)


def build(work, args, main, config, groups="", extra_include="", link="",
          sokol=False):
    (work / "include").mkdir(parents=True, exist_ok=True)
    link_path = work / "include" / "afterhours"
    if not link_path.exists():
        link_path.symlink_to(ROOT)
    (work / "main.cpp").write_text(main)
    (work / "afterhours_config.h").write_text(config)
    (work / "Makefile").write_text(MAKEFILE.format(
        root=ROOT, include=work / "include", brew=args.brew_include,
        extra_include=extra_include, groups=groups, cxx=args.cxx,
        extra_rules=SOKOL_RULE if sokol else "",
        extra_objects="sokol_impl.o" if sokol else "", link=link))
    built = run(["make", "-j2"], cwd=work)
    return built


def header_only(work, args, extra_include=None, link=(), sokol=False):
    common = [args.cxx, "-std=c++20", "-O0", "-g", "-I", str(ROOT),
              "-isystem", str(work / "include"),
              "-isystem", str(ROOT / "vendor"),
              "-isystem", args.brew_include, "-DFMT_HEADER_ONLY",
              "-I", str(work),
              '-DAFTER_HOURS_USER_CONFIG="afterhours_config.h"']
    if extra_include:
        common += ["-I", extra_include]
    objects = []
    steps = [run(common + ["-c", str(work / "main.cpp"),
                           "-o", str(work / "plain.o")])]
    objects.append(str(work / "plain.o"))
    if sokol:
        steps.append(run(common + ["-x", "objective-c++", "-c",
                                   str(ROOT / "examples/web/sokol_impl.cc"),
                                   "-o", str(work / "plain_sokol_impl.o")]))
        objects.append(str(work / "plain_sokol_impl.o"))
    steps.append(run([args.cxx] + objects + list(link) +
                     ["-o", str(work / "game_header_only")]))
    return steps


def agree(work, what, argv=()):
    compiled = run([str(work / "game")] + list(argv), cwd=work)
    plain = run([str(work / "game_header_only")] + list(argv), cwd=work)
    check(compiled.returncode == 0 and plain.returncode == 0 and
          compiled.stdout == plain.stdout and compiled.stdout,
          what, compiled.stdout + compiled.stderr + "---\n" +
          plain.stdout + plain.stderr)
    print("".join("    " + line
                  for line in compiled.stdout.splitlines(True)))
    return compiled.stdout


def object(work, name):
    return work / "build/afterhours/obj/src/lib" / f"{name}.cpp.o"


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--cxx", default="clang++")
    parser.add_argument("--brew-include", default="/opt/homebrew/include")
    parser.add_argument("--raylib-prefix", default="/opt/homebrew/opt/raylib")
    args = parser.parse_args()
    darwin = platform.system() == "Darwin"

    with tempfile.TemporaryDirectory(prefix="afterhours-audio-image-") as tmp:
        top = Path(tmp)

        work = top / "none"
        work.mkdir()
        built = build(work, args, NONE_MAIN, """
#define AFTER_HOURS_USE_NONE
#define AFTER_HOURS_ENABLE_E2E_TESTING
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 35
""")
        check(built.returncode == 0,
              "none: the glue builds every group and the game links",
              built.stdout + built.stderr)
        if built.returncode:
            return 1
        lines = [line for line in built.stdout.splitlines()
                 if "/obj/src/lib/" in line and " -c " in line]
        check(all("-O2 -gline-tables-only" in line for line in lines) and
              len(lines) == 10,
              "none: ten library objects at -O2 -gline-tables-only",
              built.stdout)
        again = run(["make", "-j2"], cwd=work)
        check(again.returncode == 0 and " -c " not in again.stdout,
              "none: a second make compiles nothing",
              again.stdout + again.stderr)
        steps = header_only(work, args)
        check(all(step.returncode == 0 for step in steps),
              "none: the same source builds header-only",
              "".join(step.stderr for step in steps))
        agree(work, "none: sound, pixels and capture agree byte for byte",
              (str(work),))

        undefined, defined = symbols(work / "game.o")
        bodies = ("decode_image", "spatial_gain", "encode_png", "export_wav",
                  "start_voice", "gen_image_perlin_noise")
        check(all(has(undefined, b) for b in bodies[:3]) and
              not any(has(defined, b) for b in bodies),
              "none: the game object references the bodies, defines none",
              "\n".join(sorted(defined)))
        _, plain_defined = symbols(work / "plain.o")
        check(has(plain_defined, "decode_image") and
              has(plain_defined, "stbi_load_from_memory"),
              "none: header-only still carries the bodies and stb")
        _, stb = symbols(object(work, "stb_image"))
        _, image = symbols(object(work, "image"))
        _, capture = symbols(object(work, "capture_async"))
        check(has(stb, "stbi_load_from_memory") and
              has(stb, "stbi_write_png_to_func") and
              not has(image, "stbi_load_from_memory") and
              not has(capture, "stbi_write_png_to_func") and
              not has(defined, "stbi_load_from_memory"),
              "none: stb is implemented by the one library unit")

        work = top / "psx"
        work.mkdir()
        built = build(work, args, PSX_MAIN, """
#define AFTER_HOURS_USE_PSX
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 35
""", groups="AH_LIB_GROUPS := core backend")
        check(built.returncode == 0,
              "psx: core and backend build, with the old stb macro carried",
              built.stdout + built.stderr)
        if built.returncode == 0:
            steps = header_only(work, args)
            check(all(step.returncode == 0 for step in steps),
                  "psx: the same source builds header-only",
                  "".join(step.stderr for step in steps))
            agree(work, "psx: pixels and capture agree")
            _, stb = symbols(object(work, "stb_image"))
            _, defined = symbols(work / "game.o")
            check(has(stb, "stbi_load_from_memory") and
                  not has(defined, "stbi_load_from_memory"),
                  "psx: stb is the library unit, not the file with the macro")

        raylib = Path(args.raylib_prefix)
        if (raylib / "lib/libraylib.a").exists():
            work = top / "raylib"
            work.mkdir()
            if darwin:
                link = (f"{raylib}/lib/libraylib.a -framework OpenGL "
                        "-framework CoreFoundation -framework Cocoa "
                        "-framework IOKit -framework CoreGraphics "
                        "-framework CoreVideo -framework QuartzCore "
                        "-framework CoreAudio -lobjc")
            else:
                link = f"-L{raylib}/lib -lraylib -lGL -lX11 -lEGL -lm -lpthread -ldl"
            built = build(work, args, RAYLIB_MAIN, """
#define AFTER_HOURS_USE_RAYLIB
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 35
""", extra_include=f"-I{raylib}/include", link=link)
            check(built.returncode == 0,
                  "raylib: the glue builds every group and the game links",
                  built.stdout + built.stderr)
            if built.returncode == 0:
                steps = header_only(work, args, str(raylib / "include"),
                                    link.split())
                check(all(step.returncode == 0 for step in steps),
                      "raylib: the same source builds header-only",
                      "".join(step.stderr for step in steps))
                agree(work, "raylib: device, GPU pixels and capture agree",
                      (str(work), str(ROOT)))
                _, stb = symbols(object(work, "stb_image"))
                _, image = symbols(object(work, "image"))
                check(not has(stb, "stbi_") and
                      not has(image, "stbi_load_from_memory"),
                      "raylib: no library unit implements stb; raylib does")
        else:
            print("  note no raylib under", raylib, "so no raylib game")

        if darwin:
            work = top / "sokol"
            work.mkdir()
            frameworks = ("-framework Metal -framework MetalKit "
                          "-framework Cocoa -framework QuartzCore "
                          "-framework AudioToolbox -framework Foundation")
            built = build(work, args, SOKOL_MAIN, """
#define AFTER_HOURS_USE_SOKOL
#define AFTER_HOURS_MAX_COMPONENTS 192
#define AFTER_HOURS_CONFIG_ID 35
""", link=frameworks, sokol=True)
            check(built.returncode == 0,
                  "sokol: the glue builds every group and the game links",
                  built.stdout + built.stderr)
            if built.returncode == 0:
                steps = header_only(work, args, link=frameworks.split(),
                                    sokol=True)
                check(all(step.returncode == 0 for step in steps),
                      "sokol: the same source builds header-only",
                      "".join(step.stderr for step in steps))
                agree(work, "sokol: mixer, pixels and capture agree",
                      (str(work),))
                _, stb = symbols(object(work, "stb_image"))
                _, impl = symbols(work / "sokol_impl.o")
                _, audio = symbols(object(work, "audio_helpers"))
                check(not has(stb, "stbi_") and
                      has(impl, "stbi_load_from_memory") and
                      has(impl, "drmp3_init_memory") and
                      not has(audio, "drmp3_init_memory"),
                      "sokol: stb and the decoders stay in the SOKOL_IMPL unit")
        else:
            print("  note sokol here is Metal, so no sokol game off Apple")

    if failures:
        print(f"compiled audio and image: {len(failures)} failure(s)")
        return 1
    print("compiled audio and image: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())

// Decoding textures, fonts and sounds straight out of an asset pack. The
// PNG and the WAV are built in memory and the font is read once so it can
// be packed, after which the pack is the only file in its directory: no
// loose asset exists for the loaders to cheat with. The same file runs on
// raylib and sokol.

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <vector>

#include "../src/capture_async.h"
#include "../src/drawing_helpers.h"
#include "../src/graphics.h"
#include "../src/plugins/asset_pack_decode.h"
#include "../src/plugins/files.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0, failures = 0;
static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static constexpr int W = 640, H = 400;
static const Color kBg{18, 22, 34, 255};
static const Color kPanel{34, 42, 60, 255};
static const Color kRed{235, 45, 45, 255};
static const Color kGreen{40, 200, 95, 255};
static const Color kBlue{45, 100, 235, 255};
static const Color kYellow{245, 205, 45, 255};
static const Color kInk{240, 244, 252, 255};

static long count_color(const RGBACapture &c, Color want, int tol = 18) {
  long n = 0;
  for (size_t i = 0; i + 3 < c.pixels.size(); i += 4)
    if (std::abs(int(c.pixels[i]) - want.r) <= tol &&
        std::abs(int(c.pixels[i + 1]) - want.g) <= tol &&
        std::abs(int(c.pixels[i + 2]) - want.b) <= tol)
      n++;
  return n;
}
static long light_in(const RGBACapture &c, int x0, int y0, int x1, int y1) {
  long n = 0;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++) {
      const size_t i = (size_t(y) * c.width + x) * 4;
      if (c.pixels[i] > 180 && c.pixels[i + 1] > 180 && c.pixels[i + 2] > 180)
        n++;
    }
  return n;
}

static RGBACapture render(const std::function<void()> &draw) {
#ifdef AFTER_HOURS_SOKOL
  g::begin_drawing();
  g::clear_background(kBg);
  draw();
  g::end_drawing();
  auto shot = capture_render_texture_rgba(g::get_render_texture());
  return shot ? *shot : RGBACapture{};
#else
  auto rt = load_render_texture(W, H);
  begin_texture_mode(rt);
  g::clear_background(kBg);
  draw();
  end_texture_mode();
  auto shot = capture_render_texture_rgba(rt);
  unload_render_texture(rt);
  return shot ? *shot : RGBACapture{};
#endif
}
static void write_shot(const RGBACapture &c, const char *name) {
  const char *dir = std::getenv("AFTERHOURS_SHOT_DIR");
  if (!dir)
    return;
  std::filesystem::create_directories(dir);
  capture_async::save_png(c, std::filesystem::path(dir) / name);
}

// 16-bit PCM mono WAV, assembled here so nothing has to touch the disk.
static std::vector<uint8_t> wav_bytes(int frames, int rate) {
  std::vector<uint8_t> out;
  const auto tag = [&](const char *s) { out.insert(out.end(), s, s + 4); };
  const auto u32 = [&](uint32_t v) {
    for (int i = 0; i < 4; i++)
      out.push_back(uint8_t(v >> (i * 8)));
  };
  const auto u16 = [&](uint16_t v) {
    out.push_back(uint8_t(v));
    out.push_back(uint8_t(v >> 8));
  };
  tag("RIFF");
  u32(36 + frames * 2);
  tag("WAVE");
  tag("fmt ");
  u32(16);
  u16(1);
  u16(1);
  u32(rate);
  u32(rate * 2);
  u16(2);
  u16(16);
  tag("data");
  u32(frames * 2);
  for (int i = 0; i < frames; i++) {
    const float t = float(i) / rate;
    const float envelope = 1.f - float(i) / frames;
    const auto sample = int16_t(std::sin(2 * PI * 220 * t) * envelope * 26000);
    u16(uint16_t(sample));
  }
  return out;
}

static float wave_sample(const WaveType &wave, size_t i) {
#ifdef AFTER_HOURS_SOKOL
  return i < wave.samples.size() ? wave.samples[i] : 0.f;
#else
  if (!wave.data || wave.sampleSize != 16)
    return 0.f;
  return static_cast<const int16_t *>(wave.data)[i] / 32768.f;
#endif
}

// A reader that isn't an AssetPack, to prove the loaders take the interface.
struct MemoryReader : AssetReader {
  std::map<std::string, std::vector<uint8_t>> entries;
  bool contains(std::string_view k) const override {
    return entries.count(std::string(k));
  }
  std::optional<std::vector<uint8_t>> read(std::string_view k) const override {
    auto it = entries.find(std::string(k));
    return it == entries.end() ? std::nullopt
                               : std::optional<std::vector<uint8_t>>(it->second);
  }
  std::vector<std::string> keys() const override {
    std::vector<std::string> out;
    for (const auto &[k, v] : entries)
      out.push_back(k);
    return out;
  }
  size_t size() const override { return entries.size(); }
};

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("asset_pack_decode_test");

  // --- build the pack ---
  Image art{64, 64, std::vector<uint8_t>(64 * 64 * 4)};
  for (int y = 0; y < 64; y++)
    for (int x = 0; x < 64; x++) {
      Color c = y < 32 ? (x < 32 ? kRed : kGreen) : (x < 32 ? kBlue : kYellow);
      if ((x / 8 + y / 8) % 2)
        c = Color{uint8_t(c.r / 2), uint8_t(c.g / 2), uint8_t(c.b / 2), 255};
      const size_t i = (size_t(y) * 64 + x) * 4;
      art.rgba[i] = c.r;
      art.rgba[i + 1] = c.g;
      art.rgba[i + 2] = c.b;
      art.rgba[i + 3] = 255;
    }
  auto png = encode_image(art);
  auto bmp = export_image_to_memory(art, ".bmp");
  check(png && png->size() > 100, "the test PNG encodes in memory");
  check(bmp && bmp->size() > 100, "the test BMP encodes in memory");

  std::ifstream font_file("src/assets/fonts/Roboto-Regular.ttf",
                          std::ios::binary);
  std::vector<uint8_t> font_bytes{std::istreambuf_iterator<char>(font_file),
                                  {}};
  check(font_bytes.size() > 100000, "the bundled face is there to pack");
  const auto tone = wav_bytes(8820, 44100);

  const auto dir = std::filesystem::temp_directory_path() /
                   "ah_asset_pack_decode_test";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const auto pak = dir / "game.apak";
  std::vector<uint8_t> truncated(png->begin(), png->begin() + 40);
  std::vector<uint8_t> bad_font = font_bytes;
  bad_font.resize(64);
  std::vector<uint8_t> bad_wav(tone.begin(), tone.begin() + 30);
  check(AssetPack::write(
            pak.string(),
            {{"art/prop.png", *png},
             {"art/prop.bmp", *bmp},
             {"fonts/face.ttf", font_bytes},
             {"fonts/no-extension", font_bytes},
             {"sfx/thud.wav", tone},
             {"sfx/no-extension", tone},
             {"art/truncated.png", truncated},
             {"fonts/truncated.ttf", bad_font},
             {"sfx/truncated.wav", bad_wav},
             {"sfx/garbage.bin", std::vector<uint8_t>(200, 0x5a)},
             {"empty", {}}}),
        "the pack writes");
  size_t on_disk = 0;
  for (const auto &e : std::filesystem::directory_iterator(dir)) {
    (void)e;
    on_disk++;
  }
  check(on_disk == 1, "the pack is the only file in its directory");
  std::printf("  pack: %zu bytes on disk, png %zu font %zu wav %zu\n",
              size_t(std::filesystem::file_size(pak)), png->size(),
              font_bytes.size(), tone.size());

  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = W;
  cfg.height = H;
  cfg.title = "asset pack decode test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return failures ? 1 : 0;
  }
  AssetPack pack;
  check(pack.open(pak.string()) && pack.size() == 11, "the pack opens");

  // --- image and texture ---
  auto image = load_image_from_pack(pack, "art/prop.png");
  check(image.ok() && image.asset->width == 64 && image.asset->height == 64,
        "the PNG decodes at its real size");
  check(image.ok() && image.asset->rgba == art.rgba,
        "every decoded pixel matches what was packed");
  auto from_bmp = load_image_from_pack(pack, "art/prop.bmp");
  check(from_bmp.ok() && from_bmp.asset->width == 64,
        "a BMP entry decodes too, since stb sniffs the format");
  ImageLimits tiny;
  tiny.max_dimension = 32;
  check(load_image_from_pack(pack, "art/prop.png", tiny).status ==
            AssetDecodeStatus::Corrupt,
        "size limits still apply to packed images");

  auto texture =
      load_texture_from_pack(pack, "art/prop.png", g::TEXTURE_FILTER_POINT);
  check(texture.ok() && texture.asset->width() == 64,
        "the texture uploads from pack bytes");

  MemoryReader memory;
  memory.entries["prop.png"] = *png;
  auto via_reader = load_texture_from_pack(memory, "prop.png");
  check(via_reader.ok(), "any AssetReader works, not just AssetPack");

  // --- font ---
  auto font = load_font_from_pack(pack, "fonts/face.ttf", 64);
  check(font.ok(), "the font loads from pack bytes");
  const Vector2Type measured =
      font.ok() ? measure_text(*font.asset, "PACKED", 54, 1)
                : Vector2Type{0, 0};
  std::printf("  font: PACKED measures %.1f x %.1f at 54px\n", measured.x,
              measured.y);
  check(measured.x > 100 && measured.x < 320,
        "the packed face measures like a real face");
  auto bare_font = load_font_from_pack(pack, "fonts/no-extension", 64);
  check(bare_font.ok(), "an extensionless font entry loads");
  if (bare_font.ok())
    unload_font(*bare_font.asset);

  // --- audio ---
  auto wave = load_wave_from_pack(pack, "sfx/thud.wav");
  check(wave.ok() && wave.asset->frameCount == 8820 &&
            wave.asset->sampleRate == 44100 && wave.asset->channels == 1,
        "the WAV decodes with its real frame count and rate");
  float peak = 0, tail = 0;
  if (wave.ok()) {
    for (size_t i = 0; i < wave.asset->frameCount; i++)
      peak = std::max(peak, std::abs(wave_sample(*wave.asset, i)));
    for (size_t i = wave.asset->frameCount - 400; i < wave.asset->frameCount;
         i++)
      tail = std::max(tail, std::abs(wave_sample(*wave.asset, i)));
  }
  std::printf("  wav: %u frames, peak %.3f, tail %.3f\n",
              wave.ok() ? wave.asset->frameCount : 0, peak, tail);
  check(peak > 0.7f && peak < 0.85f, "the decoded samples keep their level");
  check(tail < peak / 4, "the decoded envelope still decays");
  auto bare_wave = load_wave_from_pack(pack, "sfx/no-extension");
  check(bare_wave.ok() && bare_wave.asset->frameCount == 8820,
        "the bytes name the format when the key doesn't");
  if (bare_wave.ok())
    ::afterhours::UnloadWave(*bare_wave.asset);

  auto sound = load_sound_from_pack(pack, "sfx/thud.wav");
  std::printf("  sound: status %d (audio device ready: %d)\n",
              int(sound.status), ::afterhours::IsAudioDeviceReady() ? 1 : 0);
#ifdef AFTER_HOURS_SOKOL
  check(sound.ok(), "sokol makes a voice without a device");
#else
  // No audio device is opened here, so raylib can't make a voice. That's
  // the machine's limit, and it mustn't be reported as a damaged entry.
  check(sound.ok() || sound.status == AssetDecodeStatus::Unsupported,
        "a good sound is never reported as corrupt");
#endif
  if (sound.ok())
    ::afterhours::UnloadSound(*sound.asset);

  // --- failure paths, told apart ---
  check(load_texture_from_pack(pack, "art/missing.png").status ==
            AssetDecodeStatus::Missing,
        "a missing key is Missing");
  check(load_texture_from_pack(pack, "art/truncated.png").status ==
            AssetDecodeStatus::Corrupt,
        "a truncated PNG is Corrupt");
  check(load_font_from_pack(pack, "fonts/truncated.ttf").status ==
            AssetDecodeStatus::Corrupt,
        "a truncated font is Corrupt");
  check(load_font_from_pack(pack, "art/prop.png").status ==
            AssetDecodeStatus::Corrupt,
        "a PNG asked for as a font is Corrupt");
  check(load_wave_from_pack(pack, "sfx/truncated.wav").status ==
            AssetDecodeStatus::Corrupt,
        "a truncated WAV is Corrupt");
  check(load_wave_from_pack(pack, "sfx/garbage.bin").status ==
            AssetDecodeStatus::Corrupt,
        "bytes no decoder claims are Corrupt");
  check(load_sound_from_pack(pack, "sfx/truncated.wav").status ==
            AssetDecodeStatus::Corrupt,
        "the sound path keeps the wave's verdict");
  check(load_image_from_pack(pack, "empty").status ==
            AssetDecodeStatus::Corrupt,
        "an empty entry is Corrupt, not an empty image");
  check(!load_texture_from_pack(pack, "art/truncated.png").asset.has_value(),
        "a failed load hands back no handle at all");

  // --- pixels: bytes on the left, the assets themselves on the right ---
  const auto panels = [] {
    draw_rectangle(RectangleType{36, 46, 248, 248}, kPanel);
    draw_rectangle(RectangleType{312, 46, 292, 128}, kPanel);
    draw_rectangle(RectangleType{312, 194, 292, 100}, kPanel);
  };
  auto before = render([&] {
    panels();
    // What the pack could give a game before this: byte counts.
    const size_t counts[3] = {png->size(), font_bytes.size(), tone.size()};
    for (int row = 0; row < 3; row++)
      for (int i = 0; i < 28; i++) {
        const float h =
            14 + float((counts[row] >> (i % 16)) % 37);
        draw_rectangle(RectangleType{52.f + i * 19, 90.f + row * 86, 11, h},
                       Color{96, 108, 132, 255});
      }
  });
  auto after = render([&] {
    panels();
    draw_texture_pro(texture.asset->handle, RectangleType{0, 0, 64, 64},
                     RectangleType{40, 50, 240, 240}, Vector2Type{0, 0}, 0,
                     Color{255, 255, 255, 255});
    draw_text_ex(*font.asset, "PACKED", Vector2Type{332, 66}, 54, 1, kInk);
    draw_text_ex(*font.asset, "straight from bytes", Vector2Type{334, 128},
                 24, 1, Color{160, 190, 235, 255});
    if (wave.ok())
      for (int x = 0; x < 260; x++) {
        const size_t i = size_t(x) * wave.asset->frameCount / 260;
        const float v = wave_sample(*wave.asset, i);
        draw_line_ex(Vector2Type{328.f + x, 244.f},
                     Vector2Type{328.f + x, 244.f - v * 42}, 2.f, kGreen);
      }
  });
  std::printf("  scene: before red %ld ink %ld; after red %ld green %ld "
              "blue %ld yellow %ld ink-in-text %ld wave %ld\n",
              count_color(before, kRed), light_in(before, 312, 46, 604, 174),
              count_color(after, kRed), count_color(after, kGreen),
              count_color(after, kBlue), count_color(after, kYellow),
              light_in(after, 320, 54, 604, 126),
              count_color(after, kGreen));
  check(count_color(before, kRed) == 0 &&
            light_in(before, 312, 46, 604, 174) == 0,
        "the byte-only scene has no asset in it");
  check(count_color(after, kRed) > 3000 && count_color(after, kBlue) > 3000 &&
            count_color(after, kYellow) > 3000,
        "the packed texture renders its colours");
  check(light_in(after, 320, 54, 604, 126) > 800,
        "the packed font rasterizes real glyphs");
  check(count_color(after, kGreen) > 3000,
        "the decoded waveform and texture both land");
  write_shot(before, "before.png");
  write_shot(after, "after.png");

  if (font.ok())
    unload_font(*font.asset);
  if (wave.ok())
    ::afterhours::UnloadWave(*wave.asset);
  pack.close();
  std::filesystem::remove_all(dir);
  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

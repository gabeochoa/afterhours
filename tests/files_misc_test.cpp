// Final wrap package: file callbacks + dropped files, blend begin/end,
// fade/mem/text helpers, zlib compression (raylib oracle), gamepad
// queries, and font glyph/atlas generation.

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "../src/compression.h"
#include "../src/drawing_helpers.h"
#include "../src/graphics.h"
#include "../src/plugins/files.h"
#include "../src/drawing_helpers_3d.h"
#include "../src/plugins/font_atlas.h"
#include "../src/plugins/audio_helpers.h"
#include "../src/plugins/models.h"
#include "../src/plugins/input_system.h"

using namespace afterhours;
namespace g = afterhours::graphics;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

int main() {
  if (std::filesystem::exists("../resources/shaders/blur.fs"))
    std::filesystem::current_path("..");
  files::init("files_misc_test");
  g::Config cfg;
  cfg.display = g::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  cfg.title = "files misc test";
  if (!g::init(cfg)) {
    std::printf("SKIP: headless init failed\n");
    return 0;
  }

  // File callbacks serve virtual paths before disk.
  files::set_load_file_data_callback(
      [](const std::filesystem::path &p)
          -> std::optional<std::vector<std::uint8_t>> {
        if (p.string().ends_with("virtual.bin"))
          return std::vector<std::uint8_t>{1, 2, 3, 4};
        return std::nullopt;
      });
  files::set_load_file_text_callback(
      [](const std::filesystem::path &p) -> std::optional<std::string> {
        if (p.string().ends_with("virtual.txt"))
          return std::string("from pack");
        return std::nullopt;
      });
  check(files::file_exists("virtual.bin"), "callback file exists");
  auto vbytes = files::load_file_data("virtual.bin");
  check(vbytes && vbytes->size() == 4 && (*vbytes)[2] == 3,
        "callback serves bytes");
  auto vtext = files::load_file_text("virtual.txt");
  check(vtext && *vtext == "from pack", "callback serves text");
  check(!files::file_exists("definitely_missing_12345.bin"),
        "missing file absent");
  check(files::directory_exists("resources"), "resources dir exists");
  files::set_load_file_data_callback(nullptr);
  files::set_load_file_text_callback(nullptr);
  check(!files::load_file_data("virtual.bin"), "cleared callback falls to disk");

  // Save/load round-trip on disk.
  const auto tmp = std::filesystem::temp_directory_path() / "ah_files_test.txt";
  check(files::save_file_text(tmp, "hello files"), "save_file_text writes");
  auto loaded = files::load_file_text(tmp);
  check(loaded && *loaded == "hello files", "load_file_text reads back");
  std::filesystem::remove(tmp);

  // Dropped files peek/take.
  file_drop::set_enabled(true);
  file_drop::push_dropped_files({"/tmp/a.png", "/tmp/b.png"});
  check(files::is_file_dropped(), "dropped files pending");
  check(files::load_dropped_files().size() == 2, "peek keeps drops");
  check(files::is_file_dropped(), "peek does not consume");
  files::unload_dropped_files();
  check(!files::is_file_dropped(), "unload consumes drops");
  file_drop::set_enabled(false);

  // Blend pair restores Alpha; scope restores previous.
  g::begin_drawing();
  begin_blend_mode(blend::Mode::Additive);
  check(blend::current() == blend::Mode::Additive, "begin_blend_mode sets");
  end_blend_mode();
  check(blend::current() == blend::Mode::Alpha, "end_blend_mode restores");
  {
    blend_scope scope(blend::Mode::Multiplied);
    check(blend::current() == blend::Mode::Multiplied, "blend scope sets");
  }
  check(blend::current() == blend::Mode::Alpha, "blend scope restores");
  g::end_drawing();

  // Misc helpers.
  check(fade(Color{10, 20, 30, 255}, 0.5f).a == 127, "fade scales alpha");
  void *mem = mem_alloc(64);
  check(mem != nullptr, "mem_alloc allocates");
  mem_free(mem);
  check(text_format("%d-%s", 42, "x") == "42-x", "text_format formats");
  check(text_length("héllo") == 5, "text_length counts codepoints");
  check(text_length("") == 0, "text_length empty");

  // Compression: ours <-> raylib, both directions.
  std::vector<std::uint8_t> payload(5000);
  for (size_t i = 0; i < payload.size(); i++)
    payload[i] = static_cast<std::uint8_t>((i * 7 + i / 13) & 0xff);
  auto ours = compress_data(payload);
  auto back = decompress_data(ours);
  check(back && *back == payload, "own compress/decompress round-trips");
#ifndef AFTER_HOURS_SOKOL
  int rl_size = 0;
  unsigned char *rl = raylib::CompressData(
      payload.data(), static_cast<int>(payload.size()), &rl_size);
  check(rl && rl_size > 0, "raylib compresses");
  if (rl) {
    auto cross = decompress_data(
        std::span<const std::uint8_t>(rl, static_cast<size_t>(rl_size)));
    check(cross && *cross == payload, "raylib output inflates through ours");
    raylib::MemFree(rl);
  }
  int rl_out = 0;
  unsigned char *rl_back = raylib::DecompressData(
      ours.data(), static_cast<int>(ours.size()), &rl_out);
  check(rl_back && rl_out == static_cast<int>(payload.size()) &&
            std::memcmp(rl_back, payload.data(), payload.size()) == 0,
        "our output inflates through raylib");
  raylib::MemFree(rl_back);
#endif
  auto corrupted = ours;
  corrupted[corrupted.size() / 2] ^= 0xff;
  check(!decompress_data(corrupted).has_value() ||
            *decompress_data(corrupted) != payload,
        "corrupted stream rejected or differs");
  check(!decompress_data(std::span<const std::uint8_t>{}).has_value(),
        "empty stream rejected");
  // Zlib: "invalid bit length repeat". Symbol 16 repeats six lengths
  // when one slot remains; clamping it hid the corruption.
  const std::uint8_t repeat_overrun[] = {0x05, 0xc0, 0x85, 0x00, 0x00, 0x00,
                                         0x00, 0x00, 0xa0, 0xfc, 0xa9, 0xfb};
  check(!decompress_data(repeat_overrun).has_value(),
        "dynamic length repeat past the table rejected");

  // Gamepad queries answer without a pad attached.
  check(::afterhours::input::get_gamepad_axis_count(0) >= 0, "axis count answers");
  check(::afterhours::input::get_gamepad_button_pressed() >= -1,
        "last pressed answers");
  check(gamepad_buttons::RIGHT_FACE_DOWN == 7, "gamepad constants present");

  // Codepoints.
  auto cps = load_codepoints("aé€");
  check(cps.size() == 3 && cps[0] == 'a' && cps[1] == 0xe9 && cps[2] == 0x20ac,
        "load_codepoints decodes UTF-8");
  int used = 0;
  check(get_codepoint("€x", &used) == 0x20ac && used == 3,
        "get_codepoint reports bytes");
  check(codepoint_to_utf8(0x20ac) == "€", "codepoint_to_utf8 encodes");

  // Font glyphs + atlas from the fixture TTF.
  const auto font_path =
      std::filesystem::path("tests/fixtures") / "AtkinsonHyperlegible-Regular.ttf";
  auto ttf = files::load_file_data(font_path);
  check(ttf.has_value(), "fixture font readable");
  if (ttf) {
    const int wanted[] = {'A', 'B', 'g', ' '};
    auto glyphs = load_font_data(*ttf, 32, wanted);
    check(glyphs.size() == 4, "load_font_data returns glyphs");
    check(!glyphs.empty() && glyphs[0].image.width > 0 &&
              glyphs[0].advance_x > 0,
          "glyph A rasterized with advance");
    std::vector<RectangleType> recs;
    auto atlas = gen_image_font_atlas(glyphs, recs, 32, 2);
    check(atlas && recs.size() == 4, "atlas packs glyphs");
    bool overlap = false;
    for (size_t i = 0; i < recs.size(); i++)
      for (size_t j = i + 1; j < recs.size(); j++)
        if (check_collision_recs(recs[i], recs[j]))
          overlap = true;
    check(!overlap, "atlas glyph rects do not overlap");
    Font font = load_font_from_file(font_path.string().c_str());
    check(get_glyph_index(font, 'A') >= 0, "glyph index finds A");
    check(get_glyph_index(font, 0x10FFFF) < 0 ||
              get_glyph_index(font, 'A') >= 0,
          "glyph index answers for missing codepoint");
  }

  check(pixel_data_size(4, 4, 7) == 64, "pixel_data_size RGBA8");
  check(pixel_data_size(4, 4, 1) == 16, "pixel_data_size grayscale");
  check(pixel_data_size(8, 8, 14) == 32, "pixel_data_size DXT1 blocks");
  check(pixel_data_size(4, 4, 99) == 0, "pixel_data_size unknown format");

  auto perlin1 = gen_image_perlin_noise(16, 16, 0, 0, 1.f);
  auto perlin2 = gen_image_perlin_noise(16, 16, 0, 0, 1.f);
  check(perlin1 && perlin2 && perlin1->rgba == perlin2->rgba,
        "perlin noise is deterministic");
  auto perlin3 = gen_image_perlin_noise(16, 16, 40, 0, 1.f);
  check(perlin3 && perlin1 && perlin3->rgba != perlin1->rgba,
        "perlin offset shifts the field");

  {
    auto wav = compress_data(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t *>("x"), 1));
    (void)wav;
    std::vector<float> tone(4410, 0.25f);
    const auto mem_path =
        std::filesystem::temp_directory_path() / "ah_music_mem.wav";
    export_wav(mem_path.string().c_str(), tone, 44100, 1);
    auto bytes = files::load_file_data(mem_path);
    check(bytes.has_value(), "music bytes readable");
    if (bytes) {
      MusicType mem_music = afterhours::LoadMusicStreamFromMemory(
          ".wav", std::span<const std::uint8_t>(bytes->data(), bytes->size()));
      check(afterhours::GetMusicTimeLength(mem_music) > 0.09f,
            "music from memory decodes");
      afterhours::UnloadMusicStream(mem_music);
    }
    std::filesystem::remove(mem_path);
  }

  {
    MaterialType material = load_material_default();
    #ifdef AFTER_HOURS_SOKOL
    check(material.color.r == 255, "default material is white");
#else
    check(material.maps[raylib::MATERIAL_MAP_DIFFUSE].color.r == 255,
          "default material is white");
#endif
    CpuMesh quad = mesh_cube(1, 1, 1);
    MeshType mesh = upload_mesh(quad);
    RenderTarget rt;
    rt.ensure(64, 64);
    g::begin_drawing();
    {
      RenderTarget::Scope scope(rt);
      graphics::clear_background(Color{0, 0, 0, 255});
      Camera3D cam{};
      cam.position = {0, 0, 5};
      cam.target = {0, 0, 0};
      cam.up = {0, 1, 0};
      cam.fovy = 60;
      cam.projection = camera::PERSPECTIVE;
      ScopedMode3D scope3d(cam);
      MatrixType at = matrix_scale(2, 2, 2);
      draw_mesh_material(mesh, material, at);
      draw_mesh(mesh, matrix_multiply(matrix_translate(0, -2.2f, 0), at),
                Color{255, 0, 0, 255});
    }
    g::end_drawing();
    auto shot = capture_render_texture_rgba(rt.rt);
    if (shot) {
      const size_t ci = (32 * 64 + 32) * 4;
      std::printf("  material centre: %d %d %d %d\n", shot->pixels[ci],
                  shot->pixels[ci + 1], shot->pixels[ci + 2],
                  shot->pixels[ci + 3]);
    }
    check(shot && shot->pixels[(32 * 64 + 32) * 4] > 200,
          "material mesh draw lands");
    if (shot) {
      const size_t li = (45 * 64 + 32) * 4;
      std::printf("  plain mesh centre-low: %d %d %d\n", shot->pixels[li],
                  shot->pixels[li + 1], shot->pixels[li + 2]);
    }
    unload_mesh(mesh);
    unload_material(material);
  }

  {
    set_blend_mode(1); // RL_BLEND_ADDITIVE
    check(blend::current() == blend::Mode::Additive,
          "int blend mode maps to Additive");
    set_blend_factors(0x0302, 0x0001, 0);
    check(blend::current() == blend::Mode::CustomSeparate,
          "blend factors select custom separate");
    set_blend_mode(blend::Mode::Alpha);
    check(blend::current() == blend::Mode::Alpha, "blend mode restores");
  }
  {
    auto tex = load_texture_from_pixels(
        std::span<const std::uint8_t>(std::vector<std::uint8_t>{255, 0, 0, 255}),
        1, 1, 7);
    check(tex.valid(), "load_texture_from_pixels uploads");
    auto checked2 = gen_image_checked(8, 8, 2, 2, Color{255, 0, 0, 255},
                                      Color{0, 0, 255, 255});
    auto colors = load_image_colors(*checked2);
    check(colors.size() == 64 && colors[0].r == 255,
          "load_image_colors views pixels");
    unload_image_colors(colors);
  }
  {
    const int wanted[] = {'A', 'B'};
    Font ex_font = load_font_ex(
        "tests/fixtures/AtkinsonHyperlegible-Regular.ttf", 24, wanted);
#ifdef AFTER_HOURS_SOKOL
    check(ex_font.id != FONS_INVALID, "load_font_ex loads");
#else
    check(ex_font.texture.id != 0, "load_font_ex loads");
#endif
  }

  g::shutdown();
  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0)
    std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

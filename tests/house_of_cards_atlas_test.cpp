// house_of_cards_atlas_test.cpp
// Packs five different example models into one atlas and checks the two
// things the atlas is for. Pixels: each model drawn from its cell must match
// the same model drawn from its own Cards, which is what catches a cell or
// radius read from the wrong slot of an instance matrix. Calls: the same
// crowd costs one recorded draw through the atlas and one per model without
// it. Timing prints for the record and asserts nothing; a shared CI box
// would flake on it.
//
// --shot <path> also writes the crowd the checks draw, at 960x540.

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/house_of_cards.h>

using namespace afterhours;
namespace hoc = afterhours::house_of_cards;

static int run_count = 0, passed = 0;
static void check(bool cond, const std::string &what) {
  run_count++;
  if (cond) passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static const raylib::Color SKY = {135, 190, 230, 255};

static raylib::Image render(int w, int h, const Camera3D &cam,
                            const std::function<void()> &draw,
                            raylib::Color bg = SKY,
                            const std::function<void()> &overlay = {}) {
  raylib::RenderTexture2D rt = raylib::LoadRenderTexture(w, h);
  raylib::BeginTextureMode(rt);
  raylib::ClearBackground(bg);
  raylib::BeginMode3D(cam);
  draw();
  raylib::EndMode3D();
  if (overlay) overlay();
  raylib::EndTextureMode();
  raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
  raylib::ImageFlipVertical(&img);
  raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
  raylib::UnloadRenderTexture(rt);
  return img;
}

static std::vector<raylib::Color> pixels(const raylib::Image &img) {
  const auto *p = static_cast<const raylib::Color *>(img.data);
  return {p, p + static_cast<size_t>(img.width) * img.height};
}

int main(int argc, char **argv) {
  std::string shot;
  for (int i = 1; i + 1 < argc; i++)
    if (!std::strcmp(argv[i], "--shot")) shot = argv[i + 1];

  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  afterhours::graphics::Config cfg;
  cfg.display = afterhours::graphics::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  if (!afterhours::graphics::init(cfg)) return 1;

  const char *paths[] = {
      AFTERHOURS_MODELS_DIR "/tree-large.glb",
      AFTERHOURS_MODELS_DIR "/kaykit/arch_gate.gltf",
      AFTERHOURS_MODELS_DIR "/kaykit/lantern.gltf",
      AFTERHOURS_MODELS_DIR "/kaykit/Tree_3_C_Color1.gltf",
      AFTERHOURS_MODELS_DIR "/kaykit/drafting_compass.gltf",
  };
  std::vector<hoc::Baked> baked;
  std::vector<hoc::Cards> cards;
  for (const char *path : paths) {
    raylib::Model model = raylib::LoadModel(path);
    check(model.meshCount > 0, std::format("loads {}", path));
    if (model.meshCount == 0) continue;
    baked.push_back(hoc::bake(model, 8, 64));
    cards.push_back(hoc::upload(baked.back()));
    printf("  %-52s radius %.2f center %.2f %.2f %.2f\n", path,
           static_cast<double>(baked.back().meta.radius),
           static_cast<double>(baked.back().meta.center.x),
           static_cast<double>(baked.back().meta.center.y),
           static_cast<double>(baked.back().meta.center.z));
    raylib::UnloadModel(model);
  }
  check(baked.size() == 5, "five models baked");
  if (baked.size() != 5) return 1;

  hoc::Atlas atlas;
  check(!hoc::pack_atlas({}, atlas), "an empty atlas fails");
  {
    std::vector<hoc::Baked> mixed = {baked[0], baked[1]};
    mixed[1].meta.grid = 16;
    check(!hoc::pack_atlas(mixed, atlas), "mismatched grids fail");
    check(atlas.cell_count() == 0, "a failed pack leaves the atlas alone");
  }
  check(hoc::pack_atlas(baked, atlas, 3), "five bakes pack");
  check(atlas.columns == 3 && atlas.rows == 2 && atlas.cell_count() == 5,
        "3x2 cells for five models");
  check(atlas.color.width == 3 * 512 && atlas.color.height == 2 * 512,
        "atlas texture is the cells and nothing else");
  check(!hoc::atlas_transform(atlas, 5, {}).has_value() &&
            !hoc::atlas_transform(atlas, -1, {}).has_value(),
        "a cell the atlas doesn't hold gives no instance");

  // A bake that went through disk must pack too, or only games that bake at
  // load time could use this.
  {
    const std::string prefix =
        (std::filesystem::temp_directory_path() / "hoc_atlas_test").string();
    check(hoc::save(baked[1], prefix), "save one bake");
    hoc::Baked back;
    check(hoc::load_baked(prefix, back), "load_baked reads it back");
    hoc::Atlas one;
    check(hoc::pack_atlas(std::span<const hoc::Baked>(&back, 1), one),
          "a reloaded bake packs");
    hoc::unload(one);
    hoc::unload(back);
  }

  raylib::Shader shader = hoc::load_shader();
  raylib::Shader atlas_shader = hoc::load_atlas_shader();
  raylib::Shader lit_atlas = hoc::load_atlas_shader(DEFAULT_LIGHTING);
  check(atlas_shader.locs[raylib::SHADER_LOC_MAP_HEIGHT] != -1,
        "atlas shader compiles");
  check(lit_atlas.locs[raylib::SHADER_LOC_MAP_NORMAL] != -1,
        "lit atlas shader compiles");

  // Pixels, one model at a time, from its cell and from its own Cards.
  const MatrixType identity = {1, 0, 0, 0, 0, 1, 0, 0,
                               0, 0, 1, 0, 0, 0, 0, 1};
  for (int i = 0; i < 5; i++) {
    const hoc::Meta &m = baked[static_cast<size_t>(i)].meta;
    const auto instance = hoc::atlas_transform(atlas, i, identity);
    check(instance && instance->m3 == static_cast<float>(i) &&
              instance->m7 == m.radius && instance->m11 == 0.f &&
              instance->m15 == 1.f,
          std::format("cell {} rides in the spare row", i));
    Camera3D cam{};
    cam.position = {m.center.x + m.radius * 2.4f, m.center.y + m.radius * .9f,
                    m.center.z + m.radius * 2.4f};
    cam.target = m.center;
    cam.up = {0, 1, 0};
    cam.fovy = 45.f;
    cam.projection = raylib::CAMERA_PERSPECTIVE;
    raylib::Image own = render(256, 256, cam, [&] {
      hoc::draw_instanced(cards[static_cast<size_t>(i)], shader, &identity, 1,
                          cam);
    });
    raylib::Image cell = render(256, 256, cam, [&] {
      hoc::draw_atlas(atlas, atlas_shader, &*instance, 1, cam);
    });
    const auto a = pixels(own), b = pixels(cell);
    long covered = 0, differing = 0;
    double total = 0;
    for (size_t k = 0; k < a.size(); k++) {
      const int d = std::max({std::abs(a[k].r - b[k].r), std::abs(a[k].g - b[k].g),
                              std::abs(a[k].b - b[k].b)});
      total += d;
      if (d > 12) differing++;
      if (a[k].r != SKY.r || a[k].g != SKY.g) covered++;
    }
    printf("  cell %d covered %ld differing %ld mean diff %.3f\n", i, covered,
           differing, total / static_cast<double>(a.size()));
    check(covered > 2000, std::format("cell {} draws a model, not air", i));
    check(differing < covered / 50 + 20,
          std::format("cell {} matches its own Cards", i));
    raylib::UnloadImage(own);
    raylib::UnloadImage(cell);
  }

  // The crowd: sixty cards, five models, deterministic scatter. Each model
  // scales to a chosen height so a lantern isn't the size of a tree.
  const float heights[5] = {7.f, 6.f, 3.2f, 6.f, 5.f};
  std::vector<MatrixType> crowd;
  std::vector<std::vector<MatrixType>> per_model(5);
  for (int i = 0; i < 60; i++) {
    const int cell = i % 5;
    const int row = i / 12, col = i % 12;
    const float x = -19.f + static_cast<float>(col) * 3.5f +
                    std::sin(static_cast<float>(i) * 2.7f) * 1.1f;
    const float z = -22.f + static_cast<float>(row) * 5.5f +
                    std::cos(static_cast<float>(i) * 1.9f) * 1.4f;
    const float s = heights[cell] /
                    (2.f * baked[static_cast<size_t>(cell)].meta.radius);
    const MatrixType t = model_transform(
        {x, 0.f, z}, static_cast<float>((i * 67) % 360), {s, s, s});
    crowd.push_back(*hoc::atlas_transform(atlas, cell, t));
    per_model[static_cast<size_t>(cell)].push_back(t);
  }
  Camera3D cam{};
  cam.position = {0.f, 6.5f, 13.f};
  cam.target = {0.f, 2.5f, -12.f};
  cam.up = {0, 1, 0};
  cam.fovy = 50.f;
  cam.projection = raylib::CAMERA_PERSPECTIVE;
  const auto ground = [] {
    raylib::DrawPlane({0.f, 0.f, -10.f}, {90.f, 70.f}, {96, 140, 84, 255});
  };
  const auto label = [] {
    raylib::DrawRectangle(0, 0, 960, 34, {18, 24, 32, 235});
    raylib::DrawText("60 cards, 5 models, 1 draw call  (house_of_cards "
                     "draw_atlas)",
                     14, 8, 20, raylib::WHITE);
  };

  capture::enable();
  capture::clear();
  raylib::Image scene = render(
      960, 540, cam,
      [&] {
        ground();
        hoc::draw_atlas(atlas, atlas_shader, crowd.data(),
                        static_cast<int>(crowd.size()), cam);
      },
      SKY, label);
  const auto atlas_calls = capture::calls();
  check(atlas_calls.size() == 1 && atlas_calls[0].op == "house_of_cards_atlas" &&
            atlas_calls[0].text == "instances=60",
        "sixty cards of five models cost one call");

  capture::clear();
  raylib::Image loose = render(960, 540, cam, [&] {
    ground();
    for (int i = 0; i < 5; i++)
      hoc::draw_instanced(cards[static_cast<size_t>(i)], shader,
                          per_model[static_cast<size_t>(i)].data(),
                          static_cast<int>(per_model[static_cast<size_t>(i)].size()),
                          cam);
  });
  check(capture::calls().size() == 5,
        "the same crowd costs five calls without the atlas");
  capture::disable();
  // Same scene either way. The label bar is only on one of them, so the
  // comparison starts under it.
  {
    const auto a = pixels(scene), b = pixels(loose);
    long differing = 0, covered = 0;
    for (int y = 40; y < 540; y++)
      for (int x = 0; x < 960; x++) {
        const size_t k = static_cast<size_t>(y) * 960 + x;
        if (std::max({std::abs(a[k].r - b[k].r), std::abs(a[k].g - b[k].g),
                      std::abs(a[k].b - b[k].b)}) > 12)
          differing++;
        if (a[k].r != SKY.r || a[k].g != SKY.g) covered++;
      }
    printf("  crowd covered %ld differing %ld\n", covered, differing);
    check(covered > 100000, "the crowd fills the frame");
    check(differing < covered / 100 + 50,
          "one call draws what five calls drew");
  }

  // The atlas and the shadow map landed apart, so this is the seam: the
  // crowd casts in one call, and the ground and the cards both receive.
  {
    ShadowMap shadows = load_shadow_map(1024);
    auto caster = hoc::load_atlas_shadow_caster_shader();
    auto atlas_shadow = hoc::load_atlas_shader(
        {.lighting = DEFAULT_LIGHTING, .shadow_map = true});
    auto ground_shadow = load_lit_shader({.shadow_map = true});
    auto ground_plain = load_lit_shader();
    check(graphics::is_shader_valid(caster) &&
              graphics::is_shader_valid(atlas_shadow),
          "atlas caster and receiver shaders compile");
    auto ground_model = raylib::LoadModelFromMesh(
        raylib::GenMeshPlane(90.f, 70.f, 1, 1));
    ground_model.materials[0].maps[raylib::MATERIAL_MAP_DIFFUSE].color =
        raylib::Color{126, 150, 96, 255};
    Lighting light;
    light.direction = {-0.62f, -1.f, -0.34f};
    const auto scene_with = [&](bool shadowed) {
      begin_shadow_map(shadows,
                       shadow_view({0, 2.f, -10.f}, light.direction, 26.f));
      hoc::draw_atlas_shadow_casters(atlas, caster, crowd.data(), 60,
                                     shadows);
      end_shadow_map(shadows);
      return render(480, 360, cam, [&] {
        auto gs = shadowed ? ground_shadow : ground_plain;
        ground_model.materials[0].shader = gs;
        apply_lighting(gs, light, cam.position);
        if (shadowed) {
          apply_shadow_map(gs, shadows);
          set_model_shadow_map(ground_model, shadows);
        }
        raylib::DrawModel(ground_model, {0, 0, -10.f}, 1.f, raylib::WHITE);
        auto as = shadowed ? atlas_shadow : lit_atlas;
        apply_lighting(as, light, cam.position);
        if (shadowed) hoc::apply_shadow_map(atlas, as, shadows);
        hoc::draw_atlas(atlas, as, crowd.data(), 60, cam);
      });
    };
    raylib::Image plain_img = scene_with(false);
    raylib::Image shadow_img = scene_with(true);
    const auto a = pixels(plain_img), b = pixels(shadow_img);
    long darker = 0, brighter = 0;
    for (size_t k = 0; k < a.size(); k++) {
      const int d = (a[k].r + a[k].g + a[k].b) - (b[k].r + b[k].g + b[k].b);
      darker += d > 30;
      brighter += d < -30;
    }
    printf("  atlas shadows: %ld darker, %ld brighter\n", darker, brighter);
    check(darker > 1000, "the packed crowd puts a real shadow down");
    check(brighter < darker / 20, "and doesn't brighten the scene");
    raylib::UnloadImage(plain_img);
    raylib::UnloadImage(shadow_img);
    raylib::UnloadModel(ground_model);
  }

  // Timing for the PR body, not a gate. 200 frames of CPU submission into a
  // target nobody reads back, so this is call overhead, not GPU time.
  const auto time_it = [&](const std::function<void()> &draw) {
    raylib::RenderTexture2D rt = raylib::LoadRenderTexture(960, 540);
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; i++) {
      raylib::BeginTextureMode(rt);
      raylib::ClearBackground(SKY);
      raylib::BeginMode3D(cam);
      draw();
      raylib::EndMode3D();
      raylib::EndTextureMode();
    }
    raylib::Image done = raylib::LoadImageFromTexture(rt.texture);
    const double ms = std::chrono::duration<double, std::milli>(
                          std::chrono::steady_clock::now() - start)
                          .count();
    raylib::UnloadImage(done);
    raylib::UnloadRenderTexture(rt);
    return ms / 200.0;
  };
  printf("  timing (local, 60 cards, ms/frame): atlas %.3f, 5 calls %.3f, "
         "60 calls %.3f\n",
         time_it([&] {
           hoc::draw_atlas(atlas, atlas_shader, crowd.data(), 60, cam);
         }),
         time_it([&] {
           for (int i = 0; i < 5; i++)
             hoc::draw_instanced(cards[static_cast<size_t>(i)], shader,
                                 per_model[static_cast<size_t>(i)].data(), 12,
                                 cam);
         }),
         time_it([&] {
           // The museum's shape: every card its own model, so its own call.
           for (int i = 0; i < 5; i++)
             for (const MatrixType &t : per_model[static_cast<size_t>(i)])
               hoc::draw_instanced(cards[static_cast<size_t>(i)], shader, &t,
                                   1, cam);
         }));

  if (!shot.empty()) check(raylib::ExportImage(scene, shot.c_str()), "shot");
  raylib::UnloadImage(scene);
  raylib::UnloadImage(loose);
  for (auto &c : cards) hoc::unload(c);
  for (auto &b : baked) hoc::unload(b);
  hoc::unload(atlas);
  raylib::UnloadShader(shader);
  raylib::UnloadShader(atlas_shader);
  raylib::UnloadShader(lit_atlas);
  afterhours::graphics::shutdown();
  printf("house_of_cards_atlas_test: %d/%d checks passed\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}

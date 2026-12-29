// house_of_cards_sway_shadow_test.cpp
// Sway has to bend the crown and leave the base alone, at the same time
// twice over. That last part matters more than it sounds: the card quad is a
// window the shader casts a ray through, so a hook that moved the vertex and
// its fragment position together would look perfectly still and pass a
// test that only checked the shader compiled.
//
// Shadows: a casting card darkens the ground under it, a receiving card
// darkens where it stands in a blob, and a card that asked for neither
// renders exactly as it did before any of this existed.
//
// --shot <path> writes two groves at two sway times, with their blobs.

#include <cmath>
#include <cstdio>
#include <cstring>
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
static const raylib::Color GROUND = {150, 180, 120, 255};

struct Shot {
  raylib::Image img{};
  std::vector<raylib::Color> px;
  [[nodiscard]] raylib::Color at(int x, int y) const {
    return px[static_cast<size_t>(y) * img.width + x];
  }
};

static Shot render(int w, int h, const Camera3D &cam,
                   const std::function<void()> &draw,
                   const std::function<void()> &overlay = {}) {
  raylib::RenderTexture2D rt = raylib::LoadRenderTexture(w, h);
  raylib::BeginTextureMode(rt);
  raylib::ClearBackground(SKY);
  raylib::BeginMode3D(cam);
  raylib::DrawPlane({0.f, 0.f, 0.f}, {80.f, 80.f}, GROUND);
  draw();
  raylib::EndMode3D();
  if (overlay) overlay();
  raylib::EndTextureMode();
  Shot out;
  out.img = raylib::LoadImageFromTexture(rt.texture);
  raylib::ImageFlipVertical(&out.img);
  raylib::ImageFormat(&out.img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
  const auto *p = static_cast<const raylib::Color *>(out.img.data);
  out.px.assign(p, p + static_cast<size_t>(w) * h);
  raylib::UnloadRenderTexture(rt);
  return out;
}

// Mean x of everything that isn't sky or ground, over a band of rows.
static double centroid_x(const Shot &s, int y0, int y1) {
  double sum = 0, n = 0;
  for (int y = y0; y < y1; y++)
    for (int x = 0; x < s.img.width; x++) {
      const raylib::Color c = s.at(x, y);
      if ((c.r == SKY.r && c.g == SKY.g) || (c.r == GROUND.r && c.g == GROUND.g))
        continue;
      sum += x;
      n++;
    }
  return n ? sum / n : 0;
}

static long differing(const Shot &a, const Shot &b, int tolerance = 8) {
  long n = 0;
  for (size_t i = 0; i < a.px.size(); i++)
    if (std::max({std::abs(a.px[i].r - b.px[i].r),
                  std::abs(a.px[i].g - b.px[i].g),
                  std::abs(a.px[i].b - b.px[i].b)}) > tolerance)
      n++;
  return n;
}

// How much darker `b` is than `a`, summed over a box, in channel units.
static long darkening(const Shot &a, const Shot &b, int x0, int x1, int y0,
                      int y1) {
  long n = 0;
  for (int y = y0; y < y1; y++)
    for (int x = x0; x < x1; x++)
      n += (a.at(x, y).r - b.at(x, y).r) + (a.at(x, y).g - b.at(x, y).g);
  return n;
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

  raylib::Model model =
      raylib::LoadModel(AFTERHOURS_MODELS_DIR "/tree-large.glb");
  check(model.meshCount > 0, "tree loads");
  hoc::Baked baked = hoc::bake(model, 8, 64);
  hoc::Cards cards = hoc::upload(baked);
  raylib::UnloadModel(model);

  raylib::Shader plain = hoc::load_shader();
  raylib::Shader swaying = hoc::load_shader(nullptr, hoc::SWAY);
  raylib::Shader custom = hoc::load_shader(nullptr, R"(
vec3 card_vertex_offset(vec3 p, float height_weight, vec3 world_center,
                        vec3 right, vec3 up) {
  return right * height_weight * 0.3;  // a game leaning its cards one way
}
)");
  check(swaying.locs[raylib::SHADER_LOC_MAP_HEIGHT] != -1,
        "sway shader compiles");
  check(custom.locs[raylib::SHADER_LOC_MAP_HEIGHT] != -1,
        "a game's own snippet compiles");

  // One big tree, close to the camera, so a crown shift is many pixels.
  const MatrixType tree = model_transform({0.f, 0.f, 0.f}, 20.f, {3.f, 3.f, 3.f});
  Camera3D cam{};
  cam.position = {0.f, 3.5f, 11.f};
  cam.target = {0.f, 2.8f, 0.f};
  cam.up = {0, 1, 0};
  cam.fovy = 45.f;
  cam.projection = raylib::CAMERA_PERSPECTIVE;
  const auto one = [&](raylib::Shader shader) {
    return render(480, 360, cam,
                  [&] { hoc::draw_instanced(cards, shader, &tree, 1, cam); });
  };

  Shot still = one(plain);
  hoc::apply_sway(swaying, {.time = 4.f, .strength = 0.f, .amplitude = .25f});
  Shot calm = one(swaying);
  check(differing(still, calm, 0) == 0,
        "strength 0 renders exactly the plain card");

  hoc::apply_sway(swaying, {.time = 1.3f, .amplitude = .25f});
  Shot lean_a = one(swaying);
  Shot lean_again = one(swaying);
  check(differing(lean_a, lean_again, 0) == 0,
        "the same time gives the same pixels");
  hoc::apply_sway(swaying, {.time = 3.9f, .amplitude = .25f});
  Shot lean_b = one(swaying);

  // Crown rows and base rows, found from the still render rather than guessed.
  int top = 360, bottom = 0;
  for (int y = 0; y < 360; y++)
    if (centroid_x(still, y, y + 1) > 0) {
      top = std::min(top, y);
      bottom = std::max(bottom, y);
    }
  const int crown_y1 = top + (bottom - top) / 4;
  const int base_y0 = bottom - (bottom - top) / 6;
  const double crown_still = centroid_x(still, top, crown_y1);
  const double crown_a = centroid_x(lean_a, top, crown_y1);
  const double crown_b = centroid_x(lean_b, top, crown_y1);
  const double base_still = centroid_x(still, base_y0, bottom);
  const double base_a = centroid_x(lean_a, base_y0, bottom);
  printf("  tree rows %d..%d crown x still %.1f a %.1f b %.1f | base still "
         "%.1f a %.1f\n",
         top, bottom, crown_still, crown_a, crown_b, base_still, base_a);
  check(std::abs(crown_a - crown_still) > 6, "the crown moves");
  check(std::abs(crown_a - crown_b) > 6, "two times lean differently");
  check(std::abs(base_a - base_still) < std::abs(crown_a - crown_still) / 3,
        "the base stays planted");

  Shot leaned = one(custom);
  check(std::abs(centroid_x(leaned, top, crown_y1) - crown_still) > 6,
        "a custom snippet moves the crown too");

  // Shadows. The blob goes on open ground either side of the trunk, so read
  // the ground there rather than the tree.
  const hoc::Instance caster{tree, true, false};
  const hoc::Instance neither{tree, false, false};
  const auto blobs = hoc::blob_shadows(cards, std::span(&caster, 1), 0.f);
  check(blobs.size() == 1 && blobs[0].visible() && blobs[0].alpha > .3f,
        "a casting tree on the ground gets a full blob");
  check(hoc::blob_shadows(cards, std::span(&neither, 1), 0.f).empty(),
        "a card that didn't ask gets none");
  {
    const hoc::Instance flying{
        model_transform({0.f, 30.f, 0.f}, 0.f, {3.f, 3.f, 3.f}), true, false};
    const auto up = hoc::blob_shadows(cards, std::span(&flying, 1), 0.f);
    check(up.size() == 1 && !up[0].visible(),
          "a card far above the ground drags no blob");
  }
  const auto draw_one = [&](hoc::Instance instance, hoc::Shadows shadows) {
    return render(480, 360, cam, [&] {
      hoc::draw_instanced(cards, plain, std::span(&instance, 1), cam, shadows);
    });
  };
  Shot no_shadow = draw_one(neither, {});
  check(differing(still, no_shadow, 0) == 0,
        "flags off renders exactly the plain card");
  Shot cast = draw_one(caster, {});
  const long ground_darkening =
      darkening(no_shadow, cast, 150, 330, base_y0, 360);
  printf("  cast darkening under the tree %ld\n", ground_darkening);
  check(ground_darkening > 20000, "casting darkens the ground");

  // Receiving: a wide blob centred on the tree, as a bigger neighbour would
  // leave. The card has to darken low down and much less at the crown.
  const BlobShadow wide[] = {compute_blob_shadow({0.f, 0.f, 0.f}, 5.f, 0.f,
                                                  BlobShadowConfig{})};
  hoc::Shadows receive;
  receive.blobs = wide;
  Shot receives = draw_one({tree, false, true}, receive);
  Shot ignores = draw_one(neither, receive);
  check(differing(no_shadow, ignores, 0) == 0,
        "a card that doesn't receive ignores the blob entirely");
  const long low = darkening(no_shadow, receives, 180, 300, base_y0 - 40, bottom);
  const long high = darkening(no_shadow, receives, 180, 300, top, crown_y1);
  printf("  receive darkening low %ld crown %ld\n", low, high);
  check(low > 5000, "receiving darkens the card where it stands in the blob");
  check(high < low / 2, "and fades out up the card");

  // The same tree packed into an atlas. Sway and the shadow flags landed
  // in a different PR from the atlas, in the same shader, and m11 is where
  // they meet.
  {
    hoc::Atlas atlas;
    check(hoc::pack_atlas(std::span(&baked, 1), atlas), "one bake packs");
    auto atlas_plain = hoc::load_atlas_shader();
    auto atlas_sway = hoc::load_atlas_shader(nullptr, hoc::SWAY);
    const auto still_instance = *hoc::atlas_transform(atlas, 0, tree);
    const auto flagged = *hoc::atlas_transform(atlas, 0, tree, true, true);
    check(flagged.m11 == 3.f, "the flags ride in the slot the atlas reserved");
    check(hoc::blob_shadows(atlas, std::span(&flagged, 1), 0.f).size() == 1 &&
              hoc::blob_shadows(atlas, std::span(&still_instance, 1), 0.f)
                  .empty(),
          "only a casting atlas card gets a blob");
    const auto draw_atlas_one = [&](raylib::Shader shader, MatrixType m,
                                    hoc::Shadows shadows) {
      return render(480, 360, cam, [&] {
        hoc::draw_atlas(atlas, shader, std::span(&m, 1), cam, shadows);
      });
    };
    Shot atlas_still = draw_atlas_one(atlas_plain, still_instance, {});
    check(differing(still, atlas_still) < 200,
          "the packed tree is the same tree");
    hoc::apply_sway(atlas_sway, {.time = 1.3f, .amplitude = .25f});
    Shot atlas_lean = draw_atlas_one(atlas_sway, still_instance, {});
    check(std::abs(centroid_x(atlas_lean, top, crown_y1) - crown_still) > 6,
          "a packed crown sways too");
    Shot atlas_receives = draw_atlas_one(atlas_plain, flagged, receive);
    check(darkening(atlas_still, atlas_receives, 150, 330, base_y0 - 40, 360) >
              20000,
          "a packed card casts its blob and sits in a neighbour's");
    hoc::unload(atlas);
    raylib::UnloadShader(atlas_plain);
    raylib::UnloadShader(atlas_sway);
  }

  // The shot: the same grove twice, at two times, both casting.
  Camera3D wide_cam{};
  wide_cam.position = {0.f, 6.f, 18.f};
  wide_cam.target = {0.f, 2.5f, -4.f};
  wide_cam.up = {0, 1, 0};
  wide_cam.fovy = 50.f;
  wide_cam.projection = raylib::CAMERA_PERSPECTIVE;
  const auto grove = [](float offset) {
    std::vector<hoc::Instance> out;
    for (int i = 0; i < 14; i++) {
      const float x = offset + -7.5f + static_cast<float>(i % 5) * 3.6f +
                      std::sin(static_cast<float>(i) * 2.3f);
      const float z = -2.f - static_cast<float>(i / 5) * 5.f;
      const float s = 2.6f + static_cast<float>(i % 3) * .5f;
      out.push_back({model_transform({x, 0.f, z},
                                     static_cast<float>((i * 53) % 360),
                                     {s, s, s}),
                     true, true});
    }
    return out;
  };
  const auto left = grove(-9.f), right = grove(9.f);
  Shot scene = render(
      960, 540, wide_cam,
      [&] {
        // Blobs each grove's cards can receive: their own casters, which is
        // the contact darkening a game would ask for.
        const auto left_blobs = hoc::blob_shadows(cards, left, 0.f);
        const auto right_blobs = hoc::blob_shadows(cards, right, 0.f);
        hoc::Shadows a, b;
        a.blobs = left_blobs;
        b.blobs = right_blobs;
        hoc::apply_sway(swaying, {.time = 1.3f, .amplitude = .45f});
        hoc::draw_instanced(cards, swaying, left, wide_cam, a);
        hoc::apply_sway(swaying, {.time = 3.9f, .amplitude = .45f});
        hoc::draw_instanced(cards, swaying, right, wide_cam, b);
      },
      [] {
        raylib::DrawRectangle(0, 0, 960, 34, {18, 24, 32, 235});
        raylib::DrawText("card sway t=1.3s (amplitude turned up)", 14, 8, 20, raylib::WHITE);
        raylib::DrawText("t=3.9s, same grove, blob shadows both", 500, 8, 20,
                         raylib::WHITE);
        raylib::DrawRectangle(479, 34, 2, 506, {18, 24, 32, 200});
      });
  check(differing(scene, scene) == 0 && centroid_x(scene, 40, 300) > 0,
        "the groves render");
  if (!shot.empty())
    check(raylib::ExportImage(scene.img, shot.c_str()), "shot written");

  hoc::unload(cards);
  hoc::unload(baked);
  raylib::UnloadShader(plain);
  raylib::UnloadShader(swaying);
  raylib::UnloadShader(custom);
  afterhours::graphics::shutdown();
  printf("house_of_cards_sway_shadow_test: %d/%d checks passed\n", passed,
         run_count);
  return passed == run_count ? 0 : 1;
}

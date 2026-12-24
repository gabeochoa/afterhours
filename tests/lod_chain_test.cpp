// lod_chain_test.cpp
// A four-level chain over real meshes: the Kenney tree near, a magenta cone
// standing in for its low model (magenta so a pixel count can tell the two
// apart without guessing), the tree's own baked cards far, and nothing past
// the fog. Each case renders through LodChainBatcher and counts pixels, so a
// routing mistake, a shader that stopped compiling, or a dither uniform left
// set from the frame before all show up as the wrong picture, not as a
// bookkeeping number that still adds up.

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/lod_chain.h>

using namespace afterhours;
namespace hoc = afterhours::house_of_cards;

static int checks_run = 0;
static int checks_passed = 0;
static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) checks_passed++;
  else std::fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

constexpr int SIZE = 128;
constexpr raylib::Color BACKGROUND = {20, 30, 50, 255};

struct Pixels {
  int covered = 0;  // not the background
  int magenta = 0;  // the low model, unblended
  double distance_from_background = 0; // summed channel difference
  int other = 0;        // neither the background nor the ground plane
};

static Camera3D test_camera() {
  Camera3D cam{};
  cam.position = {2.6f, 2.0f, 3.4f};
  cam.target = {0, 1, 0};
  cam.up = {0, 1, 0};
  cam.fovy = 45.f;
  cam.projection = raylib::CAMERA_PERSPECTIVE;
  return cam;
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  if (!graphics::init(cfg)) {
    std::fprintf(stderr, "lod_chain_test: headless graphics init failed\n");
    return 1;
  }

  raylib::Model tree = raylib::LoadModel(AFTERHOURS_MODELS_DIR "/tree-large.glb");
  check(tree.meshCount > 0, "tree fixture loads");
  raylib::Model low = raylib::LoadModelFromMesh(raylib::GenMeshCone(0.9f, 2.f, 12));
  low.materials[0].maps[raylib::MATERIAL_MAP_DIFFUSE].color = {255, 0, 255, 255};
  hoc::Baked baked = hoc::bake(tree, 8, 32);
  hoc::Cards cards = hoc::upload(baked);
  ShaderType instancing = load_instancing_shader();
  ShaderType card_shader = hoc::load_shader();
  check(set_lod_dither(instancing, LodDither::Off),
        "the instancing shader carries lodDither");
  check(set_lod_dither(card_shader, LodDither::Off),
        "the card shader carries lodDither");
  check(std::fabs(lod_cards_distance(cards) - cards.meta.radius * 16.f) < 1e-5f,
        "cards distance follows the bake's radius at 16 radii");

  LodChain chain{{LodLevel::model(tree), LodLevel::model(low),
                  LodLevel::cards(cards), LodLevel::nothing()},
                 {{10.f, 0.f, LodSwap::Dither, 0.25f},
                  {50.f, 0.f, LodSwap::Dither, 0.25f},
                  {150.f, 0.f, LodSwap::CrossFade, 0.25f}}};
  check(chain.valid(), "the four-level chain is valid");
  check(!LodChain{{LodLevel::nothing()}, {{10.f}}}.valid(),
        "a threshold without a level is not valid");
  check(!LodChain{{LodLevel::nothing(), LodLevel::nothing(),
                   LodLevel::nothing()},
                  {{50.f}, {10.f}}}.valid(),
        "thresholds that do not climb are not valid");
  check(!LodChain{{LodLevel::nothing(), LodLevel::nothing()},
                  {{10.f, 1.f}}}.valid(),
        "a margin of 1 is not valid, since nothing could come back");

  raylib::RenderTexture2D rt = raylib::LoadRenderTexture(SIZE, SIZE);
  Camera3D cam = test_camera();
  LodChainBatcher lods; // one batcher across every case, as a game keeps it
  MatrixType at_origin = model_transform({0, 0, 0}, 0.f, {1, 1, 1});

  // Renders whatever is queued and measures it.
  auto render = [&](bool ground = false) {
    raylib::BeginTextureMode(rt);
    raylib::ClearBackground(BACKGROUND);
    raylib::BeginMode3D(cam);
    if (ground) raylib::DrawPlane({0, 0, 0}, {40, 40}, {90, 130, 80, 255});
    lods.flush(instancing, card_shader, cam);
    raylib::EndMode3D();
    raylib::EndTextureMode();
    raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
    raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    auto *px = static_cast<raylib::Color *>(img.data);
    Pixels out;
    for (int i = 0; i < SIZE * SIZE; i++) {
      int diff = std::abs(px[i].r - BACKGROUND.r) +
                 std::abs(px[i].g - BACKGROUND.g) +
                 std::abs(px[i].b - BACKGROUND.b);
      out.covered += diff > 12;
      out.distance_from_background += diff;
      out.magenta += px[i].r > 200 && px[i].b > 200 && px[i].g < 60;
      int ground_diff = std::abs(px[i].r - 90) + std::abs(px[i].g - 130) +
                        std::abs(px[i].b - 80);
      out.other += diff > 12 && ground_diff > 12;
    }
    raylib::UnloadImage(img);
    return out;
  };
  // A copy that has lived at `distance` long enough to settle there.
  auto settled_at = [&](float distance) {
    LodState state;
    state.update(distance, chain.thresholds, 0.f);
    return state;
  };

  LodState near = settled_at(2.f);
  lods.add(chain, near, 2.f, 0.016f, at_origin);
  check(lods.stats().models == 1 && lods.stats().cards == 0,
        "a near copy routes to a model");
  Pixels full = render();
  check(full.covered > 500 && full.magenta == 0, "near draws the real tree");

  LodState middle = settled_at(25.f);
  lods.add(chain, middle, 25.f, 0.016f, at_origin);
  Pixels low_px = render();
  check(low_px.magenta > 500, "the middle level draws the low model");

  // The position form measures the distance itself. The camera position fed
  // in is 90m away while the render camera stays put, so the cards are big
  // enough to count.
  LodState far = settled_at(90.f);
  lods.add(chain, far, Vector3Type{0, 1, 90}, Vector3Type{0, 1, 0}, 0.016f,
           at_origin);
  check(lods.stats().cards == 1 && lods.stats().models == 0,
        "a far copy routes to cards");
  Pixels card_px = render();
  std::printf("  full %d covered, low %d magenta, cards %d covered\n",
              full.covered, low_px.magenta, card_px.covered);
  check(card_px.covered > 500 && card_px.magenta == 0,
        "far draws the baked cards, not a model");
  check(std::abs(card_px.covered - full.covered) < full.covered / 4,
        "the cards cover about what the tree covers");

  LodState gone = settled_at(400.f);
  lods.add(chain, gone, 400.f, 0.016f, at_origin);
  check(lods.stats().nothing == 1, "past the fog a copy is nothing");
  check(render().covered == 0, "nothing draws no pixels");

  // A whole field in one flush: copies land on the level their own distance
  // puts them on, and models still batch by model underneath.
  {
    std::vector<LodState> states;
    for (float d : {1.f, 3.f, 9.f, 20.f, 40.f, 80.f, 120.f, 140.f, 300.f})
      states.push_back(settled_at(d));
    float distances[] = {1.f, 3.f, 9.f, 20.f, 40.f, 80.f, 120.f, 140.f, 300.f};
    for (size_t i = 0; i < states.size(); i++)
      lods.add(chain, states[i], distances[i], 0.016f,
               model_transform({static_cast<float>(i) - 4.f, 0, 0}, 0.f,
                               {1, 1, 1}));
    check(lods.stats().models == 5 && lods.stats().cards == 3 &&
              lods.stats().nothing == 1,
          "a field splits 5 models, 3 cards, 1 nothing");
    check(render().covered > 500, "the field renders");
  }

  // Dithering halfway from the tree to the low model: the low model owns
  // about half its own silhouette, in the pattern's pixels, and the tree
  // owns the rest. Neither drawing whole (a missing uniform) nor both
  // discarding the same pixels (complementary alphas on one comparison)
  // lands in this band.
  {
    LodState state = settled_at(2.f);
    lods.add(chain, state, 25.f, 0.125f, at_origin); // half of 0.25s
    check(lods.stats().transitioning == 1 && lods.stats().models == 2,
          "a dither swap queues both models");
    Pixels half = render();
    std::printf("  dither halfway: %d magenta of %d settled, %d covered\n",
                half.magenta, low_px.magenta, half.covered);
    check(half.magenta > low_px.magenta * 0.3 &&
              half.magenta < low_px.magenta * 0.7,
          "halfway through a dither the low model owns about half its pixels");
    check(half.covered > full.covered / 2,
          "the tree still owns the other half of the screen");

    // The next plain frame must not inherit the dither uniform.
    LodState plain = settled_at(25.f);
    lods.add(chain, plain, 25.f, 0.016f, at_origin);
    check(render().magenta == low_px.magenta,
          "a settled copy after a dither draws whole again");
  }

  // Dithering from a model into cards, the boundary the todo asked for.
  {
    LodState state = settled_at(25.f);
    lods.add(chain, state, 90.f, 0.125f, at_origin);
    check(lods.stats().models == 1 && lods.stats().cards == 1,
          "a model-to-cards swap queues one of each");
    Pixels half = render();
    check(half.magenta > low_px.magenta * 0.3 &&
              half.magenta < low_px.magenta * 0.7,
          "the cards take half the low model's pixels, not all of them");
    check(half.covered > 500, "cards fill the pixels the model gave up");
  }

  // Cross-fading cards out to nothing: the silhouette stays, the colour
  // walks toward the background.
  {
    LodState state = settled_at(90.f);
    lods.add(chain, state, 400.f, 0.125f, at_origin);
    check(lods.stats().transitioning == 1 && lods.stats().cards == 1,
          "fading to nothing queues only the cards");
    Pixels half = render();
    std::printf("  cross-fade halfway: %.0f from background, settled %.0f\n",
                half.distance_from_background, card_px.distance_from_background);
    check(half.distance_from_background > card_px.distance_from_background * 0.3 &&
              half.distance_from_background < card_px.distance_from_background * 0.7,
          "halfway through a cross-fade the cards are halfway to the sky");
    // Depth writes come back: a plain tree after a fade covers what it did.
    LodState plain = settled_at(2.f);
    lods.add(chain, plain, 2.f, 0.016f, at_origin);
    check(render().covered == full.covered,
          "the frame after a cross-fade draws normally");

    // The same fade over a ground plane the game drew first. The plane sits
    // in raylib's render batch until something flushes it, and a fade that
    // writes no depth disappears under it if the batch outlives the flush.
    LodState over_ground = settled_at(90.f);
    lods.add(chain, over_ground, 400.f, 0.125f, at_origin);
    check(render(/*ground=*/true).other > 300,
          "a cross-fade stays visible over batched ground");
  }

  // Reduced motion and invalid chains, in pixels.
  {
    LodState state = settled_at(2.f);
    lods.add(chain, state, 25.f, 0.016f, at_origin, /*reduced_motion=*/true);
    check(lods.stats().transitioning == 0, "reduced motion does not swap");
    check(render().magenta == low_px.magenta,
          "reduced motion lands on the low model in one frame");

    LodChain broken{{LodLevel::model(tree)}, {{10.f}}};
    LodState other;
    lods.add(broken, other, 2.f, 0.016f, at_origin);
    check(lods.stats().models == 0 && render().covered == 0,
          "an invalid chain draws nothing instead of guessing");
  }

  raylib::UnloadRenderTexture(rt);
  raylib::UnloadShader(instancing);
  raylib::UnloadShader(card_shader);
  hoc::unload(cards);
  hoc::unload(baked);
  raylib::UnloadModel(low);
  raylib::UnloadModel(tree);
  graphics::shutdown();
  std::printf("lod_chain_test: %d/%d checks passed\n", checks_passed,
              checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

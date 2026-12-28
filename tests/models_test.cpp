// models_test.cpp
// ModelLibrary::load under raylib: a file that does not load must not be
// stored, since raylib returns an empty model instead of failing and
// Library::load would keep it and report success.
//
// The second half is the lazy queue over the real example models: register
// without loading, draw the fallback, then stream the files in under a
// budget and watch the real models take over.
//
// Opens a hidden window: LoadModel uploads meshes and needs a GL context.

#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/models.h>

using namespace afterhours;

static int checks_run = 0;
static int checks_passed = 0;

static void check(bool cond, const std::string &what) {
  checks_run++;
  if (cond) {
    checks_passed++;
  } else {
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
  }
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  afterhours::graphics::Config cfg;
  cfg.display = afterhours::graphics::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  if (!afterhours::graphics::init(cfg)) {
    fprintf(stderr, "models_test: headless graphics init failed\n");
    return 1;
  }

  auto &models = ModelLibrary::get();

  check(!models.load("does/not/exist.glb", "missing"),
        "missing file reports failure");
  check(!models.contains("missing"), "missing file is not stored");

  check(models.load(AFTERHOURS_MODEL_FIXTURE, "tree"), "fixture loads");
  check(models.contains("tree") && is_model_loaded(models.get("tree")),
        "fixture is stored with meshes");

  check(!models.load(AFTERHOURS_MODEL_FIXTURE, "tree"),
        "duplicate name reports failure");
  check(models.size() == 1, "duplicate name stores nothing new");

  // draw_model straight after draw_model_instanced of the same model. raylib
  // leaves the instance attributes enabled on the mesh's VAO, and until
  // draw_model_instanced turned them off this drew nothing.
  {
    const ModelType &tree = models.get("tree");
    raylib::Shader shader = load_instancing_shader();
    const raylib::Matrix identity = {1, 0, 0, 0, 0, 1, 0, 0,
                                     0, 0, 1, 0, 0, 0, 0, 1};
    raylib::Camera3D cam{};
    cam.position = {0, 2, 5};
    cam.target = {0, 1, 0};
    cam.up = {0, 1, 0};
    cam.fovy = 45.f;
    cam.projection = raylib::CAMERA_PERSPECTIVE;
    raylib::RenderTexture2D rt = raylib::LoadRenderTexture(64, 64);
    raylib::BeginTextureMode(rt);
    raylib::BeginMode3D(cam);
    draw_model_instanced(tree, shader, &identity, 1);
    raylib::EndMode3D();
    raylib::ClearBackground({0, 0, 0, 0});
    raylib::BeginMode3D(cam);
    draw_model(tree, {0, 0, 0}, 0.f, {1, 1, 1});
    raylib::EndMode3D();
    raylib::EndTextureMode();
    raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
    raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    auto *px = static_cast<raylib::Color *>(img.data);
    int covered = 0;
    for (int i = 0; i < 64 * 64; i++) covered += px[i].a > 0;
    check(covered > 100, "draw_model works after draw_model_instanced");
    raylib::UnloadImage(img);
    raylib::UnloadRenderTexture(rt);
    raylib::UnloadShader(shader);
  }

  // --- lazy and streamed loads ---
  {
    const std::string dir = AFTERHOURS_MODELS_DIR;
    // What the caller would put on screen for a name, as pixels.
    auto draw_pixels = [&](const ModelType *model) {
      raylib::Camera3D cam{};
      cam.position = {4, 3, 6};
      cam.target = {0, 1.5f, 0};
      cam.up = {0, 1, 0};
      cam.fovy = 45.f;
      cam.projection = raylib::CAMERA_PERSPECTIVE;
      raylib::RenderTexture2D rt = raylib::LoadRenderTexture(96, 96);
      raylib::BeginTextureMode(rt);
      raylib::ClearBackground({20, 30, 50, 255});
      raylib::BeginMode3D(cam);
      if (model) draw_model(*model, {0, 0, 0}, 20.f, {1, 1, 1});
      raylib::EndMode3D();
      raylib::EndTextureMode();
      raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
      raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
      auto *px = static_cast<raylib::Color *>(img.data);
      std::vector<raylib::Color> out(px, px + 96 * 96);
      raylib::UnloadImage(img);
      raylib::UnloadRenderTexture(rt);
      return out;
    };
    auto differing = [](const std::vector<raylib::Color> &a,
                        const std::vector<raylib::Color> &b) {
      int n = 0;
      for (size_t i = 0; i < a.size(); i++)
        n += std::abs(a[i].r - b[i].r) + std::abs(a[i].g - b[i].g) +
                 std::abs(a[i].b - b[i].b) >
             30;
      return n;
    };

    const ModelType *tree = models.try_get("tree");
    check(tree != nullptr && models.try_get("arch") == nullptr,
          "try_get answers only for loaded models");
    check(models.load_state("arch") == ModelLoadState::Unknown,
          "an unregistered name is unknown");
    check(!models.bounds("arch"), "an unknown name has no bounds");

    check(models.register_lazy((dir + "/kaykit/arch_gate.gltf").c_str(),
                               "arch", "tree"),
          "registering the arch touches no file");
    check(models.register_lazy((dir + "/kaykit/lantern.gltf").c_str(),
                               "lantern", "tree") &&
              models.register_lazy((dir + "/kaykit/drafting_compass.gltf").c_str(),
                                   "compass", "lantern") &&
              models.register_lazy((dir + "/kaykit/Tree_3_C_Color1.gltf").c_str(),
                                   "kaykit_tree", "tree"),
          "three more models queue behind it");
    check(models.pending_lazy() == 4 && models.size() == 1,
          "pending models are not loaded models");
    check(!models.contains("arch"), "contains still means loaded");
    check(!models.register_lazy("x.glb", "arch") &&
              !models.register_lazy("x.glb", "tree"),
          "a pending or loaded name will not register again");
    check(models.get_or_fallback("arch") == tree,
          "the fallback stands in while the arch streams");
    check(models.get_or_fallback("compass") == tree,
          "a chain of pending fallbacks reaches the loaded tree");

    // Bounds from the file, before any mesh exists. The arch's accessors say
    // 4.41m tall; its node translations are sideways, so the height is the
    // number that survives loading.
    auto pending_bounds = models.bounds("arch");
    check(pending_bounds && std::fabs(pending_bounds->size().y - 4.414f) < 0.01f,
          "a pending glTF knows its height");
    check(models.pending_lazy() == 4, "asking for bounds loads nothing");

    std::vector<raylib::Color> stand_in = draw_pixels(models.get_or_fallback("arch"));
    check(differing(stand_in, draw_pixels(nullptr)) > 200,
          "the stand-in actually draws");

    // The player turned toward the lantern, so it jumps the queue. A budget
    // of zero still loads exactly one: a model cannot be split, and a pump
    // that can return without progress can stall a scene forever.
    auto generation = models.generation();
    check(models.request("lantern"), "request finds a pending model");
    check(!models.request("tree"), "request ignores a loaded model");
    check(models.pump_lazy(0.0) == 1, "a zero budget loads one model");
    check(models.load_state("lantern") == ModelLoadState::Loaded &&
              models.load_state("arch") == ModelLoadState::Pending,
          "the requested model arrived first");
    check(models.generation() > generation,
          "the generation moves when a model lands");
    check(models.get_or_fallback("compass") == models.try_get("lantern"),
          "the compass now falls back to the nearer lantern");

    // The budget itself, on a clock the test owns: every look at the clock
    // costs 4ms, so a 5ms budget fits the arch and the compass and stops.
    double clock_ms = 0;
    auto fake_clock = [&] {
      double now = clock_ms;
      clock_ms += 4.0;
      return now;
    };
    check(models.pump_lazy(5.0, fake_clock) == 2,
          "the pump stops once the budget is spent");
    check(models.load_state("arch") == ModelLoadState::Loaded &&
              models.load_state("compass") == ModelLoadState::Loaded &&
              models.load_state("kaykit_tree") == ModelLoadState::Pending,
          "models load in queue order until time runs out");
    auto loaded_bounds = models.bounds("arch");
    check(loaded_bounds &&
              std::fabs(loaded_bounds->size().y - pending_bounds->size().y) < 0.01f,
          "the loaded arch is as tall as its file promised");
    check(differing(draw_pixels(models.get_or_fallback("arch")), stand_in) > 200,
          "the real arch replaces its stand-in on screen");

    check(models.load_now("kaykit_tree"), "load_now ignores the budget");
    check(models.load_now("kaykit_tree") && !models.load_now("nope"),
          "load_now is true for loaded, false for unknown");
    check(models.pump_lazy(1000.0) == 0, "an empty queue pumps nothing");

    // A bad path degrades to the fallback instead of emptying the scene, and
    // the name can try again.
    check(models.register_lazy("does/not/exist.glb", "ghost", "tree"),
          "a bad path registers like any other");
    check(models.pump_lazy(0.0) == 1, "the bad path gets its turn");
    check(models.load_state("ghost") == ModelLoadState::Failed &&
              models.get_or_fallback("ghost") == tree,
          "a failed model keeps its fallback");
    check(!models.load_now("ghost"), "a failed model does not retry itself");
    check(models.register_lazy((dir + "/kaykit/lantern.gltf").c_str(), "ghost") &&
              models.load_now("ghost"),
          "a failed name registers again once the path is fixed");

    // fallbacks in a circle, and a plain load of a queued name.
    models.register_lazy("a.glb", "circle_a", "circle_b");
    models.register_lazy("b.glb", "circle_b", "circle_a");
    check(models.get_or_fallback("circle_a") == nullptr,
          "circular fallbacks resolve to nothing, not a hang");
    check(models.register_lazy((dir + "/kaykit/lantern.gltf").c_str(), "direct"),
          "one more pending model");
    size_t pending = models.pending_lazy();
    // The deferred PR and this one disagreed here. A queued entry carries
    // a shader and a fallback that plain load() knows nothing about, so
    // load() refuses and load_now() is the spelling that keeps them.
    check(!models.load((dir + "/kaykit/lantern.gltf").c_str(), "direct") &&
              models.pending_lazy() == pending,
          "load() on a queued name refuses and leaves the queue alone");
    check(models.load_now("direct") && models.pending_lazy() == pending - 1,
          "load_now() loads it and dequeues it");
  }

  models.unload_all();
  check(models.pending_lazy() == 0 &&
            models.load_state("circle_a") == ModelLoadState::Unknown,
        "unload_all forgets the queue too");
  check(models.size() == 0 && !models.contains("tree"),
        "unload_all drops the entries");

  afterhours::graphics::shutdown();

  printf("models_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

// models_test.cpp
// ModelLibrary::load under raylib: a file that does not load must not be
// stored, since raylib returns an empty model instead of failing and
// Library::load would keep it and report success.
//
// Opens a hidden window: LoadModel uploads meshes and needs a GL context.

#include <cstdio>
#include <cstdlib>
#include <string>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers.h>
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
  cfg.width = 640;
  cfg.height = 400;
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


  // Lazy registration: named at startup, paid for on first draw, and a
  // missing file is a magenta cube rather than a hole.
  {
    check(models.register_lazy(AFTERHOURS_MODEL_FIXTURE, "lazy_tree"),
          "lazy model registers");
    check(!models.register_lazy(AFTERHOURS_MODEL_FIXTURE, "lazy_tree"),
          "registering twice is refused");
    check(models.register_lazy("does/not/exist.glb", "ghost"),
          "a missing file can still be registered");
    check(models.state("lazy_tree") == ModelLibrary::State::Registered,
          "registered is not loaded");
    check(models.load_progress() == 0.f, "no progress before loading");
    check(models.load_next_registered(), "one model a call for a loading screen");
    check(models.state("lazy_tree") == ModelLibrary::State::Loaded,
          "the queue loaded the first");
    check(models.load_progress() == 0.5f, "half the queue is done");
    ModelType &ghost = models.get_and_load_if_needed("ghost");
    check(models.state("ghost") == ModelLibrary::State::Failed,
          "a missing file fails once");
    check(is_model_loaded(ghost), "the fallback has a mesh");
    check(&models.get_and_load_if_needed("ghost") == &ghost,
          "and is not retried per draw");
    check(&models.get_and_load_if_needed("never_named") == &ghost,
          "an unknown name is the same cube");
    check(!models.load_next_registered(), "the queue is drained");
    check(models.load_progress() == 1.f, "failures count as drained");

    raylib::Camera3D cam{};
    cam.position = {3.5f, 3.f, 6.f};
    cam.target = {0, 1, 0};
    cam.up = {0, 1, 0};
    cam.fovy = 42.f;
    cam.projection = raylib::CAMERA_PERSPECTIVE;
    graphics::begin_frame();
    graphics::clear_background(Color{26, 32, 46, 255});
    raylib::BeginMode3D(cam);
    raylib::DrawGrid(10, 1.0f);
    draw_model(models.get_and_load_if_needed("lazy_tree"), {-1.6f, 0, 0},
               20.f, {1, 1, 1});
    draw_model(ghost, {1.4f, 0.5f, 0}, 30.f, {1, 1, 1});
    raylib::EndMode3D();
    graphics::end_frame();
    auto shot = capture_render_texture_rgba(graphics::get_render_texture());
    check(shot.has_value(), "scene captures");
    if (shot) {
      int magenta = 0;
      for (size_t i = 0; i + 3 < shot->pixels.size(); i += 4)
        if (shot->pixels[i] > 150 && shot->pixels[i + 1] < 110 &&
            shot->pixels[i + 2] > 120)
          magenta++;
      printf("  fallback magenta pixels: %d\n", magenta);
      check(magenta > 2000, "the missing model is visible, not a hole");
      if (const char *path = std::getenv("AH_GAPS2_SHOT")) {
        raylib::Image img{const_cast<unsigned char *>(shot->pixels.data()),
                          shot->width, shot->height, 1,
                          raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
        check(raylib::ExportImage(img, path), "screenshot written");
      }
    }
  }

  models.unload_all();
  check(models.size() == 0 && !models.contains("tree"),
        "unload_all drops the entries");

  afterhours::graphics::shutdown();

  printf("models_test: %d/%d checks passed\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

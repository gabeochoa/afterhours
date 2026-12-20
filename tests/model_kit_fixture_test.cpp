// The model kit's own output, loaded by the library. tools/test_model_kit.py
// proves the checked-in lamp still matches what tools/model_kit.py writes,
// so this catches a writer raylib won't read even though CI has no Pillow.
//
// Opens a hidden window: LoadModel uploads meshes and needs a GL context.

#include <cmath>
#include <cstdio>
#include <string>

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
    fprintf(stderr, "model_kit_fixture_test: headless graphics init failed\n");
    return 1;
  }

  auto &models = ModelLibrary::get();
  check(models.load(AFTERHOURS_MODEL_KIT_FIXTURE, "kit_lamp"),
        "kit-written glTF loads through ModelLibrary");
  if (models.contains("kit_lamp")) {
    const ModelType &lamp = models.get("kit_lamp");
    check(is_model_loaded(lamp), "lamp has meshes");
    check(model_triangle_count(lamp) == 84,
          "lamp keeps its 84 triangles (box 12, cylinder 28, lathe 24, "
          "blob 20)");
    const Bounds b = model_bounds(lamp);
    const auto near = [](float got, float want) {
      return std::fabs(got - want) < 1e-4f;
    };
    check(near(b.min.x, -0.3f) && near(b.min.y, 0.f) && near(b.min.z, -0.3f),
          "lamp bounds start at (-0.3, 0, -0.3)");
    check(near(b.max.x, 0.3f) && near(b.max.y, 1.2f) && near(b.max.z, 0.3f),
          "lamp bounds end at (0.3, 1.2, 0.3)");
    check(lamp.materialCount > 0 &&
              lamp.materials[0]
                      .maps[raylib::MATERIAL_MAP_DIFFUSE]
                      .texture.id != 0,
          "the shared palette texture came with it");
  }

  models.unload_all();
  afterhours::graphics::shutdown();
  printf("model_kit_fixture_test: %d/%d checks passed\n", checks_passed,
         checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

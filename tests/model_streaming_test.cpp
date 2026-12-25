#include <cstdio>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/models.h>

using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool c, const std::string &what) {
  run++;
  if (c) passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main() {
  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 960;
  cfg.height = 540;
  if (!graphics::init(cfg)) return 1;

  auto &models = ModelLibrary::get();
  ShaderType lit = load_lit_shader();
  const std::string dir = AFTERHOURS_MODELS_DIR;
  const std::vector<std::pair<std::string, std::string>> wanted = {
      {"tree", dir + "/tree-large.glb"},
      {"gate", dir + "/kaykit/arch_gate.gltf"},
      {"lantern", dir + "/kaykit/lantern.gltf"},
      {"kaykit_tree", dir + "/kaykit/Tree_3_C_Color1.gltf"},
      {"compass", dir + "/kaykit/drafting_compass.gltf"}};
  for (auto &[name, path] : wanted)
    check(models.load_deferred(path.c_str(), name.c_str(), lit),
          "queues " + name);
  check(models.pending_count() == 5 && models.size() == 0, "queueing loads nothing");
  check(!models.load_deferred(wanted[0].second.c_str(), "tree"), "duplicate queue refuses");
  check(!models.load(wanted[0].second.c_str(), "tree"), "immediate load of a pending name refuses");
  check(models.header_bounds("tree").has_value() &&
            models.header_bounds("tree")->size().y > 0.f,
        "pending GLB already has header bounds");
  check(models.header_bounds("gate").has_value(), "pending glTF has header bounds");
  check(models.state("nope") == ModelLibrary::ModelState::UNKNOWN, "unknown name");

  auto first = models.pump(0.0);
  check(first.loaded == 1 && first.remaining == 4,
        "a zero-millisecond budget still makes progress, one model");
  check(models.get("tree").materials[0].shader.id == lit.id,
        "the shader attaches on load");

  auto second = models.pump(ModelLibrary::PumpBudget{.ms = 1000.0, .bytes = 8000});
  check(second.loaded == 1 && second.bytes <= 8000 && second.remaining == 3,
        "the byte budget stops the slice");

  auto rest = models.pump(ModelLibrary::PumpBudget{.ms = 1000.0});
  check(rest.loaded == 3 && rest.remaining == 0 && rest.failed == 0,
        "a roomy budget drains the queue");
  check(models.pump(1000.0).loaded == 0, "pumping an empty queue does nothing");
  auto counted = models.pump(ModelLibrary::PumpBudget{.max_models = 0});
  check(counted.loaded == 0, "max_models 0 loads nothing");

  check(models.load_deferred("does/not/exist.glb", "ghost"), "missing file queues");
  auto bad = models.pump(1000.0);
  check(bad.failed == 1 && models.state("ghost") == ModelLibrary::ModelState::FAILED,
        "a missing file fails in the pump and says so");
  check(models.load_deferred(wanted[2].second.c_str(), "ghost"),
        "a failed name can be queued again");
  check(models.pump(1000.0).loaded == 1, "and loads the second time");

  models.release_grace_seconds = 0.5f;
  check(models.pin("tree") && models.pins("tree") == 1, "pin counts");
  check(models.release("tree"), "release starts the grace");
  check(models.tick(0.25f) == 0 &&
            models.state("tree") == ModelLibrary::ModelState::RESIDENT,
        "inside the grace the model stays");
  check(models.pin("tree"), "pinning again inside the grace");
  check(models.tick(10.f) == 0 &&
            models.state("tree") == ModelLibrary::ModelState::RESIDENT,
        "that pin cancels the eviction");
  models.pin("gate");
  models.release("tree");
  check(models.tick(0.6f) == 1 &&
            models.state("tree") == ModelLibrary::ModelState::EVICTED &&
            models.state("gate") == ModelLibrary::ModelState::RESIDENT,
        "past the grace only the unpinned model goes");
  check(models.header_bounds("tree").has_value(), "evicted model keeps its bounds");
  check(models.pin("tree") &&
            models.state("tree") == ModelLibrary::ModelState::PENDING,
        "pinning an evicted model queues it again");
  check(models.pump(1000.0).loaded == 1 &&
            models.get("tree").materials[0].shader.id == lit.id,
        "it returns with its shader");
  check(!models.pin("never_seen") && !models.release("never_seen"),
        "unknown names refuse pin and release");
  check(models.tick(100.f) == 0, "models nobody released never evict");

  printf("model_streaming: %d/%d checks passed\n", passed, run);
  models.unload_all();
  graphics::shutdown();
  return passed == run ? 0 : 1;
}

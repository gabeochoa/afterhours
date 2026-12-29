// Deferred model loads against the real fixtures, with a panel rendered
// after each pump so the screenshot shows models arriving rather than a
// drawing of the idea. Budgets get checked in the units that don't flake
// (bytes, counts, and a zero-millisecond slice); the real elapsed times
// are printed and drawn as bars, not asserted.
//
//   model_streaming_test --shot out.png
#include <cstdio>
#include <cstring>
#include <format>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/models.h>

using namespace afterhours;

static int run = 0, passed = 0;
static void check(bool c, const std::string &what) {
  run++;
  if (c) passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main(int argc, char **argv) {
  const char *shot = argc > 2 && std::strcmp(argv[1], "--shot") == 0 ? argv[2] : nullptr;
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
          std::format("queues {}", name));
  check(models.pending_count() == 5 && models.size() == 0, "queueing loads nothing");
  check(!models.load_deferred(wanted[0].second.c_str(), "tree"), "duplicate queue refuses");
  check(!models.load(wanted[0].second.c_str(), "tree"), "immediate load of a pending name refuses");
  check(models.header_bounds("tree").has_value() &&
            models.header_bounds("tree")->size().y > 0.f,
        "pending GLB already has header bounds");
  check(models.header_bounds("gate").has_value(), "pending glTF has header bounds");
  check(models.state("nope") == ModelLibrary::ModelState::UNKNOWN, "unknown name");

  std::vector<raylib::RenderTexture2D> panels;
  std::vector<ModelLibrary::PumpResult> slices;
  const auto render_panel = [&](const std::string &label) {
    raylib::RenderTexture2D rt = raylib::LoadRenderTexture(480, 215);
    raylib::BeginTextureMode(rt);
    raylib::ClearBackground(Color{150, 195, 225, 255});
    Camera3D cam{{0, 4.5f, 14.f}, {0, 1.4f, 0}, {0, 1, 0}, 45.f,
                 camera::PERSPECTIVE};
    raylib::BeginMode3D(cam);
    draw_plane({0, 0, 0}, {20.f, 8.f}, Color{104, 168, 88, 255});
    Lighting lighting;
    apply_lighting(lit, lighting, cam.position);
    for (size_t i = 0; i < wanted.size(); i++) {
      const float x = -5.f + static_cast<float>(i) * 2.5f;
      if (models.state(wanted[i].first) != ModelLibrary::ModelState::RESIDENT) {
        draw_cube_wires({x, 1.f, 0}, 1.4f, 2.f, 1.4f, Color{90, 100, 115, 255});
        continue;
      }
      const ModelType &m = models.get(wanted[i].first);
      const Bounds b = model_bounds(m);
      const float scale = b.size().y > 0.f ? 2.8f / b.size().y : 1.f;
      draw_model(m, {x, -b.min.y * scale, 0}, 25.f, {scale, scale, scale});
    }
    raylib::EndMode3D();
    raylib::DrawText(label.c_str(), 12, 12, 20, Color{25, 40, 55, 255});
    raylib::EndTextureMode();
    panels.push_back(rt);
  };

  render_panel("queued: 5 pending");
  auto first = models.pump(0.0);
  slices.push_back(first);
  check(first.loaded == 1 && first.remaining == 4,
        "a zero-millisecond budget still makes progress, one model");
  check(models.get("tree").materials[0].shader.id == lit.id,
        "the shader attaches on load");
  render_panel("pump(0 ms): 1 in");

  // Bytes: room for the gate's file, not for the lantern behind it.
  auto second = models.pump(ModelLibrary::PumpBudget{.ms = 1000.0, .bytes = 8000});
  slices.push_back(second);
  check(second.loaded == 1 && second.bytes <= 8000 && second.remaining == 3,
        "the byte budget stops the slice");
  render_panel("pump(8 KB): 2 in");

  auto rest = models.pump(ModelLibrary::PumpBudget{.ms = 1000.0});
  slices.push_back(rest);
  check(rest.loaded == 3 && rest.remaining == 0 && rest.failed == 0,
        "a roomy budget drains the queue");
  render_panel("pump(roomy): all 5");
  check(models.pump(1000.0).loaded == 0, "pumping an empty queue does nothing");
  auto counted = models.pump(ModelLibrary::PumpBudget{.max_models = 0});
  check(counted.loaded == 0, "max_models 0 loads nothing");
  for (auto &s : slices)
    printf("  slice: loaded=%d failed=%d bytes=%zu elapsed=%.2f ms remaining=%zu\n",
           s.loaded, s.failed, s.bytes, s.elapsed_ms, s.remaining);

  check(models.load_deferred("does/not/exist.glb", "ghost"), "missing file queues");
  auto bad = models.pump(1000.0);
  check(bad.failed == 1 && models.state("ghost") == ModelLibrary::ModelState::FAILED,
        "a missing file fails in the pump and says so");
  check(models.load_deferred(wanted[2].second.c_str(), "ghost"),
        "a failed name can be queued again");
  check(models.pump(1000.0).loaded == 1, "and loads the second time");

  // Pins and grace. The clock is dt, so this is exact.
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

  if (shot) {
    raylib::RenderTexture2D out = raylib::LoadRenderTexture(960, 540);
    raylib::BeginTextureMode(out);
    raylib::ClearBackground(Color{28, 34, 44, 255});
    for (size_t i = 0; i < panels.size(); i++)
      raylib::DrawTextureRec(
          panels[i].texture, {0, 0, 480, -215},
          {static_cast<float>(i % 2 * 480), static_cast<float>(i / 2 * 215)},
                             Color{255, 255, 255, 255});
    double worst = 0.001;
    for (auto &s : slices) worst = std::max(worst, s.elapsed_ms);
    for (size_t i = 0; i < slices.size(); i++) {
      const int y = 448 + static_cast<int>(i) * 30;
      const std::string text = std::format(
          "slice {}: {} model(s), {} bytes, {:.2f} ms", i + 1, slices[i].loaded,
          slices[i].bytes, slices[i].elapsed_ms);
      raylib::DrawText(text.c_str(), 24, y, 20, Color{230, 236, 245, 255});
      raylib::DrawRectangle(460, y + 2,
                            static_cast<int>(460.0 * slices[i].elapsed_ms / worst),
                            16, Color{110, 200, 150, 255});
    }
    raylib::EndTextureMode();
    auto frame = capture_render_texture_rgba(out);
    check(frame.has_value(), "strip captures");
    if (frame) {
      raylib::Image img{const_cast<uint8_t *>(frame->pixels.data()), 960, 540, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      check(raylib::ExportImage(img, shot), "shot writes");
    }
  }
  printf("model_streaming: %d/%d checks passed\n", passed, run);
  models.unload_all();
  graphics::shutdown();
  return passed == run ? 0 : 1;
}

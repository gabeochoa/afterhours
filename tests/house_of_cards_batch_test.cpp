// house_of_cards_batch_test.cpp
// Folder mode over a copy of the example models, plus the things a real
// folder has in it that an example doesn't: a broken export, textures and
// .bin sidecars, two models that want the same output name, a pattern with
// a placeholder nobody defined.
//
// The bakes are real ones at a small grid, and one gets loaded back through
// house_of_cards::load, so a bake that wrote files nobody can read fails
// here. --shot <path> writes the sheets this run baked, labelled with the
// names the pattern gave them.

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/tools/house_of_cards/batch.h>

using namespace afterhours;
namespace hoc = afterhours::house_of_cards;
namespace fs = std::filesystem;

static int run_count = 0, passed = 0;
static void check(bool cond, const std::string &what) {
  run_count++;
  if (cond) passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

int main(int argc, char **argv) {
  std::string shot;
  for (int i = 1; i + 1 < argc; i++)
    if (!std::strcmp(argv[i], "--shot")) shot = argv[i + 1];

  const fs::path root = fs::temp_directory_path() / "ah_hoc_batch";
  fs::remove_all(root);
  const fs::path input = root / "models";
  fs::create_directories(input);
  fs::copy(AFTERHOURS_MODELS_DIR "/kaykit", input / "kaykit",
           fs::copy_options::recursive);
  fs::copy(AFTERHOURS_MODELS_DIR "/Textures", input / "Textures",
           fs::copy_options::recursive); // the tree's external colormap
  fs::copy_file(AFTERHOURS_MODELS_DIR "/tree-large.glb",
                input / "tree-large.glb");
  std::ofstream(input / "kaykit/broken.glb") << "not a model, just regrets\n";
  std::ofstream(input / "notes.txt") << "bake me not\n";

  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  afterhours::graphics::Config cfg;
  cfg.display = afterhours::graphics::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  if (!afterhours::graphics::init(cfg)) return 1;

  const auto models = hoc::batch::find_models(input);
  check(models.size() == 6, "six models, and textures aren't models");
  check(models == hoc::batch::find_models(input) &&
            std::is_sorted(models.begin(), models.end()),
        "the order is the same every run");

  hoc::batch::Options options;
  options.input = input;
  options.output = root / "cards";
  options.grid = 4; // small, so a test bakes five models and stays a test
  options.tile = 64;
  int progress = 0;
  const auto result = hoc::batch::bake_folder(
      options, [&](const hoc::batch::Entry &) { progress++; });
  for (const auto &entry : result.entries)
    printf("  %-44s %s%s\n", entry.prefix.filename().string().c_str(),
           entry.ok ? "baked" : "skipped: ", entry.error.c_str());
  check(result.error.empty() && result.baked() == 5 && result.failed() == 1,
        "five baked, one skipped, the run kept going");
  check(progress == 6, "progress runs per model, failures included");
  const auto broken = std::find_if(result.entries.begin(), result.entries.end(),
                                   [](const hoc::batch::Entry &e) { return !e.ok; });
  check(broken != result.entries.end() &&
            broken->model.filename() == "broken.glb" &&
            broken->prefix.filename() == "kaykit__broken",
        "the entry names the model that didn't load");
  check(fs::exists(root / "cards/kaykit__arch_gate.cards") &&
            fs::exists(root / "cards/models__tree-large.cards"),
        "{category} covers a folder and a loose model");
  for (const char *suffix : {".png", "_depth.png", "_normal.png", ".cards"})
    check(fs::exists(root / "cards" /
                     (std::string("kaykit__lantern") + suffix)),
          std::format("a bake writes {}", suffix));
  {
    hoc::Cards cards;
    check(hoc::load((root / "cards/kaykit__arch_gate").string(), cards),
          "a batch bake loads back");
    check(cards.meta.grid == 4 && cards.color.width == 256,
          "at the size the options asked for");
    hoc::unload(cards);
  }

  // The runs that were wrong before they started.
  hoc::batch::Options wrong = options;
  wrong.pattern = "{name}";
  const auto bad_pattern = hoc::batch::bake_folder(wrong);
  check(!bad_pattern.error.empty() && bad_pattern.entries.empty(),
        std::format("a bad placeholder fails up front ({})", bad_pattern.error));
  wrong = options;
  wrong.input = root / "ghost";
  check(!hoc::batch::bake_folder(wrong).error.empty(), "a missing folder fails");
  fs::create_directories(root / "empty");
  wrong.input = root / "empty";
  check(!hoc::batch::bake_folder(wrong).error.empty(),
        "a folder with no models fails instead of baking nothing happily");

  // Two trees, one name.
  fs::create_directories(root / "clash/a");
  fs::create_directories(root / "clash/b");
  fs::copy_file(input / "tree-large.glb", root / "clash/a/tree.glb");
  fs::copy_file(input / "tree-large.glb", root / "clash/b/tree.glb");
  hoc::batch::Options clash;
  clash.input = root / "clash";
  clash.output = root / "clash_out";
  clash.pattern = "{stem}";
  clash.grid = 4;
  clash.tile = 16;
  const auto clashed = hoc::batch::bake_folder(clash);
  check(clashed.baked() == 1 && clashed.failed() == 1 &&
            clashed.entries[1].error.find("{category}") != std::string::npos,
        "a name clash is reported, not overwritten");
  clash.pattern = "{category}/{stem}";
  clash.output = root / "nested_out";
  check(hoc::batch::bake_folder(clash).baked() == 2 &&
            fs::exists(root / "nested_out/a/tree.cards"),
        "a slash in the pattern makes subdirectories");

  if (!shot.empty()) {
    // Load first: a texture loaded inside a render target comes back empty,
    // and DrawTexturePro paints that as a white square.
    std::vector<raylib::Texture2D> sheets;
    for (const auto &entry : result.entries)
      if (entry.ok)
        sheets.push_back(
            raylib::LoadTexture((entry.prefix.string() + ".png").c_str()));
    check(sheets.size() == 5 && sheets[0].id != 0 && sheets[0].width == 256,
          "the sheets read back as textures");
    raylib::RenderTexture2D rt = raylib::LoadRenderTexture(960, 540);
    raylib::BeginTextureMode(rt);
    raylib::ClearBackground({28, 34, 46, 255});
    raylib::DrawText("hoc_bake --folder: 5 models baked in one window, "
                     "1 broken export skipped",
                     14, 8, 20, raylib::WHITE);
    int i = 0;
    for (const auto &entry : result.entries) {
      if (!entry.ok) continue;
      const int x = 20 + (i % 3) * 315, y = 44 + (i / 3) * 250;
      raylib::DrawRectangle(x, y, 290, 215, {150, 185, 215, 255});
      const raylib::Texture2D sheet = sheets[static_cast<size_t>(i)];
      raylib::DrawTexturePro(
          sheet, {0, 0, static_cast<float>(sheet.width),
                  static_cast<float>(sheet.height)},
          {static_cast<float>(x + 38), static_cast<float>(y + 4), 215.f, 215.f},
          {0, 0}, 0.f, raylib::WHITE);
      raylib::DrawText(entry.prefix.filename().string().c_str(), x + 4, y + 220,
                       18, raylib::WHITE);
      i++;
    }
    raylib::EndTextureMode();
    raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
    raylib::ImageFlipVertical(&img);
    check(raylib::ExportImage(img, shot.c_str()), "shot written");
    raylib::UnloadImage(img);
    raylib::UnloadRenderTexture(rt);
    for (auto sheet : sheets) raylib::UnloadTexture(sheet);
  }

  afterhours::graphics::shutdown();
  printf("house_of_cards_batch_test: %d/%d checks passed\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}

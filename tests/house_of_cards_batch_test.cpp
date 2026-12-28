
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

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

int main() {

  const fs::path root = fs::temp_directory_path() / "ah_hoc_batch";
  fs::remove_all(root);
  const fs::path input = root / "models";
  fs::create_directories(input);
  fs::copy(AFTERHOURS_MODELS_DIR "/kaykit", input / "kaykit",
           fs::copy_options::recursive);
  fs::copy(AFTERHOURS_MODELS_DIR "/Textures", input / "Textures",
           fs::copy_options::recursive);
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
  options.grid = 4;
  options.tile = 64;
  int progress = 0;
  const auto result = hoc::batch::bake_folder(
      options, [&](const hoc::batch::Entry &) { progress++; });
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


  afterhours::graphics::shutdown();
  printf("house_of_cards_batch_test: %d/%d checks passed\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}

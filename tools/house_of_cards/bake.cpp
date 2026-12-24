// bake — turn models into house_of_cards impostor cards.
//
//   bake <model> <out_prefix> [--grid N] [--tile px]
//   bake --folder <model_folder> <out_folder> [--pattern P] [--grid N]
//        [--tile px]
//
// Folder mode bakes every model under the folder in one hidden window, in
// sorted order, naming each bake from the pattern ({stem} and {category} by
// default give kaykit__arch_gate). A model that won't load is reported and
// skipped rather than taking the run with it. Exit 0 when everything baked,
// 1 when something didn't, 2 for a run that was wrong before it started.
//
// Writes <prefix>.png (colour), <prefix>_depth.png, <prefix>_normal.png and
// <prefix>.cards per model. Defaults: 16x16 views of 64px.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace raylib {
#include <raylib.h>
} // namespace raylib

#include <afterhours/ah.h>
#include "batch.h"

using namespace afterhours;

static int usage() {
  std::fprintf(stderr,
               "usage: bake <model> <out_prefix> [--grid N] [--tile px]\n"
               "       bake --folder <model_folder> <out_folder> "
               "[--pattern '{category}__{stem}'] [--grid N] [--tile px]\n");
  return 2;
}

int main(int argc, char **argv) {
  int grid = 16, tile = 64;
  bool folder = false;
  std::string pattern = "{category}__{stem}";
  std::vector<std::string> positional;
  for (int i = 1; i < argc; i++) {
    const std::string arg = argv[i];
    const auto value = [&]() -> const char * {
      return i + 1 < argc ? argv[++i] : nullptr;
    };
    if (arg == "--folder") folder = true;
    else if (arg == "--grid" || arg == "--tile" || arg == "--pattern") {
      const char *v = value();
      if (!v) return usage();
      if (arg == "--grid") grid = std::atoi(v);
      else if (arg == "--tile") tile = std::atoi(v);
      else pattern = v;
    } else if (arg.starts_with("--")) {
      std::fprintf(stderr, "bake: unknown option %s\n", arg.c_str());
      return usage();
    } else positional.push_back(arg);
  }
  if (positional.size() != 2 || grid < 2 || tile <= 0) return usage();

  raylib::SetTraceLogLevel(raylib::LOG_WARNING);
  raylib::SetConfigFlags(raylib::FLAG_WINDOW_HIDDEN);
  raylib::InitWindow(64, 64, "house_of_cards bake");

  int code = 0;
  if (folder) {
    house_of_cards::batch::Options options;
    options.input = positional[0];
    options.output = positional[1];
    options.pattern = pattern;
    options.grid = grid;
    options.tile = tile;
    const auto result = house_of_cards::batch::bake_folder(
        options, [](const house_of_cards::batch::Entry &entry) {
          if (entry.ok)
            std::printf("bake: %s -> %s\n", entry.model.string().c_str(),
                        entry.prefix.string().c_str());
          else
            std::fprintf(stderr, "bake: skip %s: %s\n",
                         entry.model.string().c_str(), entry.error.c_str());
        });
    if (!result.error.empty()) {
      std::fprintf(stderr, "bake: %s\n", result.error.c_str());
      code = 2;
    } else {
      std::printf("bake: %d of %zu models baked into %s", result.baked(),
                  result.entries.size(), positional[1].c_str());
      if (result.failed()) std::printf(" (%d skipped)", result.failed());
      std::printf("\n");
      code = result.failed() ? 1 : 0;
    }
  } else {
    raylib::Model model = raylib::LoadModel(positional[0].c_str());
    if (model.meshCount == 0) {
      std::fprintf(stderr, "bake: failed to load %s\n", positional[0].c_str());
      raylib::CloseWindow();
      return 1;
    }
    house_of_cards::Baked baked = house_of_cards::bake(model, grid, tile);
    const bool ok = house_of_cards::save(baked, positional[1]);
    if (ok)
      std::printf("bake: %s -> %s (%d views, %dx%d atlas)\n",
                  positional[0].c_str(), positional[1].c_str(),
                  baked.meta.views(), baked.color.width, baked.color.height);
    else
      std::fprintf(stderr, "bake: failed to write %s.*\n", positional[1].c_str());
    house_of_cards::unload(baked);
    raylib::UnloadModel(model);
    code = ok ? 0 : 1;
  }
  raylib::CloseWindow();
  return code;
}

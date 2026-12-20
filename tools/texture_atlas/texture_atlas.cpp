// texture_atlas — pack a folder of PNGs into a sheet and a region manifest.
//
//   texture_atlas <folder> <out.png> <out.json> [--size px] [--padding px]
//
// File stems become region names and subfolders become groups. Defaults
// are a 2048 sheet and 2px of transparent padding.

#include <cstdio>
#include <cstdlib>
#include <cstring>

#define FMT_HEADER_ONLY
#define AFTER_HOURS_USE_NONE
#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include <fmt/format.h>

#include <afterhours/ah.h>
#include <afterhours/src/plugins/texture_atlas_pack.h>

using namespace afterhours;

int main(int argc, char **argv) {
  if (argc < 4) {
    std::fprintf(stderr, "usage: texture_atlas <folder> <out.png> <out.json> "
                         "[--size px] [--padding px]\n");
    return 2;
  }
  TextureAtlasPackOptions options;
  for (int i = 4; i < argc; i++) {
    if (!std::strcmp(argv[i], "--size") && i + 1 < argc)
      options.max_size = std::atoi(argv[++i]);
    else if (!std::strcmp(argv[i], "--padding") && i + 1 < argc)
      options.padding = std::atoi(argv[++i]);
    else {
      std::fprintf(stderr, "texture_atlas: unknown argument %s\n", argv[i]);
      return 2;
    }
  }
  auto sprites = load_texture_atlas_folder(argv[1]);
  if (!sprites)
    return 1;
  auto packed = pack_texture_atlas(*sprites, options);
  if (!packed || !write_texture_atlas(*packed, argv[2], argv[3]))
    return 1;
  std::printf("texture_atlas: %s -> %s + %s (%zu regions, %dx%d)\n", argv[1],
              argv[2], argv[3], packed->manifest.regions.size(),
              packed->manifest.width, packed->manifest.height);
  return 0;
}

// The whole atlas loop against generated PNGs: pack a folder, read the
// manifest back exactly, load it through the library, and draw regions by
// name. Pass a path to also write the headless frame as a PNG.

#define FMT_HEADER_ONLY
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL)
#define AFTER_HOURS_USE_NONE
#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include <fmt/format.h>
#include <afterhours/ah.h>
#else
#include <afterhours/src/graphics.h>
#endif
#include <afterhours/src/plugins/texture_atlas_pack.h>

#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>

using namespace afterhours;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const std::string &what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what.c_str());
  }
}

static bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

static Image sprite(int width, int height, Color body, Color detail) {
  Image image = *make_image(width, height, Color{0, 0, 0, 0});
  draw_rectangle(image, 1, 1, width - 2, height - 2, body);
  draw_rectangle(image, 1, 1, width - 2, 3, detail);
  draw_rectangle(image, width / 2 - 1, height / 2, 3, height / 3,
                 Color{255, 255, 255, 255});
  draw_pixel(image, 0, height - 1, Color{9, 80, 200, 128});
  return image;
}

using Sources = std::map<std::string, Image>;

static Sources write_folder(const std::filesystem::path &folder) {
  const std::map<std::string, std::pair<std::string, Image>> fixture = {
      {"cola", {"drinks", sprite(12, 20, {210, 30, 40, 255}, {200, 205, 215, 255})}},
      {"mug", {"drinks", sprite(14, 16, {40, 130, 200, 255}, {240, 220, 180, 255})}},
      {"burger", {"food", sprite(20, 14, {225, 170, 80, 255}, {90, 170, 80, 255})}},
      {"key", {"controls", sprite(18, 12, {60, 64, 80, 255}, {170, 180, 200, 255})}},
      {"star", {"", sprite(12, 12, {245, 200, 40, 255}, {255, 235, 140, 255})}},
  };
  Sources sources;
  for (const auto &[name, grouped] : fixture) {
    const auto path = folder / grouped.first / (name + ".png");
    std::filesystem::create_directories(path.parent_path());
    check(export_image(grouped.second, path), "fixture PNG written: " + name);
    sources.emplace(name, grouped.second);
  }
  return sources;
}

static void check_manifests() {
  const auto toss = parse_texture_atlas_manifest(
      R"({"atlas":"lab.png","texture_size":256,"regions":{"Surface01":{"x":0,"y":0,"w":256,"h":256},"ComputeNode":{"x":512,"y":0,"w":256,"h":256}}})");
  check(toss && toss->texture == "lab.png" && toss->width == 0 &&
            toss->regions.at("ComputeNode") == TextureAtlasRegion{512, 0, 256, 256},
        "toss manifest without a sheet size parses");

  const auto chef = parse_texture_atlas_manifest(
      R"({"meta":{"app":"pack_pixelfood.py","image":"food.png","size":{"w":64,"h":16},"padding":0,"groupRows":{}},"groups":{"mains":["burger.png"],"desserts":["cake.png"]},"frames":{"burger.png":{"frame":{"x":0,"y":0,"w":16,"h":16},"rotated":false,"group":"mains"},"cake.png":{"frame":{"x":16,"y":0,"w":16,"h":16},"group":"desserts"}}})");
  check(chef && chef->texture == "food.png" && chef->width == 64 &&
            chef->groups.at("mains") == std::vector<std::string>{"burger.png"} &&
            chef->regions.at("cake.png").x == 16,
        "Chef grouped frames manifest parses");

  const auto frames_only = parse_texture_atlas_manifest(
      R"({"meta":{"image":"f.png","size":{"w":8,"h":8}},"frames":{"a.png":{"frame":{"x":0,"y":0,"w":8,"h":8},"group":"g"}}})");
  check(frames_only && frames_only->groups.at("g").size() == 1,
        "frame groups are indexed when no groups table is present");

  const std::map<std::string, std::string> bad = {
      {"junk", "not json"},
      {"no regions", R"({"texture":"s.png"})"},
      {"both shapes", R"({"regions":{"a":{"x":0,"y":0,"w":1,"h":1}},"frames":{}})"},
      {"empty", R"({"regions":{}})"},
      {"float", R"({"regions":{"a":{"x":0.5,"y":0,"w":1,"h":1}}})"},
      {"missing h", R"({"regions":{"a":{"x":0,"y":0,"w":1}}})"},
      {"duplicate", R"({"regions":{"a":{"x":0,"y":0,"w":1,"h":1},"a":{"x":1,"y":0,"w":1,"h":1}}})"},
      {"past sheet", R"({"width":8,"height":8,"regions":{"a":{"x":7,"y":0,"w":2,"h":1}}})"},
      {"zero width", R"({"regions":{"a":{"x":0,"y":0,"w":0,"h":1}}})"},
      {"negative", R"({"regions":{"a":{"x":-1,"y":0,"w":1,"h":1}}})"},
      {"half size", R"({"width":8,"regions":{"a":{"x":0,"y":0,"w":1,"h":1}}})"},
      {"unknown group member", R"({"regions":{"a":{"x":0,"y":0,"w":1,"h":1}},"groups":{"g":["b"]}})"},
      {"repeated group member", R"({"regions":{"a":{"x":0,"y":0,"w":1,"h":1}},"groups":{"g":["a","a"]}})"},
  };
  for (const auto &[why, text] : bad)
    check(!parse_texture_atlas_manifest(text, why),
          "manifest refused: " + why);
}

static std::filesystem::path root_for_test() {
  const auto root = std::filesystem::temp_directory_path() /
                    ("afterhours_atlas_" + std::to_string(::getpid()));
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  return root;
}

static void check_pack(const std::filesystem::path &root,
                       const Sources &sources) {
  auto sprites = load_texture_atlas_folder(root / "sprites");
  check(sprites && sprites->size() == 5, "folder loads every generated PNG");
  if (!sprites)
    return;
  auto packed = pack_texture_atlas(*sprites, {.max_size = 64, .padding = 2});
  check(packed.has_value(), "unequal sprites pack");
  if (!packed)
    return;

  // Shelf order is tallest first, so these are exact rather than plausible.
  const std::map<std::string, TextureAtlasRegion> expected = {
      {"cola", {0, 0, 12, 20}},   {"mug", {14, 0, 14, 16}},
      {"burger", {30, 0, 20, 14}}, {"key", {0, 22, 18, 12}},
      {"star", {20, 22, 12, 12}},
  };
  check(packed->manifest.regions == expected, "manifest regions are exact");
  check(packed->manifest.width == 50 && packed->manifest.height == 34,
        "sheet is tight around the shelves");
  check(packed->manifest.groups.at("drinks") ==
                std::vector<std::string>({"cola", "mug"}) &&
            packed->manifest.groups.size() == 3,
        "subfolders become groups and loose files stay out");

  // Every texel, including the half-transparent marker at each sprite's
  // bottom left, and every texel outside a region.
  int texels = 0;
  bool exact = true;
  for (const auto &[name, region] : expected)
    for (int y = 0; y < region.h; y++)
      for (int x = 0; x < region.w; x++) {
        ++texels;
        exact = exact && same(packed->image.pixel(region.x + x, region.y + y),
                              sources.at(name).pixel(x, y));
      }
  check(texels > 1000 && exact, "region texels round-trip exactly");
  bool gutter_clear = true;
  for (int y = 0; y < packed->image.height; y++)
    for (int x = 0; x < packed->image.width; x++) {
      bool inside = false;
      for (const auto &[name, r] : expected)
        inside = inside || (x >= r.x && x < r.x + r.w && y >= r.y &&
                            y < r.y + r.h);
      if (!inside)
        gutter_clear =
            gutter_clear && same(packed->image.pixel(x, y), Color{0, 0, 0, 0});
    }
  check(gutter_clear, "padding gutters carry no neighbour colour");
  check(expected.at("mug").x - (expected.at("cola").x + expected.at("cola").w) ==
                2 &&
            expected.at("key").y - expected.at("cola").h == 2,
        "neighbours sit a full padding apart on both axes");

  check(write_texture_atlas(*packed, root / "images" / "sheet.png",
                            root / "config" / "sheet.json"),
        "sheet and manifest are written apart");
  std::ifstream in(root / "config" / "sheet.json");
  const std::string text(std::istreambuf_iterator<char>(in), {});
  const auto reparsed = parse_texture_atlas_manifest(text);
  check(reparsed && reparsed->texture == "../images/sheet.png" &&
            reparsed->regions == expected &&
            reparsed->groups == packed->manifest.groups,
        "written manifest parses back, texture relative to itself");
  const auto sheet = load_image(root / "images" / "sheet.png");
  check(sheet && sheet->rgba == packed->image.rgba, "sheet PNG is exact");

  check(!pack_texture_atlas(*sprites, {.max_size = 16, .padding = 2}),
        "a sprite wider than the sheet is refused");
  check(!pack_texture_atlas(*sprites, {.max_size = 24, .padding = 2}),
        "shelves past the sheet size are refused, not warned about");
  check(!pack_texture_atlas({}), "no sprites is refused");
  std::vector<TextureAtlasSprite> repeated = *sprites;
  repeated.push_back(repeated.front());
  check(!pack_texture_atlas(repeated), "a repeated name is refused");

  std::filesystem::create_directories(root / "empty");
  check(!load_texture_atlas_folder(root / "empty"), "empty folder is refused");
  std::filesystem::create_directories(root / "corrupt");
  {
    std::ofstream junk(root / "corrupt" / "bad.png", std::ios::binary);
    junk << "not a png";
  }
  check(!load_texture_atlas_folder(root / "corrupt"),
        "one corrupt PNG fails the folder instead of vanishing");
}

static void check_live(const std::filesystem::path &root, const char *shot) {
  const std::string manifest = (root / "config" / "sheet.json").string();
#ifdef AFTER_HOURS_USE_NONE
  (void)shot;
  auto &library = TextureAtlasLibrary::get();
  check(!library.load(manifest.c_str(), "sheet"),
        "none backend stores no textureless atlas");
  check(!library.contains("sheet") && library.size() == 0,
        "the refused atlas is not in the library");
#else
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 480;
  config.height = 240;
  check(graphics::init(config), "headless init");

  auto &library = TextureAtlasLibrary::get();
  check(library.load(manifest.c_str(), "sheet"),
        "library loads the split manifest and sheet");
  check(!library.load(manifest.c_str(), "sheet"),
        "a taken name reports failure");
  check(library.size() == 1, "a taken name stores nothing new");
  check(!library.load("does/not/exist.json", "missing") &&
            !library.contains("missing"),
        "a missing manifest is not stored");

  const std::filesystem::path stale = root / "config" / "stale.json";
  {
    auto parsed = parse_texture_atlas_manifest(
        texture_atlas_manifest_json(library.get("sheet").manifest));
    parsed->width = 64;
    std::ofstream out(stale);
    out << texture_atlas_manifest_json(*parsed);
  }
  check(!library.load(stale.string().c_str(), "stale") &&
            !library.contains("stale"),
        "a manifest that disagrees with its sheet is refused");

  const TextureAtlas &atlas = library.get("sheet");
  check(atlas.width() == 50 && atlas.height() == 34 &&
            atlas.get_region("burger") == TextureAtlasRegion{30, 0, 20, 14},
        "regions are readable by name");
  check(atlas.group("drinks").size() == 2, "groups survive loading");
  check(atlas.find_region("nope") == nullptr, "find_region answers quietly");
  bool threw = false;
  try {
    (void)atlas.get_region("nope");
  } catch (const std::out_of_range &) {
    threw = true;
  }
  check(threw, "get_region on a missing name throws");
  check(!atlas.draw_region("nope", Vector2Type{0, 0}),
        "drawing a missing name reports failure");

  graphics::begin_frame();
  // Twice, as sokol_blend_test does: the headless pass loads whatever the
  // render texture already held rather than clearing it.
  draw_rectangle(RectangleType{0, 0, 480, 240}, Color{24, 28, 38, 255});
  draw_rectangle(RectangleType{0, 0, 480, 240}, Color{24, 28, 38, 255});
  const std::map<std::string, Vector2Type> places = {
      {"cola", {36, 36}}, {"mug", {150, 52}}, {"burger", {272, 60}},
      {"key", {70, 150}}, {"star", {250, 150}},
  };
  for (const auto &[name, at] : places)
    check(atlas.draw_region(name, at, 4.f), "draws by name: " + name);
  graphics::end_frame();

  const auto rgba =
      capture_render_texture_rgba(graphics::get_render_texture());
  check(rgba && rgba->width == 480 && rgba->height == 240, "frame readback");
  if (rgba) {
    auto pixel = [&](int x, int y) {
      const auto *p = rgba->pixels.data() + (y * rgba->width + x) * 4;
      return Color{p[0], p[1], p[2], p[3]};
    };
    // Body texels away from edges: red can, blue mug, tan burger, yellow star.
    const Color cola = pixel(44, 80), mug = pixel(160, 90),
                burger = pixel(282, 95), star = pixel(260, 185),
                backdrop = pixel(460, 220);
    check(cola.r > 180 && cola.g < 70, "cola drew red at its place");
    check(mug.b > 170 && mug.r < 80, "mug drew blue at its place");
    check(burger.r > 190 && burger.g > 130 && burger.b < 120,
          "burger drew tan at its place");
    check(star.r > 210 && star.g > 170 && star.b < 90,
          "star drew yellow at its place");
    // Within a few counts rather than exact, again as sokol_blend_test
    // samples blended pixels: exact passed on a real GPU and failed on
    // CI's Metal, and a miss now prints what the pixel actually was.
    const auto near = [](int a, int b) { return (a > b ? a - b : b - a) <= 6; };
    const bool backdrop_ok = near(backdrop.r, 24) && near(backdrop.g, 28) &&
                             near(backdrop.b, 38) && near(backdrop.a, 255);
    if (!backdrop_ok)
      std::printf("  backdrop pixel was %d,%d,%d,%d, expected about "
                  "24,28,38,255\n",
                  backdrop.r, backdrop.g, backdrop.b, backdrop.a);
    check(backdrop_ok, "backdrop is untouched away from the sprites");
    if (shot) {
      Image frame{rgba->width, rgba->height, rgba->pixels};
      check(export_image(frame, shot), "screenshot written");
    }
  }

  library.unload_all();
  check(library.size() == 0 && !library.contains("sheet"),
        "unload_all clears entries, not just GPU data");
  check(library.load(manifest.c_str(), "sheet"),
        "the same atlas loads again after unload_all");
  library.unload_all();
  graphics::shutdown();
#endif
}

int main(int argc, char **argv) {
  const auto root = root_for_test();
  const Sources sources = write_folder(root / "sprites");
  check_manifests();
  check_pack(root, sources);
  check_live(root, argc > 1 ? argv[1] : nullptr);
  std::filesystem::remove_all(root);
  std::printf("texture_atlas_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures > 0 ? 1 : 0;
}

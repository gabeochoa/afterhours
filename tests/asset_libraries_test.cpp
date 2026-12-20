// Load, cache, missing, and reload semantics for the texture, shader, and
// font libraries, on every backend that can answer differently. The
// failures matter most here: a library that stores a fallback shader or a
// texture that never loaded makes contains() lie to the rest of the game.

#define FMT_HEADER_ONLY
#if !defined(AFTER_HOURS_USE_RAYLIB) && !defined(AFTER_HOURS_USE_SOKOL) &&    \
    !defined(AFTER_HOURS_USE_PSX)
#define AFTER_HOURS_USE_NONE
#endif
#if defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
#define AFTERHOURS_STB_IMAGE_IMPLEMENTATION
#include <fmt/format.h>
#include <afterhours/ah.h>
#else
#include <afterhours/src/graphics.h>
#endif
#include <afterhours/src/plugins/asset_libraries.h>
// image.h and the psx backend both instantiate stb_image, so that target
// writes its fixtures with stb_image_write directly.
#ifdef AFTER_HOURS_USE_PSX
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>
#else
#include <afterhours/src/image.h>
#endif

#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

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

template <typename F> static bool throws(F &&f) {
  try {
    f();
  } catch (const std::out_of_range &) {
    return true;
  }
  return false;
}

static bool write_png(const std::filesystem::path &path, int width,
                      int height) {
#ifdef AFTER_HOURS_USE_PSX
  std::vector<unsigned char> pixels(static_cast<size_t>(width * height * 4), 200);
  return stbi_write_png(path.string().c_str(), width, height, 4, pixels.data(),
                        width * 4) != 0;
#else
  return afterhours::export_image(
      *afterhours::make_image(width, height, Color{200, 40, 40, 255}), path);
#endif
}

static const char *GOOD_FS = R"(#version 330
in vec2 fragTexCoord;
uniform vec2 direction;
out vec4 finalColor;
void main() { finalColor = vec4(fragTexCoord + direction * 0.001, 0.5, 1.0); }
)";

int main() {
  const auto root = std::filesystem::temp_directory_path() /
                    ("afterhours_libraries_" + std::to_string(::getpid()));
  std::filesystem::remove_all(root);
  std::filesystem::create_directories(root);
  const auto write = [&](const char *name, const std::string &text) {
    const auto path = root / name;
    std::ofstream(path) << text;
    return path.string();
  };
  check(write_png(root / "hand.png", 8, 6), "texture fixture written");
  check(write_png(root / "small.png", 4, 4), "replacement fixture written");
  const std::string hand = (root / "hand.png").string();
  const std::string small = (root / "small.png").string();
  const std::string corrupt = write("corrupt.png", "not a png");
  const std::string blur = write("blur.fs", GOOD_FS);
  const std::string water = write("water.fs", GOOD_FS);
  const std::string font =
      (std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
       "AtkinsonHyperlegible-Regular.ttf")
          .string();
  const std::string other_font =
      (std::filesystem::path(AFTERHOURS_TEST_FIXTURES) /
       "ArchivoNarrow-Regular.ttf")
          .string();

#if !defined(AFTER_HOURS_USE_NONE) && !defined(AFTER_HOURS_USE_PSX)
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 64;
  config.height = 64;
  check(graphics::init(config), "headless init");
  graphics::clear_shader_failures();
#endif

  auto &textures = TextureLibrary::get();
  auto &shaders = ShaderLibrary::get();
  auto &fonts = FontLibrary::get();

#ifdef AFTER_HOURS_USE_NONE
  check(!textures.load(hand.c_str(), "hand") && textures.size() == 0,
        "none backend stores no texture");
#else
  const auto handle = textures.intern("hand");
  check(textures.load(hand.c_str(), "hand"), "texture loads");
  check(textures.get("hand").width == 8 && textures.get("hand").height == 6,
        "texture keeps its dimensions");
  check(textures.contains(handle) && textures.get(handle).width == 8,
        "an interned handle resolves after the load");
  check(!textures.load(small.c_str(), "hand") &&
            textures.get("hand").width == 8,
        "a taken name keeps the first texture");
  check(!textures.load("does/not/exist.png", "missing") &&
            !textures.contains("missing"),
        "a missing texture is not stored");
  check(!textures.load(corrupt.c_str(), "corrupt") &&
            !textures.contains("corrupt"),
        "a corrupt texture is not stored");
  check(throws([&] { (void)textures.get("missing"); }),
        "getting a missing texture throws");
  check(!textures.reload(corrupt.c_str(), "hand") &&
            textures.get("hand").width == 8,
        "a failed reload keeps the old texture");
  check(textures.reload(small.c_str(), "hand") &&
            textures.get("hand").width == 4,
        "reload replaces the texture in place");
  check(textures.reload(hand.c_str(), "fresh") && textures.contains("fresh"),
        "reloading an unknown name loads it");
  textures.unload_all();
  check(textures.size() == 0 && !textures.contains(handle),
        "unload_all clears entries and handles");
  check(textures.load(hand.c_str(), "hand"), "texture loads again after unload");
  textures.unload_all();
#endif

#if defined(AFTER_HOURS_USE_NONE) || defined(AFTER_HOURS_USE_PSX)
  check(!shaders.load(blur.c_str(), "blur") && shaders.size() == 0,
        "a backend without a graphics API stores no shader");
  check(!shaders.load_from_memory(nullptr, GOOD_FS, "memory"),
        "memory shaders refuse there too");
  check(shaders.get_location("blur", "direction") == -1,
        "an unknown shader has no uniform locations");
  check(!fonts.load(font.c_str(), "english") && fonts.size() == 0,
        "a backend without font faces stores no font");
#else
  check(shaders.load(blur.c_str(), "blur"), "fragment shader loads by file");
  const auto first_id = shaders.get("blur").id;
  check(first_id != 0, "the stored shader is live");
  check(!shaders.load(blur.c_str(), "blur") &&
            shaders.get("blur").id == first_id,
        "a taken name keeps the first shader");
  check(shaders.get_location("blur", "direction") >= 0,
        "a real uniform resolves");
  check(shaders.get_location("blur", "direction") ==
            shaders.get_location("blur", "direction"),
        "the uniform cache answers consistently");
  check(shaders.get_location("blur", "no_such_uniform") == -1,
        "an unknown uniform answers -1");
  check(shaders.get_location("nope", "direction") == -1,
        "an unknown shader answers -1");
  check(!shaders.load("does/not/exist.fs", "missing") &&
            !shaders.contains("missing"),
        "a missing shader file is not stored, fallback and all");
  check(throws([&] { (void)shaders.get("missing"); }),
        "getting a missing shader throws");
  check(!shaders.reload("does/not/exist.fs", "blur") &&
            shaders.get("blur").id == first_id,
        "a failed shader reload keeps the working shader");
  check(shaders.reload(blur.c_str(), "blur") &&
            shaders.get("blur").id != first_id,
        "reload compiles the replacement before dropping the old one");
  check(shaders.get_location("blur", "direction") >= 0,
        "locations are asked again after a reload");

#ifdef AFTER_HOURS_USE_RAYLIB
  check(!shaders.load_from_memory(nullptr, "#version 330\nnot glsl\n",
                                  "broken") &&
            !shaders.contains("broken"),
        "a compile failure is not stored");
  check(!shaders.load_from_memory(
            nullptr,
            "#version 330\nin vec3 nope;\nout vec4 c;\n"
            "void main() { c = vec4(nope, 1.0); }\n",
            "fallback") &&
            !shaders.contains("fallback"),
        "raylib's fallback program is not stored as the requested shader");
  check(!shaders.load("does/not/exist.vs", blur.c_str(), "hybrid") &&
            !shaders.contains("hybrid"),
        "a missing stage beside a good one is refused through the collector");
  check(!graphics::shader_failures().empty(),
        "those refusals still reach shader_failures()");
  check(shaders.load_from_memory(nullptr, GOOD_FS, "memory"),
        "a good memory shader loads");
  const auto memory_id = shaders.get("memory").id;
  check(!shaders.reload_from_memory(nullptr, "not glsl", "memory") &&
            shaders.get("memory").id == memory_id,
        "a broken hot reload keeps the shader that works");
#else
  check(!shaders.load(water.c_str(), "water") && !shaders.contains("water"),
        "sokol stores nothing for a shader it has no program for");
  check(!shaders.load_from_memory(nullptr, GOOD_FS, "memory"),
        "sokol refuses GLSL from memory");
  check(!shaders.load(blur.c_str(), blur.c_str(), "vertex"),
        "sokol refuses a vertex shader it cannot honour");
#endif
  shaders.unload_all();
  check(shaders.size() == 0, "shader unload_all clears the entries");
  check(shaders.load(blur.c_str(), "blur"), "shader loads again after unload");
  shaders.unload_all();

  check(fonts.load(font.c_str(), "english"), "font loads");
  check(is_font_loaded(fonts.get("english")), "the stored font is live");
  check(!fonts.load(other_font.c_str(), "english") && fonts.size() == 1,
        "a taken name keeps the first font");
  check(!fonts.load("does/not/exist.ttf", "missing") &&
            !fonts.contains("missing"),
        "a missing font is not stored as a default face");
  check(fonts.load_with_codepoints(font.c_str(), "subset", {'A', 'B', 'C'}),
        "a font loads with codepoints");
  check(!fonts.load_with_codepoints(font.c_str(), "empty", {}),
        "no codepoints is refused rather than loading a default");
  check(throws([&] { (void)fonts.get("missing"); }),
        "getting a missing font throws");
  check(!fonts.reload("does/not/exist.ttf", "english") &&
            is_font_loaded(fonts.get("english")),
        "a failed font reload keeps the old face");
  check(fonts.reload(other_font.c_str(), "english") &&
            is_font_loaded(fonts.get("english")),
        "reload replaces the face");
  check(fonts.reload(other_font.c_str(), "english"),
        "reloading the same path is safe where faces are cached");
  fonts.unload_all();
  check(fonts.size() == 0, "font unload_all clears the entries");
  check(fonts.load(font.c_str(), "english"), "font loads again after unload");
  fonts.unload_all();
  graphics::shutdown();
#endif

  std::filesystem::remove_all(root);
  std::printf("asset_libraries_test: %d/%d checks passed\n",
              checks - failures, checks);
  return failures > 0 ? 1 : 0;
}

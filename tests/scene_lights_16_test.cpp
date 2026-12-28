// scene_lights_16_test.cpp
// Two halves of one complaint: a town has more than four lights, and the
// lighting code lives in four shaders because GLSL can't include.
//
// The resolver checks are pure text in and text out, including the failures,
// because a missing include that silently expands to nothing is worse than
// one that stops the build. The town then compiles a shader that really does
// #include the scene-lights chunk from another directory, so #line
// directives from a resolver nobody ran would show up here as a driver
// error. A copied four-light chunk gets fed twelve lights too.
//
// --shot <path> writes the town with all twelve lanterns lit.

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/effects.h>

using namespace afterhours;
namespace fs = std::filesystem;

static int run_count = 0, passed = 0;
static void check(bool cond, const std::string &what) {
  run_count++;
  if (cond) passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

static void write_file(const fs::path &path, const std::string &text) {
  fs::create_directories(path.parent_path());
  std::ofstream(path) << text;
}

int main(int argc, char **argv) {
  std::string shot;
  for (int i = 1; i + 1 < argc; i++)
    if (!std::strcmp(argv[i], "--shot")) shot = argv[i + 1];

  const fs::path dir = fs::temp_directory_path() / "ah_scene_lights_16";
  fs::remove_all(dir);
  write_file(dir / "common/lighting.glsl",
             std::string(effects::SCENE_LIGHTS_GLSL) + "\n");
  write_file(dir / "common/fog.glsl", "#include \"lighting.glsl\"\n");
  write_file(dir / "shaders/town.fs",
             "#version 330\n"
             "in vec3 fragPos;\n"
             "in vec3 fragNormal;\n"
             "in vec4 fragColor;\n"
             "out vec4 finalColor;\n"
             "// #include \"not_real.glsl\" is a comment, not a request\n"
             "#include \"../common/fog.glsl\"\n"
             "void main() {\n"
             "  finalColor = vec4(ah_apply_scene_lights(fragColor.rgb, "
             "fragPos, fragNormal), 1.0);\n"
             "}\n");

  const auto town = effects::resolve_shader_includes((dir / "shaders/town.fs").string());
  check(town.ok, std::format("nested relative includes resolve ({})", town.error));
  check(town.source.starts_with("#version 330\n#line 2 0\n"),
        "#version stays first and numbering starts after it");
  check(town.files.size() == 3 && town.files[2].ends_with("lighting.glsl"),
        "#line source numbers index the files they came from");
  check(town.source.find("ahPointPos[16]") != std::string::npos &&
            town.source.find("not_real") != std::string::npos,
        "the chunk arrived and the comment stayed a comment");
  // The include was on line 7, so what follows it is line 8 of source 0.
  check(town.source.find("#line 8 0\nvoid main()") != std::string::npos,
        "numbering picks up where the include left off");

  write_file(dir / "shaders/missing.fs",
             "#version 330\nvoid main() {}\n#include \"nope.glsl\"\n");
  const auto missing =
      effects::resolve_shader_includes((dir / "shaders/missing.fs").string());
  check(!missing.ok && missing.error_line == 3 &&
            missing.error.find("nope.glsl") != std::string::npos,
        std::format("a missing include names the line asking for it ({})",
                    missing.error));

  write_file(dir / "a.glsl", "#include \"b.glsl\"\n");
  write_file(dir / "b.glsl", "\n\n#include \"./sub/../a.glsl\"\n");
  const auto cycle = effects::resolve_shader_includes((dir / "a.glsl").string());
  check(!cycle.ok && cycle.error_line == 3 &&
            cycle.error.find("cycle: a.glsl -> b.glsl -> a.glsl") !=
                std::string::npos,
        std::format("a cycle through .. is still a cycle ({})", cycle.error));

  write_file(dir / "bad.fs", "#version 330\n#include lighting.glsl\n");
  const auto bad = effects::resolve_shader_includes((dir / "bad.fs").string());
  check(!bad.ok && bad.error_line == 2, "a malformed include stops the build");
  write_file(dir / "versioned.glsl", "#version 330\nvec3 x;\n");
  write_file(dir / "uses.fs", "#version 330\n#include \"versioned.glsl\"\n");
  check(!effects::resolve_shader_includes((dir / "uses.fs").string()).ok,
        "#version in an included file is an error here, not at the driver");
  check(!effects::resolve_shader_includes((dir / "ghost.fs").string()).ok,
        "a missing shader fails");
  {
    std::string out;
    std::vector<std::string> stack;
    check(effects::Effect::expand_includes((dir / "shaders/town.fs").string(),
                                           out, stack) &&
              out == town.source,
          "expand_includes keeps working for games that call it");
    const auto memory = effects::resolve_shader_includes_from(
        "#version 330\n#include \"common/lighting.glsl\"\n", dir.string());
    check(memory.ok && memory.files.size() == 2,
          "a shader held in memory resolves against a base directory");
  }

  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  afterhours::graphics::Config cfg;
  cfg.display = afterhours::graphics::DisplayMode::Headless;
  cfg.width = 64;
  cfg.height = 64;
  if (!afterhours::graphics::init(cfg)) return 1;

  const char *VS = R"(#version 330
in vec3 vertexPosition;
in vec2 vertexTexCoord;
in vec3 vertexNormal;
in vec4 vertexColor;
uniform mat4 mvp;
uniform mat4 matModel;
uniform mat4 matNormal;
out vec3 fragPos;
out vec3 fragNormal;
out vec4 fragColor;
void main() {
  fragPos = (matModel * vec4(vertexPosition, 1.0)).xyz;
  fragNormal = normalize(mat3(matNormal) * vertexNormal);
  fragColor = vertexColor;
  gl_Position = mvp * vec4(vertexPosition, 1.0);
})";
  effects::Effect effect;
  effect.name = "town";
  effect.shader =
      graphics::load_shader_from_memory_named("town", VS, town.source.c_str());
  effect.loaded = graphics::is_shader_valid(effect.shader);
  check(effect.ok(), "the included town shader compiles, #line and all");

  // A street of houses with lanterns down both sides. Twelve lights, of
  // which the old chunk could have shown four.
  const raylib::Color lantern_colors[] = {
      {255, 180, 90, 255}, {120, 200, 255, 255}, {255, 110, 160, 255},
      {140, 255, 170, 255}, {255, 220, 120, 255}, {180, 140, 255, 255}};
  std::vector<effects::SceneLights::Point> lanterns;
  for (int i = 0; i < 12; i++) {
    const float side = i % 2 ? 4.5f : -4.5f;
    lanterns.push_back({{side, 2.6f, 6.f - static_cast<float>(i / 2) * 5.f},
                        lantern_colors[i % 6], 9.f});
  }
  effects::SceneLights lights;
  lights.sun = {30, 40, 80, 255}; // moonlight, and not much of it
  lights.ambient = {26, 32, 52, 255};
  lights.sun_direction = {-.4f, -1.f, -.3f};
  check(lights.select_nearest(lanterns, {0.f, 3.f, 14.f}) == 12,
        "twelve lanterns fit");
  {
    std::vector<effects::SceneLights::Point> many = lanterns;
    for (int i = 0; i < 40; i++)
      many.push_back({{100.f + static_cast<float>(i), 2.f, 0.f},
                      {255, 255, 255, 255}, 9.f});
    effects::SceneLights picked;
    check(picked.select_nearest(many, {0.f, 3.f, 14.f}) == 16 &&
              picked.point_count == 16,
          "a bigger town gets the sixteen nearest");
    check(picked.points[0].position.z == 6.f &&
              std::abs(picked.points[0].position.x) < 10.f,
          "nearest first, and the far lanterns didn't win");
  }

  raylib::Camera3D cam{};
  cam.position = {0.f, 5.5f, 17.f};
  cam.target = {0.f, 2.f, -8.f};
  cam.up = {0, 1, 0};
  cam.fovy = 52.f;
  cam.projection = raylib::CAMERA_PERSPECTIVE;
  lights.camera_pos = cam.position;

  const auto render_town = [&](int point_count, bool label) {
    lights.point_count = point_count;
    lights.apply_to(effect);
    raylib::RenderTexture2D rt = raylib::LoadRenderTexture(960, 540);
    raylib::BeginTextureMode(rt);
    raylib::ClearBackground({16, 22, 42, 255});
    raylib::BeginMode3D(cam);
    raylib::BeginShaderMode(effect.shader);
    raylib::DrawPlane({0.f, 0.f, -8.f}, {40.f, 60.f}, {150, 150, 160, 255});
    for (int i = 0; i < 14; i++) {
      const float side = i % 2 ? 9.f : -9.f;
      const float z = 8.f - static_cast<float>(i / 2) * 5.5f;
      const float h = 4.f + static_cast<float>(i % 3) * 1.4f;
      const raylib::Color walls[] = {{210, 190, 170, 255}, {180, 200, 215, 255},
                                     {215, 175, 175, 255}};
      raylib::DrawCube({side, h / 2, z}, 6.f, h, 4.5f, walls[i % 3]);
      raylib::DrawCube({side, h + .4f, z}, 6.6f, .8f, 5.f, {90, 70, 80, 255});
    }
    for (const auto &lantern : lanterns) {
      raylib::DrawCube({lantern.position.x, 1.3f, lantern.position.z}, .18f,
                       2.6f, .18f, {60, 60, 70, 255});
      raylib::DrawSphere(lantern.position, .38f, {240, 240, 240, 255});
    }
    raylib::EndShaderMode();
    raylib::EndMode3D();
    if (label) {
      raylib::DrawRectangle(0, 0, 960, 34, {12, 16, 28, 235});
      raylib::DrawText("12 coloured lanterns in one SceneLights (cap 16), "
                       "lighting #included",
                       14, 8, 20, raylib::WHITE);
    }
    raylib::EndTextureMode();
    raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
    raylib::ImageFlipVertical(&img);
    raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    raylib::UnloadRenderTexture(rt);
    return img;
  };

  raylib::Image four = render_town(4, false);
  raylib::Image twelve = render_town(12, true);
  const auto *a = static_cast<const raylib::Color *>(four.data);
  const auto *b = static_cast<const raylib::Color *>(twelve.data);
  long brighter = 0, colourful = 0;
  double luma_a = 0, luma_b = 0;
  for (int y = 40; y < 540; y++)
    for (int x = 0; x < 960; x++) {
      const size_t i = static_cast<size_t>(y) * 960 + x;
      luma_a += a[i].r + a[i].g + a[i].b;
      luma_b += b[i].r + b[i].g + b[i].b;
      if (b[i].r + b[i].g + b[i].b > a[i].r + a[i].g + a[i].b + 30) brighter++;
      // Pink or green pools: colours lanterns past the fourth put there.
      if ((b[i].r > b[i].g + 40 && b[i].b > b[i].g + 10) ||
          b[i].g > b[i].r + 40)
        colourful++;
    }
  printf("  town luma 4 lights %.0f, 12 lights %.0f, brighter px %ld, "
         "coloured px %ld\n",
         luma_a, luma_b, brighter, colourful);
  check(luma_b > luma_a * 1.08, "lights past the fourth actually light");
  check(brighter > 20000, "and they cover the far end of the street");
  check(colourful > 2000, "in their own colours");

  // The chunk as main shipped it, copied into a game shader the way games
  // do. Feeding it twelve lights must still light its first four.
  {
    std::string old = effects::SCENE_LIGHTS_GLSL;
    for (const char *from : {"[16]", "i < 16"}) {
      const std::string to = std::string(from) == "[16]" ? "[4]" : "i < 4";
      for (size_t at = old.find(from); at != std::string::npos;
           at = old.find(from, at))
        old.replace(at, std::strlen(from), to);
    }
    effects::Effect legacy;
    legacy.name = "legacy";
    legacy.shader = graphics::load_shader_from_memory_named(
        "legacy", VS,
        ("#version 330\nin vec3 fragPos;\nin vec3 fragNormal;\nin vec4 "
         "fragColor;\nout vec4 finalColor;\n" +
         old +
         "void main(){ finalColor = vec4(ah_apply_scene_lights("
         "fragColor.rgb, fragPos, fragNormal), 1.0); }\n")
            .c_str());
    legacy.loaded = graphics::is_shader_valid(legacy.shader);
    check(legacy.ok(), "a copied four-light chunk still compiles");
    lights.point_count = 12;
    lights.apply_to(legacy); // uniforms it doesn't declare are dropped
    raylib::RenderTexture2D rt = raylib::LoadRenderTexture(64, 64);
    raylib::BeginTextureMode(rt);
    raylib::ClearBackground({0, 0, 0, 255});
    raylib::BeginMode3D(cam);
    raylib::BeginShaderMode(legacy.shader);
    raylib::DrawPlane({0.f, 0.f, -8.f}, {40.f, 60.f}, {200, 200, 200, 255});
    raylib::EndShaderMode();
    raylib::EndMode3D();
    raylib::EndTextureMode();
    raylib::Image img = raylib::LoadImageFromTexture(rt.texture);
    raylib::ImageFormat(&img, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    const auto *p = static_cast<const raylib::Color *>(img.data);
    int brightest = 0;
    for (int i = 0; i < 64 * 64; i++)
      brightest = std::max(brightest, p[i].r + p[i].g + p[i].b);
    check(brightest > 200, "and its first four lights still light it");
    raylib::UnloadImage(img);
    raylib::UnloadRenderTexture(rt);
  }

  if (!shot.empty()) check(raylib::ExportImage(twelve, shot.c_str()), "shot");
  raylib::UnloadImage(four);
  raylib::UnloadImage(twelve);
  afterhours::graphics::shutdown();
  printf("scene_lights_16_test: %d/%d checks passed\n", passed, run_count);
  return passed == run_count ? 0 : 1;
}

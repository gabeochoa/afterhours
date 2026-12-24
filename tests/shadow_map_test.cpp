#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/shadow_map.h>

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

  ShadowMap shadows;
  check(!shadows.begin({0, 0, 0}, {{-1, 0, -1}, {1, 1, 1}}), "zero direction refuses");
  check(!shadows.begin({0, -1, 0}, {}), "empty bounds refuse");
  check(!shadows.rendered(), "refused passes render nothing");

  ModelType tree = load_model(AFTERHOURS_MODEL_FIXTURE);
  check(is_model_loaded(tree), "tree fixture loads");
  const Bounds tree_bounds = model_bounds(tree);
  const float tree_scale = tree_bounds.size().y > 0.f ? 3.2f / tree_bounds.size().y : 1.f;
  MeshType ground = upload_mesh(mesh_plane(18.f, 18.f, 1, 1));
  MeshType box = upload_mesh(mesh_cube(2.f, 3.f, 2.f));
  MaterialType grass = load_material_default();
  grass.maps[raylib::MATERIAL_MAP_DIFFUSE].color = Color{96, 168, 80, 255};
  MaterialType clay = load_material_default();
  clay.maps[raylib::MATERIAL_MAP_DIFFUSE].color = Color{198, 128, 84, 255};
  const MatrixType identity = model_transform({0, 0, 0}, 0.f, {1, 1, 1});
  const MatrixType box_at = model_transform({0, 1.5f, 0}, 0.f, {1, 1, 1});
  const Vector3Type light{0.55f, -1.f, 0.25f};

  ShaderType instancing = load_instancing_shader();
  std::vector<MatrixType> trees;
  for (Vector3Type p : {Vector3Type{-6.f, 0, -5.f}, Vector3Type{5.5f, 0, -5.5f},
                        Vector3Type{-1.f, 0, -7.f}, Vector3Type{7.f, 0, 2.f}})
    trees.push_back(model_transform(
        {p.x, -tree_bounds.min.y * tree_scale, p.z}, p.x * 20.f,
        {tree_scale, tree_scale, tree_scale}));
  const auto draw_trees = [&] {
    draw_model_instanced(tree, instancing, trees.data(),
                         static_cast<int>(trees.size()));
  };

  check(shadows.render(light, {{-9, 0, -9}, {9, 4, 9}}, [&] {
          shadows.draw_caster(ground, grass, identity);
          shadows.draw_caster(box, clay, box_at);
          draw_trees();
        }),
        "depth pass renders");
  check(shadows.rendered() && shadows.depth_texture().id != 0, "depth texture exists");
  check(shadows.light_camera().projection == camera::ORTHOGRAPHIC &&
            std::abs(shadows.light_camera().target.x) < 0.01f,
        "light camera frames the bounds");

  ShaderType lit = load_shadow_lit_shader();
  check(graphics::is_shader_valid(lit), "shadowed lit shader compiles");
  check(!shadows.apply_to(instancing), "a shader without the chunk refuses uniforms");
  Lighting lighting;
  lighting.direction = light;
  lighting.ambient = Color{70, 80, 95, 255};

  Camera3D cam{{10.f, 8.f, 12.f}, {0, 0.8f, 0}, {0, 1, 0}, 42.f, camera::PERSPECTIVE};
  raylib::RenderTexture2D rt = raylib::LoadRenderTexture(960, 540);
  raylib::BeginTextureMode(rt);
  raylib::ClearBackground(Color{135, 190, 230, 255});
  raylib::BeginMode3D(cam);
  apply_lighting(lit, lighting, cam.position);
  shadows.draw_receiver(ground, grass, lit, identity);
  shadows.draw_receiver(box, clay, lit, box_at);
  draw_trees();
  raylib::EndMode3D();
  raylib::EndTextureMode();

  auto frame = capture_render_texture_rgba(rt);
  check(frame.has_value(), "frame captures");
  if (!frame) return 1;
  const auto pixel = [&](Vector3Type world) {
    const Vector2Type s = get_world_to_screen_ex(world, cam, 960, 540);
    const int x = std::clamp(static_cast<int>(s.x), 0, 959);
    const int y = std::clamp(static_cast<int>(s.y), 0, 539);
    const size_t i = (static_cast<size_t>(y) * 960 + x) * 4;
    return Color{frame->pixels[i], frame->pixels[i + 1], frame->pixels[i + 2], 255};
  };
  const auto brightness = [](Color c) { return c.r + c.g + c.b; };

  // Sample inside the box shadow the light direction predicts.
  const Color in_shadow = pixel({1.9f, 0, 0.8f});
  const Color in_sun = pixel({-4.f, 0, 5.f});
  check(in_sun.g > 120, "sunlit ground is bright green");
  check(brightness(in_shadow) < brightness(in_sun) * 0.62,
        "the box's shadow darkens the ground where the maths puts it");
  check(brightness(pixel({3.4f, 0, 0.8f})) > brightness(in_sun) * 0.85,
        "ground past the shadow is lit again");
  check(brightness(pixel({-3.5f, 0, 0.5f})) > brightness(in_sun) * 0.85,
        "ground up-light of the box is lit");

  // Self-cast ground must stay flat, not striped.
  int low = 999, high = 0;
  for (float x = -7.5f; x <= -2.5f; x += 0.25f)
    for (float z : {4.f, 5.5f, 7.f}) {
      const int g = pixel({x, 0, z}).g;
      low = std::min(low, g);
      high = std::max(high, g);
    }
  check(high - low <= 10, "no acne striping on self-cast ground");

  int tree_pixels = 0;
  for (size_t i = 0; i + 2 < frame->pixels.size(); i += 4)
    tree_pixels += frame->pixels[i + 1] > 60 && frame->pixels[i] < 90 &&
                   frame->pixels[i + 2] < 90;
  check(tree_pixels > 2000, "ground and trees cover the frame");

  printf("shadow_map: %d/%d checks passed\n", passed, run);
  graphics::shutdown();
  return passed == run ? 0 : 1;
}

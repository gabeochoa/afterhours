#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/world_label.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>

using namespace afterhours;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)

static Camera3D scene_cam() {
  Camera3D cam{};
  cam.position = {0, 3.2f, 7.5f};
  cam.target = {0, 1, 0};
  cam.up = {0, 1, 0};
  cam.fovy = 45.f;
  cam.projection = camera::PERSPECTIVE;
  return cam;
}

int main() {
  // Margin and clamp, in pixels.
  {
    Camera3D cam{};
    cam.position = {0, 0, 0};
    cam.target = {0, 0, -1};
    cam.up = {0, 1, 0};
    cam.fovy = 60.f;
    cam.projection = camera::PERSPECTIVE;
    const float edge = 10.f * std::tan(30.f * DEG2RAD) * (800.f / 600.f);
    const Vector3Type just_off{edge * 1.08f, 0, -10};
    CHECK(!project_world_label(cam, just_off, 800, 600, {160, 40}).visible);
    const auto clamped = project_world_label(
        cam, just_off, 800, 600, {160, 40}, {LabelEdge::Clamp, 8.f, 96.f});
    CHECK(clamped.visible);
    CHECK(clamped.rect.x + clamped.rect.width <= 792.f + 0.01f);
    CHECK(clamped.screen.x > 800.f); // the tail still knows the truth
    const Vector3Type far_off{edge * 1.6f, 0, -10};
    CHECK(!project_world_label(cam, far_off, 800, 600, {160, 40},
                               {LabelEdge::Clamp, 8.f, 96.f}).visible);
    CHECK(!project_world_label(cam, {0, 0, 10}, 800, 600, {160, 40},
                               {LabelEdge::Clamp, 8.f, 9999.f}).visible);
  }

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 500;
  if (!graphics::init(config)) return 1;

  // A two-cell atlas, made here so the icon path draws real texture cells.
  auto atlas_target = load_render_texture(64, 32);
  begin_texture_mode(atlas_target);
  graphics::clear_background(Color{0, 0, 0, 0});
  draw_circle_v({16, 16}, 13, Color{235, 90, 70, 255});
  draw_circle_v({48, 16}, 13, Color{90, 210, 130, 255});
  end_texture_mode();
  const TextureType atlas = texture_of(atlas_target);

  struct Customer { Vector3Type at; const char *order; float cell; Color body; };
  const Customer customers[] = {
      {{-2.4f, 0, 0.2f}, "2x Mojito", 0, Color{80, 140, 230, 255}},
      {{0.2f, 0, -0.4f}, "Soup!", 32, Color{240, 170, 90, 255}},
      {{4.6f, 0, 0.4f}, "Me too", 0, Color{170, 130, 230, 255}},
  };
  for (const auto &c : customers) {
    Entity &e = EntityHelper::createEntity();
    auto &label = e.addComponent<WorldLabel>();
    label.text = c.order;
    label.anchor = c.at;
    label.rise = 2.05f;
    label.bubble = true;
    label.icon = atlas;
    label.icon_source = {c.cell, 0, 32, 32};
    label.edge = LabelEdge::Clamp;
    label.font_size = 22.f;
  }
  EntityHelper::merge_entity_arrays();

  world_labels::Floaters floaters;
  floaters.spawn({0.2f, 2.3f, -0.4f}, "+$12");
  floaters.spawn({-2.4f, 2.3f, 0.2f}, "+$8", Color{140, 240, 170, 255}, 0.4f);
  floaters.update(0.2f);
  CHECK(floaters.live.size() == 2);
  CHECK(floaters.live[0].label.anchor.y > 2.3f);

  SystemManager systems;
  auto draw = std::make_unique<world_labels::DrawWorldLabels>();
  draw->camera = scene_cam;
  draw->font = [] { return get_default_font(); };
  draw->viewport = [] { return Vector2Type{800, 500}; };
  auto *draw_ptr = draw.get();
  systems.register_render_system(std::move(draw));

  graphics::begin_frame();
  graphics::clear_background(Color{25, 31, 45, 255});
  Camera3D cam = scene_cam();
  begin_3d(cam);
  draw_grid(14, 1.f);
  for (const auto &c : customers) {
    draw_cube_v({c.at.x, 0.75f, c.at.z}, {0.55f, 1.5f, 0.35f}, c.body);
    draw_sphere({c.at.x, 1.75f, c.at.z}, 0.24f, Color{240, 205, 170, 255});
  }
  end_3d();
  systems.render_all(0.016f);
  CHECK(draw_ptr->drawn_last_frame == 3);
  CHECK(floaters.draw(get_default_font(), cam, 800, 500) == 2);
  graphics::end_frame();

  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (shot) {
    int ink = 0;
    for (size_t i = 0; i + 3 < shot->pixels.size(); i += 4)
      if (shot->pixels[i] > 90 || shot->pixels[i + 1] > 110) ink++;
    printf("  scene ink pixels: %d\n", ink);
    CHECK(ink > 5000);
    if (const char *path = std::getenv("AH_GAPS2_SHOT")) {
      raylib::Image img{const_cast<unsigned char *>(shot->pixels.data()),
                        shot->width, shot->height, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      CHECK(raylib::ExportImage(img, path));
    }
  }
  floaters.update(0.3f);
  CHECK(floaters.live.size() == 1); // the short one expired
  floaters.update(2.f);
  CHECK(floaters.live.empty());

  // Icon-only labels draw; empty ones do not.
  graphics::begin_frame();
  WorldLabel icon_only;
  icon_only.anchor = {0, 1, 0};
  icon_only.icon = atlas;
  icon_only.icon_source = {0, 0, 32, 32};
  icon_only.bubble = true;
  CHECK(draw_world_label(get_default_font(), cam, icon_only, 800, 500));
  CHECK(!draw_world_label(get_default_font(), cam, WorldLabel{}, 800, 500));
  graphics::end_frame();

  unload_render_texture(atlas_target);
  graphics::shutdown();
  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

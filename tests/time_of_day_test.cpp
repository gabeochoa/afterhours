// The clock is arithmetic, so most of this is exact numbers. The rest
// renders one scene at six hours through the real SceneLights shader,
// because a gradient that looks right in a table can still light a scene
// backwards.
//
//   time_of_day_test --shot out.png   also writes the six-hour strip
#include <cmath>
#include <cstdio>
#include <cstring>
#include <format>
#include <string>
#include <vector>

#include <afterhours/ah.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/e2e_testing/time_of_day_commands.h>
#include <afterhours/src/plugins/models.h>
#include <afterhours/src/plugins/time_of_day.h>

using namespace afterhours;
using namespace afterhours::testing;

static int run = 0, passed = 0;
static void check(bool c, const std::string &what) {
  run++;
  if (c) passed++;
  else fprintf(stderr, "  FAIL: %s\n", what.c_str());
}
static bool near(float a, float b, float eps = 1e-4f) {
  return std::abs(a - b) < eps;
}

int main(int argc, char **argv) {
  const char *shot = argc > 2 && std::strcmp(argv[1], "--shot") == 0 ? argv[2] : nullptr;

  TimeOfDay clock;
  clock.day_length_seconds = 240.f; // 10 real seconds an hour
  clock.set_hour(23.5f);
  clock.advance(10.f);
  check(near(clock.hour, 0.5f) && clock.day == 2, "advance wraps past midnight into day 2");
  clock.timescale = 4.f;
  clock.advance(10.f);
  check(near(clock.hour, 4.5f), "timescale multiplies the clock");
  clock.paused = true;
  clock.advance(1000.f);
  check(near(clock.hour, 4.5f), "paused clock holds");
  clock.paused = false;
  clock.set_hour(25.25f);
  check(near(clock.hour, 1.25f), "set_hour wraps");
  clock.set_hour(-1.f);
  check(near(clock.hour, 23.f), "set_hour wraps backwards");

  clock.set_hour(13.f); // middle of 6..20
  check(clock.is_day() && clock.sun_elevation() > 0.99f, "sun peaks mid-day");
  check(clock.sun_direction().y < -0.9f, "mid-day light travels down");
  clock.set_hour(6.f);
  check(near(clock.sun_elevation(), 0.f) && clock.sun_direction().x < -0.99f,
        "sunrise light travels west from the horizon");
  clock.set_hour(20.f);
  check(!clock.is_day() && clock.sun_direction().x > 0.99f, "sunset light travels east");
  clock.set_hour(1.f); // middle of the night
  check(clock.moon_elevation() > 0.99f && clock.moon_direction().y < -0.9f,
        "moon peaks mid-night");
  check(near(vector3_length(clock.sun_direction()), 1.f), "directions are unit");

  // Gradient: exact at a key, halfway between two, and continuous where
  // the last key of the day meets the first of the next.
  clock.set_hour(12.f);
  check(clock.colors().sky_top.r == 70 && clock.colors().sun.g == 245,
        "a keyframe hour returns that keyframe");
  TimeOfDay custom;
  custom.keyframes = {{6.f, {}}, {18.f, {}}};
  custom.keyframes[0].colors.sky_top = Color{0, 0, 0, 255};
  custom.keyframes[1].colors.sky_top = Color{200, 100, 40, 255};
  custom.set_hour(12.f);
  check(custom.colors().sky_top.r == 100 && custom.colors().sky_top.g == 50,
        "midway between keys is the midpoint");
  custom.set_hour(0.f); // halfway from 18:00 back round to 06:00
  check(custom.colors().sky_top.r == 100 && custom.colors().sky_top.g == 50,
        "the wraparound pair blends across midnight");
  custom.keyframes = {custom.keyframes[1]};
  custom.set_hour(3.f);
  check(custom.colors().sky_top.r == 200, "one key is a constant day");

  effects::SceneLights lights;
  lights.point_count = 1;
  lights.points[0].position = {1, 2, 3};
  lights.fog_near = 20.f;
  lights.fog_far = 80.f;
  clock.set_hour(12.f);
  clock.apply_to(lights);
  const Color noon_sun = lights.sun;
  check(noon_sun.r == 255 && lights.point_count == 1 &&
            lights.points[0].position.y == 2.f && lights.fog_far == 80.f,
        "apply_to keeps points and fog range");
  clock.set_hour(1.f);
  clock.apply_to(lights);
  check(lights.sun_direction.y < 0.f && lights.sun.b > lights.sun.r,
        "the moon takes the directional slot at night");
  check(clock.clear_color().b < 80, "clear colour is dark at night");

  // Plugin plus script commands, through a real SystemManager.
  {
    EntityCollection collection;
    EntityHelper::set_default_collection(&collection);
    SystemManager systems;
    PluginContext(systems, collection)
        .use(TimeOfDayPlugin{.hour = 9.f, .paused = true});
    time_of_day_commands::register_time_of_day_commands(systems);
    const auto send = [&](std::string name, std::vector<std::string> args) {
      auto &cmd = collection.createEntity().addComponent<PendingE2ECommand>();
      cmd.name = std::move(name);
      cmd.args = std::move(args);
      collection.merge_entity_arrays();
      systems.tick(EntityHelper::get_entities_for_mod(), 0.f);
      return &cmd;
    };
    check(send("set_time", {"14:30"})->succeeded(), "set_time takes HH:MM");
    check(send("expect_time", {"14.5", "0.01"})->succeeded(), "expect_time matches");
    PendingE2ECommand *wrong = send("expect_time", {"9", "0.1"});
    check(!wrong->is_consumed() && wrong->last_mismatch.find("14.50") != std::string::npos,
          "a wrong expect_time retries with both times named");
    check(send("set_time", {"23:54"})->succeeded(), "set_time late");
    check(send("expect_time", {"0", "0.2"})->succeeded(),
          "expect_time measures the short way around midnight");
    check(send("set_timescale", {"4"})->succeeded(), "set_timescale");
    check(EntityHelper::get_singleton_cmp<TimeOfDay>()->timescale == 4.f,
          "timescale lands on the singleton");
    check(!send("set_time", {"dusk"})->succeeded(), "set_time refuses words");
    check(!send("set_time", {})->succeeded(), "set_time needs its argument");
    EntityHelper::set_default_collection(nullptr);
  }

  raylib::SetTraceLogLevel(raylib::LOG_ERROR);
  graphics::Config cfg;
  cfg.display = graphics::DisplayMode::Headless;
  cfg.width = 960;
  cfg.height = 540;
  if (!graphics::init(cfg)) return 1;

  ModelType tree = load_model(AFTERHOURS_MODEL_FIXTURE);
  const Bounds tb = model_bounds(tree);
  const float ts = tb.size().y > 0.f ? 3.4f / tb.size().y : 1.f;
  MeshType ground = upload_mesh(mesh_plane(20.f, 20.f, 1, 1));
  MeshType box = upload_mesh(mesh_cube(2.4f, 2.4f, 2.4f));
  MaterialType grass = load_material_default();
  grass.maps[raylib::MATERIAL_MAP_DIFFUSE].color = Color{96, 168, 80, 255};
  MaterialType clay = load_material_default();
  clay.maps[raylib::MATERIAL_MAP_DIFFUSE].color = Color{198, 128, 84, 255};

  const std::string lighting = std::format(
      "{}\nvec3 lighting(vec3 a, vec3 p, vec3 n) "
      "{{ return ah_apply_scene_lights(a, p, n); }}\n",
      effects::SCENE_LIGHTS_GLSL);
  ShaderType lit = load_lit_shader(lighting.c_str());
  check(graphics::is_shader_valid(lit), "SceneLights shader compiles");
  effects::Effect effect;
  effect.shader = lit;
  effect.loaded = true;

  const float hours[] = {2.f, 7.f, 12.f, 17.5f, 19.5f, 22.f};
  raylib::RenderTexture2D strip = raylib::LoadRenderTexture(960, 540);
  std::vector<int> ground_green;
  for (int panel = 0; panel < 6; panel++) {
    clock.set_hour(hours[panel]);
    const DayColors c = clock.colors();
    effects::SceneLights scene;
    clock.apply_to(scene);
    scene.camera_pos = {-9, 6, -12};
    scene.apply_to(effect);

    raylib::RenderTexture2D rt = raylib::LoadRenderTexture(320, 270);
    raylib::BeginTextureMode(rt);
    raylib::DrawRectangleGradientV(0, 0, 320, 270, c.sky_top, c.sky_bottom);
    Camera3D cam{{-9, 6, -12}, {0, 1, 0}, {0, 1, 0}, 42.f, camera::PERSPECTIVE};
    raylib::BeginMode3D(cam);
    const bool sun_up = clock.sun_elevation() >= 0.f;
    const Vector3Type toward =
        vector3_negate(sun_up ? clock.sun_direction() : clock.moon_direction());
    draw_sphere(vector3_scale(toward, 26.f), sun_up ? 1.6f : 1.1f,
                sun_up ? Color{255, 220, 140, 255} : Color{220, 228, 245, 255});
    MaterialType g = grass; g.shader = lit;
    MaterialType b = clay; b.shader = lit;
    raylib::DrawMesh(ground, g, model_transform({0, 0, 0}, 0.f, {1, 1, 1}));
    raylib::DrawMesh(box, b, model_transform({1.5f, 1.2f, 0}, 20.f, {1, 1, 1}));
    ModelType lit_tree = tree;
    set_model_shader(lit_tree, lit);
    draw_model(lit_tree, {-3.f, -tb.min.y * ts, -2.f}, 30.f, {ts, ts, ts});
    draw_model(lit_tree, {4.5f, -tb.min.y * ts, -4.f}, 90.f, {ts, ts, ts});
    raylib::EndMode3D();
    const std::string label = std::format(
        "{:02d}:{:02d}", static_cast<int>(hours[panel]),
        static_cast<int>((hours[panel] - static_cast<int>(hours[panel])) * 60));
    raylib::DrawText(label.c_str(), 12, 10, 24, Color{255, 255, 255, 255});
    raylib::EndTextureMode();

    auto frame = capture_render_texture_rgba(rt);
    if (frame) {
      // Ground near the bottom middle, clear of the box and trees.
      const size_t i = (static_cast<size_t>(245) * 320 + 90) * 4;
      ground_green.push_back(frame->pixels[i + 1]);
    }
    raylib::BeginTextureMode(strip);
    raylib::DrawTextureRec(rt.texture, {0, 0, 320, -270},
                           {static_cast<float>(panel % 3 * 320),
                            static_cast<float>(panel / 3 * 270)},
                           Color{255, 255, 255, 255});
    raylib::EndTextureMode();
    raylib::UnloadRenderTexture(rt);
  }
  printf("  ground green by hour:");
  for (int g : ground_green) printf(" %d", g);
  printf("\n");
  check(ground_green.size() == 6 && ground_green[2] > ground_green[0] + 60,
        "noon ground is far brighter than 02:00");
  check(ground_green[2] >= ground_green[1] && ground_green[2] >= ground_green[4],
        "noon is the brightest panel");
  clock.set_hour(19.5f);
  check(clock.colors().sky_bottom.r > clock.colors().sky_bottom.b + 80,
        "sunset sky is warm");

  if (shot) {
    auto frame = capture_render_texture_rgba(strip);
    check(frame.has_value(), "strip captures");
    if (frame) {
      raylib::Image img{const_cast<uint8_t *>(frame->pixels.data()), 960, 540, 1,
                        raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
      check(raylib::ExportImage(img, shot), "shot writes");
    }
  }
  printf("time_of_day: %d/%d checks passed\n", passed, run);
  graphics::shutdown();
  return passed == run ? 0 : 1;
}

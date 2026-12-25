#define FMT_HEADER_ONLY
#include <fmt/format.h>
#include <afterhours/src/drawing_helpers_3d.h>
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/inspector_panel.h>

#include <cstdio>
#include <string>

using namespace afterhours;
static int run = 0, passed = 0;
static void check(bool c, const char *e, int l) {
  run++;
  if (c) passed++; else fprintf(stderr, "  FAIL: %s (line %d)\n", e, l);
}
#define CHECK(e) check((e), #e, __LINE__)

struct Transform : BaseComponent { float x = 0, z = 0; };
struct HasPatience : BaseComponent { float seconds = 12.f; float total = 30.f; };
struct Order : BaseComponent { std::string drink = "Mojito"; bool ready = false; int count = 2; };
struct Secret : BaseComponent { int hidden = 1; };

int main() {
  EntityCollection world;
  Entity &customer = world.createEntity();
  Entity &other = world.createEntity();
  world.merge_entity_arrays();
  customer.addComponent<Transform>().x = -1.5f;
  customer.addComponent<HasPatience>();
  customer.addComponent<Order>();
  customer.addComponent<Secret>();
  other.addComponent<Transform>().x = 2.f;

  inspector::Inspector inspector;
  inspector.enabled = true;
  inspector.registry
      .component<Transform>("Transform",
                            inspector::field("x", &Transform::x),
                            inspector::field("z", &Transform::z))
      .component<HasPatience>(
          "HasPatience", inspector::field("seconds", &HasPatience::seconds),
          inspector::field_computed<HasPatience>("pct", [](const HasPatience &p) {
            return std::to_string(static_cast<int>(100 * p.seconds / p.total)) + "%";
          }))
      .component<Order>("Order", inspector::field("drink", &Order::drink),
                        inspector::field("count", &Order::count),
                        inspector::field("ready", &Order::ready));

  const auto picked = inspector::pick_nearest(
      {{customer.id, {-1.5f, 1, 0}}, {other.id, {2, 1, 0}}},
      {-1.4f, 1.2f, 6}, {0, 0, -1});
  CHECK(picked == customer.id);
  CHECK(!inspector::pick_nearest({{customer.id, {0, 0, 10}}}, {0, 0, 0},
                                  {0, 0, -1})
             .has_value());
  inspector.select(picked);

  const auto tree = inspector.tree(world);
  CHECK(tree.rows.size() == 7);
  CHECK(tree.unregistered_components == 1);
  CHECK(inspector.value_of(world, customer.id, "HasPatience", "pct") == "40%");

  CHECK(!inspector.edit(world, "HasPatience", "seconds", "soon"));
  CHECK(customer.get<HasPatience>().seconds == 12.f);
  CHECK(!inspector.edit(world, "HasPatience", "pct", "99%"));
  CHECK(inspector.edit(world, "Order", "drink", "Soup"));
  CHECK(customer.get<Order>().drink == "Soup");
  CHECK(inspector.undo(world));
  CHECK(customer.get<Order>().drink == "Mojito");
  CHECK(inspector.redo(world));
  CHECK(customer.get<Order>().drink == "Soup");
  inspector.watch(customer.id, "HasPatience", "seconds");
  inspector.watch(customer.id, "HasPatience", "seconds");
  CHECK(inspector.watches.size() == 1);

  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 500;
  if (!graphics::init(config)) return 1;
  inspector::Panel panel;
  const Font font = get_default_font();
  auto scene = [&](const inspector::PanelInput &input) {
    graphics::begin_frame();
    graphics::clear_background(Color{25, 31, 45, 255});
    Camera3D cam{};
    cam.position = {0, 3.2f, 7.5f};
    cam.target = {0, 1, 0};
    cam.up = {0, 1, 0};
    cam.fovy = 45.f;
    cam.projection = camera::PERSPECTIVE;
    begin_3d(cam);
    draw_grid(12, 1.f);
    draw_cube_v({-1.5f, 0.75f, 0}, {0.55f, 1.5f, 0.35f}, Color{80, 140, 230, 255});
    draw_sphere({-1.5f, 1.75f, 0}, 0.24f, Color{240, 205, 170, 255});
    draw_cube_v({1.2f, 0.75f, -0.5f}, {0.55f, 1.5f, 0.35f}, Color{240, 170, 90, 255});
    draw_sphere({1.2f, 1.75f, -0.5f}, 0.24f, Color{240, 205, 170, 255});
    end_3d();
    const bool landed = panel.draw(inspector, world, font, input);
    graphics::end_frame();
    return landed;
  };
  scene({});
  scene({.click = Vector2Type{560, 178}});
  CHECK(panel.editing.has_value());

  CHECK(scene({.typed = "0", .enter = true}));
  CHECK(customer.get<HasPatience>().seconds == 120.f);
  scene({.click = Vector2Type{560, 178}});
  scene({.typed = "9", .escape = true});
  CHECK(customer.get<HasPatience>().seconds == 120.f);
  customer.get<HasPatience>().seconds = 18.f;
  scene({.click = Vector2Type{560, 178}});

  auto shot = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(shot.has_value());
  if (shot) {
    int ink = 0;
    for (size_t i = 0; i + 3 < shot->pixels.size(); i += 4)
      if (shot->pixels[i] > 90 || shot->pixels[i + 2] > 110) ink++;
    CHECK(ink > 5000);
  }
  graphics::shutdown();
  printf("%d/%d checks passed\n", passed, run);
  return passed == run ? 0 : 1;
}

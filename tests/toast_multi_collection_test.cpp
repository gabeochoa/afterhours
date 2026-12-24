// Real headless loop and captured pixels: queued an id used to pass while nothing rendered.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/toast.h>
#include <afterhours/src/plugins/ui.h>

#include <cstdlib>
#include <filesystem>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

namespace {

constexpr Color kToastBg{18, 170, 92, 255};
constexpr Color kClear{16, 20, 34, 255};

struct MailStop : BaseComponent {
  int parcels = 0;
};

struct BuildUI : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    auto panel = div(ctx, mk(entity, 0),
                     ComponentConfig{}
                         .with_size({pixels(680), pixels(420)})
                         .with_absolute_position(60, 50)
                         .with_custom_background(Color{34, 42, 66, 255})
                         .with_roundness(0.08f)
                         .with_padding(Padding::all(pixels(28))));
    div(ctx, mk(panel.ent(), 0),
        ComponentConfig{}
            .with_size({pixels(560), pixels(52)})
            .with_transparent_bg()
            .with_label("Route 12")
            .with_font_size(pixels(40)));
    div(ctx, mk(panel.ent(), 1),
        ComponentConfig{}
            .with_size({pixels(560), pixels(36)})
            .with_transparent_bg()
            .with_label("12 parcels delivered on this loop")
            .with_font_size(pixels(24)));
    button(ctx, mk(panel.ent(), 2),
           ComponentConfig{}
               .with_label("Save route")
               .with_size({pixels(220), pixels(56)}));
  }
};

int count_colour(const RGBACapture &c, Color want, int tol = 6) {
  int n = 0;
  for (size_t i = 0; i + 3 < c.pixels.size(); i += 4)
    if (std::abs((int)c.pixels[i] - want.r) <= tol &&
        std::abs((int)c.pixels[i + 1] - want.g) <= tol &&
        std::abs((int)c.pixels[i + 2] - want.b) <= tol)
      n++;
  return n;
}

// Tight bounds, so failures say where it went.
Rectangle colour_bounds(const RGBACapture &c, Color want, int tol = 6) {
  int x0 = c.width, y0 = c.height, x1 = -1, y1 = -1;
  for (int y = 0; y < c.height; y++)
    for (int x = 0; x < c.width; x++) {
      const size_t i = ((size_t)y * (size_t)c.width + (size_t)x) * 4;
      if (std::abs((int)c.pixels[i] - want.r) > tol ||
          std::abs((int)c.pixels[i + 1] - want.g) > tol ||
          std::abs((int)c.pixels[i + 2] - want.b) > tol)
        continue;
      x0 = std::min(x0, x);
      y0 = std::min(y0, y);
      x1 = std::max(x1, x);
      y1 = std::max(y1, y);
    }
  if (x1 < 0)
    return {0, 0, 0, 0};
  return {(float)x0, (float)y0, (float)(x1 - x0 + 1), (float)(y1 - y0 + 1)};
}

void write_shot(const RGBACapture &c) {
  const char *dir = std::getenv("TOAST_SHOT_DIR");
  if (!dir)
    return;
  std::filesystem::create_directories(dir);
  raylib::Image img{const_cast<uint8_t *>(c.pixels.data()), c.width, c.height,
                    1, raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
  raylib::ExportImage(
      img, (std::filesystem::path(dir) / "toast-collection.png")
               .string()
               .c_str());
  img.data = nullptr;
}

size_t toasts_in(EntityCollection &coll) {
  return EntityQuery(coll, {.force_merge = true})
      .whereHasComponent<toast::Toast>()
      .gen()
      .size();
}

} // namespace

TEST(toast_scheduled_from_a_game_collection_renders_in_the_ui_one) {
  EntityCollection game;
  for (int i = 0; i < 24; i++)
    game.createEntity().addComponent<MailStop>().parcels = i;
  game.merge_entity_arrays();

  // Debug render reads the collector without asking whether one exists.
  input::add_singleton_components(EntityHelper::createEntity(),
                                  ui::default_keymap<DefaultAction>());
  SystemManager systems;
  Entity &ui_root = ui::setup_with_resolution<>(systems, {800, 600},
                                                std::make_unique<BuildUI>());
  toast::enforce_singletons(systems);
  toast::register_update_systems(systems);
  // UI render first, toast layout after: the broken order.
  ui::register_render_systems<DefaultAction>(systems);
  toast::register_layout_systems<DefaultAction>(systems);

  auto &ctx = ui_root.get<DefaultUIContext>();
  EntityID toast_id = -1;
  EntityID duplicate_id = -1;
  {
    EntityHelper::ScopedCollection scope(game);
    toast_id = toast::send_custom(ctx, "Route saved - 12 parcels", kToastBg,
                                  30.f)
                   .ent()
                   .id;
  }
  CHECK(toast_id >= 0);

  auto &ui_coll = UICollectionHolder::get().collection;
  CHECK(toasts_in(ui_coll) == 1);
  CHECK(toasts_in(game) == 0);
  CHECK(toasts_in(EntityHelper::get_default_collection()) == 0);
  if (auto opt = ui_coll.getEntityForID(toast_id); opt.valid())
    CHECK(opt.asE().ah_owner_collection == &ui_coll);
  else
    CHECK(false);
  CHECK(toast::get_root().ah_owner_collection == &ui_coll);

  {
    EntityHelper::ScopedCollection scope(game);
    duplicate_id = toast::send_custom(ctx, "Route saved - 12 parcels",
                                      kToastBg, 30.f)
                       .ent()
                       .id;
  }
  CHECK(duplicate_id == toast_id);
  CHECK(toasts_in(ui_coll) == 1);

  // Three frames: the old bug cleared the queue at the next begin.
  std::optional<RGBACapture> capture;
  for (int frame = 0; frame < 3; frame++) {
    graphics::begin_frame();
    graphics::clear_background(kClear);
    systems.run(1.f / 60.f);
    graphics::end_frame();
    capture = capture_render_texture_rgba(graphics::get_render_texture());
  }
  CHECK(capture.has_value());
  if (!capture)
    return;
  write_shot(*capture);

  const int toast_px = count_colour(*capture, kToastBg);
  const Rectangle bounds = colour_bounds(*capture, kToastBg);
  printf("  toast background: %d px, bounds %.0f,%.0f %.0fx%.0f "
         "(frame %dx%d)\n",
         toast_px, bounds.x, bounds.y, bounds.width, bounds.height,
         capture->width, capture->height);
  CHECK(toast_px > 6000);
  CHECK(bounds.width > 240.f);
  CHECK(bounds.height > 30.f);
  CHECK_APPROX(bounds.x + bounds.width / 2.f, 400.f);
  CHECK(bounds.y > 480.f);

  auto live = ui_coll.getEntityForID(toast_id);
  CHECK(live.valid());
  if (live.valid())
    CHECK(live.asE().get<toast::Toast>().elapsed > 0.f);

  game.delete_all_entities(true);
  CHECK(ui_coll.getEntityForID(toast_id).valid());
  CHECK(toast::get_root().id >= 0);

  // Cleanup bridge is ahead of update: marked one tick, freed the next.
  auto &entities = EntityHelper::get_entities_for_mod();
  systems.tick(entities, 31.f);
  systems.tick(entities, 1.f / 60.f);
  CHECK(!ui_coll.getEntityForID(toast_id).valid());
  CHECK(toasts_in(ui_coll) == 0);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result =
      ui_test::run_registered_tests("toast multi-collection");
  graphics::shutdown();
  return result;
}

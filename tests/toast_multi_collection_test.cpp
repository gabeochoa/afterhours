// toast_multi_collection_test.cpp
// A toast scheduled while the game collection is the scoped default has to
// end up in the UI collection all the same, and the order an app happens to
// register the toast layout in can't be allowed to eat it.
//
// Both halves were broken at once. schedule() used
// EntityHelper::createEntity(), so the toast landed in whatever collection
// was default at the call site; ToastLayoutSystem then queried that same
// default and the render bridge resolved the queued id against the UI
// collection first. Entity ids are global and UICollectionHolder falls back
// to the current default, which papered over the plain two-collection case
// -- but only while the toast's collection stayed default. Scope a game
// collection for the call, the way a game system would, and the toast was
// created in a collection nothing in the UI pass ever looks at again.
// register_layout_systems() also put layout in the render stage, so calling
// it after ui::register_render_systems() queued the toast after the bridge
// had flushed, and BeginUIContextManager cleared the queue next frame.
//
// This drives the real loop (setup_with_resolution + SystemManager::run)
// headless and counts the toast's background colour in the captured frame,
// because "queued an id" is exactly the claim that used to pass while
// nothing reached the screen.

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

// Game-side state. It lives in its own collection, which is the whole point:
// no UI pass iterates it, and nothing UI-owned may leak into it.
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

// Tight bounds of a colour, so a failure says where the toast went instead
// of only that the count was wrong.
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

  // What ui::run() sets up before setup(): the debug render system reads
  // the collector without asking whether one exists.
  input::add_singleton_components(EntityHelper::createEntity(),
                                  ui::default_keymap<DefaultAction>());
  SystemManager systems;
  Entity &ui_root = ui::setup_with_resolution<>(systems, {800, 600},
                                                std::make_unique<BuildUI>());
  toast::enforce_singletons(systems);
  toast::register_update_systems(systems);
  // The order mailboy hit: UI render first, toast layout after it. Layout
  // has to run before the bridge no matter which call came first.
  ui::register_render_systems<DefaultAction>(systems);
  toast::register_layout_systems<DefaultAction>(systems);

  auto &ctx = ui_root.get<DefaultUIContext>();
  EntityID toast_id = -1;
  EntityID duplicate_id = -1;
  {
    // A game system reporting what it just did.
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
  // The root is UI-owned too, or a default-collection wipe takes it out
  // from under a singleton that's still pointing at it.
  CHECK(toast::get_root().ah_owner_collection == &ui_coll);

  // Same message again from inside the game scope: the duplicate check has
  // to find the live toast where it actually lives, not stack a second one.
  {
    EntityHelper::ScopedCollection scope(game);
    duplicate_id = toast::send_custom(ctx, "Route saved - 12 parcels",
                                      kToastBg, 30.f)
                       .ent()
                       .id;
  }
  CHECK(duplicate_id == toast_id);
  CHECK(toasts_in(ui_coll) == 1);

  // Three real frames. One would do for the pixels, but the old ordering
  // bug cleared the queue at the *next* begin, so stay long enough that a
  // one-frame-late toast would have shown up if that's all it was.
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
  // 283x40 at this resolution, less the rounded corners and the label.
  CHECK(toast_px > 6000);
  CHECK(bounds.width > 240.f);
  CHECK(bounds.height > 30.f);
  // Bottom centre, where toast::position says it goes.
  CHECK_APPROX(bounds.x + bounds.width / 2.f, 400.f);
  CHECK(bounds.y > 480.f);

  // Expiry runs over the UI collection as well. The update system sits in
  // the default manager, whose own iteration never sees a UI entity, so a
  // System<Toast> pass would leave this toast young forever.
  auto live = ui_coll.getEntityForID(toast_id);
  CHECK(live.valid());
  if (live.valid())
    CHECK(live.asE().get<toast::Toast>().elapsed > 0.f);

  // Wiping the game side is what a screen change does. The toast and its
  // root have to survive that.
  game.delete_all_entities(true);
  CHECK(ui_coll.getEntityForID(toast_id).valid());
  CHECK(toast::get_root().id >= 0);

  // Run it out. The post-update bridge does the UI collection's cleanup, and
  // it's registered ahead of the toast update here, so the toast gets marked
  // on one tick and freed on the next.
  auto &entities = EntityHelper::get_entities_for_mod();
  // Motion time has a hitch ceiling and expiry plays an exit, so step
  // real frames rather than teleporting 31 seconds.
  for (int i = 0; i < 400 && ui_coll.getEntityForID(toast_id).valid(); ++i)
    systems.tick(entities, 0.1f);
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

// The one application file, and only setup.h to get there.
//
// Screens include imm.h; this TU is the expensive one on purpose. It has to
// instantiate what templates would otherwise hide: init, the layout and
// post-layout bridges, hit targeting, and both renderers, on a backend with
// no window, and the widget it builds has to come out laid out and drawn.

#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY

#include <afterhours/src/plugins/ui/setup.h>

#include <cmath>
#include <cstdio>
#include <memory>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *expr, int line) {
  checks++;
  if (!cond) {
    failures++;
    std::fprintf(stderr, "  FAIL: %s  (line %d)\n", expr, line);
  }
}
#define CHECK(expr) check((expr), #expr, __LINE__)

namespace {
EntityID button_id = -1;
int build_calls = 0;

struct Screen : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    build_calls++;
    auto [left, right] = hsplit(ctx, mk(entity), {pixels(200), expand(1.f)});
    button_id = button(ctx, mk(left.ent(), 0), "Click Me").id();
    label(ctx, mk(right.ent(), 0), "Panel");
  }
};
} // namespace

int main() {
  // What ui::run() wires before setup: an input collector with the
  // conventional chords. The debug renderer reads it every frame.
  input::add_singleton_components(EntityHelper::createEntity(),
                                  ui::default_keymap<DefaultAction>());
  SystemManager systems;
  input::register_update_systems(systems);
  ui::setup_with_resolution<>(systems, {800, 600},
                              std::make_unique<Screen>());
  ui::register_render_systems<DefaultAction>(systems);

  // The batched bridge is instantiated too, in its own manager: an app picks
  // one renderer, and the header owes both.
  SystemManager batched;
  ui::register_batched_render_systems<DefaultAction>(batched);
  ui::register_layout_systems<DefaultAction>(batched);
  ui::register_post_layout_systems<DefaultAction>(batched);

  CHECK(EntityHelper::has_singleton<
        window_manager::ProvidesCurrentResolution>());

  clear_draw_calls();
  systems.run(1.f / 60.f);

  CHECK(build_calls == 1);
  CHECK(button_id != -1);
  if (button_id != -1) {
    const RectangleType rect =
        UICollectionHolder::getEntityForIDEnforce(button_id)
            .get<UIComponent>()
            .rect();
    CHECK(rect.width > 0.f && rect.height > 0.f);
  }
  // Layout ran and then a renderer did, which is the whole claim setup.h
  // makes over imm.h.
  CHECK(!draw_calls().empty());

  // Theme file I/O is in the application header, not on every screen.
  theme_io::HotReloadTheme theme("afterhours-setup-entry-test.theme");
  (void)theme;

  std::printf("setup_entry_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}

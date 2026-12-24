// setup.h alone must init, lay out and draw with both renderers.

#define AFTER_HOURS_USE_NONE 1
#define FMT_HEADER_ONLY

#include <afterhours/src/plugins/ui/setup.h>

#include <cstdio>
#include <memory>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

static int checks = 0, failures = 0;
#define CHECK(e) do { ++checks; if (!(e)) { ++failures; \
  std::fprintf(stderr, "  FAIL: %s  (line %d)\n", #e, __LINE__); } } while (0)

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
  // What ui::run() wires: input collector, read by debug renderer.
  input::add_singleton_components(EntityHelper::createEntity(),
                                  ui::default_keymap<DefaultAction>());
  SystemManager systems;
  input::register_update_systems(systems);
  ui::setup_with_resolution<>(systems, {800, 600},
                              std::make_unique<Screen>());
  ui::register_render_systems<DefaultAction>(systems);

  // Batched bridge too: the header owes both renderers.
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
  CHECK(!draw_calls().empty());

  theme_io::HotReloadTheme theme("afterhours-setup-entry-test.theme");
  (void)theme;

  std::printf("setup_entry_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures == 0 ? 0 : 1;
}

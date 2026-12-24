#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/toast.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
bool same(Color a, Color b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}
struct CtxSingleton {
  explicit CtxSingleton(ImmTestHarness &h) {
    EntityHelper::registerSingleton<UIContext<ui_test::TestInputAction>>(
        h.context_entity());
  }
  ~CtxSingleton() {
    EntityHelper::get_default_collection().singletonMap.erase(
        components::get_type_id<UIContext<ui_test::TestInputAction>>());
  }
};
} // namespace

TEST(a_toast_is_styled_when_it_is_sent) {
  ImmTestHarness h;
  const Color fill{24, 28, 40, 255};
  auto notice = toast::send_warning(
      h.context(), "Disk almost full", 30.f,
      {.background = fill,
       .border = Color{240, 180, 60, 255},
       .font_size = pixels(19.f),
       .width = pixels(460.f),
       .corner_radius = 16.f,
       .icon = std::string(""),
       .render_layer = 7,
       .debug_name = "disk_toast"});
  CHECK(same(notice.ent().get<HasColor>().color(), fill));
  CHECK(notice.ent().get<HasLabel>().label == "Disk almost full");
  CHECK(notice.ent().has<HasBorder>());
  CHECK_APPROX(notice.cmp().font_size.value, 19.f);
  CHECK_APPROX(notice.cmp().desired[Axis::X].value, 460.f);
  CHECK(notice.ent().get<HasRoundedCorners>().radius_px.has_value());
  CHECK_APPROX(*notice.ent().get<HasRoundedCorners>().radius_px, 16.f);
  CHECK(notice.ent().get<toast::Toast>().render_layer == 7);
  CHECK(notice.ent().get<UIComponentDebug>().name() == "disk_toast");
  // A new fill without a new ink gets contrasted again, not left with the
  // ink the warning colour needed.
  const auto ink = notice.ent().get<HasLabel>().explicit_text_color;
  CHECK(ink.has_value() && colors::contrast_ratio(*ink, fill) >= 4.5f);
}

TEST(unset_style_is_exactly_the_old_toast) {
  ImmTestHarness h;
  auto notice = toast::send_warning(h.context(), "Careful", 30.f);
  CHECK(notice.ent().get<HasLabel>().label == "[!] Careful");
  CHECK(same(notice.ent().get<HasColor>().color(), h.context().theme.warning));
  CHECK(notice.ent().get<toast::Toast>().render_layer == 100);
  CHECK(!notice.ent().has<HasBorder>());
}

TEST(sending_the_same_toast_again_restyles_it) {
  ImmTestHarness h;
  auto first = toast::send_info(h.context(), "Synced", 30.f);
  EntityHelper::merge_entity_arrays();
  first.ent().get<toast::Toast>().elapsed = 2.f;
  const Color fill{18, 90, 62, 255};
  auto again = toast::send_info(h.context(), "Synced", 30.f,
                                {.background = fill, .width = pixels(420.f)});
  CHECK(again.id() == first.id());
  CHECK_APPROX(again.ent().get<toast::Toast>().elapsed, 0.f);
  CHECK(same(again.ent().get<HasColor>().color(), fill));
  CHECK_APPROX(again.cmp().desired[Axis::X].value, 420.f);
}

TEST(styled_width_survives_layout_and_wrapping) {
  ImmTestHarness h;
  CtxSingleton guard(h);
  auto wide = toast::send_info(h.context(), "A longer notice that would "
                                            "wrap in the default toast",
                               30.f, {.width = pixels(560.f)});
  EntityHelper::merge_entity_arrays();
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(0.f);
  CHECK_APPROX(wide.cmp().computed[Axis::X], 560.f);
  CHECK(wide.cmp().rect().width > toast::resolve_size(toast::WIDTH, 800, 600));
}

TEST(render_styled_toasts_to_png) {
  ImmTestHarness h;
  CtxSingleton guard(h);
  h.begin_frame();
  div(h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
          .with_custom_background(Color{16, 19, 26, 255})
          .with_debug_name("shot_root"));
  div(h.context(), mk(h.root(), 1),
      ComponentConfig{}
          .with_label("Toasts, styled at send")
          .with_size(ComponentSize{pixels(460.f), pixels(32.f)})
          .with_absolute_position(40, 36)
          .with_custom_text_color(Color{238, 242, 250, 255})
          .with_font_size(pixels(26.f)));
  // Toasts live in the default collection and outlive a harness.
  for (Entity &e : EntityQuery().whereHasComponent<toast::Toast>().gen())
    e.cleanup = true;
  EntityHelper::merge_entity_arrays();
  toast::position = toast::Position::BottomCenter;
  toast::send_success(h.context(), "Saved", 30.f);
  toast::send_warning(h.context(), "Disk almost full", 30.f,
                      {.background = Color{24, 28, 40, 255},
                       .border = Color{240, 180, 60, 255},
                       .font_size = pixels(19.f),
                       .width = pixels(460.f),
                       .corner_radius = 16.f,
                       .icon = std::string("")});
  toast::send(h.context(), "Deploy finished in 4m 12s", toast::Level::Custom,
              30.f,
              {.background = Color{52, 110, 240, 255},
               .width = pixels(520.f),
               .corner_radius = 24.f,
               .icon = std::string("OK")});
  EntityHelper::merge_entity_arrays();
  h.layout_only();
  toast::ToastLayoutSystem<ui_test::TestInputAction> layout;
  layout.once(0.f);

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{16, 19, 26, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto png = capture_render_texture_png(graphics::get_render_texture());
  CHECK(png.has_value());
  if (!png)
    return;
  std::filesystem::create_directories("/tmp/ah-wm-ui-shots");
  const std::filesystem::path out = "/tmp/ah-wm-ui-shots/wm-toast-style.png";
  std::ofstream file(out, std::ios::binary);
  file.write(reinterpret_cast<const char *>(png->bytes.data()),
             static_cast<std::streamsize>(png->bytes.size()));
  file.close();
  CHECK(std::filesystem::file_size(out) > 1000);
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config))
    return 1;
  const int result = ui_test::run_registered_tests("toast style");
  graphics::shutdown();
  return result;
}

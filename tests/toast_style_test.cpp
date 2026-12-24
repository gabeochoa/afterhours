#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/toast.h>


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
  toast::position = toast::Position::BottomCenter;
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

TEST(styled_toast_pixels_carry_the_fill) {
  ImmTestHarness h;
  CtxSingleton guard(h);
  h.begin_frame();
  for (Entity &e : EntityQuery().whereHasComponent<toast::Toast>().gen())
    e.cleanup = true;
  EntityHelper::merge_entity_arrays();
  auto notice = toast::send(h.context(), "Deploy finished", toast::Level::Custom,
                            30.f, {.background = Color{52, 110, 240, 255},
                                   .width = pixels(520.f)});
  EntityHelper::merge_entity_arrays();
  h.layout_only();
  toast::ToastLayoutSystem<ui_test::TestInputAction>{}.once(0.f);
  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{0, 0, 0, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture) return;
  int blue = 0;
  for (size_t i = 0; i + 2 < capture->pixels.size(); i += 4)
    blue += capture->pixels[i + 2] > 200 && capture->pixels[i] < 100;
  CHECK(blue > 5000);
  CHECK_APPROX(notice.cmp().rect().width, 520.f);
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

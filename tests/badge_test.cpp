#include "ui_test_harness.h"

#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/badge.h>

#include <filesystem>
#include <fstream>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
ElementResult host(ImmTestHarness &h, int id, const char *name,
                   float w = 120.f, float ht = 44.f) {
  return div(h.context(), mk(h.root(), id),
             ComponentConfig{}
                 .with_size(ComponentSize{pixels(w), pixels(ht)})
                 .with_custom_background(Color{40, 48, 64, 255})
                 .with_debug_name(name));
}
} // namespace

TEST(badge_text_caps_without_lying_below_the_cap) {
  CHECK(badge_text(0) == "0");
  CHECK(badge_text(3) == "3");
  CHECK(badge_text(99) == "99");
  CHECK(badge_text(100) == "99+");
  CHECK(badge_text(140, 9) == "9+");
  CHECK(badge_text(9, 9) == "9");
  CHECK(badge_text(-4) == "0");
  // A cap of zero would say "0+" for one notification.
  CHECK(badge_text(1, 0) == "1");
  CHECK(badge_text(2, 0) == "1+");
}

TEST(badge_straddles_the_trailing_top_corner_above_its_parent) {
  ImmTestHarness h;
  h.begin_frame();
  auto card = host(h, 0, "card");
  auto b = badge(h.context(), mk(card.ent()), 3,
                 ComponentConfig{}.with_debug_name("b3"));
  h.layout_only();

  CHECK(static_cast<bool>(b));
  const auto host_rect = card.cmp().rect();
  const auto rect = b.cmp().rect();
  CHECK_APPROX(rect.x + rect.width, host_rect.x + host_rect.width + 6.f);
  CHECK_APPROX(rect.y, host_rect.y - 6.f);
  CHECK_APPROX(rect.height, 18.f);
  CHECK(rect.width >= 18.f);
  CHECK(b.cmp().render_layer == card.cmp().render_layer + 1);
  CHECK(b.ent().has<IgnorePointerEvents>());
  CHECK(b.cmp().skip_when_tabbing);
  CHECK(b.ent().get<HasLabel>().label == "3");
}

TEST(badge_corners_and_overlap_are_the_callers) {
  ImmTestHarness h;
  h.begin_frame();
  auto card = host(h, 0, "card");
  auto bottom = badge(h.context(), mk(card.ent(), 1), 7,
                      ComponentConfig{}.with_debug_name("bottom"),
                      {.corner = AbsoluteAnchor::LeadingBottom});
  auto tucked = badge(h.context(), mk(card.ent(), 2), 7,
                      ComponentConfig{}.with_debug_name("tucked"),
                      {.overlap = -4.f});
  h.layout_only();

  const auto host_rect = card.cmp().rect();
  CHECK_APPROX(bottom.cmp().rect().x, host_rect.x - 6.f);
  CHECK_APPROX(bottom.cmp().rect().y + bottom.cmp().rect().height,
               host_rect.y + host_rect.height + 6.f);
  CHECK_APPROX(tucked.cmp().rect().x + tucked.cmp().rect().width,
               host_rect.x + host_rect.width - 4.f);
  CHECK_APPROX(tucked.cmp().rect().y, host_rect.y + 4.f);
}

TEST(badge_widens_with_the_count_and_says_the_real_number) {
  ImmTestHarness h;
  h.begin_frame();
  auto a = host(h, 0, "a");
  auto small = badge(h.context(), mk(a.ent()), 3);
  auto b = host(h, 1, "b");
  auto capped = badge(h.context(), mk(b.ent()), 140);
  h.layout_only();

  CHECK(capped.cmp().rect().width > small.cmp().rect().width);
  CHECK(capped.ent().get<HasLabel>().label == "99+");
  CHECK(capped.ent().has<HasAccessibility>());
  if (capped.ent().has<HasAccessibility>()) {
    CHECK(capped.ent().get<HasAccessibility>().name == "140 notifications");
    CHECK(capped.ent().get<HasAccessibility>().role == AccessibleRole::Text);
  }
}

TEST(zero_hides_in_place_and_the_badge_keeps_its_identity) {
  ImmTestHarness h;
  // One call site, as an app has: mk() identity is parent + source location.
  auto frame = [&](int count, BadgeOptions options = {}) {
    h.begin_frame();
    auto card = host(h, 0, "card");
    return badge(h.context(), mk(card.ent()), count, {}, options);
  };
  auto quiet = frame(0);
  const EntityID id = quiet.id();
  CHECK(!static_cast<bool>(quiet));
  CHECK(quiet.ent().has<ShouldHide>());

  auto loud = frame(5);
  CHECK(loud.id() == id);
  CHECK(static_cast<bool>(loud));
  CHECK(!loud.ent().has<ShouldHide>());
  CHECK(loud.ent().get<HasLabel>().label == "5");

  auto shown_zero = frame(0, {.show_zero = true});
  CHECK(shown_zero.id() == id);
  CHECK(static_cast<bool>(shown_zero));
  CHECK(!shown_zero.ent().has<ShouldHide>());
  // Under zero is a caller bug, not a count: hidden even with show_zero.
  auto negative = frame(-2, {.show_zero = true});
  CHECK(!static_cast<bool>(negative));
  CHECK(negative.ent().has<ShouldHide>());
}

TEST(dot_and_unanchored_badges) {
  ImmTestHarness h;
  h.begin_frame();
  auto card = host(h, 0, "card");
  auto dot = badge(h.context(), mk(card.ent()), 1, {}, {.dot = true});

  auto row = div(h.context(), mk(h.root(), 1),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(240.f), pixels(32.f)})
                     .with_flex_direction(FlexDirection::Row)
                     .with_align_items(AlignItems::Center)
                     .with_gap(pixels(8.f))
                     .with_debug_name("row"));
  div(h.context(), mk(row.ent(), 0),
      ComponentConfig{}
          .with_label("Inbox")
          .with_size(ComponentSize{pixels(80.f), pixels(20.f)})
          .with_debug_name("row_label"));
  auto inline_badge = badge(h.context(), mk(row.ent(), 1), 12, {},
                            {.anchored = false});
  h.layout_only();

  CHECK_APPROX(dot.cmp().rect().width, 10.f);
  CHECK_APPROX(dot.cmp().rect().height, 10.f);
  CHECK(!dot.ent().has<HasLabel>() ||
        dot.ent().get<HasLabel>().label.empty());
  // In flow: after the label, inside the row, not hanging off a corner.
  CHECK(inline_badge.cmp().rect().x >= row.cmp().rect().x + 80.f);
  CHECK(inline_badge.cmp().rect().x + inline_badge.cmp().rect().width <=
        row.cmp().rect().x + row.cmp().rect().width);
  CHECK(!inline_badge.cmp().absolute);
}

TEST(caller_styling_wins) {
  ImmTestHarness h;
  h.begin_frame();
  auto card = host(h, 0, "card");
  const Color mine{20, 160, 120, 255};
  auto b = badge(h.context(), mk(card.ent()), 4,
                 ComponentConfig{}
                     .with_custom_background(mine)
                     .with_accessible_name("4 unread messages")
                     .with_debug_name("mine"));
  h.layout_only();
  CHECK(b.ent().has<HasColor>());
  if (b.ent().has<HasColor>()) {
    const Color got = b.ent().get<HasColor>().color();
    CHECK(got.r == mine.r && got.g == mine.g && got.b == mine.b);
  }
  CHECK(b.ent().has<HasAccessibility>());
  if (b.ent().has<HasAccessibility>())
    CHECK(b.ent().get<HasAccessibility>().name == "4 unread messages");
}

TEST(render_badges_to_png) {
  ImmTestHarness h;
  h.begin_frame();
  auto screen = div(
      h.context(), mk(h.root(), 0),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(800.f), pixels(600.f)})
          .with_custom_background(Color{16, 19, 26, 255})
          .with_flex_direction(FlexDirection::Column)
          .with_padding(Padding::all(pixels(40.f)))
          .with_gap(pixels(30.f))
          .with_debug_name("shot_root"));
  div(h.context(), mk(screen.ent(), 90),
      ComponentConfig{}
          .with_label("Notification badges")
          .with_size(ComponentSize{pixels(400.f), pixels(32.f)})
          .with_custom_text_color(Color{238, 242, 250, 255})
          .with_font_size(pixels(26.f))
          .with_debug_name("shot_title"));

  auto bar = div(h.context(), mk(screen.ent(), 1),
                 ComponentConfig{}
                     .with_size(ComponentSize{pixels(700.f), pixels(84.f)})
                     .with_custom_background(Color{28, 33, 45, 255})
                     .with_rounded_corners(std::bitset<4>(0b1111))
                     .with_corner_radius(14.f)
                     .with_flex_direction(FlexDirection::Row)
                     .with_align_items(AlignItems::Center)
                     .with_padding(Padding::horizontal(pixels(24.f)))
                     .with_gap(pixels(28.f))
                     .with_debug_name("shot_bar"));
  struct Item {
    const char *label;
    int count;
    BadgeOptions options;
  };
  const Item items[] = {
      {"Inbox", 3, {}},
      {"Alerts", 140, {}},
      {"Deploys", 1, {.dot = true}},
      {"Quiet", 0, {}},
      {"Queue", 9, {.max_count = 9}},
  };
  for (int i = 0; i < 5; i++) {
    auto item = button(
        h.context(), mk(bar.ent(), i),
        ComponentConfig{}
            .with_label(items[i].label)
            .with_size(ComponentSize{pixels(108.f), pixels(44.f)})
            .with_custom_background(Color{44, 52, 72, 255})
            .with_custom_text_color(Color{230, 236, 248, 255})
            .with_rounded_corners(std::bitset<4>(0b1111))
            .with_corner_radius(10.f)
            .with_font_size(pixels(16.f))
            .with_debug_name(fmt::format("shot_item_{}", i)));
    badge(h.context(), mk(item.ent()), items[i].count, {}, items[i].options);
  }

  // The same primitive in flow, at the end of a list row.
  const char *rows[] = {"Design review", "Release notes", "On-call handoff"};
  const int counts[] = {12, 2, 0};
  for (int i = 0; i < 3; i++) {
    auto row = div(h.context(), mk(screen.ent(), 10 + i),
                   ComponentConfig{}
                       .with_size(ComponentSize{pixels(700.f), pixels(56.f)})
                       .with_custom_background(Color{24, 28, 39, 255})
                       .with_rounded_corners(std::bitset<4>(0b1111))
                       .with_corner_radius(10.f)
                       .with_flex_direction(FlexDirection::Row)
                       .with_align_items(AlignItems::Center)
                       .with_padding(Padding::horizontal(pixels(20.f)))
                       .with_debug_name(fmt::format("shot_row_{}", i)));
    div(h.context(), mk(row.ent(), 0),
        ComponentConfig{}
            .with_label(rows[i])
            .with_size(ComponentSize{pixels(600.f), pixels(24.f)})
            .with_custom_text_color(Color{220, 226, 240, 255})
            .with_font_size(pixels(17.f)));
    badge(h.context(), mk(row.ent(), 1), counts[i], {},
          {.anchored = false});
  }
  h.layout_only();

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
  const std::filesystem::path out = "/tmp/ah-wm-ui-shots/wm-badge.png";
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
  const int result = ui_test::run_registered_tests("badge");
  graphics::shutdown();
  return result;
}

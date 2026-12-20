// design_defaults_test.cpp
// The library-level findings from docs/DESIGN_REVIEW.md, written as executable
// claims instead of prose. Each TEST asserts the behaviour the review says the
// library SHOULD have, so the ones that are still broken fail here and go green
// when the corresponding fix lands.
//
// These are deliberately about defaults and scales, not about any one screen.
// A screenshot can only show that a screen looks wrong; these say why, at the
// one place every screen inherits it from.
//
// The harness measure stub is width = chars * font_size * 0.5, height =
// font_size, so position_text_ex's returned rect.height IS the font size it
// resolved to. That is what makes the auto-fit findings observable without a
// font or a GPU.

#include "ui_test_harness.h"

#include <afterhours/src/plugins/ui/styling_defaults.h>
#include <cstdio>
#include <format>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {
struct SpacingDefaultsScope {
  ScalingMode previous_mode = UIStylingDefaults::get().scaling_mode;
  window_manager::ProvidesCurrentResolution &resolution =
      *EntityHelper::get_singleton_cmp<window_manager::ProvidesCurrentResolution>();
  window_manager::Resolution previous_resolution = resolution.current_resolution;

  SpacingDefaultsScope(ScalingMode mode, window_manager::Resolution next) {
    UIStylingDefaults::get().scaling_mode = mode;
    resolution.current_resolution = next;
  }
  ~SpacingDefaultsScope() {
    UIStylingDefaults::get().scaling_mode = previous_mode;
    resolution.current_resolution = previous_resolution;
  }
};

// Resolved font size for `text` auto-fitted into `box`. Auto-fit is the path
// taken whenever font_size is not explicitly set, which is 82 of 101 screens.
float autofit_size(ImmTestHarness &h, const std::string &text, float w,
                   float h_px) {
  return position_text_ex(*h.render_font(), text,
                          RectangleType{0.f, 0.f, w, h_px}, TextAlignment::Left,
                          Vector2Type{0.f, 0.f})
      .rect.height;
}
} // namespace

// ---------------------------------------------------------------------------
// L1. Text auto-fits its box, so font size is a function of string length
// ---------------------------------------------------------------------------

// The finding, reduced to two labels. Same box, same role, different length:
// a type scale says these render at one size. This is what made empire_tycoon
// show three sizes in one card and powerwash_settings alternate between
// shouting and whispering down a single column.
//
// Goes through div() rather than position_text_ex, because the fix is the
// ComponentConfig default; the raw call auto-fits whatever the default is.
TEST(siblings_of_different_label_length_get_the_same_size) {
  ImmTestHarness h;
  auto row = [&](int i, const char *label) {
    return div(h.context(), mk(h.root(), i),
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(200), pixels(40)})
                   .with_label(label)
                   .with_debug_name(label));
  };
  row(0, "Vsync");
  row(1, "Reduced Collision Damage");
  h.render();

  const auto calls = h.drawn("text");
  CHECK(calls.size() == 2);
  if (calls.size() == 2)
    CHECK_APPROX(calls[0].rect.height, calls[1].rect.height);
}

// And auto-fit stays available for the size-constrained cases it suits.
TEST(with_autofit_still_sizes_text_to_its_box) {
  ImmTestHarness h;
  const float shortish = autofit_size(h, "Vsync", 200.f, 40.f);
  const float longish = autofit_size(h, "Reduced Collision Damage", 200.f, 40.f);
  CHECK(shortish > longish);
}

// Auto-fit's floor is MIN_FONT_SIZE = 10.0f, but the library separately
// declares MIN_ACCESSIBLE_SIZE_720P = 16.0f as its own accessibility minimum.
// Nothing enforces the second, so the first silently wins and text lands at
// 10px. Two constants, one of which is a lie.
TEST(autofit_floor_respects_the_declared_accessibility_minimum) {
  CHECK(MIN_FONT_SIZE >= TypographyScale::MIN_ACCESSIBLE_SIZE_720P);
}

// The floor as actually reachable: a long label in a small box bottoms out.
// Whatever the clamp is, it must not produce text below the accessible size.
TEST(a_label_too_long_for_its_box_clamps_no_lower_than_accessible) {
  ImmTestHarness h;
  const float size = autofit_size(h, "Reduced Collision Damage", 60.f, 20.f);
  CHECK(size >= TypographyScale::MIN_ACCESSIBLE_SIZE_720P);
}

// ---------------------------------------------------------------------------
// L2. Two spacing scales exist and they disagree
// ---------------------------------------------------------------------------

// DefaultSpacing is an 8pt grid; the Spacing enum is screen-percentage. 23
// screens use both, so elements land 1.6px apart forever. Resolved at the same
// screen height they must agree, or neither is a scale.
TEST(the_two_spacing_scales_agree) {
  ImmTestHarness h;
  SpacingDefaultsScope settings(ScalingMode::Proportional, {1280, 720});
  const float screen_h = 720.f;
  struct Pair {
    const char *name;
    Spacing enum_value;
    Size default_value;
  };
  const Pair pairs[] = {
      {"xs/tiny", Spacing::xs, DefaultSpacing::tiny()},
      {"sm/small", Spacing::sm, DefaultSpacing::small()},
      {"md/medium", Spacing::md, DefaultSpacing::medium()},
      {"lg/large", Spacing::lg, DefaultSpacing::large()},
      {"xl/xlarge", Spacing::xl, DefaultSpacing::xlarge()},
  };
  for (const auto &p : pairs) {
    const float from_enum =
        resolve_to_pixels(spacing_to_size(p.enum_value), screen_h);
    const float from_defaults = resolve_to_pixels(p.default_value, screen_h);
    // Sub-pixel, not CHECK_APPROX: its 1.5px tolerance is wider than the
    // 1.6px misalignment this finding is about, so the xs pair (7.2 vs 8)
    // would pass while being exactly the bug.
    const bool agrees = std::fabs(from_enum - from_defaults) < 0.01f;
    if (!agrees)
      std::fputs(std::format("  {} disagrees: Spacing={} DefaultSpacing={}\n",
                             p.name, from_enum, from_defaults)
                     .c_str(),
                 stdout);
    CHECK(agrees);
  }
}

// screen_pct lands on fractional pixels at 720p, which is where the soft
// off-by-one edges come from. Spacing must resolve to whole pixels.
TEST(spacing_resolves_to_whole_pixels) {
  ImmTestHarness h;
  SpacingDefaultsScope settings(ScalingMode::Proportional, {1280, 720});
  const float screen_h = 720.f;
  for (Spacing s : {Spacing::xs, Spacing::sm, Spacing::md, Spacing::lg,
                    Spacing::xl}) {
    const float px = resolve_to_pixels(spacing_to_size(s), screen_h);
    const bool whole = std::fabs(px - std::round(px)) < 0.01f;
    if (!whole)
      std::fputs(std::format("  Spacing::{} resolves to {} px\n",
                             static_cast<int>(s), px)
                     .c_str(),
                 stdout);
    CHECK(whole);
  }
}

// ---------------------------------------------------------------------------
// L3. The semantic palette has `error` but no `success` or `warning`
// ---------------------------------------------------------------------------

// Without these, ToastShowcase maps warning to accent and success to
// secondary, which renders a purple "Success" beside a crimson "Warning" on
// the one screen whose entire subject is semantic colour.
TEST(the_theme_has_success_and_warning) {
  Theme t;
  CHECK(t.is_valid(Theme::Usage::Success));
  CHECK(t.is_valid(Theme::Usage::Warning));
}

// A status colour that equals another status colour carries no status. Green,
// amber and red must be three distinguishable things.
TEST(the_status_colours_are_distinct) {
  Theme t;
  auto same = [](const Color &a, const Color &b) {
    return a.r == b.r && a.g == b.g && a.b == b.b;
  };
  CHECK(!same(t.color_ref(Theme::Usage::Success),
              t.color_ref(Theme::Usage::Error)));
  CHECK(!same(t.color_ref(Theme::Usage::Warning),
              t.color_ref(Theme::Usage::Error)));
  CHECK(!same(t.color_ref(Theme::Usage::Success),
              t.color_ref(Theme::Usage::Warning)));
}

TEST(last_corner_unit_setter_controls_the_rendered_radius) {
  ImmTestHarness h;
  auto circle = button(h.context(), mk(h.root(), 0), ComponentConfig{}
      .with_size({pixels(44), pixels(44)}).with_corner_radius(0).with_roundness(1));
  auto fixed = button(h.context(), mk(h.root(), 1), ComponentConfig{}
      .with_size({pixels(44), pixels(44)}).with_roundness(1).with_corner_radius(4));
  h.layout_only();
  const auto radius = [](auto &item) {
    const auto &corners = item.ent().template get<HasRoundedCorners>();
    auto rect = item.cmp().rect();
    return resolve_roundness(corners.radius_px, corners.roundness, rect) *
        std::min(rect.width, rect.height) * .5f;
  };
  CHECK_APPROX(radius(circle), 22.f);
  CHECK_APPROX(radius(fixed), 4.f);
}

TEST(spacing_uses_baseline_before_window_dimensions_are_available) {
  ImmTestHarness h;
  SpacingDefaultsScope settings(ScalingMode::Proportional, {0, 0});
  CHECK(DefaultSpacing::medium().dim == Dim::ScreenPercent);
  CHECK(DefaultSpacing::medium().screen_reference == ScreenReference::Height);
  CHECK(std::abs(resolve_to_pixels(DefaultSpacing::medium(), 1280.f, 720.f) - 24.f) < .01f);
}

TEST(spacing_uses_screen_height_equally_for_both_layout_axes) {
  for (const auto mode : {ScalingMode::Proportional, ScalingMode::Adaptive}) {
    for (const auto resolution : {window_manager::Resolution{1280, 720},
                                  window_manager::Resolution{2560, 720},
                                  window_manager::Resolution{1920, 1080},
                                  window_manager::Resolution{800, 600}}) {
      for (const float zoom : {1.f, 1.4f, 2.f}) {
        for (const auto direction : {FlexDirection::Row, FlexDirection::Column}) {
          ImmTestHarness h;
          SpacingDefaultsScope settings(mode, resolution);
          h.context().theme.ui_scale = zoom;
          h.context().scaling_mode = mode;
          const float expected = 24.f * (mode == ScalingMode::Adaptive
              ? zoom : static_cast<float>(resolution.height) / 720.f);
          auto box = div(h.context(), mk(h.root(), 0), ComponentConfig{}
              .with_size({pixels(200), pixels(160)})
              .with_flex_direction(direction).with_no_wrap()
              .with_padding(Spacing::md).with_gap(DefaultSpacing::medium()));
          auto first = div(h.context(), mk(box.ent(), 0), ComponentConfig{}
              .with_size({pixels(20), pixels(20)}));
          auto second = div(h.context(), mk(box.ent(), 1), ComponentConfig{}
              .with_size({pixels(20), pixels(20)}));
          auto margin = div(h.context(), mk(h.root(), 1), ComponentConfig{}
              .with_size({pixels(20), pixels(20)}).with_absolute_position(0, 0)
              .with_margin(Spacing::md));
          h.coll.merge_entity_arrays();
          std::vector<Entity *> mapping;
          for (const auto &entity : h.coll.get_entities()) {
            if (!entity) continue;
            mapping.resize(std::max(mapping.size(), static_cast<size_t>(entity->id) + 1));
            mapping[static_cast<size_t>(entity->id)] = entity.get();
          }
          AutoLayout::autolayout(h.root().get<UIComponent>(), resolution, mapping, false, zoom);
          const auto close = [](float a, float b) { return std::abs(a - b) < .01f; };
          CHECK(close(box.cmp().computed_padd[Axis::left], expected));
          CHECK(close(box.cmp().computed_padd[Axis::right], expected));
          CHECK(close(box.cmp().computed_padd[Axis::top], expected));
          CHECK(close(box.cmp().computed_padd[Axis::bottom], expected));
          CHECK(close(first.cmp().rect().x - box.cmp().rect().x, expected));
          CHECK(close(first.cmp().rect().y - box.cmp().rect().y, expected));
          CHECK(close(margin.cmp().computed_margin[Axis::left], expected));
          CHECK(close(margin.cmp().computed_margin[Axis::top], expected));
          const Axis axis = direction == FlexDirection::Row ? Axis::X : Axis::Y;
          CHECK(close(second.cmp().computed_rel[axis] - first.cmp().computed_rel[axis] -
                      first.cmp().computed[axis], expected));
          for (const auto spacing : {DefaultSpacing::micro(), DefaultSpacing::tiny(),
               DefaultSpacing::small(), DefaultSpacing::medium(), DefaultSpacing::large(),
               DefaultSpacing::xlarge(), DefaultSpacing::container()}) {
            CHECK(spacing.dim == (mode == ScalingMode::Adaptive ? Dim::Pixels : Dim::ScreenPercent));
            CHECK(close(resolve_to_pixels(spacing, static_cast<float>(resolution.width), mode, zoom,
                                          static_cast<float>(resolution.height)),
                        resolve_to_pixels(spacing, static_cast<float>(resolution.height), mode, zoom,
                                          static_cast<float>(resolution.height))));
          }
        }
      }
    }
  }
}

TEST(persistent_spacing_created_before_resolution_tracks_later_resizes) {
  auto &defaults = UIStylingDefaults::get();
  const auto old_mode = defaults.scaling_mode;
  defaults.scaling_mode = ScalingMode::Proportional;
  EntityCollection startup;
  auto *old_collection = EntityHelper::get_thread_default_collection_ptr();
  EntityHelper::set_default_collection(&startup);
  CHECK(!EntityHelper::has_singleton<window_manager::ProvidesCurrentResolution>());
  const auto medium = DefaultSpacing::medium();
  const auto large = DefaultSpacing::large();
  const auto persistent = ComponentConfig{}.with_size({pixels(500), pixels(400)})
      .with_flex_direction(FlexDirection::Row).with_no_wrap()
      .with_padding(Spacing::md).with_margin(Spacing::md).with_gap(medium);
  EntityHelper::set_default_collection(old_collection);
  defaults.scaling_mode = old_mode;
  ImmTestHarness h;
  SpacingDefaultsScope settings(ScalingMode::Proportional, {1280, 720});
  auto box = div(h.context(), mk(h.root(), 0), persistent);
  auto first = div(h.context(), mk(box.ent(), 0), ComponentConfig{}.with_size({medium, medium}));
  auto second = div(h.context(), mk(box.ent(), 1), ComponentConfig{}
      .with_size({half_size(medium), half_size(medium)}));
  auto constrained = div(h.context(), mk(box.ent(), 2), ComponentConfig{}
      .with_size({pixels(200), pixels(200)}).with_max_width(large).with_max_height(large));
  for (const auto resolution : {window_manager::Resolution{1280, 720},
                                window_manager::Resolution{1920, 1080},
                                window_manager::Resolution{2560, 720},
                                window_manager::Resolution{1280, 720}}) {
    settings.resolution.current_resolution = resolution;
    h.layout_only(false, resolution);
    const float expected = 24.f * static_cast<float>(resolution.height) / 720.f;
    const auto close = [](float a, float b) { return std::abs(a - b) < .01f; };
    for (const Axis edge : {Axis::left, Axis::right, Axis::top, Axis::bottom}) {
      CHECK(close(box.cmp().computed_padd[edge], expected));
      CHECK(close(box.cmp().computed_margin[edge], expected));
    }
    CHECK(close(first.cmp().rect().width, expected));
    CHECK(close(first.cmp().rect().height, expected));
    CHECK(close(second.cmp().rect().width, expected / 2.f));
    CHECK(close(second.cmp().rect().height, expected / 2.f));
    CHECK(close(second.cmp().rect().x - first.cmp().rect().x - first.cmp().rect().width, expected));
    CHECK(close(constrained.cmp().rect().width, expected * 32.f / 24.f));
    CHECK(close(constrained.cmp().rect().height, expected * 32.f / 24.f));
    const auto measured = measure_config(ComponentConfig{}.with_size({medium, medium})
        .with_margin(Spacing::md), 500.f, 400.f);
    CHECK(close(measured.size.x, expected));
    CHECK(close(measured.size.y, expected));
    CHECK(close(measured.margin.x, expected * 2.f));
    CHECK(close(measured.margin.y, expected * 2.f));
    CHECK(close(resolve_to_pixels(h720(24), static_cast<float>(resolution.width),
                                  static_cast<float>(resolution.height)),
                24.f * static_cast<float>(resolution.width) / 720.f));
    CHECK(close(resolve_to_pixels(w1280(24), static_cast<float>(resolution.height),
                                  static_cast<float>(resolution.height)),
                24.f * static_cast<float>(resolution.height) / 1280.f));
  }
}

int main() { return ui_test::run_registered_tests("design defaults"); }

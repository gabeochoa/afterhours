// The control a settings screen actually wanted: segmented chips with an LCD
// readout, built by the caller inside a row that still owns the label, the
// height, disabled and tabbing.

#include "ui_test_harness.h"
#include <afterhours/src/graphics.h>
#include <afterhours/src/plugins/ui/setting_row.h>

#include <array>
#include <cstdlib>
#include <string>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

const std::array<const char *, 3> LEVELS = {"EASY", "NORMAL", "HARD"};

// Genuinely bespoke: a readout plus three chips, and changed only when the
// value actually moves.
auto chips(int &level) {
  return [&level](auto &ctx, Entity &slot, const SettingRowControl &ctl) {
    bool changed = false;
    div(ctx, mk(slot, 9),
        ComponentConfig(ctl.config)
            .with_size({pixels(92), ctl.config.size.y_axis})
            .with_label(LEVELS[static_cast<size_t>(level)])
            .with_custom_background(Color{8, 34, 38, 255})
            .with_custom_text_color(Color{64, 230, 205, 255})
            .with_font_size(pixels(18.f))
            .with_margin(Margin{.right = pixels(10)})
            .with_debug_name("lcd_readout"));
    for (int i = 0; i < 3; ++i) {
      const bool on = level == i;
      if (button(ctx, mk(slot, i),
                 ComponentConfig(ctl.config)
                     .with_size({pixels(86), ctl.config.size.y_axis})
                     .with_label(LEVELS[static_cast<size_t>(i)])
                     .with_custom_background(
                         on ? Color{14, 130, 125, 255} : Color{42, 50, 72, 255})
                     .with_custom_text_color(Color{225, 245, 245, 255})
                     .with_font_size(pixels(17.f))
                     .with_margin(Margin{.right = pixels(6)})
                     .with_debug_name(fmt::format("chip_{}", i))) &&
          !ctl.disabled && level != i) {
        level = i;
        changed = true;
      }
    }
    return changed && !ctl.disabled;
  };
}

void click_chip(ImmTestHarness &h, const std::string &name) {
  UIComponent *chip = h.find(name);
  if (!chip) return;
  const auto r = chip->rect();
  auto &ctx = h.context();
  ctx.mouse.pos = {r.x + r.width / 2.f, r.y + r.height / 2.f};
  ctx.mouse.left_down = true;
  ctx.mouse.just_pressed = true;
  ctx.mouse.press_moved = false;
  ctx.set_hot(ctx.ROOT);
  ctx.set_active(ctx.ROOT);
  ResolveHitTarget<ui_test::TestInputAction> resolver;
  resolver.context = &ctx;
  resolver.resolve();
  HandleClicks<ui_test::TestInputAction> clicks;
  clicks.context = &ctx;
  for (const auto &e : h.coll.get_entities())
    if (e && e->has<UIComponent>() && e->has<HasClickListener>())
      clicks.for_each_with(*e, e->get<UIComponent>(),
                           e->get<HasClickListener>(), 0.f);
  ctx.mouse.just_pressed = false;
  ctx.mouse.left_down = false;
}

ComponentConfig row_box(const std::string &name) {
  return ComponentConfig{}
      .with_size({pixels(640), pixels(56)})
      .with_custom_background(Color{24, 30, 46, 255})
      .with_custom_text_color(Color{232, 238, 248, 255})
      .with_font_size(pixels(21.f))
      .with_padding(Padding{.left = pixels(16), .right = pixels(16)})
      .with_debug_name(name);
}

} // namespace

TEST(changed_fires_exactly_when_the_callback_says) {
  ImmTestHarness h;
  int level = 1;
  auto build = [&]() {
    h.begin_frame();
    auto result = setting_row_custom(h.context(), mk(h.root(), 0),
                                     "Difficulty", chips(level), "", colors::soft_blue,
                                     row_box("difficulty_row"));
    h.layout_only();
    return static_cast<bool>(result);
  };
  CHECK(!build());
  click_chip(h, "chip_2");
  CHECK(build()); // the click is delivered on the next build, as for a toggle
  CHECK(level == 2);
  CHECK(!build());
  click_chip(h, "chip_2"); // already selected
  CHECK(!build());
  CHECK(level == 2);
  click_chip(h, "chip_0");
  CHECK(build());
  CHECK(level == 0);
}

TEST(an_element_result_callback_works_too) {
  ImmTestHarness h;
  h.begin_frame();
  auto result = setting_row_custom(
      h.context(), mk(h.root(), 0), "Seed",
      [](auto &ctx, Entity &slot, const SettingRowControl &ctl) {
        return button(ctx, mk(slot, 0),
                      ComponentConfig(ctl.config).with_label("Reroll"));
      });
  h.layout_only();
  CHECK(!static_cast<bool>(result));
}

TEST(the_row_owns_height_disabled_and_tabbing) {
  ImmTestHarness h;
  int level = 1;
  auto build = [&](bool disabled, bool skip) {
    h.begin_frame();
    ComponentConfig cfg = row_box("row");
    cfg.with_disabled(disabled);
    cfg.skip_when_tabbing = skip;
    SettingRowConfig row;
    // A slot config asking for far more height than the row has.
    row.with_control_config(
        ComponentConfig{}.with_size({children(), pixels(120)}));
    auto result = setting_row_custom(h.context(), mk(h.root(), 0),
                                     "Difficulty", chips(level), "",
                                     colors::soft_blue, cfg, row);
    h.layout_only();
    return static_cast<bool>(result);
  };

  CHECK(!build(false, false));
  UIComponent *slot = h.find("setting_row_control");
  UIComponent *chip = h.find("chip_1");
  UIComponent *label = h.find("setting_row_label");
  CHECK(slot != nullptr && chip != nullptr && label != nullptr);
  if (!slot || !chip || !label) return;
  CHECK(slot->rect().height == 56.f);
  CHECK(chip->rect().height <= 48.5f);
  CHECK(chip->rect().x > label->rect().x + label->rect().width);
  Entity &chip_ent = UICollectionHolder::getEntityForIDEnforce(chip->id);
  CHECK(h.context().is_tab_focusable(chip_ent));

  // Disabled: the pointer can't reach the chips, Tab can't either, and the
  // row won't report a change even if a stale click is sitting on a chip.
  click_chip(h, "chip_2");
  CHECK(!build(true, false));
  CHECK(level == 1);
  const int after = level;
  click_chip(h, "chip_0");
  CHECK(!build(true, false));
  CHECK(level == after);
  chip = h.find("chip_1");
  CHECK(chip != nullptr);
  if (chip) {
    Entity &e = UICollectionHolder::getEntityForIDEnforce(chip->id);
    CHECK(e.has<IsDisabled>());
    CHECK(!h.context().is_tab_focusable(e));
  }

  CHECK(!build(false, true));
  chip = h.find("chip_1");
  CHECK(chip != nullptr);
  if (chip) {
    Entity &e = UICollectionHolder::getEntityForIDEnforce(chip->id);
    CHECK(!e.has<IsDisabled>());
    CHECK(!h.context().is_tab_focusable(e));
  }
}

TEST(a_control_that_ignores_the_handed_config_is_still_governed) {
  ImmTestHarness h;
  h.begin_frame();
  ComponentConfig cfg = row_box("row");
  cfg.with_disabled(true);
  cfg.skip_when_tabbing = true;
  auto result = setting_row_custom(h.context(), mk(h.root(), 0), "Rogue",
                     [](auto &ctx, Entity &slot, const SettingRowControl &) {
                       button(ctx, mk(slot, 0),
                              ComponentConfig{}
                                  .with_size({pixels(120), pixels(40)})
                                  .with_label("Press me")
                                  .with_debug_name("rogue"));
                       return true; // even this doesn't become a change
                     },
                     "", colors::soft_blue, cfg);
  h.layout_only();
  CHECK(!static_cast<bool>(result));
  UIComponent *rogue = h.find("rogue");
  CHECK(rogue != nullptr);
  if (!rogue) return;
  Entity &e = UICollectionHolder::getEntityForIDEnforce(rogue->id);
  CHECK(e.has<IsDisabled>());
  CHECK(e.get<HasLabel>().is_disabled);
  CHECK(rogue->skip_when_tabbing);
  CHECK(!h.context().is_tab_focusable(e));
}

TEST(bespoke_control_beside_normal_rows_renders) {
  ImmTestHarness h;
  int level = 2;
  bool music = true;
  float volume = 0.65f;
  auto build = [&]() {
    h.begin_frame();
    auto panel = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(700), pixels(430)})
                         .with_absolute_position(50, 70)
                         .with_skip_grid_snap(true)
                         .with_custom_background(Color{16, 20, 34, 255})
                         .with_padding(Padding::all(pixels(30)))
                         .with_debug_name("panel"));
    div(h.context(), mk(panel.ent(), 0),
        row_box("title").with_label("Puzzle settings")
            .with_background(Theme::Usage::None)
            .with_alignment(TextAlignment::Left)
            .with_font_size(pixels(30.f)));
    setting_row_custom(h.context(), mk(panel.ent(), 1), "Difficulty",
                       chips(level), "", colors::soft_blue,
                       row_box("difficulty_row"));
    setting_row_toggle(h.context(), mk(panel.ent(), 2), "Music", music, "",
                       colors::soft_green, row_box("music_row"));
    setting_row_slider(h.context(), mk(panel.ent(), 3), "Volume", volume, "",
                       colors::soft_red, row_box("volume_row"));
    setting_row_display(h.context(), mk(panel.ent(), 4), "Best time", "4:12",
                        "", colors::soft_purple, row_box("best_row"));
    h.layout_only();
  };
  build();
  UIComponent *lcd = h.find("lcd_readout");
  UIComponent *chip = h.find("chip_2");
  CHECK(lcd != nullptr && chip != nullptr);
  if (!lcd || !chip) return;

  FontManager fonts;
  fonts.load_font(UIComponent::DEFAULT_FONT, get_default_font());
  fonts.load_font(UIComponent::UNSET_FONT, get_default_font());
  graphics::begin_frame();
  graphics::clear_background(Color{8, 10, 18, 255});
  RenderImm<ui_test::TestInputAction>{}.for_each_with_derived(
      h.root(), h.context(), fonts, 0.f);
  graphics::end_frame();
  auto capture = capture_render_texture_rgba(graphics::get_render_texture());
  CHECK(capture.has_value());
  if (!capture) return;
  const auto px = [&](float x, float y) {
    const size_t o = (static_cast<size_t>(y) * capture->width +
                      static_cast<size_t>(x)) * 4;
    return std::array<int, 3>{capture->pixels[o], capture->pixels[o + 1],
                              capture->pixels[o + 2]};
  };
  const auto teal = px(chip->rect().x + 6, chip->rect().y + 6);
  CHECK(teal[1] > 80 && teal[1] > teal[0] + 40); // selected chip fill
  const auto dark = px(lcd->rect().x + 4, lcd->rect().y + 4);
  CHECK(dark[0] < 40 && dark[1] < 70); // LCD glass, not the row
  if (const char *shot = std::getenv("AH_SHOT")) {
    raylib::Image img{const_cast<uint8_t *>(capture->pixels.data()),
                      capture->width, capture->height, 1,
                      raylib::PIXELFORMAT_UNCOMPRESSED_R8G8B8A8};
    CHECK(raylib::ExportImage(img, shot));
    img.data = nullptr;
  }
}

int main() {
  graphics::Config config;
  config.display = graphics::DisplayMode::Headless;
  config.width = 800;
  config.height = 600;
  if (!graphics::init(config)) return 1;
  const int result = ui_test::run_registered_tests("setting row custom");
  graphics::shutdown();
  return result;
}

#pragma once

#include <afterhours/src/plugins/gallery/shell.h>
#include <afterhours/src/random_engine.h>

#include <string>
#include <vector>

namespace gallery_fixture {

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

inline std::vector<std::string> &visits() {
  static std::vector<std::string> seen;
  return seen;
}
inline std::vector<std::uint32_t> &seeds() {
  static std::vector<std::uint32_t> seen;
  return seen;
}
inline std::vector<int> &rolls() {
  static std::vector<int> seen;
  return seen;
}

template <int ID> struct FixtureScreen : System<DefaultUIContext> {
  std::string title;
  std::string detail;
  int roll;
  explicit FixtureScreen(std::string name, std::string body)
      : title(std::move(name)), detail(std::move(body)),
        roll(RandomEngine::get().get_int(1, 1000000)) {
    visits().push_back(title);
    seeds().push_back(RandomEngine::get().get_seed());
    rolls().push_back(roll);
  }
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    auto panel = vstack(
        ctx, mk(entity, 1),
        ComponentConfig{}
            .with_size({screen_pct(0.62f), screen_pct(0.72f)})
            .with_absolute_position(48, 48)
            .with_custom_background(ctx.theme.surface)
            .with_padding(Padding::all(pixels(24)))
            .with_no_wrap()
            .with_debug_name("fixture_panel"));
    div(ctx, mk(panel.ent(), 2),
        ComponentConfig{}
            .with_label(title)
            .with_size({percent(1), pixels(48)})
            .with_font_size(32)
            .with_custom_text_color(ctx.theme.font)
            .with_auto_text_color(false)
            .with_debug_name("fixture_title"));
    div(ctx, mk(panel.ent(), 3),
        ComponentConfig{}
            .with_label(detail)
            .with_size({percent(1), pixels(72)})
            .with_font_size(18)
            .with_custom_text_color(ctx.theme.font_muted)
            .with_auto_text_color(false));
    if constexpr (ID == 0) {
      button(ctx, mk(panel.ent(), 4),
             ComponentConfig{}
                 .with_label("Primary action")
                 .with_size({pixels(220), pixels(44)}));
      button(ctx, mk(panel.ent(), 5),
             ComponentConfig{}
                 .with_label("Secondary")
                 .with_size({pixels(220), pixels(44)}));
    } else if constexpr (ID == 1) {
      virtual_list(
          ctx, mk(panel.ent(), 4), 24, 28.f,
          [&](std::size_t i, Entity &row) {
            div(ctx, mk(row, 0),
                ComponentConfig{}
                    .with_label(fmt::format("Entry {}  ·  {}", i + 1,
                                            (roll + static_cast<int>(i) * 37) %
                                                997))
                    .with_size({percent(1), pixels(28)})
                    .with_font_size(16));
          },
          ComponentConfig{}.with_size({percent(1), pixels(240)}));
    } else if constexpr (ID == 2) {
      bool enabled = true;
      checkbox(ctx, mk(panel.ent(), 4), enabled,
               ComponentConfig{}
                   .with_label("Capture HUD")
                   .with_size({pixels(260), pixels(40)}));
      float volume = 0.65f;
      slider(ctx, mk(panel.ent(), 5), volume,
             ComponentConfig{}
                 .with_label("Settle time")
                 .with_size({pixels(320), pixels(48)}));
    } else {
      div(ctx, mk(panel.ent(), 4),
          ComponentConfig{}
              .with_label(fmt::format("Seeded roll {}", roll))
              .with_size({percent(1), pixels(40)})
              .with_font_size(20));
    }
  }
};

inline gallery::Gallery make_gallery() {
  gallery::Gallery screens;
  screens.category_order = {"Components", "Tools"};
  screens.category_aliases = {{"Widgets", "Components"}};
  screens.add({"buttons", "Widgets", "Buttons in their ordinary states",
               [] {
                 return std::make_unique<FixtureScreen<0>>(
                     "buttons", "The controls a screen reaches for first.");
               }});
  screens.add({"entries", "Tools", "A long list that only builds its window",
               [] {
                 return std::make_unique<FixtureScreen<1>>(
                     "entries", "Twenty-four rows, built a window at a time.");
               }});
  screens.add({"settings", "Widgets", "A checkbox and a slider",
               [] {
                 return std::make_unique<FixtureScreen<2>>(
                     "settings", "Ordinary settings controls, nothing clever.");
               }});
  screens.add({"seeded", "Tools", "Shows the roll its tour seed produced",
               [] {
                 return std::make_unique<FixtureScreen<3>>(
                     "seeded", "The same seed has to produce the same roll.");
               }});
  return screens;
}

} // namespace gallery_fixture

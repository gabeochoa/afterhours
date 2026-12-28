#include "ui_test_harness.h"
using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;
namespace {
constexpr float BOX_W = 300.f;
constexpr float BOX_H = 120.f;
constexpr float TEXT = 20.f;
Vector2Type text_pos(ComponentConfig cfg) {
  ImmTestHarness h;
  div(h.context(), mk(h.root(), 0),
      cfg.with_label("HI").with_font_size(pixels(TEXT)));
  h.render();
  for (const auto &call : h.drawn("text"))
    if (call.text == "HI")
      return {call.rect.x, call.rect.y};
  CHECK(false);
  return {-1.f, -1.f};
}

ComponentConfig box() {
  return ComponentConfig{}.with_size(
      ComponentSize{pixels(BOX_W), pixels(BOX_H)});
}
}

TEST(default_div_label_reads_flexstart) {
  const auto p = text_pos(box());
  CHECK_APPROX(p.x, 0.f);
  CHECK_APPROX(p.y, 0.f);
}

TEST(column_div_label_follows_justify_and_align) {
  const JustifyContent jcs[] = {JustifyContent::FlexStart,
                                JustifyContent::Center, JustifyContent::FlexEnd};
  const float ys[] = {0.f, 50.f, 100.f};
  const AlignItems ais[] = {AlignItems::FlexStart, AlignItems::Center,
                            AlignItems::FlexEnd};
  const float xs[] = {0.f, 140.f, 280.f};
  for (int j = 0; j < 3; j++)
    for (int a = 0; a < 3; a++) {
      const auto p =
          text_pos(box().with_justify_content(jcs[j]).with_align_items(ais[a]));
      CHECK_APPROX(p.x, xs[a]);
      CHECK_APPROX(p.y, ys[j]);
    }
}

TEST(row_div_label_follows_justify_and_align_swapped) {
  const JustifyContent jcs[] = {JustifyContent::FlexStart,
                                JustifyContent::Center, JustifyContent::FlexEnd};
  const float xs[] = {0.f, 140.f, 280.f};
  const AlignItems ais[] = {AlignItems::FlexStart, AlignItems::Center,
                            AlignItems::FlexEnd};
  const float ys[] = {0.f, 50.f, 100.f};
  for (int j = 0; j < 3; j++)
    for (int a = 0; a < 3; a++) {
      const auto p = text_pos(box()
                                  .with_flex_direction(FlexDirection::Row)
                                  .with_justify_content(jcs[j])
                                  .with_align_items(ais[a]));
      CHECK_APPROX(p.x, xs[j]);
      CHECK_APPROX(p.y, ys[a]);
    }
}

TEST(single_item_distribution_values) {
  auto p = text_pos(box().with_justify_content(JustifyContent::SpaceBetween)
                        .with_align_items(AlignItems::Stretch));
  CHECK_APPROX(p.x, 0.f);
  CHECK_APPROX(p.y, 0.f);
  p = text_pos(box().with_justify_content(JustifyContent::SpaceAround));
  CHECK_APPROX(p.x, 0.f);
  CHECK_APPROX(p.y, 50.f);
}

TEST(explicit_text_alignment_beats_flex_horizontally) {
  const auto p = text_pos(box()
                              .with_alignment(TextAlignment::Center)
                              .with_justify_content(JustifyContent::FlexEnd));
  CHECK_APPROX(p.x, 140.f);
  CHECK_APPROX(p.y, 100.f);
}

TEST(multiline_own_label_follows_vertical) {
  ImmTestHarness h;
  div(h.context(), mk(h.root(), 0),
      box()
          .with_label("aaa\nbbb")
          .with_font_size(pixels(TEXT))
          .with_justify_content(JustifyContent::FlexEnd));
  h.render();
  const auto calls = h.drawn("text");
  CHECK(calls.size() == 2);
  if (calls.size() != 2)
    return;
  CHECK_APPROX(calls[0].rect.y, 80.f);
  CHECK_APPROX(calls[1].rect.y, 100.f);
}

TEST(batched_renderer_honours_the_mapping) {
  auto batched_pos = [](ComponentConfig cfg) {
    ImmTestHarness h;
    div(h.context(), mk(h.root(), 0),
        cfg.with_label("HI").with_font_size(pixels(TEXT)));
    h.render_batched();
    for (const auto &call : h.drawn("text"))
      if (call.text == "HI")
        return Vector2Type{call.rect.x, call.rect.y};
    CHECK(false);
    return Vector2Type{-1.f, -1.f};
  };
  auto p = batched_pos(box());
  CHECK_APPROX(p.x, 0.f);
  CHECK_APPROX(p.y, 0.f);
  p = batched_pos(box()
                      .with_justify_content(JustifyContent::Center)
                      .with_align_items(AlignItems::Center));
  CHECK_APPROX(p.x, 140.f);
  CHECK_APPROX(p.y, 50.f);
  p = batched_pos(box()
                      .with_flex_direction(FlexDirection::Row)
                      .with_justify_content(JustifyContent::FlexEnd)
                      .with_align_items(AlignItems::FlexEnd));
  CHECK_APPROX(p.x, 280.f);
  CHECK_APPROX(p.y, 100.f);
}

TEST(batched_multiline_centres_within_line_slots) {
  auto line_ys = [](bool batched, ComponentConfig cfg) {
    ImmTestHarness h;
    div(h.context(), mk(h.root(), 0),
        cfg.with_label("aaa\nbbb")
            .with_font_size(pixels(TEXT))
            .with_line_height(pixels(40.f)));
    if (batched)
      h.render_batched();
    else
      h.render();
    std::vector<float> ys;
    for (const auto &call : h.drawn("text"))
      ys.push_back(call.rect.y);
    return ys;
  };
  const JustifyContent jcs[] = {JustifyContent::FlexStart,
                                JustifyContent::Center, JustifyContent::FlexEnd};
  const float first[] = {10.f, 30.f, 50.f};
  for (int j = 0; j < 3; j++)
    for (bool batched : {false, true}) {
      const auto ys =
          line_ys(batched, box().with_justify_content(jcs[j]));
      CHECK(ys.size() == 2);
      if (ys.size() != 2)
        continue;
      CHECK_APPROX(ys[0], first[j]);
      CHECK_APPROX(ys[1], first[j] + 40.f);
    }
}

TEST(selectable_highlight_follows_vertical) {
  auto band_and_text_y = [](bool batched, ComponentConfig cfg) {
    ImmTestHarness h;
    auto result = div(h.context(), mk(h.root(), 0),
                      cfg.with_label("HI")
                          .with_font_size(pixels(TEXT))
                          .with_selectable_text());
    h.context().set_text_selection(result.ent().id, 0, 2);
    if (batched)
      h.render_batched();
    else
      h.render();
    const Color sel = h.context().theme.selection;
    float band_y = -1.f, text_y = -1.f;
    for (const auto &call : draw_calls())
      if (call.color.r == sel.r && call.color.g == sel.g &&
          call.color.b == sel.b && call.color.a == sel.a)
        band_y = call.rect.y;
    for (const auto &call : h.drawn("text"))
      if (call.text == "HI")
        text_y = call.rect.y;
    return Vector2Type{band_y, text_y};
  };
  const JustifyContent jcs[] = {JustifyContent::FlexStart,
                                JustifyContent::Center, JustifyContent::FlexEnd};
  const float ys[] = {0.f, 50.f, 100.f};
  for (int j = 0; j < 3; j++)
    for (bool batched : {false, true}) {
      const auto p =
          band_and_text_y(batched, box().with_justify_content(jcs[j]));
      CHECK_APPROX(p.x, ys[j]);
      CHECK_APPROX(p.y, ys[j]);
    }
}

TEST(explicit_label_vertical_beats_flex) {
  auto p = text_pos(box()
                        .with_justify_content(JustifyContent::FlexEnd)
                        .with_label_vertical(VerticalAlignment::Middle));
  CHECK_APPROX(p.y, 50.f);
  p = text_pos(box()
                   .with_justify_content(JustifyContent::FlexEnd)
                   .with_label_vertical(VerticalAlignment::Top));
  CHECK_APPROX(p.y, 0.f);
  p = text_pos(box().with_label_vertical(VerticalAlignment::Bottom));
  CHECK_APPROX(p.y, 100.f);
  p = text_pos(box()
                   .with_flex_direction(FlexDirection::Row)
                   .with_align_items(AlignItems::FlexEnd)
                   .with_label_vertical(VerticalAlignment::Middle));
  CHECK_APPROX(p.y, 50.f);
}

TEST(label_vertical_survives_apply_overrides) {
  ComponentConfig over;
  over.with_label_vertical(VerticalAlignment::Middle);
  ComponentConfig base;
  base.apply_overrides_from(over);
  CHECK(base.has_label_vertical_override());
  CHECK(base.label_vertical == VerticalAlignment::Middle);

  const ComponentConfig merged =
      ComponentConfig{}.apply_overrides(over);
  CHECK(merged.has_label_vertical_override());

  ComponentConfig explicit_bottom;
  explicit_bottom.with_label_vertical(VerticalAlignment::Bottom);
  explicit_bottom.apply_overrides_from(ComponentConfig{});
  CHECK(explicit_bottom.label_vertical == VerticalAlignment::Bottom);
  CHECK(explicit_bottom.has_label_vertical_override());

  ComponentConfig cfg = box().with_justify_content(JustifyContent::FlexEnd);
  cfg.apply_overrides_from(over);
  CHECK_APPROX(text_pos(cfg).y, 50.f);
}

TEST(vertical_inset_matches_between_renderers) {
  auto ys = [](bool batched, ComponentConfig cfg) {
    ImmTestHarness h;
    div(h.context(), mk(h.root(), 0), cfg);
    if (batched)
      h.render_batched();
    else
      h.render();
    std::vector<float> out;
    for (const auto &call : h.drawn("text"))
      out.push_back(call.rect.y);
    return out;
  };
  const auto single = box()
                          .with_label("HI")
                          .with_font_size(pixels(TEXT))
                          .with_text_inset(5.f, 7.f);
  const auto multi = box()
                         .with_label("aaa\nbbb")
                         .with_font_size(pixels(TEXT))
                         .with_line_height(pixels(40.f))
                         .with_text_inset(5.f, 7.f);
  for (bool batched : {false, true}) {
    CHECK_APPROX(ys(batched, single).at(0), 7.f);
    CHECK_APPROX(
        ys(batched, ComponentConfig(single).with_label_vertical(
                        VerticalAlignment::Bottom))
            .at(0),
        93.f);
    CHECK_APPROX(ys(batched, multi).at(0), 17.f);
    CHECK_APPROX(
        ys(batched, ComponentConfig(multi).with_label_vertical(
                        VerticalAlignment::Bottom))
            .at(0),
        43.f);
  }
}

int main() { return ui_test::run_registered_tests("div label align"); }

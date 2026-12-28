// Theme::show_layout_violations. Layout has warned about a child that
// doesn't fit its parent for a long time, and the warning is the part that
// failed: the solver's correction looks plausible, so nobody found these by
// looking at the app.
//
// The cases that matter most here aren't the painted ones. They're that the
// stripe comes from layout's own detections rather than a second opinion in
// the renderer, that warn_once doesn't take it away after the first frame,
// and that a fixed layout stops painting without anyone invalidating
// anything.
#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;
using ui_test::ImmTestHarness;

namespace {

const ColorType kFill{255, 40, 40, 110};
const ColorType kEdge{255, 40, 40, 255};

bool same_colour(ColorType a, ColorType b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

std::vector<DrawCall> stripes(const std::vector<DrawCall> &calls,
                              ColorType colour) {
  std::vector<DrawCall> out;
  for (const auto &call : calls)
    if (same_colour(call.color, colour))
      out.push_back(call);
  return out;
}

struct Bar {
  EntityID bar = -1;
  EntityID field = -1;
  EntityID close = -1;
};

// The find bar from the gap report, in round numbers: a 306px NoWrap row
// holding a 296px field and a 26px close button, which is 16px more than it
// has. The buttons are pixels(), so they're strict and the solver can't
// quietly shrink them back inside.
Bar build_find_bar(ImmTestHarness &h, float field_w = 296.f,
                   float close_w = 26.f) {
  auto bar = div(h.context(), mk(h.root(), 0),
                 ComponentConfig{}
                     .with_size({pixels(306), pixels(34)})
                     .with_absolute_position(40, 40)
                     .with_flex_direction(FlexDirection::Row)
                     .with_no_wrap()
                     .with_custom_background(ColorType{30, 34, 44, 255})
                     .with_debug_name("find_bar"));
  auto field = div(h.context(), mk(bar.ent(), 0),
                   ComponentConfig{}
                       .with_size({pixels(field_w), pixels(34)})
                       .with_custom_background(ColorType{50, 58, 74, 255})
                       .with_debug_name("find_field"));
  auto close = div(h.context(), mk(bar.ent(), 1),
                   ComponentConfig{}
                       .with_size({pixels(close_w), pixels(34)})
                       .with_custom_background(ColorType{70, 80, 100, 255})
                       .with_debug_name("find_close"));
  return {bar.ent().id, field.ent().id, close.ent().id};
}

Entity &ent_of(EntityID id) {
  return UICollectionHolder::getEntityForID(id).asE();
}

const std::vector<DrawCall> &render(ImmTestHarness &h, bool batched) {
  return batched ? h.render_batched() : h.render();
}

// One frame of the find bar, built the way an app builds it: clear the tree,
// emit again, lay out, render. `begin_frame` matters because the imm entities
// are reused, so this is also what proves a record doesn't linger on a reused
// entity.
std::vector<DrawCall> frame(ImmTestHarness &h, bool batched, bool show,
                            float field_w = 296.f, float close_w = 26.f,
                            Bar *ids = nullptr) {
  h.begin_frame();
  h.context().theme.show_layout_violations = show;
  const Bar built = build_find_bar(h, field_w, close_w);
  if (ids)
    *ids = built;
  return render(h, batched);
}

void check_overflow_stripe(bool batched) {
  ImmTestHarness h;
  Bar ids;
  const auto calls = frame(h, batched, true, 296.f, 26.f, &ids);

  const auto &cmp = ent_of(ids.close).get<UIComponent>();
  CHECK(cmp.layout_violation.wrap);
  CHECK(cmp.layout_violation.overflow);
  CHECK_APPROX(cmp.layout_violation.past_right, 16.f);
  CHECK_APPROX(cmp.layout_violation.past_bottom, 0.f);
  // The child that fits says nothing, and neither does the bar.
  CHECK(!ent_of(ids.field).get<UIComponent>().layout_violation.any());
  CHECK(!ent_of(ids.bar).get<UIComponent>().layout_violation.any());

  const auto fills = stripes(calls, kFill);
  CHECK(fills.size() == size_t{1});
  if (fills.size() != 1)
    return;
  // The stripe covers what's outside, not the whole button. The bar starts
  // at 40 and is 306 wide, so it stops at 346, and the button runs to 362.
  CHECK(fills[0].entity_id == ids.close);
  CHECK_APPROX(fills[0].rect.x, 346.f);
  CHECK_APPROX(fills[0].rect.width, 16.f);
  CHECK_APPROX(fills[0].rect.y, 40.f);
  CHECK_APPROX(fills[0].rect.height, 34.f);
  const auto edges = stripes(calls, kEdge);
  CHECK(edges.size() == size_t{1});
  if (edges.size() == 1) {
    // The solid edge sits on the parent's boundary, because that's the
    // number the caller has to change.
    CHECK_APPROX(edges[0].rect.x, 346.f);
    CHECK_APPROX(edges[0].rect.width, 2.f);
  }
}

void check_off_and_clean_paint_nothing(bool batched) {
  {
    // Wrong layout, flag off. Nothing at all, including no transparent
    // rectangles a capture test would still see.
    ImmTestHarness h;
    Bar ids;
    const auto calls = frame(h, batched, false, 296.f, 26.f, &ids);
    CHECK(stripes(calls, kFill).empty());
    CHECK(stripes(calls, kEdge).empty());
    // Recording isn't gated on the flag, so a debug key can flip it
    // mid-session and the very next frame answers.
    CHECK(ent_of(ids.close).get<UIComponent>().layout_violation.overflow);
  }
  {
    // Flag on, layout that fits: 280 + 26 is exactly the bar.
    ImmTestHarness h;
    Bar ids;
    const auto calls = frame(h, batched, true, 280.f, 26.f, &ids);
    CHECK(stripes(calls, kFill).empty());
    CHECK(!ent_of(ids.close).get<UIComponent>().layout_violation.any());
  }
  {
    // Three pixels over is inside layout's 4px tolerance, which exists so
    // grid snapping doesn't cry wolf. The stripe reads layout's detection,
    // so it stays quiet too. A renderer measuring rects for itself would
    // paint this one and disagree with the log, which is the whole reason
    // the record is written where the warning is.
    ImmTestHarness h;
    Bar ids;
    const auto calls = frame(h, batched, true, 283.f, 26.f, &ids);
    CHECK(!ent_of(ids.close).get<UIComponent>().layout_violation.any());
    CHECK(stripes(calls, kFill).empty());
  }
}

void check_persistence_and_fix(bool batched) {
  ImmTestHarness h;
  // warn_once prints this mistake on the first frame and never again in this
  // process. The stripe has to outlive that, or it would flash once and then
  // hide a layout that's still wrong.
  for (int i = 0; i < 4; ++i) {
    const auto calls = frame(h, batched, true);
    CHECK(stripes(calls, kFill).size() == size_t{1});
  }
  // Fixed on the next frame, on the same reused entities.
  Bar ids;
  const auto fixed = frame(h, batched, true, 280.f, 26.f, &ids);
  CHECK(stripes(fixed, kFill).empty());
  CHECK(!ent_of(ids.close).get<UIComponent>().layout_violation.any());
  // And broken again, so clearing isn't a one-way door.
  const auto broken = frame(h, batched, true);
  CHECK(stripes(broken, kFill).size() == size_t{1});
}

void check_column_and_both_axes(bool batched) {
  {
    // A column that runs off the bottom, and one child wider than it as well.
    ImmTestHarness h;
    h.begin_frame();
    h.context().theme.show_layout_violations = true;
    auto panel = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(120), pixels(100)})
                         .with_absolute_position(20, 20)
                         .with_flex_direction(FlexDirection::Column)
                         .with_no_wrap()
                         .with_custom_background(ColorType{30, 34, 44, 255})
                         .with_debug_name("panel"));
    div(h.context(), mk(panel.ent(), 0),
        ComponentConfig{}
            .with_size({pixels(120), pixels(70)})
            .with_custom_background(ColorType{50, 58, 74, 255}));
    auto tall = div(h.context(), mk(panel.ent(), 1),
                    ComponentConfig{}
                        .with_size({pixels(160), pixels(60)})
                        .with_custom_background(ColorType{70, 80, 100, 255})
                        .with_debug_name("tall"));
    const auto &calls = render(h, batched);
    const auto &cmp = tall.ent().get<UIComponent>();
    CHECK(cmp.layout_violation.overflow);
    CHECK_APPROX(cmp.layout_violation.past_right, 40.f);
    CHECK_APPROX(cmp.layout_violation.past_bottom, 30.f);

    const auto fills = stripes(calls, kFill);
    CHECK(fills.size() == size_t{2});
    if (fills.size() == 2) {
      // Right stripe first, then the bottom one stopping short of it so the
      // corner doesn't get two translucent reds stacked into a third colour.
      CHECK_APPROX(fills[0].rect.x, 140.f);
      CHECK_APPROX(fills[0].rect.width, 40.f);
      CHECK_APPROX(fills[1].rect.x, 20.f);
      CHECK_APPROX(fills[1].rect.y, 120.f);
      CHECK_APPROX(fills[1].rect.height, 30.f);
      CHECK_APPROX(fills[1].rect.width, 120.f);
      const auto edges = stripes(calls, kEdge);
      CHECK(edges.size() == size_t{2});
      if (edges.size() == 2) {
        CHECK_APPROX(edges[0].rect.width, 2.f);
        // The bottom stripe's edge is its top, at the panel's bottom.
        CHECK_APPROX(edges[1].rect.y, 120.f);
        CHECK_APPROX(edges[1].rect.height, 2.f);
        CHECK_APPROX(edges[1].rect.width, 120.f);
      }
    }
  }
  {
    // Narrow and far too tall: the stripe is taller than it is wide, which
    // looks exactly like running off the right. Orientation has to come from
    // the detection, not from the stripe's shape.
    ImmTestHarness h;
    h.begin_frame();
    h.context().theme.show_layout_violations = true;
    auto panel = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(30), pixels(60)})
                         .with_absolute_position(20, 20)
                         .with_flex_direction(FlexDirection::Column)
                         .with_no_wrap()
                         .with_debug_name("narrow"));
    div(h.context(), mk(panel.ent(), 0),
        ComponentConfig{}.with_size({pixels(30), pixels(140)}));
    const auto &calls = render(h, batched);
    const auto edges = stripes(calls, kEdge);
    CHECK(edges.size() == size_t{1});
    if (edges.size() == 1) {
      CHECK_APPROX(edges[0].rect.height, 2.f);
      CHECK_APPROX(edges[0].rect.width, 30.f);
      CHECK_APPROX(edges[0].rect.y, 80.f);
    }
  }
}

void check_wrap_without_overflow(bool batched) {
  // A row that's allowed to wrap, with debug_wrap on the child that doesn't
  // fit. Layout warns, then puts the child on the next line inside a panel
  // tall enough to hold it, so there's nothing outside to cover. The marker
  // is a bar on the child's leading edge instead.
  ImmTestHarness h;
  h.begin_frame();
  h.context().theme.show_layout_violations = true;
  auto panel = div(h.context(), mk(h.root(), 0),
                   ComponentConfig{}
                       .with_size({pixels(200), pixels(200)})
                       .with_absolute_position(20, 20)
                       .with_flex_direction(FlexDirection::Row)
                       .with_wrap()
                       .with_custom_background(ColorType{30, 34, 44, 255})
                       .with_debug_name("wrapping"));
  div(h.context(), mk(panel.ent(), 0),
      ComponentConfig{}
          .with_size({pixels(160), pixels(40)})
          .with_custom_background(ColorType{50, 58, 74, 255}));
  auto wrapped = div(h.context(), mk(panel.ent(), 1),
                     ComponentConfig{}
                         .with_size({pixels(90), pixels(40)})
                         .with_debug_wrap()
                         .with_custom_background(ColorType{70, 80, 100, 255})
                         .with_debug_name("wrapped"));
  const auto &calls = render(h, batched);
  const auto &cmp = wrapped.ent().get<UIComponent>();
  CHECK(cmp.layout_violation.wrap);
  CHECK(!cmp.layout_violation.overflow);
  const auto fills = stripes(calls, kFill);
  CHECK(fills.size() == size_t{1});
  if (fills.size() == 1) {
    const RectangleType rect = cmp.rect();
    CHECK_APPROX(fills[0].rect.x, rect.x);
    CHECK_APPROX(fills[0].rect.y, rect.y);
    CHECK_APPROX(fills[0].rect.width, 4.f);
    CHECK_APPROX(fills[0].rect.height, rect.height);
  }
}

void check_padding_and_layers(bool batched) {
  {
    // Padding is where the second bug in the report came from, so the stripe
    // has to sit on the content box rather than the border box. A 200px panel
    // with 20px of padding has 160px to give, and it gives it from x=40.
    ImmTestHarness h;
    h.begin_frame();
    h.context().theme.show_layout_violations = true;
    auto panel = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(200), pixels(80)})
                         .with_absolute_position(20, 20)
                         .with_flex_direction(FlexDirection::Row)
                         .with_no_wrap()
                         .with_padding(Padding::all(pixels(20)))
                         .with_custom_background(ColorType{30, 34, 44, 255})
                         .with_debug_name("padded"));
    auto wide = div(h.context(), mk(panel.ent(), 0),
                    ComponentConfig{}
                        .with_size({pixels(190), pixels(40)})
                        .with_custom_background(ColorType{70, 80, 100, 255})
                        .with_debug_name("wide"));
    const auto &calls = render(h, batched);
    CHECK_APPROX(wide.ent().get<UIComponent>().layout_violation.past_right,
                 30.f);
    const auto fills = stripes(calls, kFill);
    CHECK(fills.size() == size_t{1});
    if (fills.size() == 1) {
      CHECK_APPROX(fills[0].rect.x, 200.f);
      CHECK_APPROX(fills[0].rect.width, 30.f);
    }
  }
  {
    // Margins count, because the margin box is what layout measured. The
    // child paints from 180 to 240 with 10px of margin either side, so it
    // needs room to 250 in a panel that stops at 220.
    ImmTestHarness h;
    h.begin_frame();
    h.context().theme.show_layout_violations = true;
    auto panel = div(h.context(), mk(h.root(), 0),
                     ComponentConfig{}
                         .with_size({pixels(200), pixels(80)})
                         .with_absolute_position(20, 20)
                         .with_flex_direction(FlexDirection::Row)
                         .with_no_wrap()
                         .with_debug_name("margined_panel"));
    div(h.context(), mk(panel.ent(), 0),
        ComponentConfig{}.with_size({pixels(150), pixels(40)}));
    auto child = div(h.context(), mk(panel.ent(), 1),
                     ComponentConfig{}
                         .with_size({pixels(60), pixels(40)})
                         .with_margin(Margin{.left = pixels(10),
                                             .right = pixels(10)})
                         .with_debug_name("margined"));
    const auto &calls = render(h, batched);
    CHECK_APPROX(child.ent().get<UIComponent>().layout_violation.past_right,
                 30.f);
    const auto fills = stripes(calls, kFill);
    CHECK(fills.size() == size_t{1});
    if (fills.size() == 1) {
      CHECK_APPROX(fills[0].rect.x, 220.f);
      CHECK_APPROX(fills[0].rect.width, 30.f);
    }
  }
  {
    // A stripe belongs to its own layer. Painting every violation at the end
    // of the frame would put debug red over a modal, which lies about what's
    // on screen; painting it with the widget would bury it under the next
    // sibling.
    ImmTestHarness h;
    h.begin_frame();
    h.context().theme.show_layout_violations = true;
    const Bar ids = build_find_bar(h);
    (void)ids;
    div(h.context(), mk(h.root(), 1),
        ComponentConfig{}
            .with_size({pixels(400), pixels(200)})
            .with_absolute_position(0, 0)
            .with_render_layer(50)
            .with_custom_background(ColorType{12, 12, 16, 255})
            .with_debug_name("modal"));
    const auto &calls = render(h, batched);
    int stripe_at = -1, modal_at = -1;
    for (size_t i = 0; i < calls.size(); ++i) {
      if (same_colour(calls[i].color, kFill))
        stripe_at = static_cast<int>(i);
      if (calls[i].layer == 50 && modal_at < 0)
        modal_at = static_cast<int>(i);
    }
    CHECK(stripe_at >= 0 && modal_at >= 0);
    CHECK(stripe_at < modal_at);
  }
  {
    // A scroll view holds oversized children on purpose, so layout doesn't
    // warn and the stripe doesn't paint.
    ImmTestHarness h;
    h.begin_frame();
    h.context().theme.show_layout_violations = true;
    auto view = div(h.context(), mk(h.root(), 0),
                    ComponentConfig{}
                        .with_size({pixels(200), pixels(100)})
                        .with_absolute_position(20, 20)
                        .with_overflow(Overflow::Scroll, Axis::Y)
                        .with_debug_name("list"));
    auto rows = div(h.context(), mk(view.ent(), 0),
                    ComponentConfig{}.with_size({pixels(200), pixels(600)}));
    const auto &calls = render(h, batched);
    CHECK(!rows.ent().get<UIComponent>().layout_violation.any());
    CHECK(stripes(calls, kFill).empty());
  }
}

} // namespace

TEST(immediate_overflow_stripe) { check_overflow_stripe(false); }
TEST(batched_overflow_stripe) { check_overflow_stripe(true); }
TEST(immediate_off_and_clean_paint_nothing) {
  check_off_and_clean_paint_nothing(false);
}
TEST(batched_off_and_clean_paint_nothing) {
  check_off_and_clean_paint_nothing(true);
}
TEST(immediate_stripe_persists_and_clears) {
  check_persistence_and_fix(false);
}
TEST(batched_stripe_persists_and_clears) { check_persistence_and_fix(true); }
TEST(immediate_column_and_both_axes) { check_column_and_both_axes(false); }
TEST(batched_column_and_both_axes) { check_column_and_both_axes(true); }
TEST(immediate_wrap_without_overflow) { check_wrap_without_overflow(false); }
TEST(batched_wrap_without_overflow) { check_wrap_without_overflow(true); }
TEST(immediate_padding_layers_and_scroll) {
  check_padding_and_layers(false);
}
TEST(batched_padding_layers_and_scroll) { check_padding_and_layers(true); }

TEST(violations_are_off_by_default) {
  CHECK(!Theme{}.show_layout_violations);
  CHECK(!UIComponent{}.layout_violation.any());
}

int main() { return ui_test::run_registered_tests("layout violations"); }

// rect_test.cpp
// The arithmetic a render pass does after layout hands back a rect. puzzle
// carried a 224-line geometry header with 613 uses because the library had
// only intersect_rects and a per-backend get_collision_rec.

#include "ui_test_harness.h"

using namespace afterhours;
using namespace afterhours::rect;

namespace {
bool same(RectangleType a, RectangleType b) {
  const auto near = [](float x, float y) { return std::abs(x - y) < 0.001f; };
  return near(a.x, b.x) && near(a.y, b.y) && near(a.width, b.width) &&
         near(a.height, b.height);
}
} // namespace

// The field order is the one thing here that can be wrong silently. Ours is
// Padding's {top, left, bottom, right}; puzzle's original is CSS
// {top, right, bottom, left}, so a positional initialiser means something
// different in each. This pins ours so the swap shows up as a failure.
TEST(sides_are_top_left_bottom_right_not_css_order) {
  const RectangleType r{0, 0, 100, 100};
  // 1 off the top, 2 off the left, 3 off the bottom, 4 off the right.
  const auto p = pad(r, Sides{1, 2, 3, 4});
  printf("  pad{1,2,3,4} -> x=%.0f y=%.0f w=%.0f h=%.0f\n", p.x, p.y, p.width,
         p.height);
  CHECK(same(p, RectangleType{2, 1, 94, 96}));

  // Designated initialisers say what they mean whatever the order is.
  CHECK(same(pad(r, Sides{.left = 10}), RectangleType{10, 0, 90, 100}));
  CHECK(same(pad(r, Sides{.right = 10}), RectangleType{0, 0, 90, 100}));
}

// Sides::css takes CSS order {top, right, bottom, left}, so a verbatim move
// from puzzle keeps its meaning: css(1,2,3,4) is top 1, right 2, bottom 3,
// left 4 -- the designated-initialiser Sides below (in field order) and the
// pad/expand results pin that down.
TEST(sides_css_factory_takes_css_order) {
  const RectangleType r{0, 0, 100, 100};
  const auto viaCss = Sides::css(1, 2, 3, 4);
  const Sides designated{.top = 1, .left = 4, .bottom = 3, .right = 2};
  CHECK(viaCss.top == designated.top && viaCss.left == designated.left &&
        viaCss.bottom == designated.bottom && viaCss.right == designated.right);
  CHECK(same(pad(r, viaCss), pad(r, designated)));
  CHECK(same(pad(r, viaCss), RectangleType{4, 1, 94, 96}));
  CHECK(same(expand(r, viaCss), expand(r, designated)));
}

TEST(pad_shrinks_and_expand_grows) {
  const RectangleType r{10, 20, 100, 50};
  CHECK(same(pad(r, 5.f), RectangleType{15, 25, 90, 40}));
  CHECK(same(expand(r, 5.f), RectangleType{5, 15, 110, 60}));
  // Round trip.
  CHECK(same(expand(pad(r, 7.f), 7.f), r));
}

// A pad bigger than the rect must not produce a rect that draws inside out.
TEST(pad_clamps_rather_than_going_negative) {
  const RectangleType r{0, 0, 10, 10};
  const auto p = pad(r, 50.f);
  printf("  over-pad -> w=%.0f h=%.0f\n", p.width, p.height);
  CHECK(p.width == 0.f);
  CHECK(p.height == 0.f);
}

TEST(cuts_return_the_pieces_in_spatial_order) {
  const RectangleType r{0, 0, 200, 100};

  auto [top, below] = cut_top(r, 22.f);
  CHECK(same(top, RectangleType{0, 0, 200, 22}));
  CHECK(same(below, RectangleType{0, 22, 200, 78}));

  auto [above, bottom] = cut_bottom(r, 30.f);
  CHECK(same(above, RectangleType{0, 0, 200, 70}));
  CHECK(same(bottom, RectangleType{0, 70, 200, 30}));

  auto [left, rest] = cut_left(r, 60.f);
  CHECK(same(left, RectangleType{0, 0, 60, 100}));
  CHECK(same(rest, RectangleType{60, 0, 140, 100}));

  auto [start, right] = cut_right(r, 60.f);
  CHECK(same(start, RectangleType{0, 0, 140, 100}));
  CHECK(same(right, RectangleType{140, 0, 60, 100}));
}

// The two halves of a cut have to tile the original exactly, or a layout built
// from repeated cuts drifts.
TEST(a_cut_tiles_the_original_with_no_gap_or_overlap) {
  const RectangleType r{7, 13, 199, 101};
  auto [a, b] = cut_left(r, 55.5f);
  CHECK(a.width + b.width == r.width);
  CHECK(a.x == r.x);
  CHECK(b.x == a.x + a.width);
  CHECK(!overlaps(a, b)); // sharing an edge is not overlapping
}

TEST(cutting_more_than_there_is_leaves_nothing) {
  const RectangleType r{0, 0, 40, 40};
  auto [taken, left] = cut_top(r, 500.f);
  CHECK(same(taken, r));
  CHECK(left.height == 0.f);
}

TEST(align_places_a_box_inside) {
  const RectangleType r{0, 0, 100, 100};
  CHECK(same(align_center(r, 40, 20), RectangleType{30, 40, 40, 20}));
  CHECK(same(align_top(r, 40, 20), RectangleType{30, 0, 40, 20}));
  CHECK(same(align_bottom(r, 40, 20), RectangleType{30, 80, 40, 20}));
  CHECK(same(align_left(r, 40, 20), RectangleType{0, 40, 40, 20}));
  CHECK(same(align_right(r, 40, 20), RectangleType{60, 40, 40, 20}));
}

TEST(contains_and_overlaps) {
  const RectangleType r{0, 0, 100, 100};
  CHECK(contains(r, Vector2Type{50, 50}));
  CHECK(!contains(r, Vector2Type{150, 50}));
  CHECK(overlaps(r, RectangleType{50, 50, 100, 100}));
  CHECK(!overlaps(r, RectangleType{100, 0, 10, 10})); // edge to edge
}

// The repro from the gap report, which needed a geometry header to write.
TEST(the_repro_from_the_report) {
  const RectangleType panel{0, 0, 300, 200};
  auto [header, body] = cut_top(panel, 22.f);
  const auto inner = pad(body, 6.f);
  const auto box = align_center(inner, 64, 36);

  printf("  header %.0fx%.0f, box at %.0f,%.0f\n", header.width, header.height,
         box.x, box.y);
  CHECK(same(header, RectangleType{0, 0, 300, 22}));
  CHECK(same(inner, RectangleType{6, 28, 288, 166}));
  CHECK(same(box, RectangleType{118, 93, 64, 36}));
}

TEST(inset_alias_and_negative_grows) {
  const RectangleType r{10, 20, 100, 50};
  CHECK(same(inset(r, 5.f), pad(r, 5.f)));
  CHECK(same(inset(r, Sides{.left = 3}), pad(r, Sides{.left = 3})));
  CHECK(same(pad(r, -5.f), RectangleType{5, 15, 110, 60}));
  CHECK(same(inset(r, -5.f), expand(r, 5.f)));
}

TEST(cut_always_returns_strip_then_rest_and_reassembles) {
  const RectangleType r{7, 13, 199, 101};
  for (const auto edge :
       {Edge::top, Edge::bottom, Edge::left, Edge::right}) {
    const auto t = cut(r, edge, 40.f);
    CHECK(same(bounding(t.strip, t.rest), r));
    CHECK(!overlaps(t.strip, t.rest));
    CHECK(t.strip.width + t.rest.width == r.width ||
          t.strip.height + t.rest.height == r.height);
  }
  const auto top = cut(r, Edge::top, 40.f);
  CHECK(same(top.strip, RectangleType{7, 13, 199, 40}));
  CHECK(same(top.rest, RectangleType{7, 53, 199, 61}));
  const auto bottom = cut(r, Edge::bottom, 40.f);
  CHECK(same(bottom.strip, RectangleType{7, 74, 199, 40}));
  CHECK(same(bottom.rest, RectangleType{7, 13, 199, 61}));
  const auto right = cut(r, Edge::right, 40.f);
  CHECK(same(right.strip, RectangleType{166, 13, 40, 101}));
  CHECK(same(right.rest, RectangleType{7, 13, 159, 101}));
}

TEST(align_within_corners_exact_and_matches_align_star) {
  const RectangleType r{0, 0, 100, 100};
  CHECK(same(align_within(r, 40, 20, Align::top_left),
             RectangleType{0, 0, 40, 20}));
  CHECK(same(align_within(r, 40, 20, Align::top_right),
             RectangleType{60, 0, 40, 20}));
  CHECK(same(align_within(r, 40, 20, Align::bottom_left),
             RectangleType{0, 80, 40, 20}));
  CHECK(same(align_within(r, 40, 20, Align::bottom_right),
             RectangleType{60, 80, 40, 20}));
  CHECK(same(align_within(r, 40, 20, Align::center), align_center(r, 40, 20)));
  CHECK(same(align_within(r, 40, 20, Align::top), align_top(r, 40, 20)));
  CHECK(same(align_within(r, 40, 20, Align::bottom), align_bottom(r, 40, 20)));
  CHECK(same(align_within(r, 40, 20, Align::left), align_left(r, 40, 20)));
  CHECK(same(align_within(r, 40, 20, Align::right), align_right(r, 40, 20)));
  CHECK(same(align_within(r, RectangleType{0, 0, 40, 20}, Align::center),
             align_center(r, 40, 20)));
}

TEST(intersection_bounding_contains_and_empty) {
  const RectangleType a{0, 0, 100, 100};
  CHECK(same(intersection(a, RectangleType{50, 50, 100, 100}),
             RectangleType{50, 50, 50, 50}));
  CHECK(is_empty(intersection(a, RectangleType{200, 200, 10, 10})));
  CHECK(same(bounding(a, RectangleType{50, 50, 100, 100}),
             RectangleType{0, 0, 150, 150}));
  CHECK(contains(a, RectangleType{10, 10, 50, 50}));
  CHECK(contains(a, a));
  CHECK(!contains(a, RectangleType{90, 90, 50, 50}));
  CHECK(is_empty(RectangleType{0, 0, 0, 10}));
  CHECK(!is_empty(a));
}

TEST(the_fluent_wrapper_is_the_free_functions) {
  const Rect panel{7, 13, 199, 101};
  const RectangleType raw = panel;
  CHECK(same(raw, RectangleType{7, 13, 199, 101}));
  CHECK(Rect(raw) == panel);
  CHECK(Rect{} == Rect(0, 0, 0, 0));
  CHECK(same(panel.pad(6.f), pad(raw, 6.f)));
  CHECK(same(panel.pad(Sides{.left = 3}), pad(raw, Sides{.left = 3})));
  CHECK(same(panel.inset(-2.f), inset(raw, -2.f)));
  CHECK(same(panel.expand(Sides::css(1, 2, 3, 4)),
             expand(raw, Sides::css(1, 2, 3, 4))));
  auto [header, body] = panel.cut_top(22.f);
  CHECK(same(header, cut_top(raw, 22.f).first));
  CHECK(same(body.pad(6.f).align_center(64, 36),
             align_center(pad(cut_top(raw, 22.f).second, 6.f), 64, 36)));
  CHECK(same(panel.cut_bottom(30.f).second, cut_bottom(raw, 30.f).second));
  CHECK(same(panel.cut_left(60.f).first, cut_left(raw, 60.f).first));
  CHECK(same(panel.cut_right(60.f).second, cut_right(raw, 60.f).second));
  const auto take = panel.cut(Edge::right, 40.f);
  CHECK(same(take.strip, cut(raw, Edge::right, 40.f).strip));
  CHECK(take.strip.bounding(take.rest) == panel);
  CHECK(!take.strip.overlaps(take.rest));
  CHECK(same(panel.align_within(40, 20, Align::bottom_right),
             align_within(raw, 40, 20, Align::bottom_right)));
  CHECK(same(panel.align_within(Rect{0, 0, 40, 20}, Align::top),
             align_top(raw, 40, 20)));
  CHECK(same(panel.align_left(40, 20), align_left(raw, 40, 20)));
  CHECK(same(panel.align_right(40, 20), align_right(raw, 40, 20)));
  CHECK(same(panel.align_bottom(40, 20), align_bottom(raw, 40, 20)));
  CHECK(same(panel.with_size(10, 10).with_pos(1, 2).offset(3, 4),
             RectangleType{4, 6, 10, 10}));
  CHECK(panel.center().x == center(raw).x && panel.center().y == center(raw).y);
  CHECK(panel.contains(panel.center()));
  CHECK(panel.contains(panel.pad(10.f)));
  CHECK(!panel.contains(panel.expand(1.f)));
  CHECK(Rect(0, 0, 0, 10).is_empty() && !panel.is_empty());
  CHECK(same(panel.intersection(panel.offset(100, 0)),
             intersection(raw, offset(raw, 100, 0))));
  const auto takes_raw = [](RectangleType r) { return r.width; };
  CHECK(takes_raw(panel.pad(6.f)) == 187.f);
}

int main() { return ui_test::run_registered_tests("rect"); }

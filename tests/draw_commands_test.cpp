// The filter behind expect_drawn / expect_not_drawn.
//
// The command handlers need a running e2e loop, so what is covered here is the
// part that decides yes or no: colour parsing and matching. An assertion that
// cannot fail is worse than no assertion, which is the bug expect_no_text had,
// so the negative cases matter more than the positive ones.

#include <cstdio>

#include "../src/plugins/e2e_testing/draw_commands.h"

using namespace afterhours;
using namespace afterhours::testing::draw_commands;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

int main() {
  ColorType c{};

  check(parse_hex_color("#102030", c), "parses #rrggbb");
  check(c.r == 0x10 && c.g == 0x20 && c.b == 0x30 && c.a == 255,
        "#rrggbb defaults alpha to opaque");
  check(parse_hex_color("#04050607", c), "parses #rrggbbaa");
  check(c.a == 0x07, "#rrggbbaa keeps alpha");

  // A typo must fail the assertion, not quietly match black.
  check(!parse_hex_color("102030", c), "rejects a missing hash");
  check(!parse_hex_color("#abc", c), "rejects a short colour");
  check(!parse_hex_color("", c), "rejects empty");
  check(!parse_hex_color("#gggggg", c), "rejects non-hex");
  check(!parse_hex_color("#1g2030", c), "rejects a hex byte with a bad second digit");
  check(!parse_hex_color("#-12030", c), "rejects a signed hex byte");
  check(!parse_hex_color("#+f2030", c), "rejects a plus-signed hex byte");

  capture::DrawnCall call{"rectangle_outline",
                          RectangleType{1, 2, 3, 4},
                          ColorType{0x10, 0x20, 0x30, 255},
                          "",
                          7,
                          0};

  Filter by_op;
  by_op.op = "rectangle_outline";
  check(by_op.matches(call), "matches on op");

  Filter wrong_op;
  wrong_op.op = "text";
  check(!wrong_op.matches(call), "rejects a different op");

  Filter any_op;
  any_op.op = "any";
  check(any_op.matches(call), "'any' matches every op");

  Filter by_color;
  by_color.op = "rectangle_outline";
  by_color.has_color = true;
  by_color.color = ColorType{0x10, 0x20, 0x30, 255};
  check(by_color.matches(call), "matches on colour");

  // The case hanabi #61 asks for: right shape, wrong colour, must not match.
  Filter near_color = by_color;
  near_color.color = ColorType{0x10, 0x20, 0x31, 255};
  check(!near_color.matches(call), "one channel off does not match");

  Filter alpha_off = by_color;
  alpha_off.color = ColorType{0x10, 0x20, 0x30, 254};
  check(!alpha_off.matches(call), "alpha is part of the colour");

  capture::DrawnCall labelled{
      "text", RectangleType{}, ColorType{}, "Save", 9, 0};
  Filter by_text;
  by_text.op = "text";
  by_text.has_text = true;
  by_text.text = "Save";
  check(by_text.matches(labelled), "matches on text");
  by_text.text = "Sav";
  check(!by_text.matches(labelled), "text is exact, not a prefix");

  // The handlers themselves: position keys are part of the filter, and a
  // malformed count cannot turn an empty frame into a pass.
  {
    using namespace afterhours::testing;
    EntityCollection coll;
    Entity &e = coll.createEntity();
    capture::calls().clear();
    const auto run = [&](auto handler, const char *name,
                         std::vector<std::string> args) {
      PendingE2ECommand cmd;
      cmd.name = name;
      cmd.args = std::move(args);
      handler.for_each_with(e, cmd, 0.f);
      return cmd;
    };
    auto bad_count = run(HandleExpectDrawnCommand{}, "expect_drawn",
                         {"rectangle", "min_count=lots"});
    check(bad_count.is_consumed() && !bad_count.succeeded(),
          "min_count=lots fails on an empty frame");
    auto zero_count = run(HandleExpectDrawnCommand{}, "expect_drawn",
                          {"rectangle", "min_count=0"});
    // Zero is a real count, unlike lots: >= 0 draws is what was asked for.
    check(zero_count.is_consumed() && zero_count.succeeded(),
          "min_count=0 still means at least none");
    auto negative = run(HandleExpectDrawnCommand{}, "expect_drawn",
                        {"rectangle", "min_count=-1"});
    check(negative.is_consumed() && !negative.succeeded(),
          "min_count=-1 fails");
    auto bad_x = run(HandleExpectDrawnCommand{}, "expect_drawn",
                     {"rectangle", "x=left"});
    check(bad_x.is_consumed() && !bad_x.succeeded(), "x=left fails");
    auto bad_tol = run(HandleExpectDrawnCommand{}, "expect_drawn",
                       {"rectangle", "x=1", "tol=nan"});
    check(bad_tol.is_consumed() && !bad_tol.succeeded(), "tol=nan fails");

    capture::calls().push_back(call);  // rectangle_outline at (1,2) 3x4
    auto wrong_place = run(HandleExpectDrawnCommand{}, "expect_drawn",
                           {"rectangle_outline", "x=9999"});
    check(wrong_place.is_retry(),
          "expect_drawn x=9999 does not match a draw at x=1");
    auto right_place = run(HandleExpectDrawnCommand{}, "expect_drawn",
                           {"rectangle_outline", "x=1", "y=2"});
    check(right_place.is_consumed() && right_place.succeeded(),
          "expect_drawn matches the named position");
    auto not_there = run(HandleExpectNotDrawnCommand{}, "expect_not_drawn",
                         {"rectangle_outline", "x=9999"});
    check(not_there.is_consumed() && not_there.succeeded(),
          "expect_not_drawn x=9999 is not contradicted by a draw at x=1");
    auto there = run(HandleExpectNotDrawnCommand{}, "expect_not_drawn",
                     {"rectangle_outline", "x=1"});
    check(there.is_consumed() && !there.succeeded(),
          "expect_not_drawn still fails where the draw is");
    capture::calls().clear();
  }

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  if (failures == 0) std::printf("All checks passed!\n");
  return failures == 0 ? 0 : 1;
}

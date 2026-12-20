// Pixel history and lasso: exact dirty-rectangle restoration, coalescing,
// pruning, and scanline selection on pure CPU buffers.

#include <cmath>
#include <cstdio>
#include <vector>

#include "../src/plugins/pixel_history.h"

using namespace afterhours::canvas;

static int checks = 0;
static int failures = 0;

static void check(bool cond, const char *what) {
  checks++;
  if (!cond) {
    failures++;
    std::printf("  FAIL: %s\n", what);
  }
}

static PixelBuffer patterned(int w = 40, int h = 30) {
  PixelBuffer buffer(w, h);
  for (int y = 0; y < h; y++)
    for (int x = 0; x < w; x++)
      buffer.set_pixel(x, y, {static_cast<std::uint8_t>(x * 5 + 1),
                              static_cast<std::uint8_t>(y * 7 + 2),
                              static_cast<std::uint8_t>(x + y), 255});
  return buffer;
}

// A fast stroke as far as history sees it: one gesture that touches a long
// diagonal between two distant samples. The brush itself is canvas work.
static void draw_diagonal(PixelBuffer &buffer) {
  for (int i = 0; i <= 24; i++) {
    int x = 4 + i;
    int y = 3 + i * 20 / 24;
    for (int dy = 0; dy < 2; dy++)
      for (int dx = 0; dx < 2; dx++)
        buffer.set_pixel(x + dx, y + dy, {200, 30, 30, 255});
  }
}

int main() {
  {
    PixelBuffer buffer = patterned();
    PixelBuffer before = buffer;
    PixelHistory history;
    check(history.begin_edit(buffer, 1), "begin opens an edit");
    draw_diagonal(buffer);
    PixelBuffer after = buffer;
    auto rect = history.finish_edit(buffer);
    check(rect && *rect == PixelRect{4, 3, 26, 22},
          "dirty rectangle is exactly the changed bounds");
    check(history.undo_stack.size() == 1 &&
              history.undo_stack[0].before.size() == 26u * 22 * 4,
          "patch stores the rectangle, not the whole buffer");

    auto undone = history.undo(buffer);
    check(undone && undone->layer == 1 && undone->rect == *rect,
          "undo reports its layer and rectangle");
    check(buffer.rgba == before.rgba,
          "undo restores every byte, inside and outside the rectangle");
    check(!history.undo(buffer), "second undo has nothing to do");
    auto redone = history.redo(buffer);
    check(redone && buffer.rgba == after.rgba, "redo reapplies the stroke");
  }

  {
    PixelBuffer buffer = patterned();
    PixelBuffer before = buffer;
    PixelHistory history;
    for (int frame = 0; frame < 20; frame++) {
      history.begin_edit(buffer);
      buffer.set_pixel(2 + frame, 5, {255, 255, 255, 255});
      buffer.set_pixel(2, 5, {static_cast<std::uint8_t>(frame), 0, 0, 255});
    }
    check(history.finish_edit(buffer).has_value(), "drag finishes");
    check(history.undo_stack.size() == 1,
          "a slider drag coalesces into one undo step");
    check(history.undo(buffer) && buffer.rgba == before.rgba,
          "one undo reverts the whole drag");
    check(!history.begin_edit(PixelBuffer{}), "empty buffer opens no edit");
    history.begin_edit(buffer);
    check(!history.finish_edit(buffer) && history.undo_stack.empty(),
          "an unchanged gesture leaves no entry");
    history.begin_edit(buffer);
    buffer.set_pixel(0, 0, {1, 2, 3, 255});
    history.finish_edit(buffer);
    check(!history.can_redo(), "a new edit clears redo");
  }

  {
    PixelBuffer buffer(20, 20, {0, 0, 0, 255});
    PixelHistory history;
    history.max_entries = 3;
    for (int i = 0; i < 10; i++) {
      history.begin_edit(buffer);
      buffer.set_pixel(i, 0, {255, 0, 0, 255});
      history.finish_edit(buffer);
    }
    check(history.undo_stack.size() == 3, "entry cap prunes oldest edits");
    history.max_entries = 64;
    history.max_bytes = 1;
    history.begin_edit(buffer);
    buffer.set_pixel(15, 15, {255, 0, 0, 255});
    history.finish_edit(buffer);
    check(history.undo_stack.size() == 1,
          "byte cap prunes but keeps the newest edit");
    check(history.undo(buffer) && buffer.pixel(15, 15).r == 0,
          "the kept edit still undoes");
  }

  {
    PixelBuffer buffer(10, 10, {0, 0, 0, 255});
    PixelHistory history;
    history.begin_edit(buffer);
    buffer.set_pixel(1, 1, {9, 9, 9, 255});
    PixelBuffer resized(11, 10, {0, 0, 0, 255});
    check(!history.finish_edit(resized),
          "a resized buffer discards the gesture");
    history.begin_edit(buffer);
    buffer.set_pixel(2, 2, {9, 9, 9, 255});
    check(history.undo(buffer).has_value(),
          "undo finishes an open edit first");
    check(buffer.pixel(2, 2).r == 0 && buffer.pixel(1, 1).r == 9,
          "undo reverts only the open edit");
    PixelBuffer wrong(2, 2);
    check(!history.redo(wrong) && history.redo_stack.size() == 1,
          "a mismatched buffer refuses and keeps the entry");
  }

  {
    PixelBuffer buffer = patterned();
    PixelBuffer before = buffer;
    std::vector<LassoPoint> c_shape = {{5, 5},  {25, 5}, {25, 12}, {13, 12},
                                       {13, 18}, {25, 18}, {25, 25}, {5, 25}};
    auto sel = lift_lasso(buffer, c_shape);
    check(sel.has_value(), "concave loop lifts ink");
    check(buffer.rgba == before.rgba, "lifting alone changes nothing");
    check(sel && sel->contains(20, 8) && sel->contains(20, 21) &&
              sel->contains(8, 15),
          "mask covers both arms and the spine");
    check(sel && !sel->contains(20, 15) && !sel->contains(2, 15),
          "mask leaves the notch and the outside empty");
    check(sel && sel->base.pixel(20, 8).a == 0 &&
              sel->base.pixel(20, 15) == before.pixel(20, 15),
          "base clears lifted ink only");

    PixelRect dirty = move_lasso(buffer, *sel, 6, -3);
    check(!dirty.empty() && buffer.pixel(26, 5) == before.pixel(20, 8),
          "move stamps ink at the offset");
    check(buffer.pixel(20, 8) == before.pixel(14, 11),
          "move clears or restamps the old position from base");
    move_lasso(buffer, *sel, -2, 2);
    cancel_lasso(buffer, *sel);
    check(buffer.rgba == before.rgba,
          "cancel after several moves restores every byte");
    check(move_lasso(buffer, *sel, 3, 3).empty(),
          "a cancelled selection stays dead");
  }

  {
    PixelBuffer buffer(20, 16);
    for (int y = 4; y < 8; y++)
      for (int x = 4; x < 10; x++)
        buffer.set_pixel(x, y, {static_cast<std::uint8_t>(x * 10),
                                static_cast<std::uint8_t>(y * 10), 7, 255});
    PixelBuffer before = buffer;
    std::vector<LassoPoint> loop = {{3, 3}, {11, 3}, {11, 9}, {3, 9}};
    auto sel = lift_lasso(buffer, loop);
    check(sel.has_value(), "box loop lifts the block");
    commit_lasso(buffer, *sel, 13, 10);
    check(buffer.pixel(6, 5).a == 0, "commit clears the origin");
    check(buffer.pixel(17, 14) == before.pixel(4, 4),
          "commit lands the surviving corner");
    check(buffer.pixel(19, 15) == before.pixel(6, 5),
          "commit clips at the right and bottom edges");
    int ink = 0;
    for (std::size_t i = 3; i < buffer.rgba.size(); i += 4)
      ink += buffer.rgba[i] != 0;
    check(ink == 3 * 2, "only the unclipped 3x2 of the block remains");

    std::vector<LassoPoint> tiny = {{0, 0}, {1, 1}};
    check(!lift_lasso(buffer, tiny), "two points select nothing");
    std::vector<LassoPoint> nan_loop = {
        {0, 0}, {10, 0}, {std::nanf(""), 10}};
    check(!lift_lasso(buffer, nan_loop), "a NaN point refuses the loop");
    PixelBuffer empty(20, 16);
    check(!lift_lasso(empty, loop), "a loop around empty space lifts nothing");
    std::vector<LassoPoint> offscreen = {
        {100, 100}, {120, 100}, {120, 120}, {100, 120}};
    check(!lift_lasso(buffer, offscreen), "an offscreen loop lifts nothing");
  }

  std::printf("%d/%d checks passed\n", checks - failures, checks);
  return failures == 0 ? 0 : 1;
}

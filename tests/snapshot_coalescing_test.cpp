#include <cstdio>
#include <string>

#include <afterhours/src/plugins/command_history.h>

using namespace afterhours;

static int checks_run = 0, checks_passed = 0;
static void check(bool cond, const std::string &what) {
  ++checks_run;
  if (cond)
    ++checks_passed;
  else
    fprintf(stderr, "  FAIL: %s\n", what.c_str());
}

struct Theme {
  float radius = 0.f;
  float ring = 0.f;
  int accent = 0;
  bool operator==(const Theme &) const = default;
};

int main() {
  SnapshotHistory<Theme> history;
  Theme current{};
  check(!history.undo(current) && !history.redo(current),
        "an empty history refuses both directions");

  // A drag: sixty frames, each one changed.
  for (int frame = 0; frame < 60; ++frame) {
    const Theme start = current;
    current.radius += 0.01f;
    history.record_edit(start, current, false, "radius");
  }
  check(history.undo_count() == 1 && history.gesture_open(),
        "a slider drag is one undo step");
  const float dragged = current.radius;
  check(history.undo(current) && current.radius == 0.f,
        "undo returns to before the drag, not one frame back");
  check(!history.gesture_open(), "undo closes the gesture");
  check(history.redo(current) && current.radius == dragged,
        "redo puts the whole drag back");

  // A pause is a boundary the person can feel.
  history.record_edit(current, current, false, "radius");
  Theme start = current;
  current.radius = 2.f;
  history.record_edit(start, current, false, "radius");
  check(history.undo_count() == 2, "an unchanged frame breaks the coalescing");

  // No pause, but a different slider.
  start = current;
  current.ring = 5.f;
  history.record_edit(start, current, false, "ring");
  start = current;
  current.ring = 6.f;
  history.record_edit(start, current, false, "ring");
  check(history.undo_count() == 3, "different targets don't merge");
  check(history.undo(current) && current.ring == 0.f && current.radius == 2.f,
        "undoing the second slider leaves the first alone");

  // An import isn't the person's edit, and it must not close their gesture.
  start = current;
  current.accent = 7;
  history.record_edit(start, current, false, "accent");
  const size_t depth = history.undo_count();
  history.record_edit(current, Theme{}, true, "accent");
  check(history.undo_count() == depth && history.gesture_open(),
        "a suppressed frame leaves the gesture untouched");
  check(!history.can_redo(), "a new edit clears redo");

  history.close_gesture();
  start = current;
  current.accent = 9;
  history.record_edit(start, current, false, "accent");
  check(history.undo_count() == depth + 1,
        "close_gesture ends a drag without waiting for a pause");

  // Unnamed targets keep the donor's behaviour: consecutive frames merge.
  SnapshotHistory<int> plain;
  plain.record_edit(0, 1);
  plain.record_edit(1, 2);
  check(plain.undo_count() == 1, "without a target, consecutive frames merge");

  // The cap drops the oldest step, not the newest.
  SnapshotHistory<int> capped(3);
  for (int i = 0; i < 5; ++i) {
    capped.record_edit(i, i + 1);
    capped.record_edit(i + 1, i + 1);
  }
  int value = 5;
  check(capped.undo_count() == 3 && capped.undo_stack.front() == 2,
        "the cap keeps only the newest steps");
  while (capped.undo(value)) {
  }
  check(value == 2, "undo stops at the oldest step that survived");

  // A snapshot with no operator==, which is why Equal is a parameter.
  struct Opaque {
    int r, g, b;
  };
  SnapshotHistory<Opaque, decltype([](const Opaque &a, const Opaque &b) {
                    return a.r == b.r && a.g == b.g && a.b == b.b;
                  })>
      colours;
  colours.record_edit({1, 2, 3}, {1, 2, 3});
  check(colours.undo_count() == 0, "a custom Equal sees an unchanged frame");
  colours.record_edit({1, 2, 3}, {1, 2, 4});
  check(colours.undo_count() == 1, "and a changed one");

  capped.clear();
  check(!capped.can_undo() && !capped.can_redo() && !capped.gesture_open(),
        "clear forgets the gesture too");

  printf("snapshot_coalescing_test: %d/%d\n", checks_passed, checks_run);
  return checks_passed == checks_run ? 0 : 1;
}

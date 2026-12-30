#include "check.h"

#include <afterhours/src/plugins/ui/rounded_corners.h>

#include <cstdio>
#include <string>

// #81: the corner bits were named for the opposite corner. The backends
// (raylib DrawRectangleCustom argument order, sokol fan) share one layout --
// bit 3 = top-left, 2 = top-right, 1 = bottom-left, 0 = bottom-right -- and
// every UI bitset flows to them unchanged, so the named API must agree.

int main() {
  using namespace afterhours::ui::imm;

  {
    RoundedCorners c{std::bitset<4>{}};
    c.top_left(ROUND);
    check(c.get() == std::bitset<4>(0b1000), "top_left sets bit 3 only");
  }
  {
    RoundedCorners c{std::bitset<4>{}};
    c.top_right(ROUND);
    check(c.get() == std::bitset<4>(0b0100), "top_right sets bit 2 only");
  }
  {
    RoundedCorners c{std::bitset<4>{}};
    c.bottom_left(ROUND);
    check(c.get() == std::bitset<4>(0b0010), "bottom_left sets bit 1 only");
  }
  {
    RoundedCorners c{std::bitset<4>{}};
    c.bottom_right(ROUND);
    check(c.get() == std::bitset<4>(0b0001), "bottom_right sets bit 0 only");
  }
  {
    RoundedCorners c;
    check(c.get().all(), "default is all corners rounded");
    c.sharp(TOP_LEFT);
    check(!c.get().test(3) && c.get().count() == 3,
          "sharp(TOP_LEFT) clears the top-left bit");
  }

  return report();
}

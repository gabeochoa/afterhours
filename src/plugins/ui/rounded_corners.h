#pragma once

#include <bitset>

namespace afterhours {

namespace ui {

namespace imm {

// Corner positions in the bitset: 3 top-left, 2 top-right, 1 bottom-left,
// 0 bottom-right, on every backend and every path that reads the bits --
// fills, outlines, uniform borders and gradient polygons. That was worth
// doubting once (the raylib custom rectangle takes its corners
// bottom-right first, and assuming the comments matched produced detached
// corners), so rounded_outline_mask_test now asks all sixteen masks on
// both backends instead of top-left alone. A caller who compensated for a
// backend by swapping bits should stop: the names below are the mapping.
enum CornerPosition {
  TOP_LEFT = 3,
  TOP_RIGHT = 2,
  BOTTOM_LEFT = 1,
  BOTTOM_RIGHT = 0
};

// Corner state
enum CornerState {
  ROUND = true,
  SHARP = false // shorter than NOT_ROUNDED
};

class RoundedCorners {
private:
  std::bitset<4> corners;

public:
  RoundedCorners() : corners(std::bitset<4>().set()) {} // default all rounded
  RoundedCorners(const std::bitset<4> &base) : corners(base) {}

  RoundedCorners &top_left(CornerState state) {
    corners.set(TOP_LEFT, state);
    return *this;
  }

  RoundedCorners &top_right(CornerState state) {
    corners.set(TOP_RIGHT, state);
    return *this;
  }

  RoundedCorners &bottom_left(CornerState state) {
    corners.set(BOTTOM_LEFT, state);
    return *this;
  }

  RoundedCorners &bottom_right(CornerState state) {
    corners.set(BOTTOM_RIGHT, state);
    return *this;
  }

  RoundedCorners &round(CornerPosition corner) {
    corners.set(corner, ROUND);
    return *this;
  }

  RoundedCorners &sharp(CornerPosition corner) {
    corners.set(corner, SHARP);
    return *this;
  }

  RoundedCorners &all_round() {
    corners.set();
    return *this;
  }

  RoundedCorners &all_sharp() {
    corners.reset();
    return *this;
  }

  RoundedCorners &left_round() {
    corners.set(TOP_RIGHT, SHARP);
    corners.set(BOTTOM_RIGHT, SHARP);
    corners.set(TOP_LEFT, ROUND);
    corners.set(BOTTOM_LEFT, ROUND);
    return *this;
  }

  RoundedCorners &right_round() {
    corners.set(TOP_LEFT, SHARP);
    corners.set(BOTTOM_LEFT, SHARP);
    corners.set(TOP_RIGHT, ROUND);
    corners.set(BOTTOM_RIGHT, ROUND);
    return *this;
  }

  RoundedCorners &top_round() {
    corners.set(TOP_LEFT, ROUND);
    corners.set(TOP_RIGHT, ROUND);
    corners.set(BOTTOM_RIGHT, SHARP);
    corners.set(BOTTOM_LEFT, SHARP);
    return *this;
  }

  RoundedCorners &bottom_round() {
    corners.set(TOP_LEFT, SHARP);
    corners.set(TOP_RIGHT, SHARP);
    corners.set(BOTTOM_LEFT, ROUND);
    corners.set(BOTTOM_RIGHT, ROUND);
    return *this;
  }

  RoundedCorners &left_sharp() {
    corners.set(TOP_LEFT, SHARP);
    corners.set(BOTTOM_LEFT, SHARP);
    corners.set(TOP_RIGHT, ROUND);
    corners.set(BOTTOM_RIGHT, ROUND);
    return *this;
  }

  RoundedCorners &right_sharp() {
    corners.set(TOP_RIGHT, SHARP);
    corners.set(BOTTOM_RIGHT, SHARP);
    corners.set(TOP_LEFT, ROUND);
    corners.set(BOTTOM_LEFT, ROUND);
    return *this;
  }

  RoundedCorners &top_sharp() {
    corners.set(TOP_LEFT, SHARP);
    corners.set(TOP_RIGHT, SHARP);
    corners.set(BOTTOM_RIGHT, ROUND);
    corners.set(BOTTOM_LEFT, ROUND);
    return *this;
  }

  RoundedCorners &bottom_sharp() {
    corners.set(TOP_LEFT, ROUND);
    corners.set(TOP_RIGHT, ROUND);
    corners.set(BOTTOM_LEFT, SHARP);
    corners.set(BOTTOM_RIGHT, SHARP);
    return *this;
  }

  // Conversion to bitset
  operator std::bitset<4>() const { return corners; }

  // Get the underlying bitset
  const std::bitset<4> &get() const { return corners; }
};

} // namespace imm

} // namespace ui

} // namespace afterhours

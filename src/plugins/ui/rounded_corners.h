#pragma once

#include <bitset>

namespace afterhours {

namespace ui {

namespace imm {

// Corner positions in the bitset. This layout is the one both backends
// read (raylib's DrawRectangleCustom order, the sokol fan) and every UI
// bitset reaches them unchanged, so the names must match it: bit 3 is
// top-left, not bit 0.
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
  std::bitset<4> chamfered;
  // Untouched corners keep prior with_chamfer_corners.
  std::bitset<4> chamfer_touched;

public:
  RoundedCorners() : corners(std::bitset<4>().set()) {} // default all rounded
  RoundedCorners(const std::bitset<4> &base) : corners(base) {}

  RoundedCorners &chamfer(CornerPosition corner) {
    chamfered.set(corner);
    chamfer_touched.set(corner);
    return *this;
  }
  RoundedCorners &chamfer_left() {
    return chamfer(TOP_LEFT).chamfer(BOTTOM_LEFT);
  }
  RoundedCorners &all_chamfer() {
    chamfered.set();
    chamfer_touched.set();
    return *this;
  }
  RoundedCorners &clear_chamfer() {
    chamfered.reset();
    chamfer_touched.set();
    return *this;
  }
  const std::bitset<4> &get_chamfered() const { return chamfered; }
  const std::bitset<4> &get_chamfer_touched() const { return chamfer_touched; }
  bool has_explicit_chamfer() const { return chamfer_touched.any(); }
  RoundedCorners &top_left(CornerState state) {
    return state == SHARP ? sharp(TOP_LEFT) : round(TOP_LEFT);
  }

  RoundedCorners &top_right(CornerState state) {
    return state == SHARP ? sharp(TOP_RIGHT) : round(TOP_RIGHT);
  }

  RoundedCorners &bottom_left(CornerState state) {
    return state == SHARP ? sharp(BOTTOM_LEFT) : round(BOTTOM_LEFT);
  }

  RoundedCorners &bottom_right(CornerState state) {
    return state == SHARP ? sharp(BOTTOM_RIGHT) : round(BOTTOM_RIGHT);
  }

  RoundedCorners &round(CornerPosition corner) {
    corners.set(corner, ROUND);
    return *this;
  }

  RoundedCorners &sharp(CornerPosition corner) {
    corners.set(corner, SHARP);
    chamfered.reset(corner);
    chamfer_touched.set(corner);
    return *this;
  }

  RoundedCorners &all_round() {
    corners.set();
    return *this;
  }

  RoundedCorners &all_sharp() {
    corners.reset();
    chamfered.reset();
    chamfer_touched.set();
    return *this;
  }

  RoundedCorners &left_round() {
    sharp(TOP_RIGHT);
    sharp(BOTTOM_RIGHT);
    corners.set(TOP_LEFT, ROUND);
    corners.set(BOTTOM_LEFT, ROUND);
    return *this;
  }

  RoundedCorners &right_round() {
    sharp(TOP_LEFT);
    sharp(BOTTOM_LEFT);
    corners.set(TOP_RIGHT, ROUND);
    corners.set(BOTTOM_RIGHT, ROUND);
    return *this;
  }

  RoundedCorners &top_round() {
    corners.set(TOP_LEFT, ROUND);
    corners.set(TOP_RIGHT, ROUND);
    sharp(BOTTOM_RIGHT);
    sharp(BOTTOM_LEFT);
    return *this;
  }

  RoundedCorners &bottom_round() {
    sharp(TOP_LEFT);
    sharp(TOP_RIGHT);
    corners.set(BOTTOM_LEFT, ROUND);
    corners.set(BOTTOM_RIGHT, ROUND);
    return *this;
  }

  RoundedCorners &left_sharp() {
    sharp(TOP_LEFT);
    sharp(BOTTOM_LEFT);
    corners.set(TOP_RIGHT, ROUND);
    corners.set(BOTTOM_RIGHT, ROUND);
    return *this;
  }

  RoundedCorners &right_sharp() {
    sharp(TOP_RIGHT);
    sharp(BOTTOM_RIGHT);
    corners.set(TOP_LEFT, ROUND);
    corners.set(BOTTOM_LEFT, ROUND);
    return *this;
  }

  RoundedCorners &top_sharp() {
    sharp(TOP_LEFT);
    sharp(TOP_RIGHT);
    corners.set(BOTTOM_RIGHT, ROUND);
    corners.set(BOTTOM_LEFT, ROUND);
    return *this;
  }

  RoundedCorners &bottom_sharp() {
    corners.set(TOP_LEFT, ROUND);
    corners.set(TOP_RIGHT, ROUND);
    sharp(BOTTOM_LEFT);
    sharp(BOTTOM_RIGHT);
    return *this;
  }

  // Conversion to bitset
  operator std::bitset<4>() const { return corners; }

  // Get the underlying bitset
  const std::bitset<4> &get() const { return corners; }
};

} // namespace imm

// Unscoped enums: ui::CornerPosition::TOP_LEFT is the spelling that works.
using imm::CornerPosition;
using imm::CornerState;
using imm::RoundedCorners;

} // namespace ui

} // namespace afterhours

#pragma once

// The components kart's RFC asked to share, minus the one that isn't
// shareable. Of the four it named, only CollisionConfig ever made it into
// the library (src/plugins/collision.h); these three stayed in
// kart's src/components.h.
//
// Be clear about the evidence, though: kart is the only known consumer of
// any of this, and the inventory marked the whole row park-able for exactly
// that reason. What argues for moving them anyway is that two of the three
// carry logic a second game would otherwise rewrite slightly wrong, and
// kart's versions already have the bugs to prove it. Nothing here registers
// systems or runs per frame, so including the header costs a game that
// doesn't use it nothing.
//
// HasLabels isn't here on purpose. Its LabelType is StaticText,
// VelocityText or AccelerationText, and kart's RenderLabels resolves the
// last two through its own Transform -- is_reversing(), speed(),
// accel * accel_mult -- then positions them as fractions of the car rect.
// Stripping that out leaves a vector of strings with offsets and no logic at
// all, and kart couldn't adopt the result without reintroducing its enum.
// The library's label is WorldLabel. If a second game wants 2D fractional
// labels, that's the time to design one from both.
//
//   auto &colors = entity.addComponent<ManagesAvailableColors>();
//   std::optional<Color> c = colors.claim(entity.id);
//   entity.addComponent<CanWrapAround>(50.f);
//   transform.position = wrap.wrap(transform.position, viewport);
//   entity.addComponent<TeamID>(0);

#include <cstddef>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "../core/base_component.h"
#include "color.h"

namespace afterhours {

// Hands out palette colours to owners and takes them back, so eight players
// don't share a colour and a leaving player's colour becomes available
// again. Kart keys it by entity id and keeps one as a singleton; the key is
// just a number here.
//
// The donor returned a bare Color and, when the palette ran out, handed back
// colors[0] while marking it used by the new owner too. Two players then
// owned one colour, and whichever left first freed it out from under the
// other. Rotating colours in a full lobby did the same thing. So every
// claim here returns an optional, a colour has exactly one owner, and
// running out is something the caller decides about.
struct ManagesAvailableColors : BaseComponent {
  // Kart's eight, spelled as values rather than raylib's colour macros so
  // the palette is the same on every backend.
  static std::vector<Color> default_palette() {
    return {
        {0, 121, 241, 255},   // blue
        {255, 161, 0, 255},   // orange
        {200, 122, 255, 255}, // purple
        {102, 191, 255, 255}, // sky blue
        {0, 117, 44, 255},    // dark green
        {211, 176, 131, 255}, // beige
        {190, 33, 55, 255},   // maroon
        {255, 203, 0, 255},   // gold
    };
  }

  ManagesAvailableColors() : ManagesAvailableColors(default_palette()) {}
  explicit ManagesAvailableColors(std::vector<Color> palette)
      : palette_(std::move(palette)), used_(palette_.size(), 0) {}

  [[nodiscard]] const std::vector<Color> &palette() const { return palette_; }
  [[nodiscard]] std::size_t available_count() const {
    std::size_t free = 0;
    for (char u : used_)
      free += u ? 0 : 1;
    return free;
  }
  [[nodiscard]] bool any_available() const { return available_count() > 0; }

  [[nodiscard]] std::optional<Color> color_for(std::size_t owner) const {
    const auto it = users_.find(owner);
    return it == users_.end() ? std::nullopt
                              : std::optional<Color>{palette_[it->second]};
  }

  // What claim() would hand out, without taking it. Kart paints empty lobby
  // slots with this.
  [[nodiscard]] std::optional<Color> peek_next(std::size_t start = 0) const {
    const auto index = next_free(start);
    return index ? std::optional<Color>{palette_[*index]} : std::nullopt;
  }

  // The owner's colour, claiming the next free one at or after `start` if
  // they don't have one yet. Asking twice gives the same colour, which is
  // what lets callers ask during setup without tracking it themselves.
  std::optional<Color> claim(std::size_t owner, std::size_t start = 0) {
    if (const auto existing = color_for(owner))
      return existing;
    const auto index = next_free(start);
    if (!index)
      return std::nullopt;
    used_[*index] = 1;
    users_[owner] = *index;
    return palette_[*index];
  }

  // Move the owner to the next free colour, wrapping around the palette.
  // In a full lobby they keep the colour they have rather than trading it
  // for somebody else's, and an owner with nothing to rotate from just
  // claims one.
  std::optional<Color> claim_next(std::size_t owner) {
    const auto it = users_.find(owner);
    if (it == users_.end())
      return claim(owner);
    const std::size_t current = it->second;
    // Their own colour stays marked used through the search, so the search
    // can't hand it straight back.
    const auto index = next_free(current + 1);
    if (!index)
      return palette_[current];
    used_[current] = 0;
    used_[*index] = 1;
    it->second = *index;
    return palette_[*index];
  }

  bool release(std::size_t owner) {
    const auto it = users_.find(owner);
    if (it == users_.end())
      return false;
    used_[it->second] = 0;
    users_.erase(it);
    return true;
  }

  void release_all() {
    users_.clear();
    used_.assign(palette_.size(), 0);
  }

private:
  // First free index at or after `start`, wrapping. `start` past the end is
  // fine, which matters when a caller passes a slot number.
  [[nodiscard]] std::optional<std::size_t>
  next_free(std::size_t start) const {
    for (std::size_t i = 0; i < palette_.size(); i++) {
      const std::size_t index = (start + i) % palette_.size();
      if (!used_[index])
        return index;
    }
    return std::nullopt;
  }

  std::vector<Color> palette_;
  std::vector<char> used_;
  std::map<std::size_t, std::size_t> users_; // owner to palette index
};

// Where a point lands after wrapping around a rectangle, once it's gone
// `padding` past an edge. Inside that margin nothing moves, so an entity
// can be partly off-screen without teleporting.
//
// This wraps a point, and it wraps once. Kart tests its transform's rect
// origin and assigns the position, which only agree because of how that
// transform defines rect(); pass whichever point you actually mean. A point
// ten screens away lands just past the opposite edge rather than at its
// modulo, since wrapping is for things that drove off, not for teleporting.
// A rectangle with no area wraps nothing, and negative padding counts as 0.
[[nodiscard]] inline Vector2Type wrap_position(Vector2Type position,
                                               RectangleType bounds,
                                               float padding) {
  const float pad = padding > 0.f ? padding : 0.f;
  if (bounds.width > 0.f) {
    if (position.x > bounds.x + bounds.width + pad)
      position.x = bounds.x - pad;
    else if (position.x < bounds.x - pad)
      position.x = bounds.x + bounds.width + pad;
  }
  if (bounds.height > 0.f) {
    if (position.y > bounds.y + bounds.height + pad)
      position.y = bounds.y - pad;
    else if (position.y < bounds.y - pad)
      position.y = bounds.y + bounds.height + pad;
  }
  return position;
}

// Marks an entity whose position should wrap around the play area, and
// carries how far past an edge it may go first. The system stays in the game,
// because what the bounds are isn't something a component can know: kart
// wraps around the camera viewport when there's a camera and the screen
// otherwise, and it also checks whether the entity should be culled instead.
struct CanWrapAround : BaseComponent {
  float padding = 50.f;

  CanWrapAround() = default;
  explicit CanWrapAround(float padding_in) : padding(padding_in) {}

  [[nodiscard]] Vector2Type wrap(Vector2Type position,
                                 RectangleType bounds) const {
    return wrap_position(position, bounds, padding);
  }
  // True when wrap() would move it. Useful for the things a game does on a
  // wrap that aren't the move itself, like clearing a trail.
  [[nodiscard]] bool is_outside(Vector2Type position,
                                RectangleType bounds) const {
    const Vector2Type wrapped = wrap(position, bounds);
    return wrapped.x != position.x || wrapped.y != position.y;
  }
};

// Which team an entity plays for, -1 for none. This is the thinnest of the
// three and it earns its place mostly by making "no team" one agreed value:
// kart compares team_id against 0 and 1 in a dozen places, and a plain
// equality check between two unaffiliated entities would call them teammates.
struct TeamID : BaseComponent {
  int team_id = -1;

  TeamID() = default;
  explicit TeamID(int id) : team_id(id) {}

  [[nodiscard]] bool has_team() const { return team_id >= 0; }
  // Two entities with no team aren't on the same team.
  [[nodiscard]] bool same_team(const TeamID &other) const {
    return has_team() && team_id == other.team_id;
  }
  // Both have a team and they differ. Unaffiliated isn't opposed either.
  [[nodiscard]] bool opposing(const TeamID &other) const {
    return has_team() && other.has_team() && team_id != other.team_id;
  }
};

} // namespace afterhours

#pragma once

// Kart labels stay game-side: velocity/acceleration text needs its Transform; use WorldLabel here.

#include <cstddef>
#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "../core/base_component.h"
#include "color.h"

namespace afterhours {

// One owner per colour; exhaustion is nullopt, never a shared fallback.
struct ManagesAvailableColors : BaseComponent {
  // Values, not backend colour macros.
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
    return palette_.size() - users_.size();
  }
  [[nodiscard]] bool any_available() const { return available_count() > 0; }

  [[nodiscard]] std::optional<Color> color_for(std::size_t owner) const {
    const auto it = users_.find(owner);
    return it == users_.end() ? std::nullopt
                              : std::optional<Color>{palette_[it->second]};
  }

  [[nodiscard]] std::optional<Color> peek_next(std::size_t start = 0) const {
    const auto index = next_free(start);
    return index ? std::optional<Color>{palette_[*index]} : std::nullopt;
  }

  // Existing owners keep their colour.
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

  // Full palette keeps current; it stays used during the search.
  std::optional<Color> claim_next(std::size_t owner) {
    const auto it = users_.find(owner);
    if (it == users_.end())
      return claim(owner);
    const std::size_t current = it->second;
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

// A point wraps once past padding, not modulo; empty axes stay, negative padding is 0.
[[nodiscard]] inline Vector2Type wrap_position(Vector2Type position,
                                               RectangleType bounds,
                                               float padding) {
  const float pad = padding > 0.f ? padding : 0.f;
  const auto axis = [pad](float value, float start, float size) {
    if (size <= 0.f)
      return value;
    if (value > start + size + pad)
      return start - pad;
    if (value < start - pad)
      return start + size + pad;
    return value;
  };
  return {axis(position.x, bounds.x, bounds.width),
          axis(position.y, bounds.y, bounds.height)};
}

// Bounds and culling stay game-side.
struct CanWrapAround : BaseComponent {
  float padding = 50.f;

  CanWrapAround() = default;
  explicit CanWrapAround(float padding_in) : padding(padding_in) {}

  [[nodiscard]] Vector2Type wrap(Vector2Type position,
                                 RectangleType bounds) const {
    return wrap_position(position, bounds, padding);
  }
  [[nodiscard]] bool is_outside(Vector2Type position,
                                RectangleType bounds) const {
    const Vector2Type wrapped = wrap(position, bounds);
    return wrapped.x != position.x || wrapped.y != position.y;
  }
};

// -1 is no team; unaffiliated entities are neither teammates nor opponents.
struct TeamID : BaseComponent {
  int team_id = -1;

  TeamID() = default;
  explicit TeamID(int id) : team_id(id) {}

  [[nodiscard]] bool has_team() const { return team_id >= 0; }
  [[nodiscard]] bool same_team(const TeamID &other) const {
    return has_team() && team_id == other.team_id;
  }
  [[nodiscard]] bool opposing(const TeamID &other) const {
    return has_team() && other.has_team() && team_id != other.team_id;
  }
};

}

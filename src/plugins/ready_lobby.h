#pragma once

// Transport, identity, selection, countdowns, and drawing stay game-side; all-ready is an edge.

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace afterhours {

template <std::size_t N> class ReadyLobby {
  static_assert(N > 0, "a lobby with no slots can never be ready");

public:
  struct Slot {
    bool occupied = false;
    bool ready = false;
    std::string label;
  };

  enum class Activity { Empty, Browsing, Ready };

  explicit ReadyLobby(std::size_t min_players = N,
                      std::function<void()> on_all_ready = {})
      : min_players_(min_players == 0 ? 1
                                      : (min_players > N ? N : min_players)),
        on_all_ready_(std::move(on_all_ready)) {}

  void set_on_all_ready(std::function<void()> callback) {
    on_all_ready_ = std::move(callback);
  }

  std::optional<std::size_t> join(std::string_view label = {}) {
    for (std::size_t i = 0; i < N; ++i)
      if (join_at(i, label))
        return i;
    return std::nullopt;
  }

  bool join_at(std::size_t slot, std::string_view label = {}) {
    if (slot >= N || slots_[slot].occupied)
      return false;
    slots_[slot] = Slot{true, false, std::string(label)};
    publish_edge();
    return true;
  }

  bool leave(std::size_t slot) {
    if (slot >= N || !slots_[slot].occupied)
      return false;
    slots_[slot] = Slot{};
    // Leaving can complete the lobby.
    publish_edge();
    return true;
  }

  bool set_ready(std::size_t slot, bool ready) {
    if (slot >= N || !slots_[slot].occupied)
      return false;
    slots_[slot].ready = ready;
    publish_edge();
    return true;
  }

  std::optional<bool> toggle_ready(std::size_t slot) {
    if (slot >= N || !slots_[slot].occupied)
      return std::nullopt;
    set_ready(slot, !slots_[slot].ready);
    return slots_[slot].ready;
  }

  void reset_ready() {
    for (Slot &slot : slots_)
      slot.ready = false;
    was_all_ready_ = false;
  }

  void clear() {
    slots_ = {};
    was_all_ready_ = false;
  }

  [[nodiscard]] static constexpr std::size_t capacity() { return N; }
  [[nodiscard]] std::size_t min_players() const { return min_players_; }
  [[nodiscard]] const std::array<Slot, N> &slots() const { return slots_; }

  [[nodiscard]] std::optional<Slot> slot(std::size_t index) const {
    return index < N ? std::optional<Slot>{slots_[index]} : std::nullopt;
  }

  [[nodiscard]] Activity activity(std::size_t index) const {
    if (index >= N || !slots_[index].occupied)
      return Activity::Empty;
    return slots_[index].ready ? Activity::Ready : Activity::Browsing;
  }

  [[nodiscard]] bool can_browse(std::size_t index) const {
    return activity(index) == Activity::Browsing;
  }

  [[nodiscard]] std::size_t player_count() const {
    std::size_t count = 0;
    for (const Slot &slot : slots_)
      count += slot.occupied ? 1 : 0;
    return count;
  }

  [[nodiscard]] std::size_t ready_count() const {
    std::size_t count = 0;
    for (const Slot &slot : slots_)
      count += slot.occupied && slot.ready ? 1 : 0;
    return count;
  }

  [[nodiscard]] bool full() const { return player_count() == N; }

  [[nodiscard]] bool all_ready() const {
    return player_count() >= min_players_ &&
           ready_count() == player_count();
  }

  // Includes empty seats below the minimum.
  [[nodiscard]] std::size_t waiting_for() const {
    const std::size_t players = player_count();
    const std::size_t unready = players - ready_count();
    const std::size_t missing =
        players < min_players_ ? min_players_ - players : 0;
    return unready + missing;
  }

private:
  void publish_edge() {
    const bool now = all_ready();
    const bool edge = now && !was_all_ready_;
    was_all_ready_ = now;
    // Settle state before callback.
    if (edge && on_all_ready_)
      on_all_ready_();
  }

  std::array<Slot, N> slots_{};
  std::size_t min_players_;
  std::function<void()> on_all_ready_;
  bool was_all_ready_ = false;
};

}

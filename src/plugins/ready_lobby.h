#pragma once

// Ready-up lobby slots, without a network or a screen.
//
// Pumpkin gap X, deferred by the physics2d PR because it needed lobby
// design rather than math. The design is small: N slots, a player in a
// slot is either browsing or ready, and the moment enough players are
// present and every present player is ready, the game is told once.
//
// What stays out: transport (afterhours-online owns peers), peer ids,
// names as identity (a label here is display text, duplicates allowed),
// character or map selection, countdowns, and drawing. A game maps its
// peers to slot numbers and sends ready changes however its protocol
// already works; this owns the part that is identical everywhere and
// easy to get subtly wrong -- especially that all-ready is an edge, so
// a lobby that stays ready does not start the match every frame, and a
// player who unreadies and readies again is a new edge.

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

  // min_players defaults to a full lobby, which is a two-player game's
  // rule. A four-slot game that starts at two says so. Values outside
  // 1..N are clamped rather than making an unstartable lobby.
  explicit ReadyLobby(std::size_t min_players = N,
                      std::function<void()> on_all_ready = {})
      : min_players_(min_players == 0 ? 1
                                      : (min_players > N ? N : min_players)),
        on_all_ready_(std::move(on_all_ready)) {}

  void set_on_all_ready(std::function<void()> callback) {
    on_all_ready_ = std::move(callback);
  }

  // First free slot, browsing. nullopt when full: capacity is an answer
  // the caller turns into its own Bye, not an exception.
  std::optional<std::size_t> join(std::string_view label = {}) {
    for (std::size_t i = 0; i < N; ++i) {
      if (slots_[i].occupied)
        continue;
      slots_[i] = Slot{true, false, std::string(label)};
      publish_edge();
      return i;
    }
    return std::nullopt;
  }

  // Claim a specific slot (a peer rejoining its side, a local player
  // choosing a seat). False when out of range or occupied.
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
    // Leaving can complete the lobby: the one unready player was the
    // thing everybody was waiting for.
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

  // Returns the new state, or nullopt for an empty or missing slot.
  std::optional<bool> toggle_ready(std::size_t slot) {
    if (slot >= N || !slots_[slot].occupied)
      return std::nullopt;
    set_ready(slot, !slots_[slot].ready);
    return slots_[slot].ready;
  }

  // Next match, same people. Nobody is kicked for winning.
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

  // Browse-while-unready, spelled as a question a menu can ask: menus,
  // character select, and settings stay open until this player readies,
  // not until somebody else does.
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

  // How many more ready players a start needs, counting empty seats a
  // short lobby still has to fill. For "waiting for 1 more" text that
  // does not lie when the lobby is below its minimum.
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
    // State is settled before the callback, so a game that readies or
    // kicks somebody from inside it sees a consistent lobby.
    if (edge && on_all_ready_)
      on_all_ready_();
  }

  std::array<Slot, N> slots_{};
  std::size_t min_players_;
  std::function<void()> on_all_ready_;
  bool was_all_ready_ = false;
};

} // namespace afterhours

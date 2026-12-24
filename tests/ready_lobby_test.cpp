#include <afterhours/src/plugins/ready_lobby.h>

#include <cstdio>

using namespace afterhours;

static int checks = 0;
static int failures = 0;
static void check(bool cond, const char *what) {
  ++checks;
  if (!cond) {
    ++failures;
    std::printf("  FAIL: %s\n", what);
  }
}

int main() {
  int starts = 0;
  ReadyLobby<2> lobby(2, [&] { starts++; });
  check(!lobby.all_ready() && lobby.waiting_for() == 2,
        "an empty lobby waits for everybody");
  const auto a = lobby.join("Slime");
  const auto b = lobby.join("Pumpkin");
  check(a == 0 && b == 1 && lobby.full(), "first free slots, in order");
  check(!lobby.join("Third"), "a full lobby says no, it does not throw");
  check(lobby.can_browse(0) && lobby.can_browse(1),
        "both players browse while unready");

  lobby.set_ready(0, true);
  check(!lobby.can_browse(0) && lobby.can_browse(1),
        "readying closes your own menus, not theirs");
  check(lobby.waiting_for() == 1 && starts == 0, "one more to wait for");
  lobby.set_ready(1, true);
  check(lobby.all_ready() && starts == 1, "all ready fires once");
  lobby.set_ready(1, true);
  lobby.set_ready(0, true);
  check(starts == 1, "staying ready does not start the match again");

  lobby.set_ready(1, false);
  check(!lobby.all_ready() && lobby.can_browse(1),
        "unreadying reopens browsing");
  check(lobby.toggle_ready(1) == true && starts == 2,
        "readying again is a new edge");

  lobby.reset_ready();
  check(lobby.player_count() == 2 && lobby.ready_count() == 0,
        "next match keeps the people");
  lobby.set_ready(0, true);
  lobby.set_ready(1, true);
  check(starts == 3, "and can start again");

  // Leaving can be the thing that completes a lobby.
  int party_starts = 0;
  ReadyLobby<4> party(2, [&] { party_starts++; });
  party.join("a");
  party.join("b");
  party.join("c");
  party.set_ready(0, true);
  party.set_ready(1, true);
  check(party_starts == 0 && party.waiting_for() == 1,
        "above the minimum, an unready player still blocks");
  party.leave(2);
  check(party.all_ready() && party_starts == 1,
        "the unready player leaving starts it");
  check(party.join("d") == 2, "and their slot is the next one handed out");
  check(!party.all_ready(), "a browsing newcomer blocks again");

  ReadyLobby<4> short_lobby(3);
  short_lobby.join();
  short_lobby.set_ready(0, true);
  check(!short_lobby.all_ready() && short_lobby.waiting_for() == 2,
        "waiting counts empty seats below the minimum, not just unready");
  check(short_lobby.join_at(3, "seat") && !short_lobby.join_at(3),
        "a specific seat can be claimed once");
  check(!short_lobby.join_at(4) && !short_lobby.leave(4) &&
            !short_lobby.set_ready(4, true) && !short_lobby.toggle_ready(1),
        "missing and empty slots are answers, not crashes");
  check(short_lobby.activity(1) == ReadyLobby<4>::Activity::Empty &&
            short_lobby.activity(3) == ReadyLobby<4>::Activity::Browsing,
        "activity names each state");

  check(ReadyLobby<4>(0).min_players() == 1 &&
            ReadyLobby<4>(99).min_players() == 4,
        "an impossible minimum clamps instead of never starting");
  ReadyLobby<1> solo;
  solo.join();
  solo.set_ready(0, true);
  check(solo.all_ready(), "a one-slot lobby works");
  solo.clear();
  check(solo.player_count() == 0 && !solo.all_ready(), "clear empties it");

  std::printf("ready_lobby_test: %d/%d checks passed\n", checks - failures,
              checks);
  return failures > 0 ? 1 : 0;
}

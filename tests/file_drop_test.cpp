
#include <afterhours/src/file_drop.h>

#include <cstdio>
#include <string>
#include <vector>

static int failures = 0;
static void check(bool ok, const char *name) {
  printf("%s: %s\n", name, ok ? "ok" : "FAIL");
  if (!ok)
    failures++;
}

int main() {
  using namespace afterhours::file_drop;

  clear();
  push_dropped_files({"/tmp/a.png", "/tmp/b.png"});
  check(take_dropped_files().empty(), "disabled drop delivers nothing");
  check(!enabled(), "disabled by default");

  set_enabled(true);
  push_dropped_files({"/tmp/a.png", "/tmp/b.png", "/tmp/c.txt"});
  push_dropped_files({"/tmp/d.png"});
  const std::vector<std::string> expected = {"/tmp/a.png", "/tmp/b.png",
                                             "/tmp/c.txt", "/tmp/d.png"};
  check(take_dropped_files() == expected, "injected drops keep path order");
  check(take_dropped_files().empty(), "take drains the queue");

  push_dropped_files({});
  check(take_dropped_files().empty(), "empty drop queues nothing");

  // Events: the sequence a destination sends, and what a frame that was
  // busy does to it.
  check(support() == Support::PathsOnly,
        "no destination installed is said, not discovered");
  check(events().size() == 2,
        "injected paths are performed events too, once each");
  Event entered;
  entered.type = EventType::Entered;
  entered.x = 10.f;
  entered.y = 20.f;
  entered.has_point = true;
  entered.types = {"public.file-url"};
  entered.count = 2;
  push_event(entered);
  for (int i = 0; i < 50; i++) {
    Event moved = entered;
    moved.type = EventType::Moved;
    moved.x = static_cast<float>(i);
    push_event(moved);
  }
  check(hover().has_value() && hover()->x == 49.f,
        "the hover is where the pointer is now");
  auto queued = events();
  check(queued.size() == 2 && queued[1].type == EventType::Moved &&
            queued[1].x == 49.f,
        "fifty pointer samples coalesce into the last move");
  Event done;
  done.type = EventType::Performed;
  done.has_point = true;
  done.paths = {"/tmp/a.png"};
  done.images = {{"public.png", {1, 2, 3}}};
  push_event(done);
  check(!hover().has_value(), "performing puts the highlight out");
  check(take_dropped_files().size() == 1,
        "a performed event feeds the path queue an older app reads");
  check(events().size() == 1, "and is still there for the app reading events");

  // An app that never drains must not accumulate a session of image bytes.
  for (int i = 0; i < 100; i++) {
    Event gesture;
    gesture.type = EventType::Cancelled;
    push_event(gesture);
  }
  check(events().size() == detail::MAX_QUEUED_EVENTS,
        "the queue is bounded by gestures");

  set_enabled(false);
  push_dropped_files({"/tmp/a.png"});
  push_event(entered);
  check(take_dropped_files().empty(), "disabling drops delivery again");
  check(events().empty() && !hover().has_value(),
        "events and the hover with it");

  clear();
  return failures == 0 ? 0 : 1;
}

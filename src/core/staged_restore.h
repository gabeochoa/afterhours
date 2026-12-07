#pragma once

#include <utility>

#include "entity_collection.h"

namespace afterhours {

// Build a candidate world in staging(), validate it whole, then commit by
// swapping it into the live collection. Until commit the live world is
// untouched, so a failed validation or a throwing build discards cleanly.
//
// Commit replaces the live contents entirely: permanent entities and
// unmerged temp entities of the old world go with it, staged temp entities
// are merged first, and permanency travels with the staged world. Live
// configuration survives (index registrations, max_pool_size_); caches
// rebuild, and version/session_generation advance monotonically. No handle
// from either world survives commit, staged handles included: re-derive
// handles with handle_for() afterwards.
class StagedRestore {
public:
  EntityCollection &staging() { return stage; }
  const EntityCollection &staging() const { return stage; }
  bool committed() const { return is_committed; }

  // Best-effort teardown, and noexcept: after a commit the swap has already
  // happened, so a throwing cleanup must not turn success into a reported
  // failure. Whatever a failed teardown leaves behind is released when
  // the staging collection itself is destroyed.
  void discard() noexcept {
    try {
      stage.delete_all_entities_NO_REALLY_I_MEAN_ALL();
    } catch (...) {
    }
  }

  bool commit(EntityCollection &live) {
    return commit_if(live, [](EntityCollection &) { return true; });
  }

  template <typename Validate>
  bool commit_if(EntityCollection &live, Validate &&validate) {
    if (is_committed)
      return false;
    stage.merge_entity_arrays();
    if (!validate(stage))
      return false;
    live.swap_contents(stage);
    // Past the point of no return: discard() is noexcept, so nothing below
    // can report this commit as failed.
    is_committed = true;
    discard();
    return true;
  }

private:
  EntityCollection stage;
  bool is_committed = false;
};

template <typename Build, typename Validate>
bool staged_restore(EntityCollection &live, Build &&build,
                    Validate &&validate) {
  StagedRestore restore;
  try {
    build(restore.staging());
    return restore.commit_if(live, std::forward<Validate>(validate));
  } catch (...) {
    return false;
  }
}

template <typename Build>
bool staged_restore(EntityCollection &live, Build &&build) {
  return staged_restore(live, std::forward<Build>(build),
                        [](EntityCollection &) { return true; });
}

}

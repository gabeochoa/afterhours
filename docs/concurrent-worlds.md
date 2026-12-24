# Concurrent worlds

Several worlds may simulate at the same time in one process. Each world belongs
to one thread while that thread works on it, and that's the whole model — the
library doesn't parallelise a single collection, and it won't stop you from
touching one collection from two threads and corrupting it.

`examples/catalog/core/two_world_server` is the shape to copy: a match owns its
collection and its systems, its thread binds the collection before running
anything, and plain values cross threads after a join.

## The rules

**One owning thread per collection.** Everything on `EntityCollection` counts,
including the reads that look innocent. Queries and indexes keep mutable caches,
so `EntityQuery(world).gen()` and `world.indexed<...>(...)` write to the
collection even through a const reference. Handles, entity references, and
component pointers belong to the owning thread too; send values across threads,
not `Entity &`.

**Bind before you run.** Systems, merges, cleanup, and singletons resolve
through the thread-local default collection, so a thread that skips the binding
quietly works on the shared default world instead of its own:

```cpp
EntityHelper::ScopedCollection binding(match.world);
match.systems.run(dt);
```

**Own the systems with the world.** A `SystemManager` and its systems carry
mutable state — accumulators, lifecycle flags, cached names, whatever your
systems keep. One manager per world, run by that world's thread. The same goes
for `CachedSingleton`, whose cached handle means something in exactly one
collection.

**Handing a world over is fine.** Ownership isn't pinned for life. Join the
thread, or pass the world through a lock or a queue, and the next thread may own
it. What matters is that two threads never hold it at once.

**Set process-wide hooks before the threads start.** Log sinks
(`log_sink_fn`, `set_trace_log_callback`) and
`SystemManager::set_profile_hook` are plain pointers and functions that every
thread reads. Installing them during startup is safe; swapping one while worlds
run is a data race, and the library doesn't lock them because they'd be read on
every system of every frame.

## What the shared state does

Entity ids come from one generator and one free list for the whole process,
which is what lets a shared entity like the UI root exist without being freed
twice. Allocation and recycling take a lock, so two worlds never hold the same
id. Component-type ids come from an atomic counter, and first use of a type is
safe from any thread. Logging serialises its own output, `warn_once` gates are
locked, a missing singleton warns through an atomic flag, and the query and
index counters in `EntityCollection::stats()` are atomic totals across worlds —
a test that wants an exact delta still has to be the only world running, because
a total can't tell you whose query it counted.

The frame clock behind `SystemManager::run` is shared and locked. Worlds that
run managers concurrently advance one counter between them, so
`SystemManager::frame_count()` isn't any single world's frame number. Keep your
own tick in a component if a world needs one.

## Resetting one world beside another

`reset_for_new_session()` empties its own collection completely either way.
What changes is identity.

Alone, the reset restarts the shared id generator, and rebuilding the same
world in the same order reproduces identical ids and handles. That's the
promise `session_reset_test` pins, and it still holds. A collection that never
held an entity — the default one, in a server that binds its own worlds —
doesn't count against you here.

Beside a live world, restarting the generator would hand the rebuilt guest ids
the keeper is still holding, so the reset doesn't. It returns the ids its own
collection owned to the shared free list and leaves the generator alone. The
rebuilt world has the same entities with ids drawn from the pool, in whatever
order the pool hands them back, and the neighbour keeps its ids, handles,
indexes, and singletons exactly as they were. Entities the resetting collection
only borrowed keep their ids too, since an alias recycling the UI root's id
would be the same bug in a different hat.

Two edges are worth knowing. "Live" means an entity entered a collection and no
reset or delete-everything has emptied it since, so a collection drained by
ordinary cleanup still blocks the restart; that's conservative in the direction
that can't corrupt identity. And the identical-ids promise assumes nothing else
is minting ids at that moment. A standalone `Entity` that belongs to no
collection doesn't register anywhere, so discard those across a reset, along
with pre-reset handles — a rebuilt entity may reuse a slot and generation by
design.

## Plugins

The test for a plugin is where its state lives. Systems and components in your
world are yours; process-global registries aren't.

These are per-world, given each world its own instance and a bound collection:
the ECS core itself (queries, indexes, level scopes, prefabs spawned into a
collection), `timer`, `collision`, `particles`, `spatial_grid`,
`indexed_grid`, `steering`, `trigger_volume`, `event_queue`,
`storage_codec`, and `snapshot`, which reads the bound collection.
`pathfinding` resolves its singletons through the bound collection, so it
follows the same rule.

A few need a word of their own:

- **`jobs::Pool`** already enforces its owner: the thread that created it
  submits and drains, and jobs must not touch a collection at all. Compute a
  value in the job and apply it on the world's thread.
- **Random** is a process-wide singleton (`RandomEngine`, and `rand()` under
  `gen_random` when the engine is off). Concurrent worlds sharing it get
  interleaved draws, which ruins reproducibility even where it doesn't race.
  Keep a stream per world.
- **Files and settings** aren't world state. Give each world its own paths if
  it saves, and don't repoint test roots or path overrides while threads run.
- **Registries you fill at startup** — prefab definitions, tunables,
  translations, look decisions — are read by every world. Register before the
  threads start and treat them as read-only while worlds run.
- **Animation** keeps its store in the bound collection, so worlds may
  animate at once, but pause, time scale, and instant mode are
  process-global plain values. Set them before threads start; two worlds
  can't disagree about them.
- **`deterministic_clock` and telemetry** keep process-global state by design.
  They're app-level, not world-level, so one thread owns them.

**The UI stays single-threaded.** The imm registries in
`src/plugins/ui/entity_management.h` — existing elements, keys, children, the
build frame, the instance stack — are process-global, and that header already
says concurrent or interleaved builds are unsupported. Nothing here changes
that. Graphics, input, audio, fonts, textures, and window state are the same
story: one app thread owns them, however many worlds simulate behind it. A
server simulating four matches and a client drawing one of them is the intended
split.

Anything not named above hasn't been audited for this. Check where its mutable
state lives before running it in two worlds at once.

## Checking it yourself

`concurrent_worlds_test` runs in the ordinary suite, and the same test builds
under ThreadSanitizer on request:

```sh
make -C tests concurrent_worlds_tsan
```

The test deliberately touches more than the collections — system runs, indexes,
a missing singleton, `warn_once`, logging, first use of `EntityHelper`, and
fifty resets beside a world that's still simulating — because a test that only
created entities would pass while all of that raced.

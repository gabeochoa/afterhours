# Concurrent worlds

Several worlds may simulate at once in one process. Each world belongs to one thread
while that thread works on it; the library doesn't parallelise a single collection, and
it won't stop you corrupting one from two threads. `examples/catalog/core/two_world_server`
is the shape to copy.

## The rules

**One owning thread per collection.** Queries and indexes keep mutable caches, so even
reads write to the collection. Handles, references, and component pointers belong to the
owning thread too; send values across threads, not `Entity &`.

**Bind before you run.** Systems, merges, cleanup, and singletons resolve through the
thread-local default, so an unbound thread quietly works on the shared world:

```cpp
EntityHelper::ScopedCollection binding(match.world);
match.systems.run(dt);
```

**Own the systems with the world.** One `SystemManager` per world, and the same goes for
`CachedSingleton`. Handing a world over is fine after a join, lock, or queue; two threads
just must never hold it at once.

**Set process-wide hooks before threads start.** Log sinks and
`SystemManager::set_profile_hook` are plain pointers every thread reads, so swapping one
while worlds run is a data race.

## Shared state

Entity ids come from one locked generator and free list, component-type ids from an
atomic counter, and logging, `warn_once`, and missing-singleton warnings are synchronised.
`EntityCollection::stats()` holds atomic totals across worlds, so an exact delta needs one
world running.

The frame clock is shared too. Concurrent managers advance one counter, so
`SystemManager::frame_count()` isn't any single world's frame number. Keep your own tick
if a world needs one.

## Resetting one world beside another

Alone, `reset_for_new_session()` restarts the id generator, and rebuilding in the same
order reproduces identical ids and handles. A collection that never held an entity doesn't
count against you.

Beside a live world, the reset returns only its own ids to the pool and leaves the
generator alone. Borrowed entities keep theirs, and the neighbour keeps its ids, handles,
indexes, and singletons.

"Live" means an entity entered and no reset emptied it since, so a collection drained by
ordinary cleanup still blocks the restart. Discard standalone entities and pre-reset
handles across a reset; neither registers anywhere safe.

## Plugins

Per-world, given its own instance and a bound collection: the ECS core, `timer`,
`collision`, `particles`, `spatial_grid`, `indexed_grid`, `steering`, `trigger_volume`,
`event_queue`, `storage_codec`, `snapshot`, and `pathfinding`.

- **`jobs::Pool`** jobs must not touch a collection. Compute a value, then apply it on the
  world's thread.
- **Random** is process-wide. Keep a stream per world if reproducibility matters.
- **Files, settings, and startup registries** aren't world state. Use separate paths, and
  treat registries as read-only while worlds run.
- **Animation** stores state per collection, but pause, time scale, and instant mode are
  process-global.
- **`deterministic_clock` and telemetry** belong to one app thread.

**The UI stays single-threaded**, along with graphics, input, audio, fonts, textures, and
window state. A server simulating four matches while a client draws one is the intended
split. Anything not named here hasn't been audited.

## Checking it yourself

```sh
make -C tests concurrent_worlds_tsan
```

The test also touches system runs, indexes, warnings, logging, `EntityHelper` first use,
and fifty resets beside a simulating world, because creating entities alone would pass
while all of that raced.

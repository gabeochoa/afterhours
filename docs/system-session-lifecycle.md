# Systems and sessions

`reset_for_new_session()` rebuilds the collection: ids restart at zero,
singletons and indexes clear, and the session generation goes up by one.
Systems survive the reset because the manager owns them, which leaves
system-owned state describing a world that no longer exists. A loader
latch stays latched, and a cache keyed by entity id hands the new session
answers about the old session's entities.

Override either hook to take part:

```cpp
struct RecipeLoader : System<> {
    bool loaded = false;
    std::map<EntityID, Recipe> cache; // bounded, keyed by recycled ids

    void once(float) override {
        if (loaded) return;
        loaded = true;
        load_recipes();
    }

    void on_session_dispose(std::uint64_t) override { cache.clear(); }
    void on_session_reset(std::uint64_t) override { loaded = false; }
};
```

Dispose gets the generation that is ending and runs newest registration
first. Reset gets the generation that is starting and runs in registration
order. Disabled groups take part, since a latch in a muted system is still
stale when the group comes back.

Most games don't call anything. The manager checks the session at the start
of the outermost `run()`, `tick()`, `fixed_tick()`, `render()`, or `*_all`
call, so drivers that tick directly see the same transition as games that
call `run()`. A system that resets the session while it runs gets its
callbacks at the next top-level call, before any system in it.

That automatic dispose runs after the collection has deleted the old
entities, so component teardown has finished and the callbacks get no old
world. A system that needs the old world asks for the other order:

```cpp
systems.dispose_session();          // old entities still live
EntityHelper::reset_for_new_session();
systems.sync_session();             // reset only; dispose isn't repeated
build_the_new_world();
```

`dispose_session_group("audio")` and `reset_session_group("audio")` reload
one group inside a session that isn't ending. An empty name means the
ungrouped systems. A manager going away for good wants an explicit
`dispose_session()`: there's no destructor hook, because giving
`SystemManager` a destructor would make it non-movable.

Entities and components stay the collection's job. These hooks clear what
the system itself owns, and systems that don't override them are never
walked outside an actual session change.

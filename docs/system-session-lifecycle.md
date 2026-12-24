# Systems and sessions

Systems survive `reset_for_new_session()` because the manager owns them, so
their latches and id-keyed caches describe a world that no longer exists.
Override either hook to clear what your system owns:

```cpp
struct RecipeLoader : System<> {
    bool loaded = false;
    std::map<EntityID, Recipe> cache;
    void on_session_dispose(std::uint64_t) override { cache.clear(); }
    void on_session_reset(std::uint64_t) override { loaded = false; }
};
```

Dispose gets the ending generation and runs newest registration first;
reset gets the starting one, in registration order. Disabled groups take
part, and hooks should be harmless on fresh state, since a system
registered between a reset and the call that notices it gets both.

Most games call nothing. The manager checks at the outermost `run()`,
`tick()`, `fixed_tick()`, `render()`, or `*_all` call, so a mid-run reset
delivers callbacks at the next top-level call, before any system in it.
That automatic dispose runs after the old entities are gone. A system that
needs them asks for the other order:

```cpp
systems.dispose_session();
EntityHelper::reset_for_new_session();
systems.sync_session(); // reset only
```

`dispose_session_group("audio")` and `reset_session_group("audio")` reload
one group mid-session; an empty name means the ungrouped systems. There's
no destructor hook, because that would make `SystemManager` non-movable,
so a manager going away wants an explicit `dispose_session()`. Entities
stay the collection's job, and nobody is walked outside a session change.

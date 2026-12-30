# Plugin API

Include `<afterhours/src/plugin.h>` for plugins, `<afterhours/src/ecs.h>` for
ECS types. `developer.h` still includes `plugin.h`, so old includes keep working.

## Write a plugin

A plugin is a config struct with `install(PluginContext &)`. No base class.
Config goes in fields, `install` wires singletons and systems, and
`PluginContext::use` runs it. Call it once at startup, in the order you want
systems to run.

```cpp
struct WeatherState : BaseComponent { float wind = 0.f; };

struct WeatherPlugin {
  float wind = 1.f;
  void install(PluginContext &ctx) const {
    ctx.ensure_singleton<WeatherState>(wind);
    ctx.add_system(Stage::Update, [w = wind](float) { /* use w */ });
  }
};

PluginContext(systems).use(WeatherPlugin{.wind = 2.f});
```

Check a plugin at compile time with
`static_assert(InstallablePlugin<WeatherPlugin>);`.

## Stage

Systems run by stage, in registration order inside a stage.

| Stage | Runs |
|---|---|
| `PreUpdate` | Update pass, first |
| `FixedUpdate` | Fixed tick only (`fixed_tick`) |
| `Update` | Update pass |
| `PostUpdate` | Update pass, last |
| `PreRender` | Render pass, first |
| `Render` | Render pass |
| `OverlayRender` | Render pass, last |

## PluginContext

| Method | What it does |
|---|---|
| `use(plugin)` | Calls `plugin.install(*this)`, returns `*this` so calls chain |
| `ensure_singleton<T>(args...)` | Returns the existing singleton component, or creates it on a permanent entity, registers it, and adds an `EnforceSingleton<T>` check. First call wins |
| `add_system(stage, system, group = {})` | Registers a `SystemBase` (or a `void(float)` callback) at a stage, optionally in a named group toggled with `SystemManager::set_group_enabled` |
| `add_e2e_command(name, handler)` | E2E builds only. Adds one of the plugin's own script commands; `add_e2e_command<Args...>` parses typed arguments first |

Construct it as `PluginContext(systems)`, `PluginContext(systems, collection)`,
or `PluginContext(systems, host_entity)` when singletons should live on a
specific entity.

## E2E commands

A plugin's script commands live in its own header, added in `install` beside
its systems. No game registers them, and there is no second header under
`e2e_testing/` to keep in step:

```cpp
void install(PluginContext &ctx) const {
  ctx.ensure_singleton<WeatherState>(wind);
#if defined(AFTER_HOURS_ENABLE_E2E_TESTING)
  ctx.add_e2e_command<float>(
      "set_wind", [](testing::PendingE2ECommand &cmd, float wind) {
        WeatherState *state = EntityHelper::get_singleton_cmp<WeatherState>();
        if (!state) {
          cmd.fail("set_wind needs the weather plugin installed");
          return;
        }
        state->wind = wind;
        cmd.consume();
      });
#endif
}
```

`AFTER_HOURS_ENABLE_E2E_TESTING` is the existing e2e build flag; define it for
the whole build, before any afterhours header. Without it the command code,
the pending-command type, and the table are not in the plugin header at all.
With it, `plugin.h` brings in only the light command header — no runner, input
injection, or UI handlers — so a plugin needs no e2e include of its own.

The untyped handler is the same `void(PendingE2ECommand &)` a game passes to
`testing::register_command`, and the typed form is the same argument parsing
and the same errors as `register_command<Args...>`. Either way the handler
owns the verdict: `consume()`, `fail()`, `expect()`/`retry_with()` for a check
that may land a frame late, or `start_running()` for a command with side
effects. Look state up when the command runs, as above. The config struct
`install` was called on is usually a temporary, and a reference captured at
install has to outlive the collection.

Commands go in a table on the collection the plugin installed into, not on a
`SystemManager`, and `register_builtin_handlers` registers the one dispatcher
that reads it. That is the whole point: `E2EApp` ticks its own handler manager
before the game frame, so a handler system in the game's manager would lose
to its unknown-command check. A table read live works whichever manager the
plugin installed into and whether it installed before or after the handlers
were registered. A host that wires its own handlers calls
`testing::register_plugin_commands(sm)` before the unknown handler and
cleanup; a second call on one manager does nothing.

Two limits follow from the runner, and both are worth knowing. Commands are
created in the default collection, so a plugin that wants script commands
installs into the default collection. And the dispatcher runs in the handler
manager's `Update`, after the builtins, so a command says nothing about
whether the plugin's own systems have run this frame — `set_time` before or
after the clock's advance depends on how the host ticks its managers, which
is why `expect_time` takes a tolerance.

Names are one namespace per collection. The builtins keep theirs, because the
dispatcher runs after them, and a game handler registered before
`register_builtin_handlers` can still take a plugin's name; either way the
dispatcher warns once that the plugin's command never ran. If two plugins
want one name the first registration wins and the warning names both.
Installing the same plugin again replaces its own handlers.

Not every command pack belongs here. One with no plugin to install
(`expect_no_shader_failures`), one that needs a provider or an object the game
owns (terminal, 3D, screen luma), and one templated on the game's input
action (UI) stay explicit `register_*` calls. `register_setting_commands` has
both spellings, since the fields and the settings object are the game's:
pass a `SystemManager` to put them on that manager, or the `PluginContext` to
put them in the table `E2EApp` reads.

## Built-in plugins

Install any of these the same way, e.g.
`PluginContext(systems).use(TimerPlugin{}).use(ToastPlugin<Action>{});`.

`TimerPlugin`, `ToastPlugin`, `WindowManagerPlugin`, `InputPlugin`,
`LayeredInputPlugin`, `ModalPlugin`, `FilesPlugin`, `SettingsPlugin`,
`SoundPlugin`, `CameraPlugin`, `PathfindingPlugin`, `AnimationPlugin`,
`translation::TranslationPlugin`, `AppStatesPlugin`, `TriggerVolumePlugin`,
`TelemetryPlugin`, `RandomPlugin`, `CollisionPlugin`

Some are templated (`ToastPlugin<Action>`, `SettingsPlugin<Data>`,
`CollisionPlugin<Transform>`); pass the type your game already uses. Compile
the implementation files a plugin needs, such as `files.cpp` and the platform
dialog/watcher files — headers alone do not provide those symbols.

## Plugin or plain header?

A plugin owns state and systems: a singleton, something that ticks or renders,
setup that must run once. That gets an `install(PluginContext &)`.

Everything else is a plain header. Include it and call the functions:
`color` (`colors::`), `byte_cache`, `charts`, rect/math helpers, and the other
stateless utilities need no wrapper, no registration, and no singleton.

## EntityHelper operations

### Entity Creation

- `EntityHelper::createEntity()`: Create a temporary entity
- `EntityHelper::createPermanentEntity()`: Create a permanent entity
- `EntityHelper::createEntityWithOptions(const CreationOptions &options)`: Create entity with options

### Singleton Management

- `EntityHelper::registerSingleton<Component>(Entity &ent)`: Register a singleton component
- `EntityHelper::get_singleton<Component>()`: Get singleton entity by component type
- `EntityHelper::get_singleton_cmp<Component>()`: Get singleton component pointer

### Entity Access

- `EntityHelper::getEntityForID(const EntityID id)`: Get entity by ID (returns OptEntity)
- `EntityHelper::getEntityForIDEnforce(const EntityID id)`: Get entity by ID (throws if not found)
- `EntityHelper::getEntityAsSharedPtr(const Entity &entity)`: Get shared pointer to entity
- `EntityHelper::getEntityAsSharedPtr(const OptEntity entity)`: Get shared pointer from OptEntity

### Entity Management

- `EntityHelper::merge_entity_arrays()`: Merge temporary entities into main entity array
- `EntityHelper::cleanup()`: Remove entities marked for cleanup
- `EntityHelper::delete_all_entities(const bool include_permanent)`: Delete all entities
- `EntityHelper::delete_all_entities_NO_REALLY_I_MEAN_ALL()`: Delete absolutely all entities
- `EntityHelper::markIDForCleanup(const int e_id)`: Mark entity for cleanup by ID

### Iteration

- `EntityHelper::forEachEntity(const std::function<ForEachFlow(Entity &)> &cb)`: Iterate over all entities

### Internal Access (Use with Caution)

- `EntityHelper::get_temp()`: Get temporary entities vector (for advanced use cases)
- `EntityHelper::get_entities()`: Get read-only entities vector
- `EntityHelper::get_entities_for_mod()`: Get modifiable entities vector (use sparingly)
- `EntityHelper::reserve_temp_space()`: Reserve space for temporary entities

Use singleton accessors instead of `singletonMap`, queries instead of
`entities_DO_NOT_USE`, `createPermanentEntity` instead of `permanent_ids`, and public
creation/access APIs instead of `temp_entities`. Macros `SINGLETON_FWD`, `SINGLETON`
and `SINGLETON_PARAM` remain available.

[Optional APIs](docs/plugins.md), [UI](src/plugins/ui/README.md), and
[profiling](docs/profiling.md) document their own contracts.

## Legacy static plugin interface

Older plugins inherit `developer::Plugin` and expose three static methods.
They still work and are unchanged; new plugins should use `install` above.

| Concept | Required static methods |
|---|---|
| `PluginCore` | `add_singleton_components(Entity&)`, `enforce_singletons(SystemManager&)`, `register_update_systems(SystemManager&)`, all returning void |
| `PluginWithRender` | PluginCore plus `register_render_systems(SystemManager&)` |
| `PluginTemplated<T, InputAction>` | Templated enforce_singletons and register_update_systems |

Use `static_assert(developer::PluginCore<MyPlugin>)` or `developer::plugin_ok<MyPlugin>`.
Concepts verify signatures, not lifecycle or registration order. See
`src/plugins/input_system.h`, `animation.h` and `window_manager.h` for examples.

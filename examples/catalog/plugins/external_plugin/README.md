# Writing a plugin outside afterhours

`weather/` is a complete plugin that doesn't live in the library, and `main.cpp`
is a small host game using it. Copy the folder into a game, rename the
namespace, and it keeps working. That's the test this example has to pass, so
the plugin is deliberately ordinary: a singleton, two systems, a component the
game puts on its own entities, and config in a struct.

```sh
make -C examples/catalog/plugins/external_plugin test
```

## What's in the folder

| File | What it holds |
|---|---|
| `weather/components.h` | The vocabulary: `Sky` (the singleton), `Exposed` (what a game adds to its entities), `Front`, `Condition` |
| `weather/systems.h` | `AdvanceSky`, `ApplyWeather`, and `sample()`, the pure schedule math both sit on |
| `weather/plugin.h` | `WeatherPlugin`, the config struct with `install(PluginContext &)`, plus the `sky(world)` accessor |

A game installs it once per world and then mostly forgets it:

```cpp
#include "weather/plugin.h"

PluginContext(systems, world).use(weather::WeatherPlugin{
    .base_temperature = 12.f,
    .fronts = {{.condition = weather::Condition::Clear, .seconds = 90},
               {.condition = weather::Condition::Rain, .seconds = 45,
                .wind = 6, .temperature_delta = -4, .precipitation = 0.8f}}});

courier.addComponent<weather::Exposed>();
if (weather::sky(world)->raining()) { /* send them the long way round */ }
```

## The boundary

Plugin headers may include `<afterhours/src/ecs.h>`,
`<afterhours/src/plugin.h>`, their own headers, and the standard library.
That's it. `make -C tests check-boundaries` enforces it for this folder as well
as for `src/plugins/`, so an example can't quietly teach something the library
would reject.

The rule earns its keep in three places you'll be tempted to break it:

- **No internal headers.** `entity_helper.h` and friends come in through
  `ecs.h`. Reaching for them directly means depending on how the core happens to
  be split into files this month.
- **No private state.** `singletonMap`, `entities_DO_NOT_USE`, `permanent_ids`
  and raw `temp_entities` all have public spellings — singleton accessors,
  queries, `createPermanentEntity`, creation and merge. If a plugin can't say
  what it needs through those, that's a library gap worth filing rather than a
  reason to reach in.
- **Your own namespace.** This plugin is `weather::`, not an addition to
  `afterhours::`. Names inside the library's namespace collide with whatever it
  ships next, and the collision arrives as a submodule bump that won't compile.

Two habits in the code are worth copying along with the structure. Systems keep
the collection they were installed into instead of asking for the thread's
default, which is what lets two worlds have different weather. And `sample()`
is a pure function, so a forecast doesn't cost a simulation and a test can pin
a transition without standing up a world.

## Installing, and what install doesn't promise

`install` runs once per world, at startup, in the order you want systems to run.
Config lives in fields with defaults a game can ignore. Stages say who reads
fresh values: the sky advances in `Update` and reaches entities in
`PostUpdate`, so game systems in `Update` see last frame's wetness. Say which
you picked where you install, because the next reader can't tell from the call.

`ensure_singleton` keeps the first singleton, and that alone doesn't make an
install idempotent. A second install here would add a second pair of systems and
tick the sky twice a frame. If your plugin may be installed by two different
callers, check for the singleton yourself and return early.

Groups are the off switch: these systems install into `"weather"`, so
`systems.set_group_enabled("weather", false)` pauses the sky without tearing
anything down.

## State, saves, and who owns what

Everything the plugin knows lives in components, which means a world can be
reset, replaced, or run beside another one without the plugin holding a grudge.
A save file needs `Sky::elapsed` and each entity's `Exposed`; hand `elapsed`
back as `starts_at` and the sky resumes mid-front, transition included.

Say plainly which fields a game may write. Here `Exposed::shelter` is the
game's, `wetness` and `feels_like` are the plugin's answer, and `Sky` is
read-only apart from `fronts` and `restart()`. A component where both sides
write everything is a bug waiting for a second author.

## Versioning

afterhours is vendored as a submodule, so a plugin pins whatever its host game
pinned. There's no plugin registry and no compatibility matrix to satisfy.
What you do owe the next person is the same thing the library owes you in
`CHANGELOG.md`: when behaviour changes, say what they'll see and what to do
about it.

In practice, for a plugin you share between games:

- Adding a config field with a default, a component, or a helper is safe.
  Games that ignore it don't change.
- Renaming a field, changing what a value means, moving a system to another
  stage, or changing saved state will break somebody's game or save. Write it
  down where they'll look, in the plugin's own changelog, and say which
  afterhours commit you tested against.
- Saved and networked state is stricter than source. `Condition` order is wire
  order if you serialise it, so append rather than insert, and read
  `docs/wire-versioning.md` before shipping a format.
- When a submodule bump breaks your plugin, check the library changelog first.
  Entries name the behaviour change and the test covering it; if yours isn't
  named, you've found either a bug or a use of something that wasn't public.

Keep a test next to the plugin for the same reason. `tests/external_plugin_example_test.cpp`
pins transitions, shelter, group toggling, resume-from-save, and two worlds
with different skies, so a change in the core that bends this plugin fails in
the library's own suite rather than in somebody's game months later.

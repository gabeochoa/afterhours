# Writing a plugin outside afterhours

`weather/` is a complete plugin that doesn't live in the library, and `main.cpp` is a
small host game using it. Copy the folder into a game, rename the namespace, and it keeps
working.

```sh
make -C examples/catalog/plugins/external_plugin test
```

| File | What it holds |
|---|---|
| `weather/components.h` | `Sky`, `Exposed`, `Front`, `Condition` |
| `weather/systems.h` | `AdvanceSky`, `ApplyWeather`, and pure `sample()` |
| `weather/plugin.h` | The config struct, `install`, and `sky(world)` |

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

Plugin headers may include `<afterhours/src/ecs.h>`, `<afterhours/src/plugin.h>`, their
own headers, and the standard library. `make -C tests check-boundaries` enforces that for
this folder too.

- **No internal headers.** `entity_helper.h` and friends come through `ecs.h`.
- **No private state.** `singletonMap`, `entities_DO_NOT_USE`, `permanent_ids`, and raw
  `temp_entities` all have public spellings. If those can't say what you need, file the gap.
- **Your own namespace.** This is `weather::`, not an addition to `afterhours::`.

Systems keep the collection they were installed into, which lets two worlds differ.
`sample()` stays pure, so a forecast doesn't cost a simulation.

## Installing

`install` runs once per world, at startup. The sky advances in `Update` and reaches
entities in `PostUpdate`, so game systems in `Update` see last frame's wetness; say which
you picked where you install.

`ensure_singleton` alone doesn't make an install idempotent. A second install here ticks
the sky twice a frame, so check for the singleton yourself if two callers may install it.
Groups are the off switch: `systems.set_group_enabled("weather", false)` pauses it.

## State and saves

Everything lives in components. A save needs `Sky::elapsed` and each `Exposed`; hand
`elapsed` back as `starts_at` and the sky resumes mid-front. Say which fields a game may
write — here `shelter` is the game's, `wetness` and `feels_like` are the plugin's answer,
and `Sky` is read-only apart from `fronts` and `restart()`.

## Versioning

afterhours is vendored, so a plugin pins whatever its host pinned. There isn't a registry
to satisfy, but behaviour changes still need a changelog entry saying what games will see.

- Adding a defaulted config field, component, or helper is safe.
- Renaming fields, changing meanings or stages, or changing saved state breaks games.
  Record it and name the afterhours commit you tested against.
- `Condition` order is wire order if you serialise it. Append rather than insert, and read
  `docs/wire-versioning.md` first.
- When a submodule bump breaks your plugin, check the library changelog first.

Keep a test beside the plugin. `tests/external_plugin_example_test.cpp` pins transitions,
shelter, groups, resume, and two worlds, so a core change fails in this suite instead of a
game months later.

# How backend-agnostic the plugins actually are

Measured on `b0697883` plus the branch that added this page, by counting
rather than by reading the todo. It exists so the next slice starts from
numbers instead of rediscovering which files are the problem.

## The counts

Three `TODO(backend-agnostic)` markers were in `src/`. One is gone
(`collision.h`), and the other two are the honest remainder:

- `models.h` calls rlgl directly to undo what `DrawMeshInstanced` leaves
  on a mesh's vertex array. Moving it behind a backend call is small, but
  it doesn't make models portable, because the file names raylib 152
  times and its shaders are GLSL 330 strings.
- `house_of_cards.h` says it plainly in its own comment: the whole plugin
  is raylib calls and GLSL 330, 106 references. Cards need baking and
  drawing routed through backend APIs, which wants the shaders-as-files
  work first.

`raylib::` appears on 608 lines under `src/plugins/` when you count
comments, and four files hold 528 of them:

| File | Lines | What it would take |
| --- | ---: | --- |
| `input_system.h` | 178 | An input adapter. Raylib and sokol branches both work today, so this is a move rather than a missing feature. |
| `models.h` | 152 | A model and shader backend, plus `.glsl` sources sokol-shdc can read. |
| `house_of_cards.h` | 106 | The same shader work, then baking through render targets. |
| `audio_helpers.h` | 92 | Raylib's audio types leak through the helper surface; `sound_system.h` already has its own sokol engine. |

The tail is `ui/text_stroke.h` (21), `window_manager.h` (16),
`inline_model.h` (13), `ui/text_effects.h` (12), `font_atlas.h` (7) and
a handful of single references. `AFTER_HOURS_USE_RAYLIB` appears 69
times in 22 plugin files, and 28 of those are `sound_system.h` alone,
which is less alarming than it sounds: both sides of most of its branches
are real implementations.

Counting branches isn't the same as counting gaps. `clipboard.h` has
three raylib references and works on raylib, sokol and a memory provider;
the adapter simply lives in the plugin instead of the backend. The camera
was the opposite shape, with five references and nothing at all on sokol,
which is why it went first.

## What the examples prove

155 catalog makefiles pick a backend each: 83 none, 34 raylib, 3 sokol,
and the rest set their flags some other way. "Build most of them on every
backend" isn't true yet and the precondition in the todo, backend-neutral
examples, hasn't been met. Two examples tried while building the sweep
show the two usual reasons:

- `catalog/ui/ui_layout` doesn't compile on sokol, because `Size` is
  ambiguous once sokol's headers are in the translation unit.
- `catalog/ui/virtual_list_overscan` calls `set_measure_text_fn`, which
  only the none backend offers.

`examples/backend_sweep.sh` therefore builds a named list
(`examples/backend_sweep.txt`, eight UI examples today) three ways,
linking and running each one. The list is the claim, and adding a line
means the example passed all three. Logic examples are the ones that can
join it now; anything that draws needs a headless harness per backend,
which is what the sokol test list already is.

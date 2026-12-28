# How backend-agnostic the plugins actually are

Measured on `b0697883` plus the branch that added this page. `raylib::`
appears on 608 lines under `src/plugins/` (comments included), and four
files hold 528 of them:

| File | Lines | What it would take |
| --- | ---: | --- |
| `input_system.h` | 178 | An input adapter. Both branches work today, so this is a move. |
| `models.h` | 152 | A model and shader backend, plus `.glsl` sources sokol-shdc can read. |
| `house_of_cards.h` | 106 | The same shader work, then baking through render targets. |
| `audio_helpers.h` | 92 | Raylib's audio types leak through; `sound_system.h` has its own sokol engine. |

The tail is `ui/text_stroke.h` (21), `window_manager.h` (16),
`inline_model.h` (13), `ui/text_effects.h` (12), `font_atlas.h` (7) and
single references. Two of the three `TODO(backend-agnostic)` markers remain,
in `models.h` and `house_of_cards.h`; neither is worth moving behind a
backend call until the shaders-as-files work lets sokol read their shaders.
`AFTER_HOURS_USE_RAYLIB` appears 69 times in 22 plugin files, 28 of them in
`sound_system.h`, where both sides of most branches are real.

Branch counts aren't gaps. `clipboard.h` has three raylib references and
works everywhere; the camera had five and worked nowhere but raylib, which
is why it went first.

## What the examples prove

155 catalog makefiles pick a backend each (83 none, 34 raylib, 3 sokol, the
rest their own way), so "most examples on every backend" isn't true yet.
Two tried for the sweep show the usual reasons: `catalog/ui/ui_layout`
finds `Size` ambiguous on sokol, and `catalog/ui/virtual_list_overscan`
needs the none backend's `set_measure_text_fn`.

`examples/backend_sweep.sh` builds, links and runs the eight UI examples in
`examples/backend_sweep.txt` three ways in CI. The list is the claim:
adding a line means it passed all three.

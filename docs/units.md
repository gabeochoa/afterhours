# Units

D10 asked whether layout, measurement and pointer injection share logical
coordinates through HiDPI and headless conversions, and said public
conversions need explicit units. They mostly do share them. This is the
table, with the places that didn't marked, because the names alone don't
say any of it.

Three spaces exist:

- **Content pixels** are the game's own resolution. Layout, text
  measurement, hit tests, `get_mouse_position`, injected pointers and
  scroll offsets all speak these, whatever the display is doing.
- **Logical window pixels** are macOS points, CSS pixels, what a scaled
  Windows display calls 1280 when the framebuffer holds 1920. The letterbox
  conversions take a window size in these.
- **Device pixels** are the framebuffer. They appear only in render-target
  and framebuffer sizes, captures, and the scissor, which scales on the way
  in.

| Call | Units | Notes |
|---|---|---|
| `window_manager::fetch_current_resolution` | content | 16:9 fitted on raylib, logical on sokol |
| `window_manager::fetch_raw_window_size` | logical window | no aspect fit, so odd sizes round-trip |
| `window_manager::set_window_size` | logical window | scaled up for raylib on Windows only |
| `window_manager::content_viewport` | logical window in, `scale` is content per logical | |
| `window_to_content` / `content_to_window` | logical ↔ content | bars map linearly now |
| `window_delta_to_content` / `content_delta_to_window` | logical ↔ content | scale only, never the offset |
| `layout_to_window` and the rect pair | layout (content ÷ `ui_scale`, plus scroll) ↔ logical | |
| `input::get_mouse_position` | content | real and injected alike |
| `input::get_mouse_delta` | content | it was logical window units before |
| `input_injector::set_mouse_position` | content | bypasses the letterbox on purpose |
| `graphics::get_screen_width` | logical, except raylib windowed | see below |
| `graphics::get_render_width` | device | supersampled headless included |
| `graphics::render_scale` | device per content pixel | integer |
| `font_display_scale` | device per logical | atlas density only |
| `measure_text` and font measurement | content | the atlas is denser, the answer isn't |
| captures and screenshot baselines | device, or a declared logical size | strict matching stays the default |

## What the audit found

The headless paths were already right, and they're the ones people doubt.
Raylib headless keeps `logical_w_` beside a render target at
`logical * render_scale` and sets an ortho projection in logical units, so
drawing, measurement and `get_screen_width` don't change when a capture gets
denser. Sokol headless does the same thing with `g_headless_w` and a
supersampled target, and its `dpi_scale()` returns 1 headless, which is
correct rather than a shortcut. Pointer injection writes content pixels
straight into the injector and `get_mouse_position` returns them before any
letterbox arithmetic, so an E2E script clicking a rect it read out of the
tree can't be off by a display scale.

Three things weren't right, and all three are fixed alongside this doc. A
point on a letterbox bar came back unchanged, which handed callers window
coordinates labelled as content — a cursor 10px into the left pillar of a
2000px window reported content x=10, inside the first row of the UI. Mouse
deltas skipped the letterbox scale on both backends, so a drag travelled at
the wrong speed in any window that wasn't exactly the content size, while
the position beside it was right. Sokol's `fetch_current_resolution`
truncated where `fetch_raw_window_size` rounded, so the two disagreed by a
pixel at fractional scales.

## Still inconsistent, deliberately not flipped here

`graphics::get_screen_width` returns logical pixels headless and on sokol,
but raylib windowed forwards `raylib::GetScreenWidth`, which is device
pixels on scaled Windows. `present.h` feeds it straight into
`content_viewport`, which wants logical, so the letterbox dest on a scaled
Windows display is probably in the wrong space. Probably is the word: raylib
draws in device pixels there too, so the dest may be right for the blit and
wrong for anything comparing it with a hit test. Settling that needs a
scaled Windows box, and flipping it from a Mac would be guessing with
somebody else's pixels. `fetch_maximum_resolution` and the monitor queries
have the same shape — raylib's monitor size against logical settings units —
and want the same session on the same machine.

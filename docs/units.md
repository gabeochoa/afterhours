# Units

Layout, measurement and pointer injection mostly share logical coordinates.
This is the table, because the names alone don't say any of it.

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

## Fixed with this doc

- A point on a letterbox bar maps linearly outside the content, instead of
  returning window coordinates labelled as content.
- Mouse deltas take the letterbox scale on both backends.
- Sokol's `fetch_current_resolution` rounds like `fetch_raw_window_size`.

Headless was already right: logical size beside a supersampled target, ortho
in logical units, injected pointers in content pixels.

## Still inconsistent

`graphics::get_screen_width` is logical headless and on sokol, but raylib
windowed forwards device pixels on scaled Windows, and `present.h` feeds it
to `content_viewport`, which wants logical. The blit may still be right
(raylib draws in device pixels there); settling it needs a scaled Windows
box. `fetch_maximum_resolution` and the monitor queries want the same session.

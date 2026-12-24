# A second window, in the order it can actually be built

The ask is a torn-off tab: a second top-level window with its own UI root,
and panes dragged between the two. Catch Up and Live Agents met the same
wall and aren't tabs at all. In the reference they're nonactivating windows
that join other apps' spaces, so they can sit beside another app and stay up
while the reader works elsewhere; drawn in the window, they can do neither.

The panel comes first because it's real without changing what a window is
everywhere else.

## What exists: the panel

`src/plugins/floating_panel.h`, macOS on sokol. A nonactivating `NSPanel`
with a `CAMetalLayer`, an offscreen target at its own backing scale that the
ordinary drawing calls render into, a blit into the layer's drawable on
sokol's queue, and a queue of presses, drags, scroll, keys, resizes and
closes in logical points with y down. It joins all spaces including a
full-screen one, doesn't hide on deactivate, doesn't activate its app, and
takes the keyboard only when asked, which is how a palette differs from a
status panel.

Three rules come with it:

- Draw it outside the main window's pass. A texture pass ends the pass it
  finds and nothing puts the swapchain back; an offscreen capture lives by
  the same rule.
- Drawing is the drawing helpers and input is a queue the app reads. There's
  no second UI root, so the app draws and hit-tests panel widgets itself
  until the work below lands.
- Text rasterises at the main window's DPI, because `dpi_scale()` is a
  process global. Logical geometry is right at any scale; a 1× panel beside
  a 2× main window gets denser glyphs than it needed, and the reverse gets
  softer ones.

## Why the rest is large

`sokol_app` is single-window by design: one `sapp_run()`, one `sapp_desc`,
and size, DPI and present answered by process globals (`sapp_width()`,
`sapp_dpi_scale()`). Above it, `metal_state.h` keeps the fontstash context,
frame callbacks, pass state and frame index as globals; `input_state()` is
one pointer, keyboard and set of edges; and the UI plugin keeps one
`UICollectionHolder`, one `UIContext` per `SystemManager`, a `FontManager`,
`ThemeDefaults` and a text measure cache that all assume one screen. A
second `CAMetalLayer` is the easy part, and the panel proves it. There's no
second tree to lay out into it and no second input stream, and every system
that asks "the screen" or "the pointer" now has two answers.

## The stages, in dependency order

1. **Per-window state, main window first.** A `WindowState` holding size,
   DPI, pass state, frame index and input, with the globals becoming the
   main window's instance. No behaviour change and no second window yet,
   which is what makes it reviewable. Fontstash and its atlases stay shared,
   or two windows rasterise the same label twice. Text DPI becomes the
   drawing window's here.
2. **A UI root that is not the singleton.** `UICollectionHolder` and
   `UIContext` per window, systems taking the collection they run over, and
   per-screen caches (theme defaults, measure) either per-window or keyed by
   what makes them differ. This is the largest stage, with the most call
   sites, and a headless surface can test it without any window: two trees
   at two sizes in one process, neither seeing the other's focus.
3. **Input routing.** The panel's queue is the shape: events with a point, a
   button, modifiers and a time, presented to the window they happened in.
   The main window's polling state becomes a reader of the same queue rather
   than a second implementation, so a press between frames and a scroll's
   point mean one thing. Focus is per window; only one window is key.
4. **A top-level window.** An `NSWindow` beside sokol_app's, with its own
   layer, drawable, DPI, resize and live-resize draw and close semantics,
   plus a frame loop that draws the windows that are dirty. On-demand
   rendering becomes per-window here, or a quiet main window stops a busy
   panel.
5. **Panes between windows.** Drag a tab out and back; a layout document
   that already holds windows as values can finally draw more than one. Most
   of this is the app's model.

Raylib is its own question at every stage: it's single-window too, and a
second window may stay a sokol feature with `supported()` saying so.

## What not to do

A second process — a second connection, cache and settings file, with
nowhere for the drag between windows to live. Or a fake second UI root, one
collection laid out twice against two sizes, which looks like stage 2 for a
week and then spends a month on focus, hot ids, modals, tooltips and the
caches.

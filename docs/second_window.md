# A second window, in the order it can actually be built

The ask is a torn-off tab: a second top-level window with its own UI
root, and panes dragged between the two. The update that came with it
names two more surfaces that met the same wall and are not tabs at all —
Catch Up and Live Agents, which in the reference are nonactivating
windows that join other apps' spaces, so they can sit beside another
app and stay up while the reader works elsewhere. Drawn in the window,
as they are today, they can do neither.

Those are different sizes of work, and the panel is first because it is
the one that is real without changing what a window is everywhere else.

## What exists: the panel

`src/plugins/floating_panel.h`, macOS on sokol. A nonactivating
`NSPanel` with a `CAMetalLayer`, an offscreen target at its own backing
scale that the ordinary drawing calls render into, a blit into the
layer's drawable on sokol's own queue, and a queue of presses, drags,
scroll, keys, resizes and closes in logical points with y down. It
joins all spaces including a full-screen one, does not hide on
deactivate, does not activate its app when shown, and takes the
keyboard only when asked, which is how a palette differs from a status
panel.

Three rules come with it, and they are the honest edges rather than
details to discover:

- Draw it outside the main window's pass. A texture pass ends the pass
  it finds and nothing puts the swapchain back. That is a sokol pass
  rule an offscreen capture already lives by.
- Drawing is the drawing helpers and input is a queue the app reads.
  There is no second UI root, so a panel of widgets is widgets the app
  draws and hit-tests itself until the work below lands.
- Text rasterises at the main window's DPI, because `dpi_scale()` is a
  process global. Logical geometry is right at any scale; a panel on a
  1× display beside a 2× main window gets glyphs rasterised denser than
  it needed, and the other way round gets them softer.

## Why the rest is large

`sokol_app` is a single-window library by design: one `sapp_run()`, one
`sapp_desc`, and size, DPI and present answered by process globals
(`sapp_width()`, `sapp_dpi_scale()`). Above it, `metal_state.h` keeps
the fontstash context, the frame callbacks, the pass state and the
frame index as globals; `input_state()` is one pointer, one keyboard
and one set of edges; and the UI plugin keeps one
`UICollectionHolder`, one `UIContext` per `SystemManager`, a
`FontManager`, `ThemeDefaults` and a text measure cache that all assume
one screen. A second `CAMetalLayer` is the easy part, and the panel
above is the proof. There is no second tree to lay out into it and no
second input stream to feed it, and every system that asks "the screen"
or "the pointer" is asking a question with two answers.

## The stages, in dependency order

1. **Per-window state, main window first.** A `WindowState` holding
   size, DPI, pass state, frame index and input, with the globals
   becoming the main window's instance and the accessors taking it.
   No behaviour change and no second window yet, which is what makes
   it reviewable. The fontstash context and the atlases stay shared:
   glyphs are not a window's, and two atlases would rasterise the same
   label twice. Text DPI becomes the drawing window's here.
2. **A UI root that is not the singleton.** `UICollectionHolder` and
   `UIContext` per window, the systems taking the collection they run
   over instead of finding it, and the caches that are really per-screen
   (theme defaults, measure) either per-window or keyed by what makes
   them differ. This is the largest stage and the one with the most
   call sites; it is also the one a headless second surface can test
   without any window at all, by laying out two trees at two sizes in
   one process and checking neither sees the other's focus.
3. **Input routing.** The panel's queue is the shape: events with a
   point, a button, modifiers and a time, presented to the window they
   happened in. The main window's polling state becomes a reader of the
   same queue rather than a second implementation, so a press between
   frames and a scroll's point mean one thing. Focus is per window, and
   only one window is key.
4. **A top-level window.** An `NSWindow` beside sokol_app's, with its
   own layer, drawable, DPI, resize and live-resize draw, close
   semantics, and a frame loop that draws the windows that are dirty
   rather than the one that exists. On-demand rendering has to become
   per-window here or a quiet main window stops a busy panel.
5. **Panes between windows.** Drag a tab out, drag it back, a layout
   document that already holds windows as values finally able to draw
   more than one of them. This is the app's model meeting the library's
   windows, and most of it is the app's.

Raylib is its own question at every stage: it is single-window too, and
the honest answer may stay that a second window is a sokol feature with
`supported()` saying so, as the panel already does.

## What not to do

A second process. It is a second connection, cache and settings file,
and the drag between windows has nowhere to live. And a fake second UI
root — one collection with two roots in it, laid out twice against two
sizes — which looks like stage 2 for a week and then spends a month on
focus, hot ids, modals, tooltips and the caches, all of which are
per-collection facts wearing per-window clothes.

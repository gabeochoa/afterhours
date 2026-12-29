# Afterhours UI Plugin

Immediate-mode UI toolkit built on the Afterhours ECS framework. All widgets are created each frame using builder-pattern `ComponentConfig` and positioned via a flexbox-like auto-layout system.

## Quick Start

```cpp
#include <afterhours/src/plugins/ui.h>

using namespace afterhours;
using namespace afterhours::ui;
using namespace afterhours::ui::imm;

struct MyUI : System<DefaultUIContext> {
  void for_each_with(Entity &entity, DefaultUIContext &ctx, float) override {
    if (button(ctx, mk(entity, 0), "Click Me")) {
      // clicked
    }
  }
};

int main() {
  SystemManager systems;
  ui::setup<>(systems, std::make_unique<MyUI>());
  systems.run(1.f);
}
```

`ui::setup()` creates the UI root and every singleton, then registers the
update systems in the only order that works with your systems in between. It
defaults `InputAction` to `ui::DefaultAction`, so nothing above declares an
enum. Use `setup_with_resolution()` to pass a starting resolution; if your app
already registered `ProvidesCurrentResolution`, setup defers to it.

For finer control the pieces are still public. `init_ui_plugin()`,
`register_before_ui_updates()`, `register_after_ui_updates()`.

### Input actions

Every widget system is templated on an `InputAction` enum and looks its actions
up by name, so a custom enum must define all 26 values the plugin references
before it will compile. `ui::DefaultAction` ships that vocabulary; supply your
own only when you want UI actions fused with your game bindings.

## Widgets and configuration

| Widget | Header | Description |
|--------|--------|-------------|
| `div` | `imm_components.h` | Container / text label. Defaults to `children()` sizing. |
| `vsplit` / `hsplit` | `imm_components.h` | Divide a region into N parts and return all N at once. N is deduced from the size list. |
| `separator` | `imm_components.h` | Horizontal or vertical line. Optional center label (`"--- OR ---"` style). |
| `div` + `with_overflow` | `imm_components.h` | Scrollable/clipped container via `config.with_overflow(Overflow::Scroll, Axis::Y)`. |
| `decorative_frame` | `imm_components.h` | Decorative border. Styles: `KraftPaper`, `Simple`, `Inset`. |

| Widget | Header | Description |
|--------|--------|-------------|
| `button` | `imm_components.h` | Clickable button. Returns `true` on click. |
| `button_group` | `imm_components.h` | Row or column of equally-sized buttons. Returns clicked index. |
| `checkbox` | `imm_components.h` | Checkbox with label. Toggles a `bool&`. |
| `checkbox_no_label` | `imm_components.h` | Checkbox without label. |
| `checkbox_group` | `imm_components.h` | Group of checkboxes backed by `std::bitset`. Optional min/max selection count. |
| `radio_group` | `imm_components.h` | Single-select radio buttons with circular indicators. |
| `toggle_switch` | `imm_components.h` | iOS-style toggle. Styles: `Pill` (sliding knob) or `Circle` (checkmark/X). |
| `image_button` | `imm_components.h` | Clickable image/sprite. |

| Widget | Header | Description |
|--------|--------|-------------|
| `slider` | `imm_components.h` | Draggable slider (0.0–1.0). Keyboard left/right support. Optional handle label. |
| `rating` | `imm_value.h` | Star rating (integer `int&`, 1–10 stars). Click a star to set; click the top star again to clear. |
| `dropdown` | `imm_components.h` | Dropdown select menu. Absolute-positioned options list. |
| `text_input` | `text_input/component.h` | Single-line text input. Cursor, selection, clipboard, password masking. |
| `text_area` | `text_input/text_area.h` | Multiline text editor. Word wrap, vertical scrolling, line height config. |

| Widget | Header | Description |
|--------|--------|-------------|
| `tab_container` | `imm_components.h` | Horizontal tab row. Equal-width tabs, active highlighting. |
| `tab_strip` | `tab_strip.h` | Editor tabs over `TabItem`: dirty dot, close request, overflow menu, drag reorder. |
| `segmented_control` | `imm_components.h` | iOS-style segmented control. Equal segments in a track; selected shown as a pill. |
| `breadcrumbs` | `breadcrumbs.h` (via `immediate.h`) | Navigation trail. Clickable ancestors, current crumb emphasized; a width collapses the middle behind a dropdown, and segments with siblings grow a chevron. |
| `navigation_bar` | `imm_components.h` | `< Label >` navigation with arrow buttons. |
| `pagination` | `imm_components.h` | Page selector with `< 1 2 3 >` buttons. |

| Widget | Header | Description |
|--------|--------|-------------|
| `progress_bar` | `imm_components.h` | Read-only progress bar. Label styles: `Percentage`, `Fraction`, `Custom`, `None`. |
| `circular_progress` | `imm_components.h` | Radial progress ring. Configurable thickness, fill/track colors. |
| `image` | `imm_components.h` | Static image display. |
| `sprite` | `imm_components.h` | Spritesheet sprite with source rectangle. |
| `icon_row` | `imm_components.h` | Row of spritesheet icons with uniform scaling. |

| Widget | Header | Description |
|--------|--------|-------------|
| `alert` | `imm_layout.h` | Inline alert/callout (distinct from transient `toast`). Levels: `Info`, `Success`, `Warning`, `Error`. Optional dismiss returns true on click. |
| `setting_row` | `setting_row.h` | Label + control row for settings screens. Control types: `Toggle`, `Stepper`, `Slider`, `Display`, `Dropdown`. |

| Plugin | Header | Description |
|--------|--------|-------------|
| `modal` | `modal.h` | Modal dialogs. Helpers: `modal::info()`, `modal::confirm()`, `modal::fyi()`. Stacking, focus trapping, input blocking, `ClosedBy` modes. |
| `toast` | `toast.h` | Toast notifications. Levels: `Info`, `Success`, `Warning`, `Error`, `Custom`. Auto-dismiss, queue, animation. |

| Function | Description |
|----------|-------------|
| `pixels(N)` | Fixed pixel size |
| `percent(0.5f)` | Fraction of parent (0–1) |
| `screen_pct(0.3f)` | Fraction of the screen on that axis |
| `h720(40)` | Pixels at 720p baseline, scales with resolution |
| `w1280(100)` | Pixels at 1280p baseline, scales with resolution |
| `children()` | Shrink-wrap to content |
| `expand(weight)` / `flex_grow(weight)` | Fill remaining space proportionally |

## Nested containers

A container only nests well when each axis has one owner. Something in the
tree has to decide how big the box is — the screen, a definite parent, or the
content itself — and everything below that point measures against the answer.
Most broken layouts ask two owners at once, usually a `children()` parent
holding `percent()` children.

The working shape is break-ross's shop, runnable at
[`examples/catalog/ui/nested_shop_layout`](../../../examples/catalog/ui/nested_shop_layout/).
An absolute panel holds a title, a column of percent-width buttons and a
footer, and only the panel knows anything about the screen:

```cpp
auto panel = div(ctx, mk(root, 1), ComponentConfig{}
    .with_size({percent(0.64f), percent(0.82f)})       // definite, both axes
    .with_absolute_position(w1280(230.f), h720(64.f))
    .with_flex_direction(FlexDirection::Column)
    .with_padding(/* 24 each side */).with_gap(h720(12.f)));

div(ctx, mk(panel.ent(), 0), ComponentConfig{}.with_label("Ross's art shop")
    .with_size({percent(0.70f), h720(42.f)}));          // of the content area

auto items = div(ctx, mk(panel.ent(), 3), ComponentConfig{}
    .with_size({percent(1.f), expand()})                // what's left over
    .with_flex_direction(FlexDirection::Column)
    .with_padding(/* ... */).with_gap(h720(10.f)));

for (int i = 0; i < 5; ++i)
  button(ctx, mk(items.ent(), i), ComponentConfig{}.with_label(stock[i])
      .with_size({percent(1.f), h720(62.f)}));

auto footer = div(ctx, mk(panel.ent(), 4), ComponentConfig{}
    .with_size({percent(1.f), children()})              // as tall as its button
    .with_flex_direction(FlexDirection::Row));
```

Children of an absolute parent need no special configuration. The solver lays
the subtree out as ordinary flow, so percent and expand work inside an
absolute panel exactly as they do inside a flow container, provided the panel
itself has a definite size on that axis.

### Choosing between children, percent and expand

| Size | Who decides | Reach for it when |
|------|-------------|------------------|
| `children()` | The flow children, plus gaps and this box's padding | A footer, toolbar or card should be exactly as tall as what it holds |
| `percent(f)` | The parent's content area | A child should keep a fixed share of its parent at any resolution |
| `expand(w)` | Whatever the definite parent has left | One region should absorb the slack so its siblings stay put |

Three details carry most of the weight:

- **Percent means the content area.** It's a fraction of the parent minus the
  parent's padding, and then the child's own margins on that axis come off as
  well. That's why `percent(1.f)` buttons sit inside a padded column instead
  of spilling over its edges, and why a `percent(1.f)` child with a 16px left
  margin still ends flush with the content edge.
- **`children()` sums one axis and maxes the other.** A column is as tall as
  its flow children plus the gaps between them, and as wide as its widest
  child; padding is added around the result, while child margins count as
  part of the child. Absolute and hidden children don't contribute at all, so
  a badge pinned to a shrink-wrapped card won't stretch the card. A leaf with
  a label falls back to measuring its text.
- **`expand()` needs something definite above it.** On the main axis it splits
  the space remaining after fixed, percent and children-sized siblings, their
  margins and the gaps, in proportion to weight. On the cross axis children
  overlap rather than stack, so expand simply stretches across the content
  box. Put an expand child under a `children()` parent and it collapses to 0
  with a warning naming both elements, because a shrink-wrapped box has no
  leftover to hand out.

A percent child of a `children()` axis is the same contradiction facing the
other way: the solver reports an error and doesn't re-resolve the percent.
Give the parent a definite size, or size the child from its own content.

`children()` and `expand()` are easy to swap by accident, and the shop shows
what each is protecting. The items column expands, so the footer stays against
the bottom of the panel however tall the panel gets. Shrink-wrap that column
instead and the footer floats up under the last button. The footer itself is
`children()` tall, so raising the checkout button's height shortens the items
column rather than clipping the button.

### Absolute positioning, translate and margins

`with_absolute_position(x, y)` measures from the immediate parent's content
box, so an offset of 0 lands inside the parent's padding rather than on its
border. The four corner anchors work the same way: a `TrailingTop` inset counts
back from the content edge. The shop's coin badge uses that to line up with the
column below it instead of with the panel's outline.

For an absolute element the offset *is* its layout position. Component init
stores it on the component and clears the render translate, which is why the
whole subtree follows the panel and the renderer doesn't apply the offset a
second time. On a flow element `with_translate()` means something narrower: a
visual offset applied when drawing, while layout, siblings and the parent's
size all stay where the solver put them.

Don't position an absolute panel with margins. `rect()` treats a margin as an
offset and never subtracts it from an absolute size, so a `pixels(200)` panel
with a 50px margin is still 200 wide, just moved. The percent case is the one
that bites, because percent sizing subtracts the element's own margins before
`rect()` ever runs: `percent(0.5f)` of a 400px parent with a 40px left margin
comes out 160 wide, not 200. Put the distance in the absolute offset and the
size stays the size you asked for.

Padding has a similar split. Inside a definite box it reserves space and
shrinks the content area; around a `children()` box it's added to the measured
content. `with_gap()` only puts space between flow children, and that space is
counted both when a parent shrink-wraps and when expand divides what's left.

One last spelling trap, from the example's own padding helper: each padding
side resolves against its own axis. `Padding::all(h720(24))` therefore makes
the left inset 24/720 of the screen width. Use `w1280()` for horizontal
offsets and insets, `h720()` for vertical ones.
### Explicit rectangles and first-frame focus

A screen whose geometry already exists -- an SVG export, a legacy absolute
layout -- does not need to be re-expressed as flex. `with_rect({x, y, w, h})`
places a control in immediate-parent pixels (screen pixels under the UI root),
clears any margin that would offset it, and lets composite controls arrange
their own insides:

```cpp
slider(ctx, mk(root, 0), volume,
       ComponentConfig{}.with_label("Volume").with_rect({80, 120, 420, 44}));
checkbox(ctx, mk(root, 1), fullscreen,
         ComponentConfig{}.with_label("Fullscreen").with_rect({80, 190, 420, 44}));
dropdown(ctx, mk(root, 2), languages, language,
         ComponentConfig{}.with_label("Language").with_rect({80, 260, 420, 44}));
```

Keyboard/gamepad-first screens set `ctx.show_initial_focus = true` so the
grabbed control wears its ring on frame 1. Do not force `has_interacted`: no
interaction happened, and other systems read that bit literally. After real
input arrives the ordinary focus-visible rules take over.

## Composition and lifetime

`vsplit`/`hsplit` return regions from a list of Sizes; the cross axis fills the
container and expand() uses leftover main-axis space. Splits fill their parent
by default. Configure the parent normally; use `restyle` for generated regions.

`restyle` overlays explicitly set fields during the build pass. It cannot express
unset-vs-false for plain booleans or layout enums. Rebuild the base config each frame;
do not retain an element handle across frames for later styling. For widgets you
create directly, branch on ordinary ComponentConfig values instead.

Use stable `mk` identities and public component APIs. Distinguish logical Size values
from resolved pixels, and label wrapping from flex wrapping. Default flex is NoWrap.
Explicit font sizes, actual font variants and insets must agree between layout and paint.

Display type takes one `TextEffects` config for horizontal squeeze, blurred
shadow, gradient fill and chromatic fringing. See
[text effects](../../../docs/text-effects.md), which also covers pinned line
heights and the overflow indicator.

See [optional plugin APIs](../../../docs/plugins.md) for dialogs, prompts and charts,
[profiling](../../../docs/profiling.md) for the panel, and the
[backlog](../../../todo.md) for limitations. The root
[quick start](../../../README.md#quick-start) includes a window/event loop.

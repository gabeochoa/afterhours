# Text effects

Display type gets one config, `TextEffects`, because its four parts share a
draw. The renderer rasterises a line once, then blurs, tints, gradients and
squeezes that one raster. Layers built from the same mask can't drift apart
in placement, and the two UI renderers call the same function, so flipping
`use_batched` doesn't change the picture.

```cpp
div(ctx, mk(parent, 0),
    ComponentConfig{}
        .with_label("FLIGHT")
        .with_font("display", h720(120))
        .with_line_height(h720(102))          // the mock's line-height: .85
        .with_text_effects(
            TextEffects{}
                .with_horizontal_scale(0.84f) // not letter spacing
                .with_shadow(TextShadow::blurred(Color{20, 30, 90, 200}, 7.f))
                .with_chromatic(Color{0, 230, 255, 160},
                                Color{255, 40, 90, 160}, 3.f)
                .with_gradient(Color{255, 210, 90, 255},
                               Color{170, 50, 210, 255})));
```

Layers paint in order: shadow, chromatic pair, stroke, fill. An existing
`with_text_stroke()` composes with all of it, and a shadow set the older way
still counts when the effects carry none of their own.

## What each part means

**Squeeze** (`horizontal_scale`) is measurement, not paint. Layout,
wrapping, ellipsis, alignment, auto-fit, selection hit testing,
`measure_config`, `measure_text_line` and the overflow indicator all see the
squeezed advance, so a word at 84% occupies 84% of the width everywhere
anyone asks. Letter spacing was the old approximation, and it only moved
letters closer together. Here the glyphs themselves narrow. Zero, negative
and non-finite scales mean no squeeze, and the value clamps to 0.05–8.

**Blurred shadow** (`TextShadow::blurred`, or `blur_radius`) is a separable
Gaussian over the line's alpha. The radius is its standard deviation in
logical pixels, and the texture carries three of them on every side.
`TextShadow::soft()` and `with_soft_text_shadow()` now blur for real; before,
soft meant only a fainter copy, which is why blooms got faked with
translucent strokes. A hard shadow alone keeps the direct text draw it has
always had, with no raster involved.

**Gradient fill** colours the glyphs per pixel, so one letter changes colour
across itself. Horizontal runs across the measured advance of a line and
vertical down its measured line height, which puts the stops where
measurement said the text is. A gradient wins over the label colour and over
styled-run colours, and runs and animated units each take the slice of the
line they occupy, so the gradient stays continuous instead of restarting at
every colour change. Each wrapped row gets its own gradient across its own
advance.

**Chromatic pair** draws two tinted copies either side of the text, the
first at `-offset` and the second at `+offset`, with the fill on top.

Only the squeeze changes measurement. Shadow, gradient and fringing paint
past the advance without moving anything, the way CSS `text-shadow` behaves,
so a `Dim::Text` box stays the size of the text and a blur won't trip the
overflow indicator. The label clip does grow by what the decoration paints,
because a blur scissored to the glyphs it came from isn't a blur. An ancestor
clip still wins over that growth.

## Which backends produce pixels

| Backend | Blur, gradient, squeeze, fringing |
|---|---|
| Raylib | Real, from the face's glyph images |
| Sokol (Metal/Vulkan/web) | Real, from fontstash atlas quads |
| `none` | Records one call per layer |
| PSX | Records layers and charges the budget |

The recording backends don't fake anything. They have no glyphs and no GPU,
so they report `text_shadow_blur`, `text_chromatic`, `text_stroke` and
`text_gradient_h`/`text_gradient_v` calls with the measured box each layer
paints, and no blur happened. Tests can assert placement and measurement
there; they can't assert that anything spread.

A raylib or sokol face with no glyph images to rasterise — a missing atlas,
most often headless — falls back to plain copies with a one-time warning. The
label still appears, unsqueezed and unblurred, rather than vanishing because
a decoration couldn't be built.

Rotation follows plain text on each backend. Raylib rotates the layers
through the draw, while sokol takes the matrix the immediate renderer pushed,
so effected text turns exactly as far as plain text does and no further. The
batched renderer still doesn't rotate sokol text at all; that's the existing
batched-rotation gap, and effects don't widen it.

## Cost

Lines are cached by face, text, size and spacing, with tinted layers built
from the mask as they're asked for. Changing a colour, an offset or the
squeeze rebuilds nothing, because tints and placement aren't part of a cached
texture. Changing the text, the blur, the gradient stops or the stroke
thickness rebuilds that layer. The cache holds 64 lines or about 32 MB,
whichever comes first, and textures let go of mid-frame wait for the next
render pass.

Lines and bytes were never the scarce thing, though. A blurred label is two
GPU images, sokol's pools are fixed at 256, and 124 distinct blurred lines in
one frame ran them dry. Effects and strokes now share one handle allowance —
half the smallest sokol pool by default, the same 128 on raylib, retired
handles counted as spent because they still hold their slots. A line past
the allowance draws as plain copies rather than failing an image creation
the app cannot see coming. `text_raster::handle_stats()` says what is held,
live and retired, and `text_raster::set_handle_allowance()` moves the line
for an app that knows its own texture count. Raster scale follows the display scale, so effected text is as
crisp as the text around it, and a very long line gets a coarser raster
instead of no effect. Text that changes every frame, like a timer, is the
case to watch: it rasterises every frame, though only into a line-sized
texture.

Effects are for labels. Text inputs and text areas don't inherit them,
because a squeezed caret and selection model is a different job from display
type.

## Large type and the overflow indicator

Copy both numbers from the mock. A 120px word in the 102px box that
`line-height: .85` gives it needs `with_line_height()` for the 102, because
nothing else declares that the text occupies less than its face's line.

Measured height wasn't wrong here. Raylib reports the font size, and
fontstash reports ascent minus descent plus line gap, which is 120 for
Archivo Narrow, Atkinson and Roboto alike. Capital ink is only about 63–75px
of that, which is why tight CSS leading still shows the word, while
descenders really can reach past a box that tight. Without a pinned line
height the indicator therefore stays, since it's telling the truth about an
undeclared box.

What was wrong is that the fit check never heard about a pinned row. Layout
sized a `Dim::Text` box to `with_line_height()`, `measure_config` reported
it, and both renderers stacked rows at it, but the renderer compared the
face's natural line against the box anyway and flagged a box the library had
just sized. A pinned row now decides what pinned-size text occupies, in both
directions: a box smaller than the row you asked for still doesn't fit, and a
width overflow still reports. Height is also judged against the box rather
than the box less the vertical inset, which cancels out of centring and
isn't where the label gets scissored. Auto-fit still reserves the inset and
still sizes against the face's own line, because there the font size is the
question.

The immediate renderer also paints one indicator for a multiline block now.
It used to let each line rect answer for itself, and a row tighter than the
face made every line of a block that fits say it didn't.

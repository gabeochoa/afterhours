# Shadows

Three styles, and two of them are sized by different numbers.

```cpp
.with_hard_shadow(4, 4, color)                       // one offset rect
.with_soft_shadow(0, 6, 16, color)                   // layered rectangles
.with_gaussian_shadow(0, 4, 11, color)               // one blurred mask
.with_gaussian_shadow(0, 4, 11, color, 2)            // ... spread 2 a side
.with_gaussian_shadow_sigma(0, 4, 5.5f, color)       // the same, as sigma
```

`with_soft_shadow`'s number is a **total spread**: the distance its three to
eight rectangles grow, half of it a side. It was called `blur_radius` and is
`layered_spread` now, because a design token handed to it asked for something
else entirely.

`with_gaussian_shadow`'s number is a **CSS `box-shadow` blur radius**, which
is twice the Gaussian's sigma, and the number Figma exports. Blur 11 is sigma
5.5. CSS `filter: blur()` and SVG `feGaussianBlur` use sigma directly, and
Apple specifies no relation for `CALayer.shadowRadius`, so a token from one of
those belongs in `with_gaussian_shadow_sigma`, calibrated once at that call
site rather than by changing what the library means.

Spread grows the shape before it blurs, per side, and may be negative. A
sharp corner stays sharp, a rounded one stays concentric, and the corner
radius is resolved from the widget's own rect rather than a grown one.

The mask is cached per size, corner radius, corners, sigma, spread and
texture scale. Colour and offset are not in the key, so a hover colour and a
moving card are hits. A blur has no detail above its own sigma, so the texture
is downsampled accordingly and a large blur is a small texture. It is full
size rather than nine-sliced.

A card that clips its children keeps its shadow. Ancestor and scroll clips
still apply, because a shadow outside a viewport is outside it. The none and
PSX backends record one `shadow_gaussian` call with the destination the quad
would have painted; PSX charges one primitive and does not model the VRAM. If
a live GPU refuses the upload the shadow falls back to layers and says so
once, rather than losing the card edge.

`TextShadow::blur_radius` is still a sigma despite its name. Renaming it is a
follow-up.

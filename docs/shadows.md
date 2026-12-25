# Shadows

```cpp
.with_hard_shadow(4, 4, color)
.with_soft_shadow(0, 6, 16, color)
.with_gaussian_shadow(0, 4, 11, color)
.with_gaussian_shadow(0, 4, 11, color, 2)
.with_gaussian_shadow_sigma(0, 4, 5.5f, color)
```

`with_soft_shadow` takes a total spread, half a side. `with_gaussian_shadow` takes a CSS `box-shadow`/Figma blur radius (twice sigma, so blur 11 is sigma 5.5); tokens that already mean sigma belong in `with_gaussian_shadow_sigma`. Gaussian spread is per side and may be negative.

Masks are cached by size, corners, sigma, spread and texture scale, not color or offset, and aren't nine-sliced. Ancestor clips still cut a shadow, but a card's own child clip doesn't. Recording backends record one `shadow_gaussian` call; a refused GPU upload falls back to layers and warns once. `TextShadow::blur_radius` is still a sigma despite its name.

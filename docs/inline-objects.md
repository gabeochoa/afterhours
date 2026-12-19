# Inline models and icons

```cpp
#include <afterhours/src/plugins/inline_model.h>

register_inline_model("watermelon");            // from ModelLibrary
ui::register_inline_texture("icon:coin", coin); // or any texture

div(ctx, mk(root), ComponentConfig{}
    .with_rich_label("Click on the [model:watermelon] to go home")
    .with_font("Atkinson", pixels(24)));
```

The model spins, and it behaves like a big emoji: it sits in the line at
the font's size, wraps whole, and an ellipsis either keeps all of it or
drops all of it.

## Translations

Keep the token in the string and parse last, after the lookup and after
fmt has filled the params in. A locale can then put the watermelon first,
last, or wherever its grammar wants it, and nothing in your code changes.

```cpp
config.with_rich_label(Plugin::get_string(Key::GoHome));
```

`[[` escapes a bracket. A token nobody registered stays visible as its own
text, because a missing icon should look broken in a screenshot. In a test,
`inline_token_problems(translations)` returns one line per locale that
dropped, renamed, or invented a token; order doesn't count against it.

Pseudo-localization carries objects too, so the doubled and mirrored fake
languages stress them along with the words.

## Size and spacing

A box is one em tall and as wide as the thing in it, so it scales with the
font and doesn't change the line height. For models the width comes from
the widest the model projects while spinning, which keeps the box stable
as it turns, and the render target carries that same aspect so nothing
stretches. Set `InlineModelOptions::width_em` if you'd rather choose.

There's no built-in bearing. The spaces in your sentence are the spacing,
and the model fills its box closely enough that `[model:watermelon].` still
reads fine.

## What it costs, and where it doesn't work

One render target per registered model, refreshed when the angle changes by
a whole degree, so a paragraph of watermelons is one small 3D pass and a
handful of quads. The angle comes from `graphics::get_time()`, which is
simulated headless, so screenshots stay deterministic.

Models are raylib-only. On other backends the box and the alt text remain
and nothing paints in it. Objects aren't clickable or focusable yet; put
the sentence in a button if the whole thing should act, and treat the model
as part of the label. Text dumps and `expect_text` read the alt text, so a
script asks for "Click on the watermelon to go home".

# Sokol web example

`main.cpp` runs bouncing ECS entities with `graphics::run`. `sokol_impl.cc` is the
single SOKOL_IMPL/Fontstash translation unit. Build selects SOKOL_METAL on macOS or
SOKOL_GLES3 on web; AFTER_HOURS_USE_METAL selects the Sokol adapter in both cases.

From this directory, `make` builds the macOS `demo`; `make web` produces
`output/web/index.html` with its js and wasm, zipped beside it, through
`tools/web.mk` the way a game would. The SDK can be on PATH or at `~/emsdk`.
`make web-test` boots that build in headless Chrome and checks the pixels,
and `make web-serve` serves it on http://localhost:8000/index.html.
WebAssembly needs HTTP, not file URLs.

`tools/web.mk` enables WebGL2/GLES3. Sokol drives requestAnimationFrame; do
not add another Emscripten main loop. See the root
[web setup](../../README.md#web-emscripten) for the raylib half and its audio
memory rules.

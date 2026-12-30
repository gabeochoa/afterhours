# Sokol web example

`main.cpp` runs bouncing ECS entities with `graphics::run`. `sokol_impl.cc` is the
single SOKOL_IMPL/Fontstash translation unit. Build selects SOKOL_METAL on macOS or
SOKOL_GLES3 on web; AFTER_HOURS_USE_METAL selects the Sokol adapter in both cases.

From this directory, `make` builds the macOS `demo`; `make web` produces
index.html/js/wasm. Install and activate the Emscripten SDK and source its
emsdk_env.sh first. `make serve` serves http://localhost:8000/index.html;
WebAssembly needs HTTP, not file URLs.

The Makefile enables WebGL2/GLES3. Sokol drives requestAnimationFrame; do not add
another Emscripten main loop. The stock shell supplies canvas id `canvas`.
Raylib applications instead use `tools/web.mk`; see the root
[web setup](../../README.md#web-emscripten--raylib) for audio memory and fullscreen requirements.

## Web audio runs on a deprecated node

Sokol and raylib/miniaudio both use `ScriptProcessorNode`. Audio works today, with a main-thread callback and a 2048-frame buffer at 44.1kHz (~46ms), so long frames can glitch. Autoplay resumes on first input.

Checked 24 December 2026: upstream sokol still uses `createScriptProcessor`, byte-identical to the vendored header, with no AudioWorklet migration. `saudio_js_init` does not check for the API, so browser removal would throw during setup, not merely silence the game. Raylib is no escape; `tools/web.mk` already forbids `ALLOW_MEMORY_GROWTH` for miniaudio.

We will not fork `sokol_audio.h` until upstream lands a worklet, a browser announces removal (or a shipped game breaks), or measured glitches cannot be tuned away and the host can serve cross-origin isolation headers. Don't design web audio around precise timing.

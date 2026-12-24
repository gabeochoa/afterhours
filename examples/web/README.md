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

Sokol audio on the web goes through `ScriptProcessorNode`, and Chrome says so
in the console on every run. Audio works today. This note exists because
"deprecated for years" is exactly the kind of thing that stays true right up
until a game ships on it, so it's worth knowing what you'd be shipping and
what would make us change it.

Checked on 24 December 2026: upstream `floooh/sokol` master still uses
`createScriptProcessor`, and its `sokol_audio.h` is byte-identical to the copy
vendored here on 3 December (`6b64bffa`; the header carries no version stamp
of its own, so the comparison is against master rather than a version
number). There's no AudioWorklet migration to pull in. The header's own
comment explains why upstream hasn't moved: a worklet runs in its own thread
and module, so getting samples out of the main thread means shared memory or
a ring buffer across a message port, and that's a lot more machinery than a
callback.

What it costs you now is latency and glitches, not silence. The callback runs
on the browser's main thread, the same one drawing your frames, with a
2048-frame buffer at 44.1kHz. That's about 46ms of buffer, and a frame that
stalls longer than the buffer has left will be audible. Our mixer in
`audio_helpers.h` runs inside that callback too, mutex and all, so a heavy
frame and a heavy mix compete for the same thread. Autoplay is handled:
sokol resumes the context on the first click, touch, or key, so a game that
starts silent and finds its voice on the first input is behaving normally.

What would break is worth being precise about, because it isn't graceful.
`saudio_js_init` calls `createScriptProcessor` without checking that it
exists. A browser that removes the node doesn't give you a quiet game with
`IsAudioDeviceReady()` false; it throws during audio setup. If you're
shipping a web build you care about, that console warning is a real
dependency on a browser keeping a deprecated API alive.

Raylib on the web isn't the escape hatch it looks like. Its audio is
miniaudio, which sits on the same deprecated node, and this repo already
carries the scar tissue: `tools/web.mk` forbids `ALLOW_MEMORY_GROWTH` because
miniaudio caches `HEAPF32` views that detach when memory grows. Moving a game
to raylib to dodge this trades one ScriptProcessor for another.

We're not forking `sokol_audio.h` for this. A worklet backend is a real piece
of work — a separate module the build has to emit, a ring buffer, and either
`SharedArrayBuffer`, which needs cross-origin isolation headers your host may
not let you set, or a message port with its own latency story. Three things
would trigger it:

1. Upstream lands AudioWorklet support, in which case we re-vendor and test
   the mixer against it.
2. A browser announces a removal date, or a shipped game starts failing to
   start audio in one.
3. A web game measures glitches it can't tune away with buffer size, and its
   host can serve the isolation headers a worklet wants.

Until one of those happens, ship it with your eyes open, and don't build a
web game's audio design around precise timing.

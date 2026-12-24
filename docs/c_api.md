# The C boundary

`src/afterhours_c.h` is a plain C11 facade over the library, written so Odin, Zig, and C programs don't each carry a private C++ shim. It isn't the whole library, and this page says where it stops. C++ consumers who never include it aren't affected at all.

## Build it

```sh
make -C tools/c_api check
```

That compiles `src/afterhours_c.cpp`, archives it as `tools/c_api/build/libafterhours_c.a`, then builds and runs a C program against the archive. Pass `RAYLIB_PREFIX=/path/to/raylib` when Raylib isn't where Homebrew puts it, and `BUILD_DIR=...` to keep the output somewhere else.

One translation unit is the design, not an accident. The facade unit registers the graphics backend, which wants exactly one unit, and it includes `files.cpp` last. A consumer therefore shouldn't compile either of those separately. The link line runs in static-archive order:

```text
program.o  libafterhours_c.a  libraylib.a  libc++ + frameworks
```

The recipe links its example with `cc` and names libc++ itself, so the C++ standard library doesn't arrive as a side effect somebody has to rediscover. macOS and Linux are covered. Windows isn't, because its backend unit needs its own work and a recipe that looks portable while failing there would waste more time than an error.

## Compatibility

`ah_backend_info_query` reports what the compiled unit expects, before any window or device exists. Believe it over a header somebody installed separately.

| Thing | State |
| --- | --- |
| C API | 1.0.0. Structs that may grow carry `struct_size`, and the library refuses one that's too small. |
| Backend | Raylib only. Another backend fails at compile time with a sentence saying so, rather than linking a facade that quietly draws nothing. |
| Raylib 5.5 | Tested locally, headless GL included. |
| Raylib 6.x | Afterhours supports both, and the facade goes through the library's wrappers where they exist. CI builds against Homebrew's Raylib, which isn't the same claim as a hand run against 6.2. |
| Sokol | Doesn't cross. The header carries no Raylib types, so the ABI doesn't have to change when it does. |
| Odin, Zig | Neither is a CI dependency. A binding declares the POD structs and callbacks from the header and links the same archive in the same order. |

Structs are mirrored by hand in a binding, so field types stay boring on purpose. Booleans are `int32_t`, handles are opaque or plain numbers, and nothing in the header is a C++ type. The test suite compiles every scenario with `cc -std=c11 -Wpedantic -Werror`, because a C++ test calling the API wouldn't prove the header is C.

## What's inside

A world owns a real entity collection and system manager, with render-only and exact fixed-step doors and a tick count per world. Input reads and injection share the library's injector. Graphics covers the whole config, frames, render textures, and capture. Assets cover fonts, textures, meshes, a diffuse material, cameras, draw state, and immediate batches. Audio covers a real device, a null device that renders exact blocks on request, sounds, music, and streams whose callbacks carry userdata.

Two costs deserve to be read rather than discovered.

Registered components are blobs. C can't instantiate a component type per registration, so an entity holds one real component containing an aligned blob per registered component. A system walks the membership list for "has any C component" and checks blobs after that, blobs aren't laid out together, and typed C++ code in the same process shares the entities without sharing the vocabulary.

Capture runs top row first. OpenGL hands a render texture back bottom-up and the library's screenshot helpers flip it, while the raw texture readback defaults to no flip; that's how rockbottom's movie writer reversed rows its screenshots didn't. This boundary offers only the top-down contract. The copy is synchronous, dimensions are physical pixels, and alpha is whatever was rendered.

## Errors and lifetimes

Errors are values, and the last error on a thread carries a sentence. Handles remember their session: graphics assets carry a context epoch, audio handles carry a session, and entity handles are generation-checked. Operations on a stale handle fail with a state error, while destroying one only frees the handle. That last part matters more than it sounds, because it takes the load-bearing shutdown order out of a game.

Strings and buffers the library hands back belong to the caller, who frees them with the matching call. Userdata never does. The header states ownership per function, and it stays in charge when this page and the header seem to disagree.

## What's outside

UI, settings, translation, typed components, shaders, model files, vertex colours, extra material maps, separate blend factors, nested render targets, async capture, window events, sound buses and fades, spatial voices, file groups and locks, and Sokol. Some of those have C++ rows of their own in flight, and the facade shouldn't fork them while they move.

## The compiled library work

PR #583 builds an optional static library inside a game that uses it, with a config fingerprint. That's substrate rather than an ABI: it answers how a C++ game stops recompiling headers, while this archive answers how a non-C++ game calls the library at all. When #583 lands, this recipe should adopt its flags rather than keep a second opinion about them.

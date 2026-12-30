# Building a game with tools/game.mk

```make
APP_NAME := my_game
APP_ID := com.example.my_game
APP_VERSION := 0.2.0
BACKEND := sokol

include vendor/afterhours/tools/game.mk
```

`APP_NAME` required; sources default `src/*.cpp`, or set `SOURCES`. Header in `tools/game.mk` lists all inputs.

- `make` builds into `output/`, copies resources, and includes `files.cpp`, `settings.cpp`, yyjson as C by default. `PLUGINS` changes or empties that.
- `make windows` cross-compiles with zig. Sokol becomes Vulkan; raylib requires `RAYLIB_WINDOWS_DIR`, never a guessed path.
- `make package` makes `.app`; `make package-windows` makes versioned exe/DLL/resources zip.
- Name/version/build-id defines depend on a stamp, so new commits cannot leave stale ids.
- `COVERAGE=1` has its own objects and system compiler, since zig lacks LLVM profile runtime. Web is `tools/web.mk`.

No PCH/compiled core: `EXTRA_CXXFLAGS`, `EXTRA_OBJECT_DEPS`, and exported `AH_GAME_*` variables are the seam. No Steam/capture/marketing packaging.

`examples/game_mk` is a headless whole game; `tests/game_mk_test.cpp` checks make output without zig.

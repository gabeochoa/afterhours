# A game in Zig

`zig build run`: `ah.collectCpp` walks and sorts `src/`, excluding `src/testing/`; `ah.add` brings flags, files/settings objects, and yyjson as C. Adding a `.cpp` is enough.

`vendor/afterhours` symlinks this checkout because Zig will not import above the build root.

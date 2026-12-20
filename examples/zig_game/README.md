# A game in Zig

`zig build run` builds this from `build.zig`, which lists no sources:
`ah.collectCpp` walks `src/`, sorts what it finds, and leaves out
`src/testing/`, while `ah.add` from `tools/afterhours.zig` brings the flags,
the files and settings objects, and yyjson as C. Adding a `.cpp` under `src/`
is the whole job.

`vendor/afterhours` is a symlink to this checkout, because Zig won't import
a file above the build root and a real game has the submodule there anyway.

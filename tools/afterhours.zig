//! Compile-speed glue for a game built with Zig: PCH, objects, dependencies,
//! debug level, cache and the implementation objects, in one place. The Make
//! half is tools/afterhours.mk and the two make the same promises.
//!
//!     const ah = @import("vendor/afterhours/tools/afterhours.zig");
//!     ah.add(b, exe, .{
//!         .root = "vendor/afterhours",
//!         .backend = .raylib,
//!         .ui_sources = &.{ "src/main.cpp", "src/hud.cpp" },
//!         .ecs_sources = &.{"src/sim.cpp"},
//!         .plain_sources = &.{"src/stb_impl.cpp"},
//!         .impl = .{ .files = true, .settings = true, .yyjson = true },
//!         .debug = .modules,
//!     });
//!
//! `ah.collectCpp(b, "src", .{})` walks a directory for the games whose
//! sources don't need sorting into profiles by hand.
//!
//! Like the .mk, this does not package, sign, bundle or build for the web,
//! and linking frameworks and raylib stays the game's. Tested with Zig
//! 0.16; std.Build moves, and this file will need the same attention every
//! other build.zig does.
//!
//! Two things are different under Zig and worth knowing before trusting it.
//! The cache is Zig's own content cache, not ccache: objects and their
//! depfiles are already keyed by what went into them, so there is no second
//! cache to configure and no sloppiness to get wrong. And std.Build has no
//! PCH concept, no way to name a generated file in a C source's flags, and
//! does not show the clang arguments it adds itself. So the PCH is built by
//! a Run step at a path this file chooses, with `zig c++` and the flags
//! below, and the sources name it in their flags. That is measured working
//! for a native macOS build; a cross build hands the PCH the module's
//! triple, and if Zig's own arguments ever disagree with it clang says so
//! rather than compiling something else. `pch = false` is the escape hatch.
//!
//! The PCH Run step has no declared outputs, which Zig reads as side
//! effects, so it runs every build. tools/ah_pch.py is a no-op while the
//! headers in its depfile are unchanged, and that is cheaper and more
//! correct than teaching the graph to hash a few hundred headers itself.

const std = @import("std");

pub const Backend = enum { raylib, sokol, none, psx };

/// Same profiles and same trades as tools/afterhours.mk: full puts every
/// type in every object, modules puts them once in the PCH, line keeps
/// backtraces without locals, none is for CI.
pub const Debug = enum { full, modules, line, none };

pub const Impl = struct {
    files: bool = true,
    settings: bool = false,
    yyjson: bool = false,
    file_watcher: bool = false,
    /// Defaults to the sokol backend needing it. Set it only to say no.
    sokol: ?bool = null,
};

pub const Options = struct {
    /// afterhours, relative to the build root.
    root: []const u8,
    backend: Backend = .raylib,
    ui_sources: []const []const u8 = &.{},
    graphics_sources: []const []const u8 = &.{},
    ecs_sources: []const []const u8 = &.{},
    /// No PCH: implementation files, replaced logging, anything
    /// ah_pch.py check refuses.
    plain_sources: []const []const u8 = &.{},
    impl: Impl = .{},
    debug: Debug = .full,
    pch: bool = true,
    pch_dir: []const u8 = "build/afterhours/pch",
    /// Extra -D spellings, on the command line where a PCH can see them.
    defines: []const []const u8 = &.{},
    /// Extra include directories, relative to the build root or absolute.
    include_dirs: []const []const u8 = &.{},
    pch_before: []const []const u8 = &.{},
    pch_after: []const []const u8 = &.{},
    cxxflags: []const []const u8 = &.{ "-std=c++20", "-Wall", "-Wextra" },
    /// The compiler that builds the PCH. It has to be the clang Zig compiles
    /// with, which is why this is not the system clang++.
    cxx: []const u8 = "zig c++",
    python: []const u8 = "python3",
    brew_prefix: ?[]const u8 = null,
    raylib_prefix: ?[]const u8 = null,
};

const Strings = std.ArrayList([]const u8);

fn append(b: *std.Build, list: *Strings, items: []const []const u8) void {
    list.appendSlice(b.allocator, items) catch @panic("OOM");
}

fn debugFlag(debug: Debug) []const u8 {
    return switch (debug) {
        .full => "-g",
        .modules => "-gmodules",
        .line => "-gline-tables-only",
        .none => "-g0",
    };
}

fn backendDefine(backend: Backend) []const u8 {
    return switch (backend) {
        .raylib => "-DAFTER_HOURS_USE_RAYLIB=",
        .sokol => "-DAFTER_HOURS_USE_SOKOL=",
        .none => "-DAFTER_HOURS_USE_NONE=",
        .psx => "-DAFTER_HOURS_USE_PSX=",
    };
}

fn optimizeFlag(optimize: ?std.builtin.OptimizeMode) []const u8 {
    // Only the PCH is told. Zig owns the objects' optimisation, and a PCH
    // instantiated at another level is a PCH for another configuration.
    return switch (optimize orelse .Debug) {
        .Debug => "-O0",
        .ReleaseSafe => "-O2",
        .ReleaseFast => "-O3",
        .ReleaseSmall => "-Os",
    };
}

fn prefix(b: *std.Build, given: ?[]const u8, env: []const u8) []const u8 {
    if (given) |value| return value;
    if (b.graph.environ_map.get(env)) |value| return value;
    return "/opt/homebrew";
}

const Glue = struct {
    b: *std.Build,
    exe: *std.Build.Step.Compile,
    options: Options,
    root: []const u8,
    flags: []const []const u8,
    pch_flags: []const []const u8,
    language: std.Build.Module.CSourceLanguage,
    language_name: []const u8,

    fn pchCommand(self: Glue, verb: []const u8, profile: []const u8) []const []const u8 {
        const b = self.b;
        var argv: Strings = .empty;
        append(b, &argv, &.{
            self.options.python,
            b.fmt("{s}/tools/ah_pch.py", .{self.root}),
            verb,
            "--profile",
            profile,
            "--out",
            b.pathFromRoot(self.options.pch_dir),
            "--backend",
            @tagName(self.options.backend),
            "--cxx",
            self.options.cxx,
            "--language",
            self.language_name,
        });
        for (self.options.pch_before) |header| {
            append(b, &argv, &.{ "--include-before", header });
        }
        for (self.options.pch_after) |header| {
            append(b, &argv, &.{ "--include-after", header });
        }
        append(b, &argv, &.{"--"});
        append(b, &argv, self.pch_flags);
        return argv.items;
    }

    fn sources(self: Glue, profile: ?[]const u8, files: []const []const u8) void {
        if (files.len == 0) return;
        const b = self.b;
        const module = self.exe.root_module;
        var flags: Strings = .empty;
        append(b, &flags, self.flags);

        if (self.options.pch) {
            if (profile) |name| {
                const printed = b.run(self.pchCommand("path", name));
                const path = std.mem.trim(u8, printed, " \t\r\n");
                const build = b.addSystemCommand(self.pchCommand("build", name));
                build.setName(b.fmt("afterhours {s} PCH", .{name}));
                self.exe.step.dependOn(&build.step);

                // The same check the Make recipe runs, once for the group:
                // a define in a source file would compile the PCH's meaning
                // and say nothing.
                var check: Strings = .empty;
                append(b, &check, &.{
                    self.options.python,
                    b.fmt("{s}/tools/ah_pch.py", .{self.root}),
                    "check",
                });
                for (files) |file| append(b, &check, &.{b.pathFromRoot(file)});
                append(b, &check, &.{"--"});
                append(b, &check, self.flags);
                const checked = b.addSystemCommand(check.items);
                checked.setName(b.fmt("afterhours {s} PCH eligibility", .{name}));
                self.exe.step.dependOn(&checked.step);

                append(b, &flags, &.{ "-include-pch", b.dupe(path) });
            }
        }
        for (files) |file| {
            module.addCSourceFile(.{
                .file = b.path(file),
                .flags = flags.items,
                .language = self.language,
            });
        }
    }

    fn implSource(self: Glue, sub_path: []const u8) void {
        // Never with a PCH: these define the sentinels that say they were
        // compiled, or SOKOL_IMPL.
        self.exe.root_module.addCSourceFile(.{
            .file = .{ .cwd_relative = self.b.fmt("{s}/{s}", .{ self.root, sub_path }) },
            .flags = self.flags,
            .language = self.language,
        });
    }
};

pub fn add(b: *std.Build, exe: *std.Build.Step.Compile, options: Options) void {
    const module = exe.root_module;
    const root = b.pathFromRoot(options.root);
    const target = module.resolved_target orelse b.graph.host;
    const objective = options.backend == .sokol and target.result.os.tag == .macos;

    // <afterhours/...> must name this checkout whatever its directory is
    // called, exactly as the makefiles pin it. A bare include of the parent
    // silently picks up a sibling clone.
    const include_root = b.fmt("{s}/.afh-include", .{b.pathFromRoot(options.pch_dir)});
    _ = b.run(&.{
        "sh",                                                                                             "-c",
        b.fmt("mkdir -p '{s}' && ln -sfn '{s}' '{s}/afterhours'", .{ include_root, root, include_root }),
    });

    const brew = prefix(b, options.brew_prefix, "BREW_PREFIX");
    var flags: Strings = .empty;
    append(b, &flags, options.cxxflags);
    append(b, &flags, &.{
        debugFlag(options.debug),
        backendDefine(options.backend),
        "-DFMT_HEADER_ONLY=",
    });
    append(b, &flags, options.defines);
    append(b, &flags, &.{
        "-isystem", include_root,
        "-isystem", b.fmt("{s}/vendor", .{root}),
        "-isystem", b.fmt("{s}/include", .{brew}),
    });
    if (options.backend == .raylib) {
        const raylib = prefix(b, options.raylib_prefix, "RAYLIB_PREFIX");
        append(b, &flags, &.{b.fmt("-I{s}/include", .{raylib})});
    }
    for (options.include_dirs) |dir| {
        const absolute = if (std.fs.path.isAbsolute(dir)) dir else b.pathFromRoot(dir);
        append(b, &flags, &.{ "-isystem", absolute });
    }

    var pch_flags: Strings = .empty;
    append(b, &pch_flags, flags.items);
    append(b, &pch_flags, &.{optimizeFlag(module.optimize)});
    if (!target.query.isNative()) {
        const triple = target.result.zigTriple(b.allocator) catch @panic("OOM");
        append(b, &pch_flags, &.{ "-target", triple });
    }

    const glue = Glue{
        .b = b,
        .exe = exe,
        .options = options,
        .root = root,
        .flags = flags.items,
        .pch_flags = pch_flags.items,
        .language = if (objective) .objective_cpp else .cpp,
        .language_name = if (objective) "objective-c++" else "c++",
    };
    glue.sources("ui", options.ui_sources);
    glue.sources("graphics", options.graphics_sources);
    glue.sources("ecs", options.ecs_sources);
    glue.sources(null, options.plain_sources);

    if (options.impl.files) glue.implSource("src/plugins/files.cpp");
    if (options.impl.settings) glue.implSource("src/plugins/settings.cpp");
    if (options.impl.file_watcher) glue.implSource("src/plugins/file_watcher.cpp");
    if (options.impl.sokol orelse (options.backend == .sokol)) {
        // The canonical sokol TU is the web example's; no second copy.
        glue.implSource("examples/web/sokol_impl.cc");
    }
    if (options.impl.yyjson) {
        module.addCSourceFile(.{
            .file = .{ .cwd_relative = b.fmt("{s}/vendor/yyjson/yyjson.c", .{root}) },
            .flags = &.{
                "-std=c99",
                "-Wall",
                "-Wextra",
                if (options.debug == .modules) "-g" else debugFlag(options.debug),
            },
            .language = .c,
        });
    }
}

pub const CollectOptions = struct {
    depth: enum { flat, recursive } = .recursive,
    /// Paths or directory prefixes to leave out, spelled the way the
    /// result spells them: `src/testing/` drops that whole directory.
    exclude: []const []const u8 = &.{},
};

/// Every .cpp under a directory, sorted.
///
/// A game whose sources all want the same treatment shouldn't have to edit
/// build.zig to add a file, which is how pharmasea's build already worked.
/// Hand the result to whichever profile fits, and list the exceptions
/// yourself:
///
///     .plain_sources = ah.collectCpp(b, "src", .{ .exclude = &.{"src/testing/"} }),
///
/// Walk order is filesystem order, so the result is sorted: otherwise the
/// same tree keys Zig's cache differently on another machine. A directory
/// that isn't there, or one holding no .cpp at all, stops the build by
/// name rather than linking a game with no main in it.
pub fn collectCpp(
    b: *std.Build,
    sub_path: []const u8,
    options: CollectOptions,
) []const []const u8 {
    const io = b.graph.io;
    var dir = b.build_root.handle.openDir(io, sub_path, .{ .iterate = true }) catch |err|
        std.debug.panic("collectCpp cannot open {s}: {t} (submodules checked out?)", .{ sub_path, err });
    defer dir.close(io);

    var list: Strings = .empty;
    switch (options.depth) {
        .flat => {
            var it = dir.iterate();
            while (it.next(io) catch @panic("iterate failed")) |entry| {
                if (entry.kind != .file or !std.mem.endsWith(u8, entry.name, ".cpp")) continue;
                collectOne(b, &list, b.pathJoin(&.{ sub_path, entry.name }), options);
            }
        },
        .recursive => {
            var walker = dir.walk(b.allocator) catch @panic("OOM");
            defer walker.deinit();
            while (walker.next(io) catch @panic("walk failed")) |entry| {
                if (entry.kind != .file or !std.mem.endsWith(u8, entry.basename, ".cpp")) continue;
                // entry.path is only valid until the next next(); pathJoin dupes it.
                collectOne(b, &list, b.pathJoin(&.{ sub_path, entry.path }), options);
            }
        },
    }
    if (list.items.len == 0) {
        std.debug.panic("collectCpp found no .cpp files under {s}", .{sub_path});
    }
    std.mem.sort([]const u8, list.items, {}, struct {
        fn lessThan(_: void, a: []const u8, c: []const u8) bool {
            return std.mem.lessThan(u8, a, c);
        }
    }.lessThan);
    return list.items;
}

fn collectOne(
    b: *std.Build,
    list: *Strings,
    path: []const u8,
    options: CollectOptions,
) void {
    for (options.exclude) |excluded| {
        const directory = std.mem.endsWith(u8, excluded, "/");
        if (std.mem.eql(u8, path, excluded) or
            (directory and std.mem.startsWith(u8, path, excluded))) return;
    }
    list.append(b.allocator, path) catch @panic("OOM");
}

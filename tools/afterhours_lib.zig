//! Static library in-game; same Options both calls. docs/compiled_mode.md.

const std = @import("std");

pub const Options = struct {
    /// afterhours, relative to the build root, as in tools/afterhours.zig.
    root: []const u8,
    target: std.Build.ResolvedTarget,
    /// Game's mode; library objects still -O2.
    optimize: std.builtin.OptimizeMode = .Debug,
    /// The game's afterhours_config.h, relative to the build root.
    config: ?[]const u8 = null,
    /// Groups to build. Empty means every group in the list.
    groups: []const []const u8 = &.{},
    /// Include directories, relative to the build root or absolute.
    include_dirs: []const []const u8 = &.{},
    system_include_dirs: []const []const u8 = &.{},
    /// Defines/target, both sides. Not optimisation or include paths.
    common_flags: []const []const u8 = &.{},
    cxxflags: []const []const u8 = &.{ "-std=c++20", "-Wall", "-Wextra" },
    cflags: []const []const u8 = &.{"-std=c99"},
    lib_opt_flags: []const []const u8 = &.{ "-O2", "-gline-tables-only" },
    name: []const u8 = "afterhours",
};

const manifest = @embedFile("afterhours_lib_sources.txt");

const Row = struct { group: []const u8, source: []const u8 };

fn rows(b: *std.Build) []const Row {
    var list: std.ArrayList(Row) = .empty;
    var lines = std.mem.splitScalar(u8, manifest, '\n');
    while (lines.next()) |line| {
        var fields = std.mem.tokenizeScalar(u8, line, ' ');
        const group = fields.next() orelse continue;
        if (std.mem.startsWith(u8, group, "#")) continue;
        const source = fields.next() orelse
            std.debug.panic("afterhours_lib_sources.txt: '{s}' is not '<group> <source>'", .{line});
        list.append(b.allocator, .{ .group = group, .source = source }) catch
            @panic("OOM");
    }
    return list.items;
}

fn contains(names: []const []const u8, name: []const u8) bool {
    for (names) |candidate| {
        if (std.mem.eql(u8, candidate, name)) return true;
    }
    return false;
}

/// Units these options select, for games with own build steps.
pub fn sources(b: *std.Build, options: Options) []const []const u8 {
    const all = rows(b);
    var known: std.ArrayList([]const u8) = .empty;
    for (all) |row| {
        if (!contains(known.items, row.group)) {
            known.append(b.allocator, row.group) catch @panic("OOM");
        }
    }
    for (options.groups) |group| {
        if (!contains(known.items, group)) {
            std.debug.panic(
                "afterhours groups: '{s}' is not in afterhours_lib_sources.txt",
                .{group},
            );
        }
    }

    var selected: std.ArrayList([]const u8) = .empty;
    for (all) |row| {
        if (options.groups.len != 0 and !contains(options.groups, row.group))
            continue;
        if (std.mem.endsWith(u8, row.source, ".mm") and
            !options.target.result.os.tag.isDarwin()) continue;
        selected.append(b.allocator, row.source) catch @panic("OOM");
    }
    if (!contains(selected.items, "src/lib/config_fingerprint.cpp")) {
        @panic("afterhours groups leave out the config fingerprint; core is not optional");
    }
    return selected.items;
}

fn path(b: *std.Build, given: []const u8) std.Build.LazyPath {
    return if (std.fs.path.isAbsolute(given))
        .{ .cwd_relative = given }
    else
        b.path(given);
}

fn configure(b: *std.Build, module: *std.Build.Module, options: Options) void {
    module.addCMacro("AH_COMPILED", "1");
    if (options.config) |config| {
        module.addIncludePath(b.path(std.fs.path.dirname(config) orelse "."));
        module.addCMacro(
            "AFTER_HOURS_USER_CONFIG",
            b.fmt("\"{s}\"", .{std.fs.path.basename(config)}),
        );
    }
    for (options.include_dirs) |dir| module.addIncludePath(path(b, dir));
    for (options.system_include_dirs) |dir| {
        module.addSystemIncludePath(path(b, dir));
    }
}

fn flags(
    b: *std.Build,
    parts: []const []const []const u8,
) []const []const u8 {
    var list: std.ArrayList([]const u8) = .empty;
    for (parts) |part| {
        list.appendSlice(b.allocator, part) catch @panic("OOM");
    }
    return list.items;
}

pub fn addLibrary(b: *std.Build, options: Options) *std.Build.Step.Compile {
    const module = b.createModule(.{
        .target = options.target,
        .optimize = options.optimize,
        // Zig Debug instruments C; library must not be the slow half.
        .sanitize_c = .off,
        .link_libcpp = true,
    });
    configure(b, module, options);

    // Per language: -std=c++20 is not a C flag.
    var cxx: std.ArrayList([]const u8) = .empty;
    var c: std.ArrayList([]const u8) = .empty;
    for (sources(b, options)) |source| {
        const list = if (std.mem.endsWith(u8, source, ".c")) &c else &cxx;
        list.append(b.allocator, source) catch @panic("OOM");
    }
    if (cxx.items.len != 0) {
        module.addCSourceFiles(.{
            .root = b.path(options.root),
            .files = cxx.items,
            .flags = flags(b, &.{
                options.common_flags, options.cxxflags, options.lib_opt_flags,
            }),
        });
    }
    if (c.items.len != 0) {
        module.addCSourceFiles(.{
            .root = b.path(options.root),
            .files = c.items,
            .flags = flags(b, &.{
                options.common_flags, options.cflags, options.lib_opt_flags,
            }),
        });
    }

    return b.addLibrary(.{
        .linkage = .static,
        .name = options.name,
        .root_module = module,
    });
}

/// Game's half: config, check unit, archive.
pub fn configureGame(
    b: *std.Build,
    module: *std.Build.Module,
    library: *std.Build.Step.Compile,
    options: Options,
) void {
    configure(b, module, options);
    module.addCSourceFile(.{
        .file = b.path(options.root).path(b, "src/lib/config_check.cpp"),
        .flags = flags(b, &.{
            options.common_flags, options.cxxflags, &.{"-O0"},
        }),
    });
    module.linkLibrary(library);
}

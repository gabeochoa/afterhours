const std = @import("std");
const ah = @import("vendor/afterhours/tools/afterhours.zig");

// A whole game build in Zig, with no source list to keep in step: adding a
// .cpp under src/ is enough. Linking stays here, as tools/afterhours.zig
// says, and this game has nothing to link beyond the library objects.

pub fn build(b: *std.Build) void {
    const target = b.standardTargetOptions(.{});
    const optimize = b.standardOptimizeOption(.{});

    const mod = b.createModule(.{
        .target = target,
        .optimize = optimize,
        .link_libcpp = true,
    });
    const exe = b.addExecutable(.{ .name = "zig_game", .root_module = mod });
    ah.add(b, exe, .{
        .root = "vendor/afterhours",
        .backend = .none,
        .plain_sources = ah.collectCpp(b, "src", .{
            .exclude = &.{"src/testing/"},
        }),
        .impl = .{ .files = true, .settings = true, .yyjson = true },
    });
    b.installArtifact(exe);

    const run_cmd = b.addRunArtifact(exe);
    run_cmd.step.dependOn(b.getInstallStep());
    run_cmd.setCwd(b.path("."));
    if (b.args) |args| run_cmd.addArgs(args);
    b.step("run", "Run the game").dependOn(&run_cmd.step);
}

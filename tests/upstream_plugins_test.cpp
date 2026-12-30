#include <cassert>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include "../src/plugins/asset_pack.h"
#include "../src/plugins/deterministic_clock.h"
#include "../src/plugins/e2e_testing/command_registry.h"
#include "../src/plugins/lambda_system.h"
#include "../src/plugins/look_decisions.h"
#include "../src/plugins/indexed_grid.h"
#include "../src/plugins/spatial_grid.h"
#include "../src/plugins/steering.h"

int main() {
    // A2: deterministic_clock
    afterhours::deterministic_clock::reset(0.0);
    afterhours::deterministic_clock::set_frozen(false);
    afterhours::deterministic_clock::advance(0.5f);
    assert(afterhours::deterministic_clock::seconds() == 0.5);
    afterhours::deterministic_clock::set_frozen(true);
    assert(afterhours::deterministic_clock::sim_dt(0.5f) == 0.f);
    afterhours::deterministic_clock::advance(1.0f);
    assert(afterhours::deterministic_clock::seconds() == 0.5);
    afterhours::deterministic_clock::set_seed(1337ULL);
    assert(afterhours::deterministic_clock::seed_for("wind") ==
           afterhours::deterministic_clock::seed_for("wind"));
    assert(afterhours::deterministic_clock::seed_for("wind") !=
           afterhours::deterministic_clock::seed_for("rain"));

    // A4: look_decisions
    assert(afterhours::look::define("water-noise", "Water surface noise",
                                    afterhours::look::C));
    assert(afterhours::look::level("water-noise") == afterhours::look::C);
    assert(afterhours::look::expand_path("rock-@water-noise@.gltf") ==
           "rock-c.gltf");
    uint64_t g0 = afterhours::look::generation();
    afterhours::look::apply_overrides("water-noise=a");
    assert(afterhours::look::is_control("water-noise"));
    assert(afterhours::look::generation() > g0);
    assert(afterhours::look::pick("water-noise", 1, 2, 3, 4) == 1);
    afterhours::look::reset_to_defaults();
    assert(afterhours::look::level("water-noise") == afterhours::look::C);

    // A7: SpatialGrid2D
    afterhours::SpatialGrid2D<int> grid(4.f);
    grid.insert(10, 0.f, 0.f, 2.f, 2.f);
    grid.insert(20, 10.f, 10.f, 12.f, 12.f);
    std::vector<int> hits;
    grid.query_radius(1.f, 1.f, 2.f, [&](int v) { hits.push_back(v); });
    assert(hits.size() == 1 && hits[0] == 10);

    // A3: AssetPack
    std::string pak_path = "/tmp/afterhours_test_asset_pack.pak";
    std::vector<uint8_t> hello = {'h', 'e', 'l', 'l', 'o'};
    assert(afterhours::AssetPack::write(pak_path, {{"greet.txt", hello}}));
    afterhours::AssetPack pack;
    assert(pack.open(pak_path));
    assert(pack.contains("greet.txt"));
    auto bytes = pack.read("greet.txt");
    assert(bytes.has_value() && *bytes == hello);
    pack.close();
    std::filesystem::remove(pak_path);

    // A1: CommandRegistry
    afterhours::testing::CommandRegistry reg;
    int ping_count = 0;
    reg.on("ping", [&] { ++ping_count; });
    reg.expect_range("expect_val", [] { return 5.f; });
    assert(reg.size() == 2);
    afterhours::Entity dummy;
    afterhours::testing::PendingE2ECommand cmd;
    cmd.name = "ping";
    reg.for_each_with(dummy, cmd, 0.016f);
    assert(ping_count == 1 && cmd.is_consumed());

    // A6: lambda_system
    int ticks = 0;
    auto sys = afterhours::make_update_system([&](float) { ++ticks; });
    assert(sys != nullptr);

    // Exact radius: a collider in the bounding square's corner isn't a hit,
    // one spanning cells comes back once, and candidates stay available.
    grid.insert(30, 2.5f, 2.5f, 3.f, 3.f);
    grid.insert(40, -20.f, 0.f, 20.f, 1.f);
    hits.clear();
    grid.query_radius(1.f, 1.f, 2.f, [&](int v) { hits.push_back(v); });
    assert(hits.size() == 2);
    assert(hits[0] != 30 && hits[1] != 30);
    hits.clear();
    grid.query_radius_candidates(1.f, 1.f, 2.f,
                                 [&](int v) { hits.push_back(v); });
    assert(hits.size() == 3);

    // No seed is distinct from any seeded value.
    afterhours::deterministic_clock::clear_seed();
    assert(!afterhours::deterministic_clock::try_seed_for("wind"));
    afterhours::deterministic_clock::set_seed(1337ULL);
    assert(afterhours::deterministic_clock::try_seed_for("wind"));

    // Look choices save as one string, unknown names don't fail a load, and
    // a decision can leave the registry.
    assert(afterhours::look::define("trees", "Tree density", afterhours::look::B));
    afterhours::look::set("trees", afterhours::look::D);
    const std::string saved = afterhours::look::serialize();
    afterhours::look::reset_to_defaults();
    assert(afterhours::look::deserialize(saved + ",gone=a") == 2);
    assert(afterhours::look::level("trees") == afterhours::look::D);
    assert(afterhours::look::undefine("trees"));
    assert(!afterhours::look::undefine("trees"));
    assert(afterhours::look::level("water-noise") == afterhours::look::C);

    // Packs list keys and refuse duplicates or ranges outside the file.
    assert(!afterhours::AssetPack::write(
        pak_path, {{"a.txt", hello}, {"a.txt", hello}}));
    assert(afterhours::AssetPack::write(
        pak_path, {{"b.txt", hello}, {"a.txt", hello}}));
    assert(pack.open(pak_path));
    assert(pack.keys() == std::vector<std::string>({"a.txt", "b.txt"}));
    const afterhours::AssetReader &reader = pack;
    assert(reader.read_text("a.txt") == "hello");
    pack.close();
    std::filesystem::resize_file(pak_path, 20);
    assert(!pack.open(pak_path));
    std::filesystem::remove(pak_path);

    // Indexed grid: negative origins, half-open upper bounds, missing cells,
    // and the last cell.
    afterhours::IndexedGrid<int> surface(-10.f, -20.f, 2.f, 4, 3);
    assert(surface.set(0, 0, 1));
    assert(surface.set(3, 2, 9));
    assert(surface.sample(-10.f, -20.f) == 1);
    assert(surface.sample(-2.01f, -14.01f) == 9);
    assert(!surface.sample(-2.f, -15.f));   // upper edge is the next map
    assert(!surface.sample(-8.f, -20.f));   // present cell, no value
    assert(!surface.sample(0.f, 0.f));
    afterhours::IndexedGrid<int> east(-2.f, -20.f, 2.f, 4, 3);
    surface.set(3, 0, 3);
    east.set(0, 0, 4);
    assert(surface.sample(-2.01f, -19.f) == 3);
    assert(east.sample(-2.f, -19.f) == 4);

    // Steering takes the desired heading, then the fan, then nothing.
    auto straight = afterhours::steering::fan_step(
        0.f, 0.f, 1.f, 0.f, 1.f, [](float, float) { return true; });
    assert(straight && straight->x == 1.f && straight->offset == 0.f);
    auto around = afterhours::steering::fan_step(
        0.f, 0.f, 1.f, 0.f, 1.f,
        [](float x, float z) { return !(x > 0.9f && z == 0.f); });
    assert(around && around->offset != 0.f);
    assert(!afterhours::steering::fan_step(
        0.f, 0.f, 1.f, 0.f, 1.f, [](float, float) { return false; }));

    const uint64_t before_define = afterhours::look::generation();
    assert(afterhours::look::define("fog", "Fog density", afterhours::look::B));
    assert(afterhours::look::generation() > before_define);
    assert(afterhours::look::undefine("fog"));

    bool grid_overflow_rejected = false;
    try {
        afterhours::IndexedGrid<int> huge(
            0.f, 0.f, 1.f, std::numeric_limits<int>::max(),
            std::numeric_limits<int>::max());
    } catch (const std::length_error&) {
        grid_overflow_rejected = true;
    }
    assert(grid_overflow_rejected);

    std::printf("upstream_plugins_test PASS\n");
    return 0;
}

#include <cassert>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "../src/plugins/asset_pack.h"
#include "../src/plugins/deterministic_clock.h"
#include "../src/plugins/e2e_testing/command_registry.h"
#include "../src/plugins/lambda_system.h"
#include "../src/plugins/look_decisions.h"
#include "../src/plugins/spatial_grid.h"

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

    std::printf("upstream_plugins_test PASS\n");
    return 0;
}

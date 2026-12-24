#include <cassert>
#include <cmath>
#include <iostream>
#include <vector>

#define AFTER_HOURS_ENTITY_HELPER
#define AFTER_HOURS_SYSTEM
#include "../../../../ah.h"
#include "../../../../src/plugins/timer.h"

using namespace afterhours;

int main(int, char **) {
    SystemManager systems;

    // Register timer systems
    timer::register_update_systems(systems);

    // Create an entity with a timer
    auto &entity1 = EntityHelper::createEntity();
    entity1.addComponent<timer::HasTimer>(2.0f,
                                          true);  // 2 second timer, auto-reset

    // Create an entity with a trigger
    auto &entity2 = EntityHelper::createEntity();
    entity2.addComponent<timer::TriggerOnDt>(1.5f);  // 1.5 second trigger

    std::cout << "Running timer example for 5 seconds..." << std::endl;
    std::cout << "Entity 1: 2s auto-reset timer" << std::endl;
    std::cout << "Entity 2: 1.5s trigger" << std::endl;
    std::cout << std::endl;

    // Both entities have to be in the collection before the first tick, or
    // whichever system merges first gives one of them a frame's head start.
    EntityHelper::merge_entity_arrays();

    const float dt = 0.1f;  // 100ms per frame
    std::vector<float> timer_fires;
    std::vector<float> trigger_fires;

    for (int frame = 1; frame <= 50; ++frame) {
        // The systems advance both; the game consumes the fires they
        // recorded. Calling trigger.test(dt) here as well advanced the
        // trigger twice a frame, so the 1.5s trigger fired at 0.8s while
        // the final count still looked right.
        systems.run(dt);
        const float total_time = static_cast<float>(frame) * dt;
        if (entity1.get<timer::HasTimer>().consume_fires()) {
            timer_fires.push_back(total_time);
            std::cout << "Frame " << frame << " (" << total_time
                      << "s): Entity 1 timer triggered!" << std::endl;
        }
        if (entity2.get<timer::TriggerOnDt>().consume_fires()) {
            trigger_fires.push_back(total_time);
            std::cout << "Frame " << frame << " (" << total_time
                      << "s): Entity 2 trigger fired!" << std::endl;
        }
    }

    // Timing, not just counts: a double advance keeps the count plausible
    // and moves every fire.
    auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
    assert(trigger_fires.size() == 3);
    assert(near(trigger_fires[0], 1.5f) && near(trigger_fires[1], 3.0f) &&
           near(trigger_fires[2], 4.5f));
    assert(timer_fires.size() == 2);
    assert(near(timer_fires[0], 2.0f) && near(timer_fires[1], 4.0f));
    const auto &timer = entity1.get<timer::HasTimer>();
    assert(timer.current_time >= 0.0f && timer.current_time < timer.reset_time);

    std::cout << "\nTimer plugin example completed successfully!" << std::endl;
    return 0;
}

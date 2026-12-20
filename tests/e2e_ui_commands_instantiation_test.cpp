// Every UI command, instantiated without the UI umbrella.
//
// An include-only probe proves very little here: command handlers are
// templates on the app's action enum, so a name only rendering.h or
// utilities.h provided stays hidden until a handler is built. This TU
// registers the full pack and runs it, and includes ui_commands.h first so
// nothing else can supply what it forgot.

#define AFTER_HOURS_USE_NONE 1
#define AFTER_HOURS_ENABLE_E2E_TESTING 1
#define FMT_HEADER_ONLY

#include <afterhours/src/plugins/e2e_testing/ui_commands.h>

#include <cstdio>

using namespace afterhours;

int main() {
  EntityCollection collection;
  EntityHelper::set_default_collection(&collection);

  SystemManager systems;
  testing::ui_commands::register_full_pack<ui::DefaultAction>(systems);

  // A command nobody can satisfy still has to be consumed by the unknown
  // handler at the end of the pack, not left for the next frame.
  Entity &entity = collection.createEntity();
  auto &cmd = entity.addComponent<testing::PendingE2ECommand>();
  cmd.name = "no_such_command";
  collection.merge_entity_arrays();
  testing::reset_command_error_count();
  systems.run(1.f / 60.f);

  const bool failed = testing::get_command_error_count() == 1;
  EntityHelper::set_default_collection(nullptr);
  std::printf("e2e_ui_commands_instantiation_test: %d/1 checks passed\n",
              failed ? 1 : 0);
  return failed ? 0 : 1;
}

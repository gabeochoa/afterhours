/* Calls across the facade, so the archive member has to be pulled in
 * and its references have to resolve in the documented link order. */
#include "../src/afterhours_c.h"

#include <stdio.h>
#include <string.h>

static int checks = 0;
static int failures = 0;
#define CHECK(cond)                                                            \
  do {                                                                         \
    checks++;                                                                  \
    if (!(cond)) { failures++; printf("  FAIL: %s\n", #cond); }               \
  } while (0)

int ah_c_build_scenario(int *out_checks) {
  ah_backend_info info;
  memset(&info, 0, sizeof(info));
  info.struct_size = (uint32_t)sizeof(info);
  CHECK(ah_backend_info_query(&info) == AH_OK);
  CHECK(info.backend == AH_BACKEND_RAYLIB && info.raylib_version.major >= 5);
  ah_config config;
  CHECK(ah_config_default(&config) == AH_OK && config.width == 1280);
  CHECK(!ah_graphics_is_initialized());
  ah_world *world = ah_world_create();
  CHECK(world != NULL);
  CHECK(ah_world_fixed_steps(world, 3) == AH_OK);
  CHECK(ah_world_tick_count(world) == 3);
  ah_world_destroy(world);
  ah_audio_config audio;
  ah_audio_config_default(&audio);
  audio.kind = AH_AUDIO_NULL;
  CHECK(ah_audio_open(&audio) == AH_OK);
  float block[8];
  CHECK(ah_audio_render(block, 4) == AH_OK && block[0] == 0);
  CHECK(ah_audio_close() == AH_OK);
  CHECK(strcmp(ah_files_temp_suffix(), ".afh-tmp") == 0);
  *out_checks = checks;
  return failures;
}

/* A C program against libafterhours_c.a.
 *
 * It steps a world exactly and pulls a null audio block, because
 * those are the two things a build check can prove without a window,
 * a GPU, or a speaker. The graphics scenes live in the test suite,
 * where headless GL is available. */
#include "../../src/afterhours_c.h"

#include <stdio.h>
#include <string.h>

typedef struct Stone {
  double x;
  double speed;
} Stone;

static void skip(ah_world *world, ah_entity entity, float dt, void *userdata) {
  ah_component stone = *(ah_component *)userdata;
  Stone *value = (Stone *)ah_world_get_component(world, entity, stone);
  value->x += value->speed * dt;
}

static void tone(float *out, int32_t frames, int32_t channels, void *userdata) {
  int *next = (int *)userdata;
  for (int i = 0; i < frames; i++) {
    float sample = (*next)++ * 0.001f;
    for (int c = 0; c < channels; c++) out[i * channels + c] = sample;
  }
}

int main(void) {
  ah_backend_info info;
  memset(&info, 0, sizeof(info));
  info.struct_size = (uint32_t)sizeof(info);
  if (ah_backend_info_query(&info) != AH_OK) return 1;
  printf("afterhours C API %d.%d.%d on %s %s\n", info.api_version.major,
         info.api_version.minor, info.api_version.patch, info.backend_name,
         info.raylib_version_string);

  ah_world *world = ah_world_create();
  ah_component_desc desc;
  memset(&desc, 0, sizeof(desc));
  desc.struct_size = (uint32_t)sizeof(desc);
  desc.name = "Stone";
  desc.size = sizeof(Stone);
  desc.alignment = _Alignof(Stone);
  ah_component stone = 0;
  if (ah_world_register_component(world, &desc, &stone) != AH_OK) return 1;
  ah_entity entity = ah_world_create_entity(world);
  Stone start = {1.0, 4.0};
  ah_world_add_component(world, entity, stone, &start, NULL);
  ah_world_set_fixed_dt(world, 0.25f);
  ah_world_add_entity_system(world, AH_STAGE_FIXED_UPDATE, NULL, &stone, 1,
                             skip, &stone, NULL);
  ah_world_fixed_steps(world, 8);
  Stone *value = (Stone *)ah_world_get_component(world, entity, stone);
  printf("stone x=%.1f after %llu ticks\n", value->x,
         (unsigned long long)ah_world_tick_count(world));
  if (value->x != 9.0) return 1;
  ah_world_destroy(world);

  ah_audio_config audio;
  ah_audio_config_default(&audio);
  audio.kind = AH_AUDIO_NULL;
  audio.sample_rate = 8000;
  if (ah_audio_open(&audio) != AH_OK) return 1;
  int next = 0;
  ah_audio_stream *stream = ah_audio_stream_create(8000, 1, tone, &next);
  ah_audio_stream_play(stream);
  float block[512 * 2];
  ah_audio_render(block, 512);
  printf("null audio: 512 frames, last sample %.3f\n", block[511 * 2]);
  if (next != 512) return 1;
  ah_audio_stream_destroy(stream);
  ah_audio_close();
  return 0;
}

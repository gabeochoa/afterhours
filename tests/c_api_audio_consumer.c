/* Sample-level audio proof with no device and no sound. */
#include "../src/afterhours_c.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static int checks = 0;
static int failures = 0;
#define CHECK(cond)                                                            \
  do {                                                                         \
    checks++;                                                                  \
    if (!(cond)) {                                                             \
      failures++;                                                              \
      printf("  FAIL: %s (line %d) last=%s\n", #cond, __LINE__,               \
             ah_last_error_message());                                         \
    }                                                                          \
  } while (0)
static int close_to(float a, float b) { return fabsf(a - b) < 0.0001f; }

typedef struct Tone {
  int next;
  int calls;
  int last_frames;
  float step;
} Tone;

static void fill_tone(float *out, int32_t frames, int32_t channels,
                      void *userdata) {
  Tone *tone = (Tone *)userdata;
  tone->calls++;
  tone->last_frames = frames;
  for (int i = 0; i < frames; i++) {
    float value = tone->next * tone->step;
    tone->next++;
    for (int c = 0; c < channels; c++) out[i * channels + c] = value;
  }
}

int ah_c_audio_scenario(const char *tmp_dir, int *out_checks) {
  ah_audio_config config;
  CHECK(ah_audio_config_default(&config) == AH_OK);
  CHECK(config.kind == AH_AUDIO_REAL);
  float block[512 * 2];
  CHECK(ah_audio_render(block, 512) == AH_ERROR_UNSUPPORTED);
  config.kind = AH_AUDIO_NULL;
  config.sample_rate = 8000;
  config.channels = 2;
  config.simulate_failure = 1;
  CHECK(ah_audio_open(&config) == AH_ERROR_BACKEND);
  ah_audio_info info;
  memset(&info, 0, sizeof(info));
  info.struct_size = (uint32_t)sizeof(info);
  CHECK(ah_audio_info_query(&info) == AH_OK && info.kind == AH_AUDIO_NONE);
  config.simulate_failure = 0;
  CHECK(ah_audio_open(&config) == AH_OK);
  CHECK(ah_audio_open(&config) == AH_ERROR_INVALID_STATE);
  CHECK(ah_audio_info_query(&info) == AH_OK);
  CHECK(info.kind == AH_AUDIO_NULL && info.ready && info.sample_rate == 8000);

  /* Silence is written, not left as whatever the buffer held. */
  for (int i = 0; i < 16; i++) block[i] = 9.0f;
  CHECK(ah_audio_render(block, 8) == AH_OK);
  CHECK(block[0] == 0 && block[15] == 0);

  float samples[] = {0.0f, 0.25f, 0.5f, 0.75f, -0.25f, -0.5f, -0.75f, 0.125f};
  ah_sound *sound = ah_sound_from_samples(samples, 8, 8000, 1);
  CHECK(sound != NULL);
  CHECK(ah_sound_play(sound) == AH_OK);
  CHECK(ah_sound_is_playing(sound));
  CHECK(ah_audio_render(block, 4) == AH_OK);
  printf("  sound block: %.3f %.3f %.3f %.3f\n", block[0], block[2], block[4],
         block[6]);
  CHECK(close_to(block[0], 0) && close_to(block[2], 0.25f));
  CHECK(close_to(block[4], 0.5f) && close_to(block[6], 0.75f));
  CHECK(close_to(block[1], block[0]) && close_to(block[7], block[6]));
  CHECK(ah_sound_pause(sound) == AH_OK);
  CHECK(ah_audio_render(block, 4) == AH_OK && block[0] == 0);
  CHECK(ah_sound_resume(sound) == AH_OK);
  CHECK(ah_audio_render(block, 8) == AH_OK);
  CHECK(close_to(block[0], -0.25f) && close_to(block[6], 0.125f));
  CHECK(block[8] == 0 && !ah_sound_is_playing(sound));

  /* Pan is logical: 1 is right, whatever raylib calls it. */
  float constant[] = {0.8f, 0.8f, 0.8f, 0.8f};
  ah_sound *panned = ah_sound_from_samples(constant, 4, 8000, 1);
  CHECK(ah_sound_set_pan(panned, 1) == AH_OK);
  CHECK(ah_sound_set_volume(panned, 0.5f) == AH_OK);
  CHECK(ah_sound_set_pan(panned, 2) == AH_ERROR_INVALID_ARGUMENT);
  ah_sound_play(panned);
  ah_audio_render(block, 2);
  printf("  hard right at half volume: %.3f %.3f\n", block[0], block[1]);
  CHECK(block[0] == 0 && close_to(block[1], 0.4f));
  CHECK(ah_audio_set_master_volume(0.5f) == AH_OK);
  ah_audio_render(block, 2);
  CHECK(close_to(block[1], 0.2f));
  CHECK(ah_audio_set_master_volume(1) == AH_OK);

  /* Pitch walks the samples twice as fast. */
  ah_sound_set_pitch(sound, 2);
  ah_sound_play(sound);
  ah_audio_render(block, 4);
  CHECK(close_to(block[0], 0) && close_to(block[2], 0.5f));
  CHECK(close_to(block[4], -0.25f) && close_to(block[6], -0.75f));
  ah_sound_set_pitch(sound, 1);

  /* Two streams, two userdatas, no singleton active pointer. */
  Tone first = {0, 0, 0, 0.001f};
  Tone second = {1000, 0, 0, 0.0001f};
  ah_audio_stream *a = ah_audio_stream_create(8000, 1, fill_tone, &first);
  ah_audio_stream *b = ah_audio_stream_create(8000, 1, fill_tone, &second);
  CHECK(a != NULL && b != NULL);
  CHECK(ah_audio_stream_create(44100, 1, fill_tone, &first) == NULL);
  CHECK(ah_last_error() == AH_ERROR_UNSUPPORTED);
  CHECK(ah_audio_stream_set_pitch(a, 2) == AH_ERROR_UNSUPPORTED);
  ah_audio_stream_play(a);
  CHECK(ah_audio_render(block, 512) == AH_OK);
  printf("  512-frame block: calls %d last %d next %d, first %.3f last %.3f\n",
         first.calls, first.last_frames, first.next, block[0], block[511 * 2]);
  CHECK(first.calls == 1 && first.last_frames == 512 && first.next == 512);
  CHECK(close_to(block[511 * 2], 0.511f));
  CHECK(second.calls == 0);
  ah_audio_stream_stop(a);
  ah_audio_stream_play(b);
  ah_audio_render(block, 4);
  CHECK(close_to(block[0], 0.1f) && second.next == 1004 && first.next == 512);
  ah_audio_stream_stop(b);

  /* Music through the real decoder, then looped by hand. */
  char path[1024];
  snprintf(path, sizeof(path), "%s/tone.wav", tmp_dir);
  float track[] = {0.25f, 0.5f, -0.5f, -0.25f, 0.125f, 0.375f, -0.375f, -0.125f};
  CHECK(ah_audio_export_wav(path, track, 8, 8000, 1) == AH_OK);
  ah_music *music = ah_music_load(path);
  CHECK(music != NULL);
  CHECK(ah_music_length_seconds(music) > 0.0009f &&
        ah_music_length_seconds(music) < 0.0011f);
  CHECK(ah_music_play(music) == AH_OK);
  CHECK(ah_music_update(music) == AH_OK);
  ah_audio_render(block, 12);
  printf("  music loop frame 0 %.4f frame 8 %.4f, played %.6f\n", block[0],
         block[16], ah_music_time_played(music));
  CHECK(close_to(block[0], block[16]));
  CHECK(block[0] > 0.24f && block[0] < 0.26f); /* 16-bit on the way through */
  CHECK(ah_music_is_playing(music));
  CHECK(ah_music_seek(music, 0.00025f) == AH_OK);
  ah_audio_render(block, 1);
  CHECK(block[0] < -0.49f);
  CHECK(ah_music_stop(music) == AH_OK);
  ah_sound *from_file = ah_sound_load(path);
  CHECK(from_file != NULL);
  ah_sound_play(from_file);
  ah_audio_render(block, 2);
  CHECK(block[0] > 0.24f && block[2] > 0.49f);
  CHECK(ah_sound_load("/nope.wav") == NULL &&
        ah_last_error() == AH_ERROR_NOT_FOUND);

  CHECK(ah_audio_info_query(&info) == AH_OK);
  printf("  rendered %llu frames in total\n",
         (unsigned long long)info.frames_rendered);
  CHECK(info.frames_rendered > 512);
  CHECK(ah_audio_close() == AH_OK);
  CHECK(ah_audio_close() == AH_ERROR_INVALID_STATE);
  CHECK(ah_sound_play(sound) == AH_ERROR_INVALID_STATE);
  ah_sound_destroy(sound);
  ah_sound_destroy(panned);
  ah_sound_destroy(from_file);
  ah_music_destroy(music);
  ah_audio_stream_destroy(a);
  ah_audio_stream_destroy(b);
  *out_checks = checks;
  return failures;
}

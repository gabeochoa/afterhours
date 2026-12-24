/* The world scenario, written in C11 because that's the claim.
 *
 * This file compiles with cc, -std=c11 -pedantic -Werror, and it
 * includes nothing from Afterhours but the C header. If the header
 * ever grows a C++ type, this file stops building. */
#include "../src/afterhours_c.h"

#include <math.h>
#include <stdint.h>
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

typedef struct Position {
  double x;
  double y;
} Position;

typedef struct Velocity {
  float x;
  float y;
} Velocity;

typedef struct Run {
  ah_component position;
  ah_component velocity;
  int update_runs;
  float update_dt;
  float last_update_dt;
  int render_visits;
  float last_render_dt;
  ah_result reenter;
} Run;

static int positions_destroyed = 0;

static void position_destroyed(void *component, void *userdata) {
  Position *position = (Position *)component;
  int *count = (int *)userdata;
  /* The bytes are still readable here; that's the contract. */
  if (position->x != 12345.0)
    (*count)++;
}

static void move(ah_world *world, ah_entity entity, float dt, void *userdata) {
  Run *run = (Run *)userdata;
  Position *position =
      (Position *)ah_world_get_component(world, entity, run->position);
  Velocity *velocity =
      (Velocity *)ah_world_get_component(world, entity, run->velocity);
  if (run->reenter == AH_OK)
    run->reenter = ah_world_render(world, 0.0f);
  position->x += (double)velocity->x * dt;
  position->y += (double)velocity->y * dt;
}

static void updated(ah_world *world, float dt, void *userdata) {
  Run *run = (Run *)userdata;
  (void)world;
  run->update_runs++;
  run->update_dt += dt;
  run->last_update_dt = dt;
}

static void rendered(ah_world *world, ah_entity entity, float dt,
                     void *userdata) {
  Run *run = (Run *)userdata;
  (void)world;
  (void)entity;
  run->render_visits++;
  run->last_render_dt = dt;
}

typedef struct Spawner {
  ah_component position;
  int spawned;
  int visits_by_tick[8];
  ah_world *world;
} Spawner;

static void spawn_once(ah_world *world, float dt, void *userdata) {
  Spawner *spawner = (Spawner *)userdata;
  (void)dt;
  if (spawner->spawned)
    return;
  spawner->spawned = 1;
  ah_entity entity = ah_world_create_entity(world);
  Position initial = {7.0, 8.0};
  ah_world_add_component(world, entity, spawner->position, &initial, NULL);
}

static void count_visit(ah_world *world, ah_entity entity, float dt,
                        void *userdata) {
  Spawner *spawner = (Spawner *)userdata;
  (void)entity;
  (void)dt;
  uint64_t tick = ah_world_tick_count(world);
  if (tick < 8)
    spawner->visits_by_tick[tick]++;
}

static void count_entity(ah_world *world, ah_entity entity, void *userdata) {
  (void)world;
  (void)entity;
  (*(int *)userdata)++;
}

static ah_component register_component(ah_world *world, const char *name,
                                       size_t size, size_t alignment,
                                       ah_component_destroy_fn destroy,
                                       void *userdata) {
  ah_component_desc desc;
  memset(&desc, 0, sizeof(desc));
  desc.struct_size = (uint32_t)sizeof(desc);
  desc.name = name;
  desc.size = size;
  desc.alignment = alignment;
  desc.destroy = destroy;
  desc.destroy_userdata = userdata;
  ah_component component = 0;
  CHECK(ah_world_register_component(world, &desc, &component) == AH_OK);
  return component;
}

int ah_c_world_scenario(const char *tmp_dir, int *out_checks) {
  /* Version and backend, before anything is initialized. */
  ah_version version = ah_api_version();
  CHECK(version.major == 1 && version.minor == 0);
  ah_backend_info info;
  memset(&info, 0, sizeof(info));
  CHECK(ah_backend_info_query(&info) == AH_ERROR_INVALID_ARGUMENT);
  info.struct_size = (uint32_t)sizeof(info);
  CHECK(ah_backend_info_query(&info) == AH_OK);
  CHECK(info.backend == AH_BACKEND_RAYLIB);
  CHECK(strcmp(info.backend_name, "raylib") == 0);
  CHECK(info.raylib_version.major == 5 || info.raylib_version.major == 6);
  CHECK(strlen(info.raylib_version_string) > 0);
  printf("  backend %s, raylib %s, api %d.%d.%d\n", info.backend_name,
         info.raylib_version_string, info.api_version.major,
         info.api_version.minor, info.api_version.patch);

  /* NULL is refused or empty, never dereferenced. */
  CHECK(ah_world_entity_count(NULL) == 0);
  CHECK(ah_world_render(NULL, 0.0f) == AH_ERROR_INVALID_ARGUMENT);
  CHECK(ah_last_error() == AH_ERROR_INVALID_ARGUMENT);
  ah_world_destroy(NULL);
  ah_buffer_free(NULL);
  ah_string_free(NULL);

  ah_world *world = ah_world_create();
  CHECK(world != NULL);
  Run run;
  memset(&run, 0, sizeof(run));
  run.position = register_component(world, "Position", sizeof(Position),
                                    _Alignof(Position), position_destroyed,
                                    &positions_destroyed);
  run.velocity = register_component(world, "Velocity", sizeof(Velocity),
                                    _Alignof(Velocity), NULL, NULL);
  ah_component tag = register_component(world, "Held", 0, 0, NULL, NULL);
  CHECK(ah_world_find_component(world, "Position") == run.position);
  CHECK(strcmp(ah_world_component_name(world, tag), "Held") == 0);
  CHECK(ah_world_component_count(world) == 3);

  ah_component_desc again;
  memset(&again, 0, sizeof(again));
  again.struct_size = (uint32_t)sizeof(again);
  again.name = "Position";
  again.size = 4;
  ah_component ignored = 0;
  CHECK(ah_world_register_component(world, &again, &ignored) ==
        AH_ERROR_INVALID_STATE);
  again.name = "Bad";
  again.alignment = 3;
  CHECK(ah_world_register_component(world, &again, &ignored) ==
        AH_ERROR_INVALID_ARGUMENT);

  ah_entity moving = ah_world_create_entity(world);
  ah_entity still = ah_world_create_entity(world);
  ah_entity bare = ah_world_create_entity(world);
  CHECK(!ah_entity_equal(moving, still));
  CHECK(ah_world_entity_count(world) == 3);
  Position start = {1.0, 2.0};
  Velocity speed = {4.0f, -2.0f};
  void *bytes = NULL;
  CHECK(ah_world_add_component(world, moving, run.position, &start, &bytes) ==
        AH_OK);
  CHECK(bytes != NULL && ((uintptr_t)bytes % _Alignof(Position)) == 0);
  CHECK(ah_world_add_component(world, moving, run.position, NULL, NULL) ==
        AH_ERROR_INVALID_STATE);
  CHECK(ah_world_add_component(world, moving, run.velocity, &speed, NULL) ==
        AH_OK);
  Position still_start = {10.0, 10.0};
  CHECK(ah_world_add_component(world, still, run.position, &still_start,
                               NULL) == AH_OK);
  CHECK(ah_world_add_component(world, still, tag, NULL, NULL) == AH_OK);
  CHECK(ah_world_has_component(world, still, tag));
  CHECK(ah_world_get_component(world, bare, run.position) == NULL);
  CHECK(ah_world_component_entity_count(world, run.position) == 2);
  int32_t raw_id = -1;
  CHECK(ah_world_entity_id(world, moving, &raw_id) == AH_OK && raw_id >= 0);

  CHECK(ah_world_set_fixed_dt(world, 0.25f) == AH_OK);
  CHECK(ah_world_set_fixed_dt(world, 0.0f) == AH_ERROR_INVALID_ARGUMENT);
  ah_component both[2] = {run.position, run.velocity};
  ah_system mover = 0;
  CHECK(ah_world_add_entity_system(world, AH_STAGE_FIXED_UPDATE, "sim", both,
                                   2, move, &run, &mover) == AH_OK);
  CHECK(ah_world_add_once_system(world, AH_STAGE_UPDATE, "game", updated,
                                 &run, NULL) == AH_OK);
  CHECK(ah_world_add_entity_system(world, AH_STAGE_RENDER, NULL,
                                   &run.position, 1, rendered, &run,
                                   NULL) == AH_OK);
  CHECK(ah_world_system_count(world) == 3);
  ah_component twice[2] = {run.position, run.position};
  CHECK(ah_world_add_entity_system(world, AH_STAGE_UPDATE, NULL, twice, 2,
                                   rendered, &run, NULL) ==
        AH_ERROR_INVALID_ARGUMENT);

  /* Render-only: a picture without an update nobody asked for. */
  CHECK(ah_world_render(world, 0.5f) == AH_OK);
  CHECK(run.render_visits == 2 && run.last_render_dt == 0.5f);
  CHECK(run.update_runs == 0 && ah_world_tick_count(world) == 0);
  Position *position =
      (Position *)ah_world_get_component(world, moving, run.position);
  CHECK(position->x == 1.0 && position->y == 2.0);

  /* Fixed-only, exact steps. Four quarters at (4,-2) is (+4,-2). */
  CHECK(ah_world_fixed_steps(world, 4) == AH_OK);
  CHECK(ah_world_tick_count(world) == 4);
  CHECK(ah_world_sim_seconds(world) == 1.0);
  CHECK(position->x == 5.0 && position->y == 0.0);
  CHECK(run.update_runs == 0 && run.render_visits == 2);
  CHECK(run.reenter == AH_ERROR_INVALID_STATE);

  int32_t ticks = 0;
  CHECK(ah_world_fixed(world, 0.6f, &ticks) == AH_OK && ticks == 2);
  CHECK(ah_world_set_time_scale(world, 2.0f) == AH_OK);
  CHECK(ah_world_fixed(world, 0.25f, &ticks) == AH_OK && ticks == 2);
  CHECK(ah_world_tick_count(world) == 8);

  /* Frozen stops dt, not the doors, and exact steps still step. */
  CHECK(ah_world_set_frozen(world, 1) == AH_OK);
  CHECK(ah_world_fixed(world, 10.0f, &ticks) == AH_OK && ticks == 0);
  CHECK(ah_world_update(world, 0.5f) == AH_OK);
  CHECK(run.update_runs == 1 && run.last_update_dt == 0.0f);
  CHECK(ah_world_fixed_steps(world, 1) == AH_OK);
  CHECK(ah_world_tick_count(world) == 9);
  CHECK(ah_world_set_frozen(world, 0) == AH_OK);
  CHECK(ah_world_set_time_scale(world, 1.0f) == AH_OK);

  /* The cap drops time instead of banking a spiral. */
  CHECK(ah_world_reset_clock(world) == AH_OK);
  CHECK(ah_world_set_max_fixed_ticks(world, 1) == AH_OK);
  CHECK(ah_world_fixed(world, 1.0f, &ticks) == AH_OK && ticks == 1);
  CHECK(ah_world_set_max_fixed_ticks(world, 0) == AH_OK);
  ah_system_stats stats;
  CHECK(ah_world_system_stats(world, mover, &stats) == AH_OK);
  printf("  mover: %llu runs, %llu entities, position (%.1f, %.1f)\n",
         (unsigned long long)stats.runs, (unsigned long long)stats.entities,
         position->x, position->y);
  CHECK(stats.runs == 10 && stats.entities == 10);

  /* Individual and group toggles. */
  double x_before = position->x;
  CHECK(ah_world_set_system_enabled(world, mover, 0) == AH_OK);
  CHECK(!ah_world_system_enabled(world, mover));
  CHECK(ah_world_fixed_steps(world, 2) == AH_OK);
  CHECK(position->x == x_before);
  CHECK(ah_world_system_stats(world, mover, &stats) == AH_OK &&
        stats.runs == 10);
  CHECK(ah_world_set_system_enabled(world, mover, 1) == AH_OK);
  CHECK(ah_world_set_group_enabled(world, "game", 0) == AH_OK);
  CHECK(ah_world_update(world, 0.1f) == AH_OK);
  CHECK(run.update_runs == 1);
  CHECK(ah_world_set_group_enabled(world, "game", 1) == AH_OK);
  CHECK(ah_world_run(world, 0.25f) == AH_OK);
  CHECK(run.update_runs == 2 && run.render_visits == 4);
  CHECK(ah_world_tick_count(world) == 4);
  CHECK(ah_world_run(world, -1.0f) == AH_ERROR_INVALID_ARGUMENT);
  CHECK(ah_world_run(world, NAN) == AH_ERROR_INVALID_ARGUMENT);

  /* Marked entities are still visited, then the sweep stales them. */
  CHECK(ah_world_mark_entity_for_cleanup(world, still) == AH_OK);
  CHECK(ah_world_entity_alive(world, still));
  CHECK(ah_world_entity_pending_cleanup(world, still));
  CHECK(ah_world_entity_count(world) == 2);
  CHECK(ah_world_render(world, 0.0f) == AH_OK);
  CHECK(run.render_visits == 6);
  CHECK(ah_world_cleanup(world) == AH_OK);
  CHECK(positions_destroyed == 1);
  CHECK(!ah_world_entity_alive(world, still));
  ah_entity replacement = ah_world_create_entity(world);
  CHECK(ah_world_entity_alive(world, replacement));
  CHECK(!ah_world_entity_alive(world, still));
  CHECK(ah_world_add_component(world, replacement, run.position, &start,
                               NULL) == AH_OK);
  int counted = 0;
  CHECK(ah_world_for_each(world, &run.position, 1, count_entity, &counted) ==
        AH_OK);
  CHECK(counted == 2);
  counted = 0;
  CHECK(ah_world_for_each(world, NULL, 0, count_entity, &counted) == AH_OK);
  CHECK(counted == 3);
  CHECK(ah_world_remove_component(world, replacement, run.position) == AH_OK);
  CHECK(positions_destroyed == 2);
  CHECK(ah_world_remove_component(world, replacement, run.position) ==
        AH_ERROR_NOT_FOUND);

  /* An entity spawned in a fixed system joins the next tick. */
  ah_world *other = ah_world_create();
  Spawner spawner;
  memset(&spawner, 0, sizeof(spawner));
  /* The same name again, because registration belongs to the world. */
  spawner.position =
      register_component(other, "Position", sizeof(Position), 8, NULL, NULL);
  CHECK(ah_world_set_fixed_dt(other, 0.5f) == AH_OK);
  CHECK(ah_world_add_once_system(other, AH_STAGE_FIXED_UPDATE, NULL,
                                 spawn_once, &spawner, NULL) == AH_OK);
  CHECK(ah_world_add_entity_system(other, AH_STAGE_FIXED_UPDATE, NULL,
                                   &spawner.position, 1, count_visit,
                                   &spawner, NULL) == AH_OK);
  CHECK(ah_world_fixed_steps(other, 3) == AH_OK);
  printf("  spawned visits by tick: %d %d %d\n", spawner.visits_by_tick[0],
         spawner.visits_by_tick[1], spawner.visits_by_tick[2]);
  CHECK(spawner.visits_by_tick[0] == 0 && spawner.visits_by_tick[1] == 1 &&
        spawner.visits_by_tick[2] == 1);
  CHECK(ah_world_tick_count(other) == 3 && ah_world_tick_count(world) == 4);
  CHECK(ah_world_sim_seconds(other) == 1.5);
  ah_world_destroy(other);

  ah_entity permanent = ah_world_create_permanent_entity(world);
  CHECK(ah_world_add_component(world, permanent, tag, NULL, NULL) == AH_OK);
  CHECK(ah_world_clear_entities(world, 0) == AH_OK);
  CHECK(ah_world_entity_count(world) == 1);
  CHECK(ah_world_entity_alive(world, permanent));
  CHECK(positions_destroyed == 3);
  CHECK(ah_world_clear_entities(world, 1) == AH_OK);
  CHECK(ah_world_entity_count(world) == 0);
  ah_world_destroy(world);

  /* Input through the injector, edges and all. */
  ah_input_set_test_mode(1);
  ah_input_clear_injected();
  CHECK(ah_input_test_mode());
  CHECK(AH_KEY_A == 65 && AH_KEY_SPACE == 32 && AH_KEY_ESCAPE == 256);
  CHECK(ah_input_inject_key_down(AH_KEY_A) == AH_OK);
  CHECK(!ah_input_key_pressed(AH_KEY_A)); /* matures a frame late */
  CHECK(ah_input_key_down(AH_KEY_A));
  ah_input_reset_frame();
  CHECK(ah_input_key_pressed(AH_KEY_A));
  CHECK(ah_input_key_pressed(AH_KEY_A)); /* every reader in the frame */
  CHECK(ah_input_pop_key_pressed() == AH_KEY_A);
  CHECK(ah_input_pop_key_pressed() == 0);
  CHECK(ah_input_inject_key_up(AH_KEY_A) == AH_OK);
  ah_input_reset_frame();
  CHECK(ah_input_key_released(AH_KEY_A));
  CHECK(!ah_input_key_down(AH_KEY_A));

  CHECK(ah_input_inject_text("a\xc3\xa9z") == AH_OK);
  CHECK(ah_input_char_pressed() == 'a');
  CHECK(ah_input_char_pressed() == 0xe9);
  CHECK(ah_input_char_pressed() == 'z');
  CHECK(ah_input_char_pressed() == 0);
  CHECK(ah_input_inject_text("\xff") == AH_ERROR_INVALID_ARGUMENT);
  CHECK(ah_input_char_pressed() == 0);

  CHECK(ah_input_inject_mouse_position(10.0f, 20.0f) == AH_OK);
  ah_vec2 mouse = ah_input_mouse_position();
  CHECK(mouse.x == 10.0f && mouse.y == 20.0f);
  CHECK(ah_input_inject_mouse_delta(3.0f, -4.0f) == AH_OK);
  ah_vec2 delta = ah_input_mouse_delta();
  CHECK(delta.x == 3.0f && delta.y == -4.0f);
  mouse = ah_input_mouse_position();
  CHECK(mouse.x == 10.0f && mouse.y == 20.0f); /* look isn't location */
  CHECK(ah_input_inject_mouse_wheel(0.5f, -2.0f) == AH_OK);
  ah_vec2 wheel = ah_input_mouse_wheel();
  CHECK(wheel.x == 0.5f && wheel.y == -2.0f);
  ah_input_reset_frame();
  wheel = ah_input_mouse_wheel();
  CHECK(wheel.x == 0.0f && wheel.y == 0.0f); /* read was its last frame */

  CHECK(ah_input_inject_mouse_button(AH_MOUSE_LEFT, 1) == AH_OK);
  CHECK(ah_input_mouse_button_pressed(AH_MOUSE_LEFT));
  ah_input_reset_frame();
  CHECK(ah_input_mouse_button_down(AH_MOUSE_LEFT));
  CHECK(!ah_input_mouse_button_pressed(AH_MOUSE_LEFT));
  ah_input_reset_frame();
  CHECK(ah_input_mouse_button_down(AH_MOUSE_LEFT)); /* held */
  CHECK(ah_input_inject_mouse_button(AH_MOUSE_LEFT, 0) == AH_OK);
  CHECK(ah_input_mouse_button_released(AH_MOUSE_LEFT));
  CHECK(ah_input_inject_mouse_button(AH_MOUSE_SIDE, 1) ==
        AH_ERROR_UNSUPPORTED);
  CHECK(ah_input_inject_mouse_button(99, 1) == AH_ERROR_INVALID_ARGUMENT);
  CHECK(ah_input_inject_key_down(999) == AH_ERROR_INVALID_ARGUMENT);

  CHECK(ah_input_inject_gamepad_button(0, AH_GAMEPAD_RIGHT_FACE_DOWN, 1) ==
        AH_ERROR_INVALID_STATE);
  CHECK(ah_input_inject_gamepad_available(0, 1) == AH_OK);
  CHECK(ah_input_inject_gamepad_axis(0, AH_GAMEPAD_AXIS_LEFT_X, 0.25f) ==
        AH_OK);
  CHECK(ah_input_gamepad_axis(0, AH_GAMEPAD_AXIS_LEFT_X) == 0.25f);
  CHECK(ah_input_inject_gamepad_tap(0, AH_GAMEPAD_RIGHT_FACE_DOWN) == AH_OK);
  ah_input_reset_frame();
  CHECK(ah_input_gamepad_button_pressed(0, AH_GAMEPAD_RIGHT_FACE_DOWN));
  CHECK(ah_input_gamepad_button_down(0, AH_GAMEPAD_RIGHT_FACE_DOWN));
  ah_input_clear_injected();
  CHECK(!ah_input_gamepad_available(0));
  ah_input_set_test_mode(0);

  /* Files: paths, then binary bytes through the atomic writer. */
  CHECK(ah_files_init("ah_c_api_world_test", NULL) == AH_OK);
  CHECK(ah_files_init("ah_c_api_world_test", NULL) == AH_ERROR_INVALID_STATE);
  char *save = NULL;
  CHECK(ah_files_save_path(&save) == AH_OK && save && strlen(save) > 0);
  ah_string_free(save);
  char *resource = NULL;
  CHECK(ah_files_resource_path("fonts", "face.ttf", &resource) == AH_OK);
  CHECK(strstr(resource, "fonts") != NULL &&
        strstr(resource, "face.ttf") != NULL);
  ah_string_free(resource);
  CHECK(strcmp(ah_files_temp_suffix(), ".afh-tmp") == 0);

  char path[1024];
  snprintf(path, sizeof(path), "%s/nested/save.bin", tmp_dir);
  const unsigned char payload[] = {0, 1, 2, 0, 255, 128, 0, 7};
  CHECK(ah_files_write_atomic(path, payload, sizeof(payload)) == AH_OK);
  CHECK(ah_files_exists(path));
  ah_buffer read;
  memset(&read, 0, sizeof(read));
  CHECK(ah_files_read(path, &read) == AH_OK);
  CHECK(read.length == sizeof(payload) &&
        memcmp(read.data, payload, sizeof(payload)) == 0);
  ah_buffer_free(&read);
  CHECK(read.data == NULL && read.length == 0);
  CHECK(ah_files_write_atomic(path, "second", 6) == AH_OK);
  CHECK(ah_files_read(path, &read) == AH_OK && read.length == 6 &&
        memcmp(read.data, "second", 6) == 0);
  ah_buffer_free(&read);
  snprintf(path, sizeof(path), "%s/nope.bin", tmp_dir);
  CHECK(ah_files_read(path, &read) == AH_ERROR_NOT_FOUND);

  *out_checks = checks;
  return failures;
}

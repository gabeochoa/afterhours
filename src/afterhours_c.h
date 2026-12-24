/* Plain C11; compile src/afterhours_c.cpp once (raylib only, includes files.cpp).
 * Caller frees string/buffer outputs; userdata must outlive its attachment.
 * Errors are values (thread-local last error); one world per thread at a time. */
#ifndef AFTERHOURS_C_H
#define AFTERHOURS_C_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AH_C_API_VERSION_MAJOR 1
#define AH_C_API_VERSION_MINOR 0
#define AH_C_API_VERSION_PATCH 0

typedef int32_t ah_bool;

typedef enum ah_result {
  AH_OK = 0,
  AH_ERROR_INVALID_ARGUMENT = 1,
  AH_ERROR_NOT_FOUND = 2,
  AH_ERROR_INVALID_STATE = 3,
  AH_ERROR_UNSUPPORTED = 4,
  AH_ERROR_BACKEND = 5,
  AH_ERROR_OUT_OF_MEMORY = 6
} ah_result;

const char *ah_result_string(ah_result result);
ah_result ah_last_error(void);
const char *ah_last_error_message(void);

typedef struct ah_vec2 {
  float x;
  float y;
} ah_vec2;

typedef struct ah_buffer {
  unsigned char *data;
  size_t length;
} ah_buffer;

void ah_buffer_free(ah_buffer *buffer);
void ah_string_free(char *text);

typedef struct ah_version {
  int32_t major;
  int32_t minor;
  int32_t patch;
} ah_version;

typedef enum ah_backend {
  AH_BACKEND_UNKNOWN = 0,
  AH_BACKEND_RAYLIB = 1,
  AH_BACKEND_SOKOL = 2,
  AH_BACKEND_NONE = 3
} ah_backend;

typedef struct ah_backend_info {
  uint32_t struct_size;
  ah_version api_version;
  int32_t backend; /* ah_backend */
  const char *backend_name;
  ah_version raylib_version;
  const char *raylib_version_string;
} ah_backend_info;

ah_version ah_api_version(void);
ah_result ah_backend_info_query(ah_backend_info *out_info);

/* C components are aligned blobs in one real component; ids are per-world. */
typedef struct ah_world ah_world;

typedef struct ah_entity {
  uint32_t slot;
  uint32_t generation;
} ah_entity;

static inline ah_entity ah_entity_invalid(void) {
  ah_entity entity;
  entity.slot = 0xffffffffu;
  entity.generation = 0;
  return entity;
}
static inline ah_bool ah_entity_equal(ah_entity a, ah_entity b) {
  return a.slot == b.slot && a.generation == b.generation;
}

typedef uint32_t ah_component;
typedef uint64_t ah_system;

typedef enum ah_stage {
  AH_STAGE_PRE_UPDATE = 0,
  AH_STAGE_FIXED_UPDATE = 1,
  AH_STAGE_UPDATE = 2,
  AH_STAGE_POST_UPDATE = 3,
  AH_STAGE_PRE_RENDER = 4,
  AH_STAGE_RENDER = 5,
  AH_STAGE_OVERLAY_RENDER = 6
} ah_stage;

/* Callbacks may mutate entities, but not run/clean/clear/destroy the world. */
typedef void (*ah_entity_system_fn)(ah_world *world, ah_entity entity,
                                    float dt, void *userdata);
typedef void (*ah_once_system_fn)(ah_world *world, float dt, void *userdata);
typedef void (*ah_component_destroy_fn)(void *component, void *userdata);

typedef struct ah_component_desc {
  uint32_t struct_size; /* sizeof(ah_component_desc) */
  const char *name;     /* copied; unique within the world */
  size_t size;          /* 0 registers a tag with no bytes of its own */
  size_t alignment;     /* 0 means 1; otherwise a power of two */
  ah_component_destroy_fn destroy; /* may be NULL */
  void *destroy_userdata;
} ah_component_desc;

ah_world *ah_world_create(void);
void ah_world_destroy(ah_world *world);

ah_result ah_world_register_component(ah_world *world,
                                      const ah_component_desc *desc,
                                      ah_component *out_component);
ah_component ah_world_find_component(const ah_world *world, const char *name);
const char *ah_world_component_name(const ah_world *world,
                                    ah_component component);

ah_entity ah_world_create_entity(ah_world *world);
ah_entity ah_world_create_permanent_entity(ah_world *world);

ah_result ah_world_mark_entity_for_cleanup(ah_world *world, ah_entity entity);
ah_bool ah_world_entity_alive(const ah_world *world, ah_entity entity);
ah_bool ah_world_entity_pending_cleanup(const ah_world *world,
                                        ah_entity entity);
ah_result ah_world_entity_id(const ah_world *world, ah_entity entity,
                             int32_t *out_id);

ah_result ah_world_add_component(ah_world *world, ah_entity entity,
                                 ah_component component, const void *initial,
                                 void **out_bytes);
/* Borrowed until component removal, entity sweep, or world destruction. */
void *ah_world_get_component(ah_world *world, ah_entity entity,
                             ah_component component);
ah_bool ah_world_has_component(const ah_world *world, ah_entity entity,
                               ah_component component);
ah_result ah_world_remove_component(ah_world *world, ah_entity entity,
                                    ah_component component);

size_t ah_world_entity_count(const ah_world *world);
size_t ah_world_pending_entity_count(const ah_world *world);
size_t ah_world_component_count(const ah_world *world);
size_t ah_world_system_count(const ah_world *world);
size_t ah_world_component_entity_count(const ah_world *world,
                                       ah_component component);

/* Snapshot of merged entities; creations during the walk do not join it. */
ah_result ah_world_for_each(ah_world *world, const ah_component *required,
                            size_t required_count,
                            void (*callback)(ah_world *, ah_entity, void *),
                            void *userdata);

ah_result ah_world_merge_entities(ah_world *world);
ah_result ah_world_cleanup(ah_world *world);
ah_result ah_world_clear_entities(ah_world *world,
                                  ah_bool include_permanent);

ah_result ah_world_add_entity_system(ah_world *world, ah_stage stage,
                                     const char *group,
                                     const ah_component *required,
                                     size_t required_count,
                                     ah_entity_system_fn callback,
                                     void *userdata, ah_system *out_system);
ah_result ah_world_add_once_system(ah_world *world, ah_stage stage,
                                   const char *group,
                                   ah_once_system_fn callback, void *userdata,
                                   ah_system *out_system);

ah_result ah_world_set_system_enabled(ah_world *world, ah_system system,
                                      ah_bool enabled);
ah_bool ah_world_system_enabled(const ah_world *world, ah_system system);
ah_result ah_world_set_group_enabled(ah_world *world, const char *group,
                                     ah_bool enabled);
ah_bool ah_world_group_enabled(const ah_world *world, const char *group);

typedef struct ah_system_stats {
  uint64_t runs;
  uint64_t entities;
} ah_system_stats;

ah_result ah_world_system_stats(const ah_world *world, ah_system system,
                                ah_system_stats *out_stats);

ah_result ah_world_set_fixed_dt(ah_world *world, float fixed_dt);
float ah_world_fixed_dt(const ah_world *world);
ah_result ah_world_set_max_fixed_ticks(ah_world *world, int32_t max_ticks);
ah_result ah_world_set_time_scale(ah_world *world, float scale);
float ah_world_time_scale(const ah_world *world);
ah_result ah_world_set_frozen(ah_world *world, ah_bool frozen);
ah_bool ah_world_frozen(const ah_world *world);

uint64_t ah_world_tick_count(const ah_world *world);
double ah_world_sim_seconds(const ah_world *world);
ah_result ah_world_reset_clock(ah_world *world);

/* run/update/fixed sweep; render does not. fixed_steps ignores scale/freeze. */
ah_result ah_world_run(ah_world *world, float dt);
ah_result ah_world_update(ah_world *world, float dt);
ah_result ah_world_fixed(ah_world *world, float dt, int32_t *out_ticks);
ah_result ah_world_fixed_steps(ah_world *world, int32_t steps);
ah_result ah_world_render(ah_world *world, float dt);

double ah_time_seconds(void);
float ah_time_frame_seconds(void);
float ah_time_delta_seconds(void);
float ah_time_fps(void);

typedef enum ah_key {
  AH_KEY_NULL = 0,
  AH_KEY_APOSTROPHE = 39,
  AH_KEY_COMMA = 44,
  AH_KEY_MINUS = 45,
  AH_KEY_PERIOD = 46,
  AH_KEY_SLASH = 47,
  AH_KEY_ZERO = 48,
  AH_KEY_ONE = 49,
  AH_KEY_TWO = 50,
  AH_KEY_THREE = 51,
  AH_KEY_FOUR = 52,
  AH_KEY_FIVE = 53,
  AH_KEY_SIX = 54,
  AH_KEY_SEVEN = 55,
  AH_KEY_EIGHT = 56,
  AH_KEY_NINE = 57,
  AH_KEY_SEMICOLON = 59,
  AH_KEY_EQUAL = 61,
  AH_KEY_A = 65,
  AH_KEY_B = 66,
  AH_KEY_C = 67,
  AH_KEY_D = 68,
  AH_KEY_E = 69,
  AH_KEY_F = 70,
  AH_KEY_G = 71,
  AH_KEY_H = 72,
  AH_KEY_I = 73,
  AH_KEY_J = 74,
  AH_KEY_K = 75,
  AH_KEY_L = 76,
  AH_KEY_M = 77,
  AH_KEY_N = 78,
  AH_KEY_O = 79,
  AH_KEY_P = 80,
  AH_KEY_Q = 81,
  AH_KEY_R = 82,
  AH_KEY_S = 83,
  AH_KEY_T = 84,
  AH_KEY_U = 85,
  AH_KEY_V = 86,
  AH_KEY_W = 87,
  AH_KEY_X = 88,
  AH_KEY_Y = 89,
  AH_KEY_Z = 90,
  AH_KEY_LEFT_BRACKET = 91,
  AH_KEY_BACKSLASH = 92,
  AH_KEY_RIGHT_BRACKET = 93,
  AH_KEY_GRAVE = 96,
  AH_KEY_SPACE = 32,
  AH_KEY_ESCAPE = 256,
  AH_KEY_ENTER = 257,
  AH_KEY_TAB = 258,
  AH_KEY_BACKSPACE = 259,
  AH_KEY_INSERT = 260,
  AH_KEY_DELETE = 261,
  AH_KEY_RIGHT = 262,
  AH_KEY_LEFT = 263,
  AH_KEY_DOWN = 264,
  AH_KEY_UP = 265,
  AH_KEY_PAGE_UP = 266,
  AH_KEY_PAGE_DOWN = 267,
  AH_KEY_HOME = 268,
  AH_KEY_END = 269,
  AH_KEY_CAPS_LOCK = 280,
  AH_KEY_SCROLL_LOCK = 281,
  AH_KEY_NUM_LOCK = 282,
  AH_KEY_PRINT_SCREEN = 283,
  AH_KEY_PAUSE = 284,
  AH_KEY_F1 = 290,
  AH_KEY_F2 = 291,
  AH_KEY_F3 = 292,
  AH_KEY_F4 = 293,
  AH_KEY_F5 = 294,
  AH_KEY_F6 = 295,
  AH_KEY_F7 = 296,
  AH_KEY_F8 = 297,
  AH_KEY_F9 = 298,
  AH_KEY_F10 = 299,
  AH_KEY_F11 = 300,
  AH_KEY_F12 = 301,
  AH_KEY_LEFT_SHIFT = 340,
  AH_KEY_LEFT_CONTROL = 341,
  AH_KEY_LEFT_ALT = 342,
  AH_KEY_LEFT_SUPER = 343,
  AH_KEY_RIGHT_SHIFT = 344,
  AH_KEY_RIGHT_CONTROL = 345,
  AH_KEY_RIGHT_ALT = 346,
  AH_KEY_RIGHT_SUPER = 347,
  AH_KEY_KB_MENU = 348,
  AH_KEY_KP_0 = 320,
  AH_KEY_KP_1 = 321,
  AH_KEY_KP_2 = 322,
  AH_KEY_KP_3 = 323,
  AH_KEY_KP_4 = 324,
  AH_KEY_KP_5 = 325,
  AH_KEY_KP_6 = 326,
  AH_KEY_KP_7 = 327,
  AH_KEY_KP_8 = 328,
  AH_KEY_KP_9 = 329,
  AH_KEY_KP_DECIMAL = 330,
  AH_KEY_KP_DIVIDE = 331,
  AH_KEY_KP_MULTIPLY = 332,
  AH_KEY_KP_SUBTRACT = 333,
  AH_KEY_KP_ADD = 334,
  AH_KEY_KP_ENTER = 335,
  AH_KEY_KP_EQUAL = 336
} ah_key;

typedef enum ah_mouse_button {
  AH_MOUSE_LEFT = 0,
  AH_MOUSE_RIGHT = 1,
  AH_MOUSE_MIDDLE = 2,
  AH_MOUSE_SIDE = 3,
  AH_MOUSE_EXTRA = 4,
  AH_MOUSE_FORWARD = 5,
  AH_MOUSE_BACK = 6
} ah_mouse_button;

typedef enum ah_gamepad_button {
  AH_GAMEPAD_UNKNOWN = 0,
  AH_GAMEPAD_LEFT_FACE_UP = 1,
  AH_GAMEPAD_LEFT_FACE_RIGHT = 2,
  AH_GAMEPAD_LEFT_FACE_DOWN = 3,
  AH_GAMEPAD_LEFT_FACE_LEFT = 4,
  AH_GAMEPAD_RIGHT_FACE_UP = 5,
  AH_GAMEPAD_RIGHT_FACE_RIGHT = 6,
  AH_GAMEPAD_RIGHT_FACE_DOWN = 7,
  AH_GAMEPAD_RIGHT_FACE_LEFT = 8,
  AH_GAMEPAD_LEFT_TRIGGER_1 = 9,
  AH_GAMEPAD_LEFT_TRIGGER_2 = 10,
  AH_GAMEPAD_RIGHT_TRIGGER_1 = 11,
  AH_GAMEPAD_RIGHT_TRIGGER_2 = 12,
  AH_GAMEPAD_MIDDLE_LEFT = 13,
  AH_GAMEPAD_MIDDLE = 14,
  AH_GAMEPAD_MIDDLE_RIGHT = 15,
  AH_GAMEPAD_LEFT_THUMB = 16,
  AH_GAMEPAD_RIGHT_THUMB = 17
} ah_gamepad_button;

typedef enum ah_gamepad_axis {
  AH_GAMEPAD_AXIS_LEFT_X = 0,
  AH_GAMEPAD_AXIS_LEFT_Y = 1,
  AH_GAMEPAD_AXIS_RIGHT_X = 2,
  AH_GAMEPAD_AXIS_RIGHT_Y = 3,
  AH_GAMEPAD_AXIS_LEFT_TRIGGER = 4,
  AH_GAMEPAD_AXIS_RIGHT_TRIGGER = 5
} ah_gamepad_axis;

/* Test mode: injector answers; presses mature one reset_frame later. */
void ah_input_set_test_mode(ah_bool enabled);
ah_bool ah_input_test_mode(void);
void ah_input_reset_frame(void);
void ah_input_clear_injected(void);

ah_bool ah_input_key_pressed(int32_t key);
ah_bool ah_input_key_pressed_repeat(int32_t key);
ah_bool ah_input_key_down(int32_t key);
ah_bool ah_input_key_released(int32_t key);
int32_t ah_input_pop_key_pressed(void);
int32_t ah_input_char_pressed(void);

ah_vec2 ah_input_mouse_position(void);
ah_vec2 ah_input_mouse_delta(void);
ah_vec2 ah_input_mouse_wheel(void);
ah_bool ah_input_mouse_button_pressed(int32_t button);
ah_bool ah_input_mouse_button_down(int32_t button);
ah_bool ah_input_mouse_button_released(int32_t button);

ah_bool ah_input_gamepad_available(int32_t gamepad);
ah_bool ah_input_gamepad_button_pressed(int32_t gamepad, int32_t button);
ah_bool ah_input_gamepad_button_down(int32_t gamepad, int32_t button);
float ah_input_gamepad_axis(int32_t gamepad, int32_t axis);

ah_result ah_input_inject_key_down(int32_t key); /* press, and held */
ah_result ah_input_inject_key_held(int32_t key); /* held, no press */
ah_result ah_input_inject_key_up(int32_t key);
ah_result ah_input_inject_key_tap(int32_t key);
ah_result ah_input_inject_char(int32_t codepoint);
ah_result ah_input_inject_text(const char *text);
ah_result ah_input_inject_mouse_position(float x, float y);
ah_result ah_input_inject_mouse_delta(float x, float y);
ah_result ah_input_inject_mouse_wheel(float x, float y);
ah_result ah_input_inject_mouse_button(int32_t button, ah_bool down);
ah_result ah_input_inject_click(int32_t button, float x, float y);
ah_result ah_input_inject_gamepad_available(int32_t gamepad, ah_bool available);
ah_result ah_input_inject_gamepad_button(int32_t gamepad, int32_t button,
                                         ah_bool down);
ah_result ah_input_inject_gamepad_tap(int32_t gamepad, int32_t button);
ah_result ah_input_inject_gamepad_axis(int32_t gamepad, int32_t axis,
                                       float value);

ah_result ah_files_init(const char *game_name, const char *root_folder);
ah_bool ah_files_initialized(void);

/* Path strings are caller-owned. */
ah_result ah_files_save_path(char **out_path);
ah_result ah_files_config_path(char **out_path);
ah_result ah_files_cache_path(char **out_path);
ah_result ah_files_resource_path(const char *group, const char *name,
                                 char **out_path);
ah_result ah_files_executable_dir(char **out_path);
ah_result ah_files_documents_path(char **out_path);

const char *ah_files_temp_suffix(void);

ah_bool ah_files_exists(const char *path);
ah_bool ah_files_directory_exists(const char *path);
ah_result ah_files_ensure_directory(const char *path);
ah_result ah_files_read(const char *path, ah_buffer *out_bytes);
ah_result ah_files_write_atomic(const char *path, const void *bytes,
                                size_t length);

#ifdef __cplusplus
}
#endif

#endif /* AFTERHOURS_C_H */

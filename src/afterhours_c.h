/* The optional C boundary over Afterhours.
 *
 * This header is plain C11 on purpose: opaque handles, POD values,
 * plain callbacks with userdata, and pointer-plus-length buffers. No C++
 * type appears here, so Odin, Zig, and other C consumers can declare the
 * same shapes without importing the template library.
 *
 * A consumer compiles one C++ translation unit, src/afterhours_c.cpp,
 * with the backend it already picked for Afterhours. That unit is also
 * the one that registers the graphics backend, and it pulls in
 * files.cpp, so don't compile files.cpp separately alongside it. The
 * first version builds against the raylib backend only and says so at
 * compile time; the names here carry no raylib types, so another
 * backend can land behind the same ABI later.
 *
 * Ownership, in one place. The per-function notes below stay in charge
 * when they say something narrower.
 *
 *   - Handles named ah_world* belong to you and end with
 *     ah_world_destroy. Entity, component, and system values are plain
 *     numbers and need no freeing.
 *   - A char* an ah_ function hands back through an out parameter is
 *     yours; free it with ah_string_free. A const char* is borrowed and
 *     the note on the function says how long it lives.
 *   - An ah_buffer filled by the library is yours; release it with
 *     ah_buffer_free, which also zeroes the struct.
 *   - Bytes and strings you pass in are copied before the call returns,
 *     unless the note says the call only reads them during the call.
 *     Userdata pointers are the exception everywhere: the library never
 *     frees userdata, and it has to outlive whatever you attached it to.
 *   - NULL handles are refused, not dereferenced. Freeing NULL, and
 *     destroying a NULL world, do nothing.
 *
 * Errors are values. Nothing throws across this boundary; the C++ side
 * catches and turns failures into ah_result, or into NULL/an invalid
 * handle for the few functions that return one. ah_last_error() and
 * ah_last_error_message() describe the most recent failure on this
 * thread. A later ah_ call on the thread may replace them, so read
 * them before you call anything else.
 *
 * Threading: one world belongs to one thread at a time. Independent
 * worlds are fine, including on different threads, but input, files,
 * graphics, and audio are process-wide in Afterhours itself and this
 * header doesn't pretend otherwise.
 */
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

/* Booleans are int32_t rather than C bool, because a binding that
 * mirrors these structs shouldn't have to guess a one-byte type.
 * Anything nonzero counts as true on the way in; the library only
 * ever writes 0 or 1. */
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

/* Borrowed static text, good forever. */
const char *ah_result_string(ah_result result);
ah_result ah_last_error(void);
/* Borrowed thread-local text, good until this thread's next ah_ call. */
const char *ah_last_error_message(void);

typedef struct ah_vec2 {
  float x;
  float y;
} ah_vec2;

typedef struct ah_buffer {
  unsigned char *data;
  size_t length;
} ah_buffer;

/* Releases a buffer the library filled and zeroes it. NULL, and a
 * buffer that's already empty, are both fine. */
void ah_buffer_free(ah_buffer *buffer);
/* Releases a char* the library handed you. NULL is fine. */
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
  /* Set this to sizeof(ah_backend_info) before the call. The library
   * refuses a struct that's too small to hold what it writes, which is
   * how a binding built against an older header finds out early. */
  uint32_t struct_size;
  ah_version api_version;
  int32_t backend; /* ah_backend */
  /* Borrowed static text, good forever. */
  const char *backend_name;
  ah_version raylib_version;
  /* Borrowed static text, good forever. Empty when the backend isn't
   * raylib, rather than a made-up number. */
  const char *raylib_version_string;
} ah_backend_info;

ah_version ah_api_version(void);
/* Which backend and Raylib version the compiled unit expects. This is
 * a compile-time fact about the library, so it answers before any
 * window or device exists. */
ah_result ah_backend_info_query(ah_backend_info *out_info);

/* ------------------------------------------------------------------ */
/* Worlds, entities, and registered components                        */
/* ------------------------------------------------------------------ */

/* An ah_world owns a real Afterhours entity collection and a real
 * SystemManager. Entities, handles, cleanup, merges, and phase order
 * are the library's own, not a second engine written for C.
 *
 * Registered components are where the boundary costs something, and
 * it's worth saying plainly. C can't instantiate a C++ component type
 * per registration, so each entity that carries C components holds one
 * real C++ component, and that component holds one aligned blob per
 * registered C component on the entity. The consequences:
 *
 *   - Membership is exact for "has any C component" and a check after
 *     that. A system requiring two C components walks the real
 *     membership list for the blob component, then asks each entity
 *     whether the blobs it wants are present. There's no per-component
 *     list, so a rare component still costs a walk over entities that
 *     carry some C component.
 *   - Blobs aren't laid out together. Two components on one entity are
 *     two allocations, and a binding that cares about cache behavior
 *     should register one larger component instead.
 *   - Registration is per world. The same name in two worlds can mean
 *     different sizes, which is what independent worlds need, and a
 *     component id from one world means nothing in another.
 *   - The typed C++ API doesn't see C components by name. C++ code in
 *     the same process shares the entities and the phases, not the
 *     component vocabulary.
 *
 * What you get back for that is the real lifecycle: generations that
 * stale old handles, cleanup that runs destroy callbacks at a stated
 * point, and systems the manager schedules with everything else. */
typedef struct ah_world ah_world;

/* Generation-checked, so a handle to a destroyed entity resolves to
 * nothing even when its slot and its raw entity id both get reused. */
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

/* 0 is never a real component or system. */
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

/* Called once per matching entity per run of the system. The callback
 * may create entities, add and remove components, and mark entities
 * for cleanup. It may not run the world's doors, clean it up, clear
 * it, or destroy it; those calls come back AH_ERROR_INVALID_STATE. */
typedef void (*ah_entity_system_fn)(ah_world *world, ah_entity entity,
                                    float dt, void *userdata);
/* Called once per run of the system, even when the world is empty.
 * The same reentrancy rules apply. */
typedef void (*ah_once_system_fn)(ah_world *world, float dt, void *userdata);
/* Called with the component's bytes just before they're freed. Don't
 * call back into the world from here: cleanup is halfway through a
 * sweep, and the entity is already on its way out. */
typedef void (*ah_component_destroy_fn)(void *component, void *userdata);

typedef struct ah_component_desc {
  uint32_t struct_size; /* sizeof(ah_component_desc) */
  const char *name;     /* copied; unique within the world */
  size_t size;          /* 0 registers a tag with no bytes of its own */
  size_t alignment;     /* 0 means 1; otherwise a power of two */
  ah_component_destroy_fn destroy; /* may be NULL */
  void *destroy_userdata;
} ah_component_desc;

/* NULL only when the allocation itself fails. */
ah_world *ah_world_create(void);
/* Runs every live component's destroy callback, then frees the world.
 * NULL does nothing. Destroying a world from inside one of its own
 * system callbacks is refused and leaves the world alone. */
void ah_world_destroy(ah_world *world);

ah_result ah_world_register_component(ah_world *world,
                                      const ah_component_desc *desc,
                                      ah_component *out_component);
/* 0 when the world has no component by that name. */
ah_component ah_world_find_component(const ah_world *world, const char *name);
/* Borrowed until the world is destroyed. NULL for an unknown id. */
const char *ah_world_component_name(const ah_world *world,
                                    ah_component component);

/* Creation merges immediately when no system is running, so a query
 * right after creation sees the entity. Inside a system the entity
 * starts in the collection's temp list, the way it does in C++, and
 * the merge points below decide when other systems meet it. */
ah_entity ah_world_create_entity(ah_world *world);
/* Permanent entities survive ah_world_clear_entities(world, 0). */
ah_entity ah_world_create_permanent_entity(ah_world *world);

/* Marks the entity; it stays resolvable, and systems still visit it,
 * until a cleanup sweep. That's the C++ behavior, stated rather than
 * smoothed over. Destroy callbacks run in the sweep. */
ah_result ah_world_mark_entity_for_cleanup(ah_world *world, ah_entity entity);
/* True while the handle resolves, including after it's marked. */
ah_bool ah_world_entity_alive(const ah_world *world, ah_entity entity);
ah_bool ah_world_entity_pending_cleanup(const ah_world *world,
                                        ah_entity entity);
/* The raw Afterhours entity id, for logs and profiling. Ids recycle
 * process-wide, so don't store one where you mean a handle. */
ah_result ah_world_entity_id(const ah_world *world, ah_entity entity,
                             int32_t *out_id);

/* Adds zero-filled bytes, or a copy of size bytes from initial when
 * initial isn't NULL. Adding a component the entity already has is a
 * state error, not a quiet overwrite. out_bytes may be NULL; when it
 * isn't, the pointer is borrowed under ah_world_get_component's rule. */
ah_result ah_world_add_component(ah_world *world, ah_entity entity,
                                 ah_component component, const void *initial,
                                 void **out_bytes);
/* Borrowed bytes, or NULL when the entity doesn't carry the component.
 * The pointer stays good until the component is removed, the entity
 * is swept, or the world is destroyed. Adding other components, to
 * this entity or another, doesn't move it. */
void *ah_world_get_component(ah_world *world, ah_entity entity,
                             ah_component component);
ah_bool ah_world_has_component(const ah_world *world, ah_entity entity,
                               ah_component component);
/* Runs the destroy callback now. AH_ERROR_NOT_FOUND when the entity
 * didn't carry the component. */
ah_result ah_world_remove_component(ah_world *world, ah_entity entity,
                                    ah_component component);

/* Counts for profiling, which the old shim couldn't answer at all.
 * Entity count covers merged and temp entities that aren't marked for
 * cleanup. The NULL world counts nothing. */
size_t ah_world_entity_count(const ah_world *world);
size_t ah_world_pending_entity_count(const ah_world *world);
size_t ah_world_component_count(const ah_world *world);
size_t ah_world_system_count(const ah_world *world);
/* Entities carrying this component, merged and temp, marked or not. */
size_t ah_world_component_entity_count(const ah_world *world,
                                       ah_component component);

/* Walks a snapshot of the merged entities that carry every required
 * component, in entity order. A zero count means every merged entity.
 * The snapshot is why the callback may mark what it's looking at, and
 * also why an entity created during the walk doesn't join it. Temp
 * entities aren't in the snapshot either. */
ah_result ah_world_for_each(ah_world *world, const ah_component *required,
                            size_t required_count,
                            void (*callback)(ah_world *, ah_entity, void *),
                            void *userdata);

/* Moves temp entities into the world. Update systems merge after each
 * one runs, every door merges before it starts, and each fixed tick
 * merges before it runs. Render systems don't merge between
 * themselves, so an entity created while rendering waits for the next
 * door. Refused while a system is running. */
ah_result ah_world_merge_entities(ah_world *world);
/* The sweep: destroy callbacks for everything marked, in entity order
 * with temp entities last, then the collection's own cleanup. Refused
 * while a system is running. */
ah_result ah_world_cleanup(ah_world *world);
/* Destroys entities, running destroy callbacks, and keeps the
 * component registry, the systems, and the clock. */
ah_result ah_world_clear_entities(ah_world *world,
                                  ah_bool include_permanent);

/* ------------------------------------------------------------------ */
/* Systems, phases, and the world's clock                             */
/* ------------------------------------------------------------------ */

/* group may be NULL. Groups are the manager's own, so toggling one
 * here toggles exactly what C++ would toggle. out_system may be NULL.
 * required may be NULL when required_count is 0, and then the system
 * visits every entity, including ones with no C components. */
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
  /* Entities the callback was actually handed. Once systems leave
   * this at zero, because they aren't handed any. */
  uint64_t entities;
} ah_system_stats;

ah_result ah_world_system_stats(const ah_world *world, ah_system system,
                                ah_system_stats *out_stats);

/* The clock belongs to the world. Afterhours' deterministic_clock is
 * process-wide and counts no ticks, which is why a balance run
 * couldn't hold two worlds; nothing here reads it, so two worlds
 * stepped in any order keep their own tick counts. */
ah_result ah_world_set_fixed_dt(ah_world *world, float fixed_dt);
float ah_world_fixed_dt(const ah_world *world);
/* A cap on ticks per ah_world_fixed call; 0 means no cap. Time past
 * the cap is dropped, the way the manager's own accumulator drops it,
 * rather than banked into a spiral. */
ah_result ah_world_set_max_fixed_ticks(ah_world *world, int32_t max_ticks);
/* Scales the dt handed to run, update, and fixed. Render keeps the dt
 * you gave it, and fixed_steps ignores the scale entirely, because an
 * exact step count is the whole point of that door. */
ah_result ah_world_set_time_scale(ah_world *world, float scale);
float ah_world_time_scale(const ah_world *world);
/* Frozen means dt reads as zero for run, update, and fixed. Update
 * and render systems still run once; fixed runs no ticks. */
ah_result ah_world_set_frozen(ah_world *world, ah_bool frozen);
ah_bool ah_world_frozen(const ah_world *world);

uint64_t ah_world_tick_count(const ah_world *world);
/* Tick count times the fixed dt, computed rather than accumulated, so
 * it can't drift from the count. Changing the fixed dt mid-run
 * re-reads the past at the new rate; set it before you step. */
double ah_world_sim_seconds(const ah_world *world);
/* Zeroes the tick count and the accumulator, and touches nothing
 * else. */
ah_result ah_world_reset_clock(ah_world *world);

/* The doors. Negative or non-finite dt is refused everywhere.
 *
 * run is the manager's frame with the world's collection bound:
 * fixed ticks from the accumulator, pre/update/post, a cleanup sweep,
 * then render with the dt you passed rather than the scaled one.
 * update runs pre/update/post and sweeps. fixed feeds the accumulator
 * and sweeps once after its ticks, so an entity marked on tick one is
 * still visited on tick two. fixed_steps runs exactly that many ticks
 * whatever the scale, the freeze, and the accumulator say, and leaves
 * the accumulator alone. render runs pre/render/overlay and nothing
 * else: no update nobody asked for, and no sweep, so an entity marked
 * while rendering waits for a cleanup. */
ah_result ah_world_run(ah_world *world, float dt);
ah_result ah_world_update(ah_world *world, float dt);
ah_result ah_world_fixed(ah_world *world, float dt, int32_t *out_ticks);
ah_result ah_world_fixed_steps(ah_world *world, int32_t steps);
ah_result ah_world_render(ah_world *world, float dt);

/* Backend time, as opposed to a world's simulated time. Headless
 * seconds are the backend's simulated clock; frame seconds and fps
 * are whatever the backend can honestly report, which is zero for fps
 * in a headless raylib session. */
double ah_time_seconds(void);
float ah_time_frame_seconds(void);
float ah_time_delta_seconds(void);
float ah_time_fps(void);

/* ------------------------------------------------------------------ */
/* Input: one door for real and injected                              */
/* ------------------------------------------------------------------ */

/* The implementation unit compiles with e2e testing on, and the read
 * side goes through the same test_input wrappers graphics uses. Turn
 * test mode on and the injector answers every reader here; leave it
 * off and the backend does. Injected presses are the injector's own,
 * edges and delays included, so a C test and a C++ script can't
 * disagree about when a press lands.
 *
 * That inherits two pieces of main's behavior worth knowing. A key
 * press matures a frame late, so inject, reset the frame, then read.
 * And mouse buttons share one auto-release flag in the injector, so
 * mixing a click with a held button wants a settle frame. Neither is
 * fixed here, because fixing only the C side would make the two
 * languages disagree. */

/* Key codes match Afterhours' keys:: table, which matches raylib and
 * GLFW. Exporting them ends the three hand-copied tables. */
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

void ah_input_set_test_mode(ah_bool enabled);
ah_bool ah_input_test_mode(void);
/* Advances the injector one frame: edges mature, read edges die, the
 * wheel and the mouse delta reset. A driver that injects owns this
 * call, once per simulated frame. */
void ah_input_reset_frame(void);
/* Drops every injected key, character, mouse state, and gamepad,
 * including the key FIFO. A long run can clear the queue it built. */
void ah_input_clear_injected(void);

/* Out-of-range keys and buttons read as false rather than indexing
 * anything. Repeat is the backend's outside test mode; inside it,
 * main routes repeat through the press query, so an injected first
 * press also reads as a repeat. That's a known main-side gap and this
 * function doesn't hide it. */
ah_bool ah_input_key_pressed(int32_t key);
ah_bool ah_input_key_pressed_repeat(int32_t key);
ah_bool ah_input_key_down(int32_t key);
ah_bool ah_input_key_released(int32_t key);
/* Pops the FIFO, destructively, like the backend. 0 when it's empty. */
int32_t ah_input_pop_key_pressed(void);
/* Queued characters reach this, which graphics' own reader doesn't
 * manage on main. The read goes through test_input, where the queue
 * lives. 0 when nothing is queued. */
int32_t ah_input_char_pressed(void);

ah_vec2 ah_input_mouse_position(void);
/* Injected delta comes from the injector. Real delta has no graphics
 * door on main, so that half asks raylib directly and will move when
 * the graphics accessor lands. */
ah_vec2 ah_input_mouse_delta(void);
ah_vec2 ah_input_mouse_wheel(void);
ah_bool ah_input_mouse_button_pressed(int32_t button);
ah_bool ah_input_mouse_button_down(int32_t button);
ah_bool ah_input_mouse_button_released(int32_t button);

ah_bool ah_input_gamepad_available(int32_t gamepad);
ah_bool ah_input_gamepad_button_pressed(int32_t gamepad, int32_t button);
ah_bool ah_input_gamepad_button_down(int32_t gamepad, int32_t button);
float ah_input_gamepad_axis(int32_t gamepad, int32_t axis);

/* Injection refuses bad values instead of reaching the injector's own
 * aborts. Keys run 0..511; mouse buttons the injector models are
 * left, right, and middle, and asking it to inject a side button is
 * unsupported rather than a pretend success. */
ah_result ah_input_inject_key_down(int32_t key); /* press, and held */
ah_result ah_input_inject_key_held(int32_t key); /* held, no press */
ah_result ah_input_inject_key_up(int32_t key);
ah_result ah_input_inject_key_tap(int32_t key);
ah_result ah_input_inject_char(int32_t codepoint);
/* UTF-8, read during the call. Invalid text queues nothing. */
ah_result ah_input_inject_text(const char *text);
/* Setting a position also derives the delta from the last one. The
 * explicit delta call below is for captured-cursor look, where the
 * pointer doesn't move; it adds to this frame's delta and leaves the
 * position alone. */
ah_result ah_input_inject_mouse_position(float x, float y);
ah_result ah_input_inject_mouse_delta(float x, float y);
ah_result ah_input_inject_mouse_wheel(float x, float y);
/* Held across resets until you release it. One press edge, one
 * release edge. */
ah_result ah_input_inject_mouse_button(int32_t button, ah_bool down);
ah_result ah_input_inject_click(int32_t button, float x, float y);
ah_result ah_input_inject_gamepad_available(int32_t gamepad, ah_bool available);
ah_result ah_input_inject_gamepad_button(int32_t gamepad, int32_t button,
                                         ah_bool down);
ah_result ah_input_inject_gamepad_tap(int32_t gamepad, int32_t button);
ah_result ah_input_inject_gamepad_axis(int32_t gamepad, int32_t axis,
                                       float value);

/* ------------------------------------------------------------------ */
/* Files                                                              */
/* ------------------------------------------------------------------ */

/* files::init keeps its provider in the process-wide default
 * collection, and the facade binds that collection for these calls.
 * Initializing from inside a system therefore can't park the provider
 * in your world. A second init is a state error, where C++ only warns
 * and keeps the first. root_folder may be NULL for "resources". */
ah_result ah_files_init(const char *game_name, const char *root_folder);
ah_bool ah_files_initialized(void);

/* Every path below writes a string you own. */
ah_result ah_files_save_path(char **out_path);
ah_result ah_files_config_path(char **out_path);
ah_result ah_files_cache_path(char **out_path);
ah_result ah_files_resource_path(const char *group, const char *name,
                                 char **out_path);
/* These two answer before init. Unsupported when the platform has no
 * answer, rather than an empty path that looks like one. */
ah_result ah_files_executable_dir(char **out_path);
ah_result ah_files_documents_path(char **out_path);

/* The atomic writer's temp suffix, borrowed and static. A save wipe
 * shouldn't have to copy an internal detail into its own source. */
const char *ah_files_temp_suffix(void);

ah_bool ah_files_exists(const char *path);
ah_bool ah_files_directory_exists(const char *path);
ah_result ah_files_ensure_directory(const char *path);
/* The whole file, binary. AH_ERROR_NOT_FOUND when it isn't there. */
ah_result ah_files_read(const char *path, ah_buffer *out_bytes);
/* Main's atomic writer: temp beside the target, fsync, rename, then
 * a directory fsync whose failure main still reports as success. The
 * C side doesn't get a step or an errno either, because the writer
 * returns one bool; that's the atomic-writes row, not this one. */
ah_result ah_files_write_atomic(const char *path, const void *bytes,
                                size_t length);

/* ------------------------------------------------------------------ */
/* Graphics: config, frames, render textures, and capture            */
/* ------------------------------------------------------------------ */

typedef struct ah_color {
  unsigned char r;
  unsigned char g;
  unsigned char b;
  unsigned char a;
} ah_color;

typedef struct ah_rect {
  float x;
  float y;
  float width;
  float height;
} ah_rect;

typedef enum ah_display {
  AH_DISPLAY_WINDOWED = 0,
  AH_DISPLAY_HEADLESS = 1
} ah_display;

typedef enum ah_cursor_mode {
  AH_CURSOR_FREE = 0,
  AH_CURSOR_HIDDEN = 1,
  AH_CURSOR_CAPTURED = 2
} ah_cursor_mode;

/* The facade's own bits, translated to whatever the backend calls
 * them. Raylib's windowed init always adds resizable, so asking for
 * it is harmless and not asking doesn't remove it; that's main's
 * behavior, and this header doesn't invent a switch for it. */
enum {
  AH_WINDOW_RESIZABLE = 1 << 0,
  AH_WINDOW_VSYNC = 1 << 1,
  AH_WINDOW_BORDERLESS = 1 << 2,
  AH_WINDOW_HIDDEN = 1 << 3,
  AH_WINDOW_UNDECORATED = 1 << 4,
  AH_WINDOW_TOPMOST = 1 << 5,
  AH_WINDOW_ALWAYS_RUN = 1 << 6
};

typedef struct ah_config {
  uint32_t struct_size; /* sizeof(ah_config) */
  int32_t display;      /* ah_display */
  int32_t width;
  int32_t height;
  /* Copied during init. NULL means "Afterhours". */
  const char *title;
  /* Headless, this scales the simulated frame dt the backend reports.
   * Windowed raylib reports real frame time and ignores it, which is
   * why a world's own time scale exists. Don't set both and expect
   * one of them to win. */
  float time_scale;
  /* Windowed, init clears the target fps after creating the window.
   * Headless has no clock to uncap, so the simulated dt still comes
   * from target_fps. */
  ah_bool uncapped_fps;
  int32_t target_fps;
  uint32_t window_flags; /* AH_WINDOW_* bits */
  /* Raylib windowed turns enable_msaa into a 4x hint and never reads
   * msaa_samples; headless raylib reads neither, and render textures
   * ignore a sample count on this backend. The fields cross because
   * the config has them and another backend honors them, not because
   * this one does. */
  ah_bool enable_msaa;
  int32_t msaa_samples;
  /* Asks the backend to own an audio device. Whether it got one is
   * ah_graphics_info.audio_ready, because a missing device isn't a
   * failed window. */
  ah_bool audio;
  ah_bool hidpi;
  int32_t hidpi_scale; /* headless supersample factor */
} ah_config;

/* Fills the same defaults graphics::Config carries. */
ah_result ah_config_default(ah_config *out_config);

typedef struct ah_graphics_info {
  uint32_t struct_size; /* set before the call, as with backend info */
  ah_bool initialized;
  int32_t display;
  ah_bool is_headless;
  int32_t logical_width;
  int32_t logical_height;
  /* The logical canvas headless, the window windowed. Read from the
   * backend each time, so a resize shows up. */
  int32_t screen_width;
  int32_t screen_height;
  int32_t render_width; /* physical pixels, HiDPI included */
  int32_t render_height;
  int32_t render_scale;
  int32_t target_fps;
  float time_scale;
  ah_bool audio_ready;
  int32_t frame_count;
  uint64_t context_epoch;
} ah_graphics_info;

/* One graphics session at a time. Init refuses a second one rather
 * than leaking the first, and a failed headless context comes back
 * AH_ERROR_BACKEND so a test can skip honestly. */
ah_result ah_graphics_init(const ah_config *config);
/* Bumps the context epoch. Handles from the session that just ended
 * are stale afterwards: operations refuse them, and destroying one
 * only frees the handle, because its GPU object died with the
 * context. Refused while a frame or a render texture is open. */
ah_result ah_graphics_shutdown(void);
ah_result ah_graphics_info_query(ah_graphics_info *out_info);
/* Says what it means, instead of making a consumer infer headless
 * from a width. False before init. */
ah_bool ah_graphics_is_headless(void);
ah_bool ah_graphics_is_initialized(void);
/* Headless has no window to close, so this stays false there. */
ah_bool ah_graphics_should_close(void);
uint64_t ah_graphics_context_epoch(void);

/* A frame draws into the engine render texture at logical
 * coordinates, headless or windowed. One target is open at a time:
 * a frame and a render texture can't nest here, because raylib's
 * end-texture-mode returns to the default framebuffer rather than to
 * whatever you came from. Draw to textures first, then open the
 * frame and use them. */
ah_result ah_graphics_begin_frame(void);
ah_result ah_graphics_end_frame(void);
/* Letterboxes the engine texture into the window using the library's
 * presented-frame math, with the bottom-up storage flip handled.
 * Headless returns AH_ERROR_UNSUPPORTED; there isn't a window, and
 * pretending to present would be a lie a test could pass on. */
ah_result ah_graphics_present(void);
/* Where content would land in a window of that size. Pure math, so it
 * answers headless and before init. */
ah_result ah_graphics_letterbox_dest(int32_t canvas_width,
                                     int32_t canvas_height,
                                     int32_t window_width,
                                     int32_t window_height,
                                     ah_rect *out_dest);
ah_result ah_graphics_resize_render_target(int32_t logical_width,
                                           int32_t logical_height,
                                           int32_t scale);
ah_result ah_graphics_set_target_fps(int32_t fps);
ah_result ah_graphics_set_exit_key(int32_t key);
ah_result ah_graphics_set_cursor_mode(ah_cursor_mode mode);
ah_cursor_mode ah_graphics_cursor_mode(void);
/* Windowed only; headless returns unsupported. */
ah_result ah_graphics_set_window_size(int32_t width, int32_t height);
ah_result ah_graphics_toggle_fullscreen(void);

/* Shapes need an open target, and say so when there isn't one,
 * instead of drawing into whatever framebuffer raylib left bound.
 * They go through the library's helpers, so capture recording sees
 * them the way it sees C++ draws. */
ah_result ah_draw_clear(ah_color color);
ah_result ah_draw_rectangle(ah_rect rect, ah_color color);
ah_result ah_draw_rectangle_outline(ah_rect rect, float thickness,
                                    ah_color color);
ah_result ah_draw_rectangle_gradient_v(ah_rect rect, ah_color top,
                                       ah_color bottom);
ah_result ah_draw_circle(ah_vec2 center, float radius, ah_color color);
ah_result ah_draw_circle_outline(ah_vec2 center, float radius,
                                 ah_color color);
ah_result ah_draw_line(ah_vec2 from, ah_vec2 to, float thickness,
                       ah_color color);
ah_result ah_draw_triangle(ah_vec2 a, ah_vec2 b, ah_vec2 c, ah_color color);

typedef struct ah_render_texture ah_render_texture;

/* Yours, until ah_render_texture_destroy. NULL when graphics aren't
 * up or the backend couldn't make the target; the last error tells
 * those apart. There's no sample count here, because this backend's
 * render textures ignore one. */
ah_render_texture *ah_render_texture_create(int32_t width, int32_t height);
/* NULL does nothing. A stale handle only frees the handle. */
void ah_render_texture_destroy(ah_render_texture *texture);
ah_result ah_render_texture_size(const ah_render_texture *texture,
                                 int32_t *out_width, int32_t *out_height);
ah_result ah_render_texture_begin(ah_render_texture *texture);
ah_result ah_render_texture_end(void);
/* Draws the stored texture the right way up into the open target.
 * The library's helper carries the negative-height flip, so a
 * feedback inset doesn't need to know about bottom-up storage. */
ah_result ah_draw_render_texture(const ah_render_texture *texture, float x,
                                 float y, ah_color tint);

/* Capture, with the contract written down.
 *
 * Format is RGBA8, four bytes per pixel, tightly packed with a stride
 * of width*4 and no padding. Dimensions are the texture's physical
 * pixels, so a HiDPI headless frame is larger than the logical canvas
 * you drew in. Alpha is whatever was rendered, including the clear
 * color's alpha; nothing premultiplies or fixes it up afterwards.
 *
 * Rows run top first. OpenGL hands the texture back bottom-up and the
 * library's capture helpers flip it vertically, so row zero is the
 * top of the scene and the same bytes the PNG holds. That isn't true
 * of every readback in the library: read_texture_rgba defaults to no
 * flip, which is why rockbottom's movie writer reversed rows that its
 * screenshots didn't. This boundary only offers the top-down capture,
 * because two row orders behind similar names is how that bug
 * happened.
 *
 * The copy is synchronous and it stalls. There's no fence and no
 * async path here. The facade flushes the draw batch before a
 * readback, and refuses capture while any target is open, so what's read is
 * a finished target rather than half a frame. The headless PNG path
 * also calls glFlush and glFinish inside the backend, while the
 * windowed one doesn't; the texture readback itself doesn't return
 * until the pixels are there, so the difference is cost, not
 * correctness.
 *
 * A NULL handle, a stale handle, an open target, and a backend
 * readback that came back empty are four different results. The old
 * shim couldn't tell a missing texture from a failed readback. */
typedef enum ah_pixel_format {
  AH_PIXELS_RGBA8 = 1
} ah_pixel_format;

typedef struct ah_image {
  unsigned char *pixels; /* yours; ah_image_free */
  size_t length;
  int32_t width;
  int32_t height;
  int32_t stride; /* bytes per row */
  int32_t format; /* ah_pixel_format */
} ah_image;

void ah_image_free(ah_image *image);
ah_result ah_graphics_capture_frame(ah_image *out_image);
ah_result ah_render_texture_capture(const ah_render_texture *texture,
                                    ah_image *out_image);
/* PNG bytes in memory, same orientation and dimensions as the RGBA
 * capture. The buffer is yours. */
ah_result ah_graphics_capture_frame_png(ah_buffer *out_png);
ah_result ah_render_texture_capture_png(const ah_render_texture *texture,
                                        ah_buffer *out_png);
/* Straight to a file through the backend. Kept for screenshots, where
 * a path is genuinely what the caller wants, and not a substitute for
 * holding the pixels. */
ah_result ah_graphics_capture_frame_to_file(const char *path);
ah_result ah_render_texture_capture_to_file(const ah_render_texture *texture,
                                            const char *path);

/* ------------------------------------------------------------------ */
/* Assets, draw state, and cameras                                    */
/* ------------------------------------------------------------------ */

/* Every handle here remembers the context epoch it was made in.
 * Shutdown bumps the epoch, so a handle from the last session is
 * refused by operations and only freed by its destroy call. That's
 * the question lazily loaded meshes and shaders couldn't ask, and
 * each handle can report its own epoch for callers that cache. */

typedef struct ah_vec3 {
  float x;
  float y;
  float z;
} ah_vec3;

/* Column-major, m[0..3] the first column, matching the library's
 * matrix layout. The builders go through the library's math, so a
 * transform made here means what a C++ transform means. */
typedef struct ah_mat4 {
  float m[16];
} ah_mat4;

ah_mat4 ah_mat4_identity(void);
ah_mat4 ah_mat4_translate(float x, float y, float z);
ah_mat4 ah_mat4_scale(float x, float y, float z);
/* Angle in degrees, axis normalized by the library. */
ah_mat4 ah_mat4_rotate(ah_vec3 axis, float degrees);
/* left * right: right applies first. */
ah_mat4 ah_mat4_multiply(ah_mat4 left, ah_mat4 right);

typedef struct ah_font ah_font;

/* The loader is the library's, so widened codepoints, atlas
 * rebuilding in a headless context, mipmaps, coverage registration,
 * missing-glyph warnings, fallback runs, and memoized measurement
 * come with it. A missing file is NULL with AH_ERROR_NOT_FOUND,
 * rather than the default font wearing the name you asked for. */
ah_font *ah_font_load(const char *path, int32_t pixel_size);
/* Bytes are read during the call and don't need to outlive it. name
 * is for diagnostics and may be NULL. */
ah_font *ah_font_load_memory(const void *bytes, size_t length,
                             const char *name, int32_t pixel_size);
/* The bundled default. The handle is yours; the face isn't, so
 * destroying the handle doesn't unload what the library owns. */
ah_font *ah_font_default(void);
void ah_font_destroy(ah_font *font);
uint64_t ah_font_context_epoch(const ah_font *font);
ah_result ah_font_info(const ah_font *font, int32_t *out_base_size,
                       int32_t *out_glyph_count);
ah_bool ah_font_has_glyph(const ah_font *font, int32_t codepoint);
/* Text is UTF-8. Measurement needs no open target; drawing does. */
ah_result ah_font_measure(const ah_font *font, const char *text, float size,
                          float spacing, ah_vec2 *out_size);
ah_result ah_draw_text(const ah_font *font, const char *text, ah_vec2 position,
                       float size, float spacing, ah_color color);

typedef enum ah_texture_filter {
  AH_TEXTURE_POINT = 0,
  AH_TEXTURE_BILINEAR = 1,
  AH_TEXTURE_TRILINEAR = 2
} ah_texture_filter;

typedef enum ah_texture_wrap {
  AH_TEXTURE_REPEAT = 0,
  AH_TEXTURE_CLAMP = 1,
  AH_TEXTURE_MIRROR_REPEAT = 2
} ah_texture_wrap;

typedef struct ah_texture ah_texture;

/* Yours, until ah_texture_destroy. A missing file is NULL with
 * AH_ERROR_NOT_FOUND. RGBA upload copies the bytes during the call:
 * four bytes per pixel, top row first, exactly width*height*4 of
 * them. */
ah_texture *ah_texture_load(const char *path);
ah_texture *ah_texture_from_rgba(const unsigned char *pixels, size_t length,
                                 int32_t width, int32_t height);
void ah_texture_destroy(ah_texture *texture);
uint64_t ah_texture_context_epoch(const ah_texture *texture);
ah_result ah_texture_size(const ah_texture *texture, int32_t *out_width,
                          int32_t *out_height);
ah_result ah_texture_set_filter(ah_texture *texture, ah_texture_filter filter);
ah_result ah_texture_set_wrap(ah_texture *texture, ah_texture_wrap wrap);
ah_result ah_texture_gen_mipmaps(ah_texture *texture);
/* Replaces the whole texture. Sub-rectangle updates don't cross yet. */
ah_result ah_texture_update_rgba(ah_texture *texture,
                                 const unsigned char *pixels, size_t length);
/* An ordinary texture hasn't been rendered into, so its readback
 * comes back in the order it was uploaded: top row first, the same
 * contract capture has. The test reads back an asymmetric texture
 * rather than assuming that. */
ah_result ah_texture_read_rgba(const ah_texture *texture, ah_image *out_image);

ah_result ah_draw_texture(const ah_texture *texture, ah_vec2 position,
                          ah_color tint);
ah_result ah_draw_texture_rec(const ah_texture *texture, ah_rect source,
                              ah_vec2 position, ah_color tint);
/* Rotation is degrees around origin, which is measured from the
 * destination's top-left. */
ah_result ah_draw_texture_pro(const ah_texture *texture, ah_rect source,
                              ah_rect dest, ah_vec2 origin, float rotation,
                              ah_color tint);

typedef struct ah_mesh ah_mesh;
typedef struct ah_material ah_material;

typedef struct ah_mesh_desc {
  uint32_t struct_size; /* sizeof(ah_mesh_desc) */
  const float *vertices; /* three floats per vertex */
  const float *normals;  /* may be NULL; up if so */
  const float *texcoords; /* may be NULL; two floats per vertex */
  size_t vertex_count;
  const uint32_t *indices;
  size_t index_count; /* a multiple of three, and required */
} ah_mesh_desc;

/* This crosses CpuMesh as main has it: vertices, normals, texcoords,
 * and indices, with no vertex colours and no non-indexed mesh. A
 * non-indexed coloured mesh is the C++ mesh-colours row, and
 * inventing colours here would fork the geometry type. Upload narrows
 * indices to 16 bits in the library, so this call refuses an index it
 * would silently truncate. Arrays are copied. */
ah_mesh *ah_mesh_create(const ah_mesh_desc *desc);
ah_mesh *ah_mesh_cube(float width, float height, float length);
ah_mesh *ah_mesh_plane(float width, float length, int32_t res_x,
                       int32_t res_z);
ah_mesh *ah_mesh_sphere(float radius, int32_t rings, int32_t slices);
void ah_mesh_destroy(ah_mesh *mesh);
uint64_t ah_mesh_context_epoch(const ah_mesh *mesh);
ah_result ah_mesh_counts(const ah_mesh *mesh, int32_t *out_vertices,
                         int32_t *out_triangles);
ah_result ah_mesh_bounds(const ah_mesh *mesh, ah_vec3 *out_min,
                         ah_vec3 *out_max);
/* Shrinks or restores how much of the mesh draws, which is what
 * rockbottom's piles need as a pile goes down. The geometry doesn't
 * move; the uploaded mesh's triangle count does. */
ah_result ah_mesh_set_draw_triangles(ah_mesh *mesh, int32_t triangles);
int32_t ah_mesh_draw_triangles(const ah_mesh *mesh);

/* The default material, with a diffuse colour and an optional diffuse
 * texture. The texture stays yours: destroying the material clears
 * its slots first, because raylib's unload would otherwise take your
 * texture with it. Second maps, shaders, and uniform arrays don't
 * cross yet, and the header says so instead of offering a map index
 * that only handles one value. */
ah_material *ah_material_create(void);
void ah_material_destroy(ah_material *material);
uint64_t ah_material_context_epoch(const ah_material *material);
ah_result ah_material_set_diffuse_color(ah_material *material, ah_color color);
/* NULL clears the texture. */
ah_result ah_material_set_diffuse_texture(ah_material *material,
                                          const ah_texture *texture);

typedef struct ah_camera2d {
  ah_vec2 offset;
  ah_vec2 target;
  float rotation; /* degrees */
  float zoom;
} ah_camera2d;

typedef enum ah_projection {
  AH_PERSPECTIVE = 0,
  AH_ORTHOGRAPHIC = 1
} ah_projection;

typedef struct ah_camera3d {
  ah_vec3 position;
  ah_vec3 target;
  ah_vec3 up;
  float fovy; /* degrees, or the ortho height */
  int32_t projection; /* ah_projection */
} ah_camera3d;

/* Cameras need an open target, one at a time, and ending a frame with
 * a camera still open is refused. The 3D begin goes through the
 * library's own, so its clip and batch bookkeeping sees the pass. */
ah_result ah_draw_begin_2d(ah_camera2d camera);
ah_result ah_draw_end_2d(void);
ah_result ah_draw_begin_3d(ah_camera3d camera);
ah_result ah_draw_end_3d(void);
ah_result ah_camera2d_screen_to_world(ah_camera2d camera, ah_vec2 screen,
                                      ah_vec2 *out_world);
ah_result ah_camera2d_world_to_screen(ah_camera2d camera, ah_vec2 world,
                                      ah_vec2 *out_screen);

/* 3D draws need an open 3D camera. */
ah_result ah_draw_mesh(const ah_mesh *mesh, const ah_material *material,
                       ah_mat4 transform);
ah_result ah_draw_mesh_tinted(const ah_mesh *mesh, ah_mat4 transform,
                              ah_color tint);
ah_result ah_draw_cube(ah_vec3 position, ah_vec3 size, ah_color color);
ah_result ah_draw_sphere(ah_vec3 position, float radius, ah_color color);
ah_result ah_draw_plane(ah_vec3 center, ah_vec2 size, ah_color color);
ah_result ah_draw_line_3d(ah_vec3 from, ah_vec3 to, ah_color color);
ah_result ah_draw_grid(int32_t slices, float spacing);

typedef enum ah_blend_mode {
  AH_BLEND_ALPHA = 0,
  AH_BLEND_ADDITIVE = 1,
  AH_BLEND_MULTIPLIED = 2,
  AH_BLEND_ALPHA_PREMULTIPLY = 3,
  /* Reported when C++ set separate factors. This boundary can't set
   * them yet, and asking it to is unsupported. */
  AH_BLEND_CUSTOM_SEPARATE = 4
} ah_blend_mode;

/* Draw state goes through the library's low-level layer, not rlgl
 * directly, so its clip and batch bookkeeping sees what C draws.
 * State isn't scoped: what you set stays set, including across
 * targets, and a session starts from the backend's defaults rather
 * than from anything this facade remembers. */
ah_result ah_draw_set_blend_mode(ah_blend_mode mode);
ah_blend_mode ah_draw_blend_mode(void);
/* Logical pixels; the library scales them for the render target. */
ah_result ah_draw_begin_scissor(int32_t x, int32_t y, int32_t width,
                                int32_t height);
ah_result ah_draw_end_scissor(void);
ah_result ah_draw_set_depth_test(ah_bool enabled);
ah_result ah_draw_set_depth_mask(ah_bool enabled);
ah_result ah_draw_set_backface_culling(ah_bool enabled);
ah_result ah_draw_set_clip_planes(float near_plane, float far_plane);
ah_result ah_draw_clip_planes(float *out_near, float *out_far);
ah_result ah_draw_flush(void);

typedef enum ah_draw_mode {
  AH_DRAW_POINTS = 0,
  AH_DRAW_LINES = 1,
  AH_DRAW_LINE_STRIP = 2,
  AH_DRAW_TRIANGLES = 3,
  AH_DRAW_TRIANGLE_STRIP = 4,
  AH_DRAW_QUADS = 5
} ah_draw_mode;

/* Immediate batches. Colour and texcoord apply to the vertices that
 * follow them. Ending a target with a batch open is refused. */
ah_result ah_draw_begin(ah_draw_mode mode);
ah_result ah_draw_end(void);
ah_result ah_draw_vertex(ah_vec3 position);
ah_result ah_draw_vertex_color(ah_color color);
ah_result ah_draw_vertex_texcoord(float u, float v);
ah_result ah_draw_vertex_normal(ah_vec3 normal);

/* ------------------------------------------------------------------ */
/* Audio: a real device, or one that renders blocks on request       */
/* ------------------------------------------------------------------ */

/* One device at a time, and handles remember which session made them.
 * The real path is the library's audio helpers over raylib. The null
 * path is src/plugins/null_audio.h, which C++ can also use directly:
 * it mixes decoded voices and callback streams only when you pull a
 * block, so a test can prove sample values without opening Core Audio
 * or waiting for a thread.
 *
 * Pan is logical everywhere here, 0 left and 1 right. Raylib's raw
 * pan runs the other way, so the facade converts at the mixer the way
 * the sound system does. */

typedef enum ah_audio_device_kind {
  AH_AUDIO_NONE = 0,
  AH_AUDIO_REAL = 1,
  AH_AUDIO_NULL = 2
} ah_audio_device_kind;

typedef struct ah_audio_config {
  uint32_t struct_size; /* sizeof(ah_audio_config) */
  int32_t kind;         /* AH_AUDIO_REAL or AH_AUDIO_NULL */
  int32_t sample_rate;  /* null only */
  int32_t channels;     /* null only, 1 or 2 */
  /* Opening fails the way a missing device fails, which is otherwise
   * a path only somebody else's machine can test. */
  ah_bool simulate_failure;
} ah_audio_config;

typedef struct ah_audio_info {
  uint32_t struct_size;
  int32_t kind;
  ah_bool ready;
  /* Zero for a real device, because raylib doesn't report its rate
   * here and inventing 44100 would look like knowledge. */
  int32_t sample_rate;
  int32_t channels;
  float master_volume;
  uint64_t frames_rendered; /* null only */
  uint64_t session;
} ah_audio_info;

ah_result ah_audio_config_default(ah_audio_config *out_config);
/* Refused while a device is already open, including one the graphics
 * config opened. Close it first if the session should change. */
ah_result ah_audio_open(const ah_audio_config *config);
/* Handles from the session go stale. Shutdown order stops being
 * load-bearing in the other direction too: a stream destroyed after
 * the device closes only frees its handle. */
ah_result ah_audio_close(void);
ah_result ah_audio_info_query(ah_audio_info *out_info);
ah_result ah_audio_set_master_volume(float volume);
float ah_audio_master_volume(void);
/* Exactly the frames asked for, interleaved at the device's channels,
 * and only on a null device. The buffer is yours and gets fully
 * written, silence included. */
ah_result ah_audio_render(float *interleaved, int32_t frames);
/* 16-bit PCM through the library's exporter. Samples are interleaved
 * and copied during the call. */
ah_result ah_audio_export_wav(const char *path, const float *samples,
                              size_t length, int32_t sample_rate,
                              int32_t channels);

typedef struct ah_sound ah_sound;
typedef struct ah_music ah_music;
typedef struct ah_audio_stream ah_audio_stream;

/* File sounds decode through the backend either way; on a null device
 * the decoded samples go into the null mixer instead of a speaker.
 * A missing file is NULL with AH_ERROR_NOT_FOUND. */
ah_sound *ah_sound_load(const char *path);
ah_sound *ah_sound_from_samples(const float *samples, size_t length,
                                int32_t sample_rate, int32_t channels);
void ah_sound_destroy(ah_sound *sound);
ah_result ah_sound_play(ah_sound *sound);
ah_result ah_sound_stop(ah_sound *sound);
ah_result ah_sound_pause(ah_sound *sound);
ah_result ah_sound_resume(ah_sound *sound);
ah_bool ah_sound_is_playing(const ah_sound *sound);
ah_result ah_sound_set_volume(ah_sound *sound, float volume);
ah_result ah_sound_set_pitch(ah_sound *sound, float pitch);
ah_result ah_sound_set_pan(ah_sound *sound, float pan);

/* Music loops by default, as the backend's music does. A null device
 * decodes the whole file up front, because streaming a file a test
 * pulls by hand would only add a thread to a deterministic device.
 * That makes memory the cost, and long tracks are where it shows. */
ah_music *ah_music_load(const char *path);
void ah_music_destroy(ah_music *music);
ah_result ah_music_play(ah_music *music);
ah_result ah_music_stop(ah_music *music);
ah_result ah_music_pause(ah_music *music);
ah_result ah_music_resume(ah_music *music);
/* Feeds a real stream. A null device advances in ah_audio_render, so
 * this is a successful no-op there rather than a special case in a
 * game's loop. */
ah_result ah_music_update(ah_music *music);
ah_bool ah_music_is_playing(const ah_music *music);
ah_result ah_music_set_looping(ah_music *music, ah_bool looping);
ah_result ah_music_set_volume(ah_music *music, float volume);
ah_result ah_music_set_pitch(ah_music *music, float pitch);
ah_result ah_music_set_pan(ah_music *music, float pan);
float ah_music_length_seconds(const ah_music *music);
float ah_music_time_played(const ah_music *music);
ah_result ah_music_seek(ah_music *music, float seconds);

/* Fill every interleaved sample. On a real device this runs on the
 * audio thread, so it can't call back into this API or take locks the
 * main thread holds while closing a stream. On a null device it runs
 * inside ah_audio_render, on your thread, which is the point. */
typedef void (*ah_audio_fill_fn)(float *interleaved, int32_t frames,
                                 int32_t channels, void *userdata);

/* Userdata is what raylib doesn't offer. The real path keeps a small
 * pool of trampolines, eight streams at once, so each callback gets
 * its own userdata instead of a singleton active pointer; a ninth is
 * unsupported rather than a silent takeover. A null stream has to
 * match the device rate and can't change pitch, because the null
 * mixer doesn't resample callbacks. */
ah_audio_stream *ah_audio_stream_create(int32_t sample_rate, int32_t channels,
                                        ah_audio_fill_fn fill, void *userdata);
void ah_audio_stream_destroy(ah_audio_stream *stream);
ah_result ah_audio_stream_play(ah_audio_stream *stream);
ah_result ah_audio_stream_stop(ah_audio_stream *stream);
ah_result ah_audio_stream_pause(ah_audio_stream *stream);
ah_result ah_audio_stream_resume(ah_audio_stream *stream);
ah_bool ah_audio_stream_is_playing(const ah_audio_stream *stream);
ah_result ah_audio_stream_set_volume(ah_audio_stream *stream, float volume);
ah_result ah_audio_stream_set_pitch(ah_audio_stream *stream, float pitch);
ah_result ah_audio_stream_set_pan(ah_audio_stream *stream, float pan);

#ifdef __cplusplus
}
#endif

#endif /* AFTERHOURS_C_H */

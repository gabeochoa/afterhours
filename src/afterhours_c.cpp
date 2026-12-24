// The one translation unit a C consumer compiles.
//
// Everything the boundary touches lives here because the graphics
// backend wants exactly one unit to register it, and asking every
// non-C++ consumer to rediscover that was half the original complaint.
// Test input goes on before any Afterhours header: the injector is how
// injected and real input stay one door, so a build of this file
// without it would quietly be a different library.

#ifndef AFTER_HOURS_ENABLE_E2E_TESTING
#define AFTER_HOURS_ENABLE_E2E_TESTING 1
#endif

#include "config.h"

#if !defined(AFTER_HOURS_USE_RAYLIB)
#error "the C facade builds against the raylib backend only for now; its header carries no raylib types, so another backend can land behind the same ABI"
#endif

#include "afterhours_c.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <utility>
#include <vector>

#include "ecs.h"
#include "drawing_helpers.h"
#include "drawing_helpers_3d.h"
#include "graphics.h"
#include "low_level_draw.h"
#include "plugins/present.h"
#include "plugins/e2e_testing/test_input.h"
#include "plugins/files.h"
#include "plugins/key_codes.h"
#include "plugins/audio_helpers.h"
#include "plugins/models.h"
#include "plugins/null_audio.h"

namespace {

using namespace afterhours;

// The exported key table has to be the library's table, not a fourth
// copy that can drift. A representative set wouldn't catch a typo in
// F9, so every name is here.
#define AH_CHECK_KEY(name)                                                     \
  static_assert(AH_KEY_##name == keys::name, "AH_KEY_" #name " drifted")
AH_CHECK_KEY(APOSTROPHE);
AH_CHECK_KEY(COMMA);
AH_CHECK_KEY(MINUS);
AH_CHECK_KEY(PERIOD);
AH_CHECK_KEY(SLASH);
AH_CHECK_KEY(ZERO);
AH_CHECK_KEY(ONE);
AH_CHECK_KEY(TWO);
AH_CHECK_KEY(THREE);
AH_CHECK_KEY(FOUR);
AH_CHECK_KEY(FIVE);
AH_CHECK_KEY(SIX);
AH_CHECK_KEY(SEVEN);
AH_CHECK_KEY(EIGHT);
AH_CHECK_KEY(NINE);
AH_CHECK_KEY(SEMICOLON);
AH_CHECK_KEY(EQUAL);
AH_CHECK_KEY(A);
AH_CHECK_KEY(B);
AH_CHECK_KEY(C);
AH_CHECK_KEY(D);
AH_CHECK_KEY(E);
AH_CHECK_KEY(F);
AH_CHECK_KEY(G);
AH_CHECK_KEY(H);
AH_CHECK_KEY(I);
AH_CHECK_KEY(J);
AH_CHECK_KEY(K);
AH_CHECK_KEY(L);
AH_CHECK_KEY(M);
AH_CHECK_KEY(N);
AH_CHECK_KEY(O);
AH_CHECK_KEY(P);
AH_CHECK_KEY(Q);
AH_CHECK_KEY(R);
AH_CHECK_KEY(S);
AH_CHECK_KEY(T);
AH_CHECK_KEY(U);
AH_CHECK_KEY(V);
AH_CHECK_KEY(W);
AH_CHECK_KEY(X);
AH_CHECK_KEY(Y);
AH_CHECK_KEY(Z);
AH_CHECK_KEY(LEFT_BRACKET);
AH_CHECK_KEY(BACKSLASH);
AH_CHECK_KEY(RIGHT_BRACKET);
AH_CHECK_KEY(GRAVE);
AH_CHECK_KEY(SPACE);
AH_CHECK_KEY(ESCAPE);
AH_CHECK_KEY(ENTER);
AH_CHECK_KEY(TAB);
AH_CHECK_KEY(BACKSPACE);
AH_CHECK_KEY(INSERT);
AH_CHECK_KEY(RIGHT);
AH_CHECK_KEY(LEFT);
AH_CHECK_KEY(DOWN);
AH_CHECK_KEY(UP);
AH_CHECK_KEY(PAGE_UP);
AH_CHECK_KEY(PAGE_DOWN);
AH_CHECK_KEY(HOME);
AH_CHECK_KEY(END);
AH_CHECK_KEY(CAPS_LOCK);
AH_CHECK_KEY(SCROLL_LOCK);
AH_CHECK_KEY(NUM_LOCK);
AH_CHECK_KEY(PRINT_SCREEN);
AH_CHECK_KEY(PAUSE);
AH_CHECK_KEY(F1);
AH_CHECK_KEY(F2);
AH_CHECK_KEY(F3);
AH_CHECK_KEY(F4);
AH_CHECK_KEY(F5);
AH_CHECK_KEY(F6);
AH_CHECK_KEY(F7);
AH_CHECK_KEY(F8);
AH_CHECK_KEY(F9);
AH_CHECK_KEY(F10);
AH_CHECK_KEY(F11);
AH_CHECK_KEY(F12);
AH_CHECK_KEY(LEFT_SHIFT);
AH_CHECK_KEY(LEFT_CONTROL);
AH_CHECK_KEY(LEFT_ALT);
AH_CHECK_KEY(LEFT_SUPER);
AH_CHECK_KEY(RIGHT_SHIFT);
AH_CHECK_KEY(RIGHT_CONTROL);
AH_CHECK_KEY(RIGHT_ALT);
AH_CHECK_KEY(RIGHT_SUPER);
AH_CHECK_KEY(KB_MENU);
AH_CHECK_KEY(KP_0);
AH_CHECK_KEY(KP_1);
AH_CHECK_KEY(KP_2);
AH_CHECK_KEY(KP_3);
AH_CHECK_KEY(KP_4);
AH_CHECK_KEY(KP_5);
AH_CHECK_KEY(KP_6);
AH_CHECK_KEY(KP_7);
AH_CHECK_KEY(KP_8);
AH_CHECK_KEY(KP_9);
AH_CHECK_KEY(KP_DECIMAL);
AH_CHECK_KEY(KP_DIVIDE);
AH_CHECK_KEY(KP_MULTIPLY);
AH_CHECK_KEY(KP_SUBTRACT);
AH_CHECK_KEY(KP_ADD);
AH_CHECK_KEY(KP_ENTER);
AH_CHECK_KEY(KP_EQUAL);
#undef AH_CHECK_KEY
static_assert(AH_KEY_NULL == keys::NULL_KEY);
static_assert(AH_KEY_DELETE == keys::DELETE_KEY);
static_assert(AH_MOUSE_LEFT == mouse_buttons::LEFT);
static_assert(AH_MOUSE_BACK == mouse_buttons::BACK);
static_assert(AH_GAMEPAD_RIGHT_THUMB == gamepad_buttons::RIGHT_THUMB);
static_assert(AH_GAMEPAD_AXIS_RIGHT_TRIGGER == gamepad_axes::RIGHT_TRIGGER);

struct LastError {
  ah_result code = AH_OK;
  std::string message;
};
thread_local LastError last_error;

ah_result fail(ah_result code, std::string message) {
  last_error.code = code;
  last_error.message = std::move(message);
  return code;
}
ah_result invalid(const char *message) {
  return fail(AH_ERROR_INVALID_ARGUMENT, message);
}
ah_result not_found(const char *message) {
  return fail(AH_ERROR_NOT_FOUND, message);
}
ah_result bad_state(const char *message) {
  return fail(AH_ERROR_INVALID_STATE, message);
}

// Exceptions stop here. A C caller gets a value, and a bad_alloc is
// worth telling apart from everything else.
template <typename F> ah_result guarded(F &&body) {
  last_error = {};
  try {
    return body();
  } catch (const std::bad_alloc &) {
    return fail(AH_ERROR_OUT_OF_MEMORY, "allocation failed");
  } catch (const std::exception &e) {
    return fail(AH_ERROR_BACKEND, e.what());
  } catch (...) {
    return fail(AH_ERROR_BACKEND, "unknown C++ exception");
  }
}

template <typename T, typename F> T guarded_value(T fallback, F &&body) {
  last_error = {};
  try {
    return body();
  } catch (const std::bad_alloc &) {
    fail(AH_ERROR_OUT_OF_MEMORY, "allocation failed");
    return fallback;
  } catch (const std::exception &e) {
    fail(AH_ERROR_BACKEND, e.what());
    return fallback;
  } catch (...) {
    fail(AH_ERROR_BACKEND, "unknown C++ exception");
    return fallback;
  }
}

char *copy_string(const std::string &text) {
  char *out = static_cast<char *>(std::malloc(text.size() + 1));
  if (!out)
    throw std::bad_alloc();
  std::memcpy(out, text.data(), text.size() + 1);
  return out;
}

bool finite_nonnegative(float value) {
  return std::isfinite(value) && value >= 0.f;
}

struct Blob {
  void *bytes = nullptr;
  size_t allocated = 0;
  size_t alignment = 1;
  ah_component_destroy_fn destroy = nullptr;
  void *userdata = nullptr;

  Blob() = default;
  Blob(size_t size, size_t align, const void *initial,
       ah_component_destroy_fn fn, void *user)
      : allocated(std::max<size_t>(size, 1)), alignment(align), destroy(fn),
        userdata(user) {
    bytes = ::operator new(allocated, std::align_val_t(alignment));
    if (initial && size)
      std::memcpy(bytes, initial, size);
    else
      std::memset(bytes, 0, allocated);
  }
  Blob(const Blob &) = delete;
  Blob &operator=(const Blob &) = delete;
  Blob(Blob &&other) noexcept
      : bytes(other.bytes), allocated(other.allocated),
        alignment(other.alignment), destroy(other.destroy),
        userdata(other.userdata) {
    other.bytes = nullptr;
  }
  ~Blob() { reset(); }

  void reset() {
    if (!bytes)
      return;
    void *owned = bytes;
    bytes = nullptr;
    if (destroy) {
      // A destroy callback that throws has already broken the
      // contract; the sweep still has other entities to finish.
      try {
        destroy(owned, userdata);
      } catch (...) {
      }
    }
    ::operator delete(owned, allocated, std::align_val_t(alignment));
  }
};

// One real component per entity, holding the registered blobs. A map
// rather than an unordered one, because destroy callbacks should run
// in registration order instead of hash order.
struct BlobComponents : BaseComponent {
  std::map<ah_component, Blob> blobs;
};

struct ComponentInfo {
  std::string name;
  size_t size = 0;
  size_t alignment = 1;
  ah_component_destroy_fn destroy = nullptr;
  void *userdata = nullptr;
};

struct SystemState {
  std::string label;
  bool enabled = true;
  ah_system_stats stats{};
};

BlobComponents *blobs_of(Entity &entity) {
  return entity.has<BlobComponents>() ? &entity.get<BlobComponents>()
                                       : nullptr;
}
const BlobComponents *blobs_of(const Entity &entity) {
  return entity.has<BlobComponents>() ? &entity.get<BlobComponents>()
                                       : nullptr;
}

bool carries_all(const Entity &entity,
                 const std::vector<ah_component> &required) {
  if (required.empty())
    return true;
  const BlobComponents *blobs = blobs_of(entity);
  if (!blobs)
    return false;
  for (const ah_component component : required)
    if (!blobs->blobs.contains(component))
      return false;
  return true;
}

} // namespace

struct ah_world {
  EntityCollection collection;
  SystemManager systems;
  std::vector<ComponentInfo> components;
  std::map<ah_system, std::shared_ptr<SystemState>> system_states;
  ah_system next_system = 1;
  uint64_t ticks = 0;
  float time_scale = 1.f;
  bool frozen = false;
  int driving = 0;
};

namespace {

ah_entity handle_of(ah_world &world, const Entity &entity) {
  const EntityHandle handle = world.collection.handle_for(entity);
  return {handle.slot, handle.gen};
}

Entity *resolve(ah_world &world, ah_entity entity) {
  OptEntity found =
      world.collection.resolve(EntityHandle{entity.slot, entity.generation});
  return found.has_value() ? found.value() : nullptr;
}
const Entity *resolve(const ah_world &world, ah_entity entity) {
  OptEntity found =
      world.collection.resolve(EntityHandle{entity.slot, entity.generation});
  return found.has_value() ? found.value() : nullptr;
}

const ComponentInfo *component_info(const ah_world &world,
                                    ah_component component) {
  if (component == 0 || component > world.components.size())
    return nullptr;
  return &world.components[component - 1];
}

ah_result check_required(const ah_world &world, const ah_component *required,
                         size_t count, std::vector<ah_component> &out) {
  if (count && !required)
    return invalid("required components are NULL but the count isn't");
  out.assign(required, required + count);
  for (const ah_component component : out)
    if (!component_info(world, component))
      return invalid("a required component isn't registered in this world");
  // Asking for one component twice is a binding bug, not a filter.
  std::sort(out.begin(), out.end());
  if (std::adjacent_find(out.begin(), out.end()) != out.end())
    return invalid("a required component appears twice");
  return AH_OK;
}

// Cleanup pools shells without destroying components, and a pooled
// shell's destroy callbacks would run whenever some later entity
// happened to reuse it. The facade clears blobs itself, first, so the
// timing is a contract instead of an accident.
void clear_blobs(Entity &entity) {
  if (BlobComponents *blobs = blobs_of(entity))
    blobs->blobs.clear();
}

void cleanup_now(ah_world &world) {
  std::vector<EntityType> marked;
  for (const auto &entity : world.collection.get_entities())
    if (entity && entity->cleanup)
      marked.push_back(entity);
  for (const auto &entity : world.collection.temp_entities)
    if (entity && entity->cleanup)
      marked.push_back(entity);
  for (const auto &entity : marked)
    clear_blobs(*entity);
  world.collection.cleanup();
}

struct Drive {
  ah_world &world;
  EntityHelper::ScopedCollection scope;
  explicit Drive(ah_world &w) : world(w), scope(w.collection) {
    world.driving++;
  }
  ~Drive() { world.driving--; }
};

void run_fixed_ticks(ah_world &world, int32_t ticks) {
  for (int32_t i = 0; i < ticks; i++) {
    world.collection.merge_entity_arrays();
    world.systems.fixed_tick(world.collection.get_entities_for_mod(),
                             world.systems.fixed_tick_rate);
    world.ticks++;
  }
}

ah_result ticks_for(ah_world &world, float dt, int32_t &out_ticks) {
  const double rate = world.systems.fixed_tick_rate;
  const double total = static_cast<double>(world.systems.accumulator) + dt;
  const double whole = std::floor(total / rate);
  if (whole > 2147483647.0)
    return invalid("that dt asks for more fixed ticks than fit in int32");
  int32_t ticks = static_cast<int32_t>(whole);
  world.systems.accumulator =
      static_cast<float>(total - static_cast<double>(ticks) * rate);
  if (world.systems.max_fixed_ticks > 0)
    ticks = std::min(ticks, world.systems.max_fixed_ticks);
  out_ticks = ticks;
  return AH_OK;
}

float scaled_dt(const ah_world &world, float dt) {
  return world.frozen ? 0.f : dt * world.time_scale;
}

struct EntityCallback {
  ah_world *world = nullptr;
  std::vector<ah_component> required;
  ah_entity_system_fn callback = nullptr;
  void *userdata = nullptr;
  std::shared_ptr<SystemState> state;

  void ran() { state->stats.runs++; }
  void visit(Entity &entity, float dt) {
    if (!carries_all(entity, required))
      return;
    state->stats.entities++;
    callback(world, handle_of(*world, entity), dt, userdata);
  }
};

// Requiring components means walking the real membership list for the
// blob component. Requiring none has to see bare entities too, which
// only System<> can do. Both override the mutable pass only, so the
// render list's second, const pass doesn't call C code twice.
struct BlobSystem : System<BlobComponents> {
  EntityCallback call;
  explicit BlobSystem(EntityCallback c) : call(std::move(c)) {}
  std::string_view name() const override { return call.state->label; }
  bool should_run(float) const override { return call.state->enabled; }
  void once(float) override { call.ran(); }
  void for_each_with(Entity &entity, BlobComponents &, float dt) override {
    call.visit(entity, dt);
  }
};

struct AllEntitiesSystem : System<> {
  EntityCallback call;
  explicit AllEntitiesSystem(EntityCallback c) : call(std::move(c)) {}
  std::string_view name() const override { return call.state->label; }
  bool should_run(float) const override { return call.state->enabled; }
  void once(float) override { call.ran(); }
  void for_each_with(Entity &entity, float dt) override {
    call.visit(entity, dt);
  }
};

struct OnceSystem : System<> {
  ah_world *world = nullptr;
  ah_once_system_fn callback = nullptr;
  void *userdata = nullptr;
  std::shared_ptr<SystemState> state;
  std::string_view name() const override { return state->label; }
  bool should_run(float) const override { return state->enabled; }
  bool should_iterate() const override { return false; }
  void once(float dt) override {
    state->stats.runs++;
    callback(world, dt, userdata);
  }
};

bool stage_of(ah_stage stage, Stage &out) {
  switch (stage) {
  case AH_STAGE_PRE_UPDATE:
    out = Stage::PreUpdate;
    return true;
  case AH_STAGE_FIXED_UPDATE:
    out = Stage::FixedUpdate;
    return true;
  case AH_STAGE_UPDATE:
    out = Stage::Update;
    return true;
  case AH_STAGE_POST_UPDATE:
    out = Stage::PostUpdate;
    return true;
  case AH_STAGE_PRE_RENDER:
    out = Stage::PreRender;
    return true;
  case AH_STAGE_RENDER:
    out = Stage::Render;
    return true;
  case AH_STAGE_OVERLAY_RENDER:
    out = Stage::OverlayRender;
    return true;
  }
  return false;
}

std::shared_ptr<SystemState> new_system(ah_world &world, ah_system &id) {
  auto state = std::make_shared<SystemState>();
  id = world.next_system++;
  state->label = "ah_c_system_" + std::to_string(id);
  world.system_states.emplace(id, state);
  return state;
}

} // namespace

extern "C" {

const char *ah_result_string(ah_result result) {
  switch (result) {
  case AH_OK:
    return "ok";
  case AH_ERROR_INVALID_ARGUMENT:
    return "invalid argument";
  case AH_ERROR_NOT_FOUND:
    return "not found";
  case AH_ERROR_INVALID_STATE:
    return "invalid state";
  case AH_ERROR_UNSUPPORTED:
    return "unsupported";
  case AH_ERROR_BACKEND:
    return "backend failure";
  case AH_ERROR_OUT_OF_MEMORY:
    return "out of memory";
  }
  return "unknown result";
}

ah_result ah_last_error(void) { return last_error.code; }
const char *ah_last_error_message(void) { return last_error.message.c_str(); }

void ah_buffer_free(ah_buffer *buffer) {
  if (!buffer)
    return;
  std::free(buffer->data);
  buffer->data = nullptr;
  buffer->length = 0;
}

void ah_string_free(char *text) { std::free(text); }

ah_version ah_api_version(void) {
  return {AH_C_API_VERSION_MAJOR, AH_C_API_VERSION_MINOR,
          AH_C_API_VERSION_PATCH};
}

ah_result ah_backend_info_query(ah_backend_info *out_info) {
  return guarded([&]() -> ah_result {
    if (!out_info)
      return invalid("backend info out parameter is NULL");
    if (out_info->struct_size < sizeof(ah_backend_info))
      return invalid("ah_backend_info.struct_size is smaller than this "
                     "library's struct; the binding is older than the ABI");
    const uint32_t given = out_info->struct_size;
    *out_info = {};
    out_info->struct_size = given;
    out_info->api_version = ah_api_version();
    out_info->backend = AH_BACKEND_RAYLIB;
    out_info->backend_name = "raylib";
    out_info->raylib_version = {RAYLIB_VERSION_MAJOR, RAYLIB_VERSION_MINOR,
                                RAYLIB_VERSION_PATCH};
    out_info->raylib_version_string = RAYLIB_VERSION;
    return AH_OK;
  });
}

ah_world *ah_world_create(void) {
  return guarded_value<ah_world *>(nullptr, [] { return new ah_world(); });
}

void ah_world_destroy(ah_world *world) {
  if (!world)
    return;
  if (world->driving) {
    fail(AH_ERROR_INVALID_STATE,
         "a world can't be destroyed from inside its own system");
    return;
  }
  last_error = {};
  // Blobs first, in a stated order, while the registry that knows how
  // to destroy them is still alive.
  for (const auto &entity : world->collection.get_entities())
    if (entity)
      clear_blobs(*entity);
  for (const auto &entity : world->collection.temp_entities)
    if (entity)
      clear_blobs(*entity);
  delete world;
}

ah_result ah_world_register_component(ah_world *world,
                                      const ah_component_desc *desc,
                                      ah_component *out_component) {
  return guarded([&]() -> ah_result {
    if (!world || !desc || !out_component)
      return invalid("world, descriptor, and out parameter are required");
    if (desc->struct_size < sizeof(ah_component_desc))
      return invalid("ah_component_desc.struct_size is too small");
    if (!desc->name || !desc->name[0])
      return invalid("a component needs a name");
    const size_t alignment = desc->alignment ? desc->alignment : 1;
    if ((alignment & (alignment - 1)) != 0 || alignment > 256)
      return invalid("component alignment must be a power of two up to 256");
    if (desc->size > (size_t{1} << 31))
      return invalid("component size is implausibly large");
    if (ah_world_find_component(world, desc->name))
      return bad_state("this world already has a component by that name");
    world->components.push_back({desc->name, desc->size, alignment,
                                 desc->destroy, desc->destroy_userdata});
    *out_component = static_cast<ah_component>(world->components.size());
    return AH_OK;
  });
}

ah_component ah_world_find_component(const ah_world *world, const char *name) {
  if (!world || !name)
    return 0;
  for (size_t i = 0; i < world->components.size(); i++)
    if (world->components[i].name == name)
      return static_cast<ah_component>(i + 1);
  return 0;
}

const char *ah_world_component_name(const ah_world *world,
                                    ah_component component) {
  if (!world)
    return nullptr;
  const ComponentInfo *info = component_info(*world, component);
  return info ? info->name.c_str() : nullptr;
}

ah_entity ah_world_create_entity(ah_world *world) {
  return guarded_value<ah_entity>(ah_entity_invalid(), [&]() -> ah_entity {
    if (!world) {
      invalid("world is NULL");
      return ah_entity_invalid();
    }
    Entity &entity = world->collection.createEntity();
    const ah_entity handle = handle_of(*world, entity);
    if (!world->driving)
      world->collection.merge_entity_arrays();
    return handle;
  });
}

ah_entity ah_world_create_permanent_entity(ah_world *world) {
  return guarded_value<ah_entity>(ah_entity_invalid(), [&]() -> ah_entity {
    if (!world) {
      invalid("world is NULL");
      return ah_entity_invalid();
    }
    Entity &entity = world->collection.createPermanentEntity();
    const ah_entity handle = handle_of(*world, entity);
    if (!world->driving)
      world->collection.merge_entity_arrays();
    return handle;
  });
}

ah_result ah_world_mark_entity_for_cleanup(ah_world *world, ah_entity entity) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    Entity *found = resolve(*world, entity);
    if (!found)
      return not_found("that entity handle doesn't resolve in this world");
    found->cleanup = true;
    return AH_OK;
  });
}

ah_bool ah_world_entity_alive(const ah_world *world, ah_entity entity) {
  return world && resolve(*world, entity) ? 1 : 0;
}

ah_bool ah_world_entity_pending_cleanup(const ah_world *world,
                                        ah_entity entity) {
  const Entity *found = world ? resolve(*world, entity) : nullptr;
  return found && found->cleanup ? 1 : 0;
}

ah_result ah_world_entity_id(const ah_world *world, ah_entity entity,
                             int32_t *out_id) {
  return guarded([&]() -> ah_result {
    if (!world || !out_id)
      return invalid("world and out parameter are required");
    const Entity *found = resolve(*world, entity);
    if (!found)
      return not_found("that entity handle doesn't resolve in this world");
    *out_id = found->id;
    return AH_OK;
  });
}

ah_result ah_world_add_component(ah_world *world, ah_entity entity,
                                 ah_component component, const void *initial,
                                 void **out_bytes) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    const ComponentInfo *info = component_info(*world, component);
    if (!info)
      return invalid("that component isn't registered in this world");
    Entity *found = resolve(*world, entity);
    if (!found)
      return not_found("that entity handle doesn't resolve in this world");
    BlobComponents &blobs = found->addComponentIfMissing<BlobComponents>();
    if (blobs.blobs.contains(component))
      return bad_state("the entity already carries that component");
    Blob blob(info->size, info->alignment, initial, info->destroy,
              info->userdata);
    void *bytes = blob.bytes;
    blobs.blobs.emplace(component, std::move(blob));
    if (out_bytes)
      *out_bytes = bytes;
    return AH_OK;
  });
}

void *ah_world_get_component(ah_world *world, ah_entity entity,
                             ah_component component) {
  return guarded_value<void *>(nullptr, [&]() -> void * {
    if (!world || !component_info(*world, component))
      return nullptr;
    Entity *found = resolve(*world, entity);
    BlobComponents *blobs = found ? blobs_of(*found) : nullptr;
    if (!blobs)
      return nullptr;
    const auto it = blobs->blobs.find(component);
    return it == blobs->blobs.end() ? nullptr : it->second.bytes;
  });
}

ah_bool ah_world_has_component(const ah_world *world, ah_entity entity,
                               ah_component component) {
  if (!world)
    return 0;
  const Entity *found = resolve(*world, entity);
  const BlobComponents *blobs = found ? blobs_of(*found) : nullptr;
  return blobs && blobs->blobs.contains(component) ? 1 : 0;
}

ah_result ah_world_remove_component(ah_world *world, ah_entity entity,
                                    ah_component component) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    if (!component_info(*world, component))
      return invalid("that component isn't registered in this world");
    Entity *found = resolve(*world, entity);
    if (!found)
      return not_found("that entity handle doesn't resolve in this world");
    BlobComponents *blobs = blobs_of(*found);
    if (!blobs || !blobs->blobs.contains(component))
      return not_found("the entity doesn't carry that component");
    blobs->blobs.erase(component);
    // Prune the empty C++ component when nobody is iterating it. Mid
    // system the manager may be holding a reference, so an emptied
    // entity stays in the blob membership until a later removal
    // outside a drive, or until it's swept.
    if (blobs->blobs.empty() && !world->driving)
      found->removeComponent<BlobComponents>();
    return AH_OK;
  });
}

size_t ah_world_entity_count(const ah_world *world) {
  if (!world)
    return 0;
  size_t count = 0;
  for (const auto &entity : world->collection.get_entities())
    count += entity && !entity->cleanup;
  for (const auto &entity : world->collection.temp_entities)
    count += entity && !entity->cleanup;
  return count;
}

size_t ah_world_pending_entity_count(const ah_world *world) {
  return world ? world->collection.temp_entities.size() : 0;
}
size_t ah_world_component_count(const ah_world *world) {
  return world ? world->components.size() : 0;
}
size_t ah_world_system_count(const ah_world *world) {
  return world ? world->system_states.size() : 0;
}

size_t ah_world_component_entity_count(const ah_world *world,
                                       ah_component component) {
  if (!world || !component_info(*world, component))
    return 0;
  size_t count = 0;
  const auto scan = [&](const Entities &entities) {
    for (const auto &entity : entities) {
      const BlobComponents *blobs = entity ? blobs_of(*entity) : nullptr;
      count += blobs && blobs->blobs.contains(component);
    }
  };
  scan(world->collection.get_entities());
  scan(world->collection.temp_entities);
  return count;
}

ah_result ah_world_for_each(ah_world *world, const ah_component *required,
                            size_t required_count,
                            void (*callback)(ah_world *, ah_entity, void *),
                            void *userdata) {
  return guarded([&]() -> ah_result {
    if (!world || !callback)
      return invalid("world and callback are required");
    std::vector<ah_component> wanted;
    if (const ah_result r = check_required(*world, required, required_count,
                                           wanted);
        r != AH_OK)
      return r;
    std::vector<ah_entity> snapshot;
    for (const auto &entity : world->collection.get_entities())
      if (entity && carries_all(*entity, wanted))
        snapshot.push_back(handle_of(*world, *entity));
    // A walk counts as driving: cleanup halfway through would stale
    // handles the snapshot still holds, and a door would reenter the
    // manager. Creating entities is fine and leaves them temp.
    world->driving++;
    for (const ah_entity entity : snapshot)
      callback(world, entity, userdata);
    world->driving--;
    return AH_OK;
  });
}

ah_result ah_world_merge_entities(ah_world *world) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    if (world->driving)
      return bad_state("entities can't merge from inside a system");
    EntityHelper::ScopedCollection scope(world->collection);
    world->collection.merge_entity_arrays();
    return AH_OK;
  });
}

ah_result ah_world_cleanup(ah_world *world) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    if (world->driving)
      return bad_state("cleanup can't run from inside a system");
    EntityHelper::ScopedCollection scope(world->collection);
    cleanup_now(*world);
    return AH_OK;
  });
}

ah_result ah_world_clear_entities(ah_world *world, ah_bool include_permanent) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    if (world->driving)
      return bad_state("entities can't be cleared from inside a system");
    EntityHelper::ScopedCollection scope(world->collection);
    const auto permanent = [&](const Entity &entity) {
      return world->collection.permanent_ids.contains(entity.id);
    };
    std::vector<EntityType> doomed;
    for (const auto &entity : world->collection.get_entities())
      if (entity && (include_permanent || !permanent(*entity)))
        doomed.push_back(entity);
    for (const auto &entity : world->collection.temp_entities)
      if (entity && (include_permanent || !permanent(*entity)))
        doomed.push_back(entity);
    for (const auto &entity : doomed)
      clear_blobs(*entity);
    world->collection.delete_all_entities(include_permanent != 0);
    return AH_OK;
  });
}

ah_result ah_world_add_entity_system(ah_world *world, ah_stage stage,
                                     const char *group,
                                     const ah_component *required,
                                     size_t required_count,
                                     ah_entity_system_fn callback,
                                     void *userdata, ah_system *out_system) {
  return guarded([&]() -> ah_result {
    if (!world || !callback)
      return invalid("world and callback are required");
    if (world->driving)
      return bad_state("systems can't be added from inside a system");
    Stage where;
    if (!stage_of(stage, where))
      return invalid("unknown stage");
    std::vector<ah_component> wanted;
    if (const ah_result r = check_required(*world, required, required_count,
                                           wanted);
        r != AH_OK)
      return r;
    ah_system id = 0;
    EntityCallback call{world, wanted, callback, userdata,
                        new_system(*world, id)};
    std::unique_ptr<SystemBase> system =
        wanted.empty()
            ? std::unique_ptr<SystemBase>(
                  std::make_unique<AllEntitiesSystem>(std::move(call)))
            : std::unique_ptr<SystemBase>(
                  std::make_unique<BlobSystem>(std::move(call)));
    world->systems.register_system(where, std::move(system),
                                   group ? group : "");
    if (out_system)
      *out_system = id;
    return AH_OK;
  });
}

ah_result ah_world_add_once_system(ah_world *world, ah_stage stage,
                                   const char *group,
                                   ah_once_system_fn callback, void *userdata,
                                   ah_system *out_system) {
  return guarded([&]() -> ah_result {
    if (!world || !callback)
      return invalid("world and callback are required");
    if (world->driving)
      return bad_state("systems can't be added from inside a system");
    Stage where;
    if (!stage_of(stage, where))
      return invalid("unknown stage");
    ah_system id = 0;
    auto system = std::make_unique<OnceSystem>();
    system->world = world;
    system->callback = callback;
    system->userdata = userdata;
    system->state = new_system(*world, id);
    world->systems.register_system(where, std::move(system),
                                   group ? group : "");
    if (out_system)
      *out_system = id;
    return AH_OK;
  });
}

ah_result ah_world_set_system_enabled(ah_world *world, ah_system system,
                                      ah_bool enabled) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    const auto it = world->system_states.find(system);
    if (it == world->system_states.end())
      return not_found("that system isn't in this world");
    it->second->enabled = enabled != 0;
    return AH_OK;
  });
}

ah_bool ah_world_system_enabled(const ah_world *world, ah_system system) {
  if (!world)
    return 0;
  const auto it = world->system_states.find(system);
  return it != world->system_states.end() && it->second->enabled ? 1 : 0;
}

ah_result ah_world_set_group_enabled(ah_world *world, const char *group,
                                     ah_bool enabled) {
  return guarded([&]() -> ah_result {
    if (!world || !group || !group[0])
      return invalid("world and a group name are required");
    world->systems.set_group_enabled(group, enabled != 0);
    return AH_OK;
  });
}

ah_bool ah_world_group_enabled(const ah_world *world, const char *group) {
  return world && group && world->systems.group_enabled(group) ? 1 : 0;
}

ah_result ah_world_system_stats(const ah_world *world, ah_system system,
                                ah_system_stats *out_stats) {
  return guarded([&]() -> ah_result {
    if (!world || !out_stats)
      return invalid("world and out parameter are required");
    const auto it = world->system_states.find(system);
    if (it == world->system_states.end())
      return not_found("that system isn't in this world");
    *out_stats = it->second->stats;
    return AH_OK;
  });
}

ah_result ah_world_set_fixed_dt(ah_world *world, float fixed_dt) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    if (!std::isfinite(fixed_dt) || fixed_dt <= 0.f)
      return invalid("the fixed dt has to be positive and finite");
    world->systems.fixed_tick_rate = fixed_dt;
    return AH_OK;
  });
}

float ah_world_fixed_dt(const ah_world *world) {
  return world ? world->systems.fixed_tick_rate : 0.f;
}

ah_result ah_world_set_max_fixed_ticks(ah_world *world, int32_t max_ticks) {
  return guarded([&]() -> ah_result {
    if (!world || max_ticks < 0)
      return invalid("world is required and the cap can't be negative");
    world->systems.max_fixed_ticks = max_ticks;
    return AH_OK;
  });
}

ah_result ah_world_set_time_scale(ah_world *world, float scale) {
  return guarded([&]() -> ah_result {
    if (!world || !finite_nonnegative(scale))
      return invalid("the time scale has to be finite and not negative");
    world->time_scale = scale;
    return AH_OK;
  });
}

float ah_world_time_scale(const ah_world *world) {
  return world ? world->time_scale : 0.f;
}

ah_result ah_world_set_frozen(ah_world *world, ah_bool frozen) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    world->frozen = frozen != 0;
    return AH_OK;
  });
}

ah_bool ah_world_frozen(const ah_world *world) {
  return world && world->frozen ? 1 : 0;
}

uint64_t ah_world_tick_count(const ah_world *world) {
  return world ? world->ticks : 0;
}

double ah_world_sim_seconds(const ah_world *world) {
  return world ? static_cast<double>(world->ticks) *
                     world->systems.fixed_tick_rate
               : 0.0;
}

ah_result ah_world_reset_clock(ah_world *world) {
  return guarded([&]() -> ah_result {
    if (!world)
      return invalid("world is NULL");
    if (world->driving)
      return bad_state("the clock can't reset from inside a system");
    world->ticks = 0;
    world->systems.accumulator = 0.f;
    return AH_OK;
  });
}

ah_result ah_world_run(ah_world *world, float dt) {
  return guarded([&]() -> ah_result {
    if (!world || !finite_nonnegative(dt))
      return invalid("world is required and dt can't be negative");
    if (world->driving)
      return bad_state("the world is already running a system");
    int32_t ticks = 0;
    if (const ah_result r = ticks_for(*world, scaled_dt(*world, dt), ticks);
        r != AH_OK)
      return r;
    Drive drive(*world);
    run_fixed_ticks(*world, ticks);
    world->collection.merge_entity_arrays();
    world->systems.tick_all(world->collection.get_entities_for_mod(),
                            scaled_dt(*world, dt));
    cleanup_now(*world);
    world->systems.render(world->collection.get_entities_for_mod(), dt);
    return AH_OK;
  });
}

ah_result ah_world_update(ah_world *world, float dt) {
  return guarded([&]() -> ah_result {
    if (!world || !finite_nonnegative(dt))
      return invalid("world is required and dt can't be negative");
    if (world->driving)
      return bad_state("the world is already running a system");
    Drive drive(*world);
    world->collection.merge_entity_arrays();
    world->systems.tick_all(world->collection.get_entities_for_mod(),
                            scaled_dt(*world, dt));
    cleanup_now(*world);
    return AH_OK;
  });
}

ah_result ah_world_fixed(ah_world *world, float dt, int32_t *out_ticks) {
  return guarded([&]() -> ah_result {
    if (!world || !finite_nonnegative(dt))
      return invalid("world is required and dt can't be negative");
    if (world->driving)
      return bad_state("the world is already running a system");
    int32_t ticks = 0;
    if (const ah_result r = ticks_for(*world, scaled_dt(*world, dt), ticks);
        r != AH_OK)
      return r;
    {
      Drive drive(*world);
      run_fixed_ticks(*world, ticks);
      cleanup_now(*world);
    }
    if (out_ticks)
      *out_ticks = ticks;
    return AH_OK;
  });
}

ah_result ah_world_fixed_steps(ah_world *world, int32_t steps) {
  return guarded([&]() -> ah_result {
    if (!world || steps < 0)
      return invalid("world is required and steps can't be negative");
    if (world->driving)
      return bad_state("the world is already running a system");
    Drive drive(*world);
    run_fixed_ticks(*world, steps);
    cleanup_now(*world);
    return AH_OK;
  });
}

ah_result ah_world_render(ah_world *world, float dt) {
  return guarded([&]() -> ah_result {
    if (!world || !finite_nonnegative(dt))
      return invalid("world is required and dt can't be negative");
    if (world->driving)
      return bad_state("the world is already running a system");
    Drive drive(*world);
    world->collection.merge_entity_arrays();
    world->systems.render(world->collection.get_entities_for_mod(), dt);
    return AH_OK;
  });
}

double ah_time_seconds(void) { return graphics::get_time(); }
float ah_time_frame_seconds(void) { return graphics::get_frame_time(); }
float ah_time_delta_seconds(void) { return graphics::get_delta_time(); }
float ah_time_fps(void) { return graphics::get_fps(); }

/* Input */

void ah_input_set_test_mode(ah_bool enabled) {
  testing::test_input::detail::test_mode = enabled != 0;
}
ah_bool ah_input_test_mode(void) {
  return testing::test_input::detail::test_mode ? 1 : 0;
}
void ah_input_reset_frame(void) { testing::test_input::reset_frame(); }
void ah_input_clear_injected(void) { testing::test_input::reset_all(); }

ah_bool ah_input_key_pressed(int32_t key) {
  return key >= 0 && key < 512 && graphics::is_key_pressed(key) ? 1 : 0;
}
ah_bool ah_input_key_pressed_repeat(int32_t key) {
  return key >= 0 && key < 512 && graphics::is_key_pressed_repeat(key) ? 1
                                                                        : 0;
}
ah_bool ah_input_key_down(int32_t key) {
  return key >= 0 && key < 512 && graphics::is_key_down(key) ? 1 : 0;
}
ah_bool ah_input_key_released(int32_t key) {
  return key >= 0 && key < 512 && graphics::is_key_released(key) ? 1 : 0;
}
int32_t ah_input_pop_key_pressed(void) { return graphics::get_key_pressed(); }
int32_t ah_input_char_pressed(void) {
  return testing::test_input::get_char_pressed(
      [] { return graphics::PlatformAPI::get_char_pressed(); });
}

ah_vec2 ah_input_mouse_position(void) {
  const auto pos = graphics::get_mouse_position();
  return {pos.x, pos.y};
}

ah_vec2 ah_input_mouse_delta(void) {
  if (testing::test_input::detail::test_mode) {
    const auto delta = testing::input_injector::get_mouse_delta();
    return {delta.x, delta.y};
  }
  const raylib::Vector2 delta = raylib::GetMouseDelta();
  return {delta.x, delta.y};
}

ah_vec2 ah_input_mouse_wheel(void) {
  if (testing::test_input::detail::test_mode) {
    const auto wheel = testing::input_injector::consume_wheel();
    return {wheel.x, wheel.y};
  }
  const raylib::Vector2 wheel = raylib::GetMouseWheelMoveV();
  return {wheel.x, wheel.y};
}

ah_bool ah_input_mouse_button_pressed(int32_t button) {
  return button >= 0 && button < 7 && graphics::is_mouse_button_pressed(button)
             ? 1
             : 0;
}
ah_bool ah_input_mouse_button_down(int32_t button) {
  return button >= 0 && button < 7 && graphics::is_mouse_button_down(button)
             ? 1
             : 0;
}
ah_bool ah_input_mouse_button_released(int32_t button) {
  return button >= 0 && button < 7 &&
                 graphics::is_mouse_button_released(button)
             ? 1
             : 0;
}

ah_bool ah_input_gamepad_available(int32_t gamepad) {
  return gamepad >= 0 &&
                 testing::test_input::is_gamepad_available(
                     gamepad, raylib::IsGamepadAvailable)
             ? 1
             : 0;
}
ah_bool ah_input_gamepad_button_pressed(int32_t gamepad, int32_t button) {
  return gamepad >= 0 &&
                 testing::test_input::is_gamepad_button_pressed(
                     gamepad, button, raylib::IsGamepadButtonPressed)
             ? 1
             : 0;
}
ah_bool ah_input_gamepad_button_down(int32_t gamepad, int32_t button) {
  return gamepad >= 0 &&
                 testing::test_input::is_gamepad_button_down(
                     gamepad, button, raylib::IsGamepadButtonDown)
             ? 1
             : 0;
}
float ah_input_gamepad_axis(int32_t gamepad, int32_t axis) {
  return gamepad < 0 ? 0.f
                     : testing::test_input::get_gamepad_axis(
                           gamepad, axis, raylib::GetGamepadAxisMovement);
}

} // extern "C"

namespace {

ah_result check_key(int32_t key) {
  return key < 0 || key >= 512 ? invalid("key codes run 0..511") : AH_OK;
}

ah_result check_gamepad(int32_t gamepad, bool connected) {
  if (!testing::input_injector::is_valid_gamepad(gamepad))
    return invalid("that gamepad id is out of range");
  if (connected && !testing::input_injector::is_gamepad_available(gamepad))
    return bad_state("that gamepad isn't connected in the injector");
  return AH_OK;
}

} // namespace

extern "C" {

ah_result ah_input_inject_key_down(int32_t key) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_key(key); r != AH_OK)
      return r;
    testing::input_injector::set_key_down(key);
    return AH_OK;
  });
}

ah_result ah_input_inject_key_held(int32_t key) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_key(key); r != AH_OK)
      return r;
    testing::input_injector::set_key_held(key);
    return AH_OK;
  });
}

ah_result ah_input_inject_key_up(int32_t key) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_key(key); r != AH_OK)
      return r;
    testing::input_injector::set_key_up(key);
    return AH_OK;
  });
}

ah_result ah_input_inject_key_tap(int32_t key) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_key(key); r != AH_OK)
      return r;
    testing::test_input::push_key(key);
    return AH_OK;
  });
}

ah_result ah_input_inject_char(int32_t codepoint) {
  return guarded([&]() -> ah_result {
    if (codepoint <= 0 || codepoint > 0x10ffff ||
        (codepoint >= 0xd800 && codepoint <= 0xdfff))
      return invalid("that isn't a Unicode scalar value");
    testing::test_input::push_char(codepoint);
    return AH_OK;
  });
}

ah_result ah_input_inject_text(const char *text) {
  return guarded([&]() -> ah_result {
    if (!text)
      return invalid("text is NULL");
    return testing::test_input::push_text(text)
               ? AH_OK
               : invalid("that text isn't valid UTF-8");
  });
}

ah_result ah_input_inject_mouse_position(float x, float y) {
  return guarded([&]() -> ah_result {
    if (!std::isfinite(x) || !std::isfinite(y))
      return invalid("the mouse position has to be finite");
    testing::test_input::set_mouse_position(x, y);
    return AH_OK;
  });
}

ah_result ah_input_inject_mouse_delta(float x, float y) {
  return guarded([&]() -> ah_result {
    if (!std::isfinite(x) || !std::isfinite(y))
      return invalid("the mouse delta has to be finite");
    // The injector has no delta verb, and deriving one from a position
    // is exactly the conflation the gap names. This writes the same
    // delta the readers consume, and nothing else.
    auto &mouse = testing::input_injector::detail::mouse;
    mouse.active = true;
    mouse.delta.x += x;
    mouse.delta.y += y;
    return AH_OK;
  });
}

ah_result ah_input_inject_mouse_wheel(float x, float y) {
  return guarded([&]() -> ah_result {
    if (!std::isfinite(x) || !std::isfinite(y))
      return invalid("the wheel delta has to be finite");
    testing::input_injector::set_mouse_wheel(x, y);
    return AH_OK;
  });
}

ah_result ah_input_inject_mouse_button(int32_t button, ah_bool down) {
  return guarded([&]() -> ah_result {
    if (button == AH_MOUSE_RIGHT) {
      testing::test_input::set_right_button_down(down != 0);
      return AH_OK;
    }
    if (button != AH_MOUSE_LEFT && button != AH_MOUSE_MIDDLE) {
      if (button < 0 || button >= 7)
        return invalid("that mouse button is out of range");
      return fail(AH_ERROR_UNSUPPORTED,
                  "the injector models left, right, and middle only");
    }
    // Held left and middle aren't public injector verbs on main, which
    // is why the Odin shim reached into detail. The state written here
    // is the injector's own, with auto-release off so a reset leaves
    // the button where the caller put it.
    auto &mouse = testing::input_injector::detail::mouse;
    mouse.active = true;
    mouse.auto_release = false;
    mouse.press_frames = 0;
    const bool want = down != 0;
    if (button == AH_MOUSE_LEFT) {
      if (mouse.left_down == want)
        return AH_OK;
      mouse.left_down = want;
      if (want) {
        mouse.just_pressed = true;
        mouse.press_read = false;
      } else {
        mouse.just_released = true;
      }
    } else {
      if (mouse.middle_down == want)
        return AH_OK;
      mouse.middle_down = want;
      if (want) {
        mouse.middle_just_pressed = true;
        mouse.middle_press_read = false;
      } else {
        mouse.middle_just_released = true;
      }
    }
    return AH_OK;
  });
}

ah_result ah_input_inject_click(int32_t button, float x, float y) {
  return guarded([&]() -> ah_result {
    if (!std::isfinite(x) || !std::isfinite(y))
      return invalid("the click position has to be finite");
    switch (button) {
    case AH_MOUSE_LEFT:
      testing::test_input::simulate_click(x, y);
      return AH_OK;
    case AH_MOUSE_RIGHT:
      testing::test_input::simulate_right_click(x, y);
      return AH_OK;
    case AH_MOUSE_MIDDLE:
      testing::test_input::simulate_middle_click(x, y);
      return AH_OK;
    default:
      if (button < 0 || button >= 7)
        return invalid("that mouse button is out of range");
      return fail(AH_ERROR_UNSUPPORTED,
                  "the injector models left, right, and middle only");
    }
  });
}

ah_result ah_input_inject_gamepad_available(int32_t gamepad, ah_bool available) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_gamepad(gamepad, false); r != AH_OK)
      return r;
    testing::input_injector::set_gamepad_available(gamepad, available != 0);
    return AH_OK;
  });
}

ah_result ah_input_inject_gamepad_button(int32_t gamepad, int32_t button,
                                         ah_bool down) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_gamepad(gamepad, true); r != AH_OK)
      return r;
    if (!testing::input_injector::is_valid_gamepad_button(button))
      return invalid("that gamepad button is out of range");
    if (down)
      testing::input_injector::set_gamepad_button_down(gamepad, button);
    else
      testing::input_injector::set_gamepad_button_up(gamepad, button);
    return AH_OK;
  });
}

ah_result ah_input_inject_gamepad_tap(int32_t gamepad, int32_t button) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_gamepad(gamepad, true); r != AH_OK)
      return r;
    if (!testing::input_injector::is_valid_gamepad_button(button))
      return invalid("that gamepad button is out of range");
    testing::input_injector::tap_gamepad_button(gamepad, button);
    return AH_OK;
  });
}

ah_result ah_input_inject_gamepad_axis(int32_t gamepad, int32_t axis,
                                       float value) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_gamepad(gamepad, true); r != AH_OK)
      return r;
    if (!testing::input_injector::is_valid_gamepad_axis(axis))
      return invalid("that gamepad axis is out of range");
    if (!std::isfinite(value))
      return invalid("the axis value has to be finite");
    testing::input_injector::set_gamepad_axis(gamepad, axis, value);
    return AH_OK;
  });
}

/* Files */

ah_result ah_files_init(const char *game_name, const char *root_folder) {
  return guarded([&]() -> ah_result {
    if (!game_name || !game_name[0])
      return invalid("files need a game name");
    auto scope = EntityHelper::ScopedCollection::use_default();
    if (files::get_provider())
      return bad_state("files are already initialized in this process");
    files::init(game_name, root_folder ? root_folder : "resources");
    return files::get_provider() ? AH_OK
                                 : fail(AH_ERROR_BACKEND,
                                        "files didn't register a provider");
  });
}

ah_bool ah_files_initialized(void) {
  auto scope = EntityHelper::ScopedCollection::use_default();
  return files::get_provider() ? 1 : 0;
}

} // extern "C"

namespace {

template <typename F> ah_result path_out(char **out, bool needs_provider, F &&get) {
  return guarded([&]() -> ah_result {
    if (!out)
      return invalid("path out parameter is NULL");
    *out = nullptr;
    auto scope = EntityHelper::ScopedCollection::use_default();
    if (needs_provider && !files::get_provider())
      return bad_state("files aren't initialized yet");
    const std::filesystem::path path = get();
    if (path.empty())
      return fail(AH_ERROR_UNSUPPORTED,
                  "this platform doesn't report that path");
    *out = copy_string(path.string());
    return AH_OK;
  });
}

} // namespace

extern "C" {

ah_result ah_files_save_path(char **out_path) {
  return path_out(out_path, true, [] { return files::get_save_path(); });
}
ah_result ah_files_config_path(char **out_path) {
  return path_out(out_path, true, [] { return files::get_config_path(); });
}
ah_result ah_files_cache_path(char **out_path) {
  return path_out(out_path, true, [] { return files::get_cache_path(); });
}
ah_result ah_files_resource_path(const char *group, const char *name,
                                 char **out_path) {
  if (!group || !name)
    return guarded([] { return invalid("group and name are required"); });
  return path_out(out_path, true,
                  [&] { return files::get_resource_path(group, name); });
}
ah_result ah_files_executable_dir(char **out_path) {
  return path_out(out_path, false, [] { return files::get_executable_dir(); });
}
ah_result ah_files_documents_path(char **out_path) {
  return path_out(out_path, false,
                  [] { return files::get_documents_path(); });
}

const char *ah_files_temp_suffix(void) { return files::TEMP_SUFFIX; }

ah_bool ah_files_exists(const char *path) {
  return path && files::file_exists(path) ? 1 : 0;
}
ah_bool ah_files_directory_exists(const char *path) {
  return path && files::directory_exists(path) ? 1 : 0;
}

ah_result ah_files_ensure_directory(const char *path) {
  return guarded([&]() -> ah_result {
    if (!path || !path[0])
      return invalid("a directory path is required");
    auto scope = EntityHelper::ScopedCollection::use_default();
    if (!files::get_provider())
      return bad_state("files aren't initialized yet");
    return files::ensure_directory_exists(path)
               ? AH_OK
               : fail(AH_ERROR_BACKEND, "the directory couldn't be created");
  });
}

ah_result ah_files_read(const char *path, ah_buffer *out_bytes) {
  return guarded([&]() -> ah_result {
    if (!path || !out_bytes)
      return invalid("path and out parameter are required");
    *out_bytes = {};
    const auto bytes = files::read_bytes(path);
    if (!bytes)
      return not_found("that file couldn't be read");
    if (!bytes->empty()) {
      out_bytes->data =
          static_cast<unsigned char *>(std::malloc(bytes->size()));
      if (!out_bytes->data)
        throw std::bad_alloc();
      std::memcpy(out_bytes->data, bytes->data(), bytes->size());
      out_bytes->length = bytes->size();
    }
    return AH_OK;
  });
}

ah_result ah_files_write_atomic(const char *path, const void *bytes,
                                size_t length) {
  return guarded([&]() -> ah_result {
    if (!path || !path[0] || (length && !bytes))
      return invalid("a path is required, and bytes for a nonzero length");
    const std::string_view content(
        length ? static_cast<const char *>(bytes) : "", length);
    return files::write_string_atomic(path, content)
               ? AH_OK
               : fail(AH_ERROR_BACKEND,
                      "the atomic writer failed; it returns one bool, so "
                      "there's no step to report");
  });
}

} // extern "C"

/* Graphics */

struct ah_render_texture {
  graphics::RenderTextureType texture{};
  uint64_t epoch = 0;
  int32_t width = 0;
  int32_t height = 0;
};

namespace {

struct GraphicsState {
  bool initialized = false;
  ah_config config{};
  std::string title;
  int32_t logical_width = 0;
  int32_t logical_height = 0;
  bool frame_open = false;
  ah_render_texture *open_texture = nullptr;
  int camera = 0; // 0, 2, or 3
  bool scissor = false;
  bool batch = false;
};
GraphicsState gfx;

struct AudioState {
  int32_t kind = AH_AUDIO_NONE;
  std::unique_ptr<null_audio::Device> null_device;
  uint64_t session = 0;
  bool opened_by_graphics = false;
};
AudioState audio_state;

struct StreamSlot {
  ah_audio_fill_fn fill = nullptr;
  void *userdata = nullptr;
  int32_t channels = 0;
};
StreamSlot stream_slots[8];


bool target_open() { return gfx.frame_open || gfx.open_texture; }

ah_result need_graphics() {
  return gfx.initialized ? AH_OK
                         : bad_state("graphics aren't initialized");
}
ah_result need_target() {
  if (const ah_result r = need_graphics(); r != AH_OK)
    return r;
  return target_open() ? AH_OK
                       : bad_state("no frame or render texture is open");
}
ah_result need_closed(const char *what) {
  return target_open() ? bad_state(what) : AH_OK;
}

Color color_of(ah_color c) { return Color{c.r, c.g, c.b, c.a}; }
RectangleType rect_of(ah_rect r) { return {r.x, r.y, r.width, r.height}; }
Vector2Type vec_of(ah_vec2 v) { return {v.x, v.y}; }

bool finite_rect(ah_rect r) {
  return std::isfinite(r.x) && std::isfinite(r.y) &&
         std::isfinite(r.width) && std::isfinite(r.height) && r.width >= 0 &&
         r.height >= 0;
}
bool finite_vec(ah_vec2 v) { return std::isfinite(v.x) && std::isfinite(v.y); }

ah_result check_texture(const ah_render_texture *texture) {
  if (!texture)
    return invalid("render texture is NULL");
  if (const ah_result r = need_graphics(); r != AH_OK)
    return r;
  if (texture->epoch != graphics::context_epoch())
    return bad_state("that render texture belongs to a graphics session "
                     "that already ended");
  return AH_OK;
}

ah_result image_out(const std::optional<RGBACapture> &capture,
                    ah_image *out) {
  if (!capture || capture->width <= 0 || capture->height <= 0)
    return fail(AH_ERROR_BACKEND, "the backend readback came back empty");
  *out = {};
  out->length = capture->pixels.size();
  out->pixels = static_cast<unsigned char *>(std::malloc(out->length));
  if (!out->pixels)
    throw std::bad_alloc();
  std::memcpy(out->pixels, capture->pixels.data(), out->length);
  out->width = capture->width;
  out->height = capture->height;
  out->stride = capture->width * 4;
  out->format = AH_PIXELS_RGBA8;
  return AH_OK;
}

ah_result png_out(const std::optional<PNGCapture> &capture, ah_buffer *out) {
  if (!capture || capture->bytes.empty())
    return fail(AH_ERROR_BACKEND, "the backend produced no PNG bytes");
  *out = {};
  out->length = capture->bytes.size();
  out->data = static_cast<unsigned char *>(std::malloc(out->length));
  if (!out->data)
    throw std::bad_alloc();
  std::memcpy(out->data, capture->bytes.data(), out->length);
  return AH_OK;
}

ah_result capture_ready(void *out) {
  if (!out)
    return invalid("capture out parameter is NULL");
  if (const ah_result r = need_graphics(); r != AH_OK)
    return r;
  if (const ah_result r =
          need_closed("capture waits for a finished target; end the frame "
                      "or render texture first");
      r != AH_OK)
    return r;
  flush_draw_batch();
  return AH_OK;
}

unsigned int window_flags_of(uint32_t flags) {
  unsigned int out = 0;
  if (flags & AH_WINDOW_RESIZABLE)
    out |= graphics::FLAG_WINDOW_RESIZABLE;
  if (flags & AH_WINDOW_VSYNC)
    out |= graphics::FLAG_VSYNC_HINT;
  if (flags & AH_WINDOW_BORDERLESS)
    out |= graphics::FLAG_BORDERLESS_WINDOWED_MODE;
  if (flags & AH_WINDOW_HIDDEN)
    out |= raylib::FLAG_WINDOW_HIDDEN;
  if (flags & AH_WINDOW_UNDECORATED)
    out |= raylib::FLAG_WINDOW_UNDECORATED;
  if (flags & AH_WINDOW_TOPMOST)
    out |= raylib::FLAG_WINDOW_TOPMOST;
  if (flags & AH_WINDOW_ALWAYS_RUN)
    out |= raylib::FLAG_WINDOW_ALWAYS_RUN;
  return out;
}

constexpr uint32_t kWindowFlags = AH_WINDOW_RESIZABLE | AH_WINDOW_VSYNC |
                                  AH_WINDOW_BORDERLESS | AH_WINDOW_HIDDEN |
                                  AH_WINDOW_UNDECORATED | AH_WINDOW_TOPMOST |
                                  AH_WINDOW_ALWAYS_RUN;

} // namespace

extern "C" {

ah_result ah_config_default(ah_config *out_config) {
  return guarded([&]() -> ah_result {
    if (!out_config)
      return invalid("config out parameter is NULL");
    const graphics::Config defaults;
    *out_config = {};
    out_config->struct_size = sizeof(ah_config);
    out_config->display = AH_DISPLAY_WINDOWED;
    out_config->width = defaults.width;
    out_config->height = defaults.height;
    out_config->title = "Afterhours";
    out_config->time_scale = defaults.time_scale;
    out_config->uncapped_fps = defaults.uncapped_fps;
    out_config->target_fps = defaults.target_fps;
    out_config->window_flags = 0;
    out_config->enable_msaa = defaults.enable_msaa;
    out_config->msaa_samples = defaults.msaa_samples;
    out_config->audio = defaults.audio;
    out_config->hidpi = defaults.hidpi;
    out_config->hidpi_scale = defaults.hidpi_scale;
    return AH_OK;
  });
}

ah_result ah_graphics_init(const ah_config *config) {
  return guarded([&]() -> ah_result {
    if (!config)
      return invalid("config is NULL");
    if (config->struct_size < sizeof(ah_config))
      return invalid("ah_config.struct_size is too small");
    if (gfx.initialized)
      return bad_state("graphics are already initialized in this process");
    if (config->audio && audio_state.kind != AH_AUDIO_NONE)
      return bad_state("an audio device is already open, so the graphics "
                       "config can't open another");
    if (config->display != AH_DISPLAY_WINDOWED &&
        config->display != AH_DISPLAY_HEADLESS)
      return invalid("unknown display mode");
    if (config->width <= 0 || config->height <= 0 || config->width > 16384 ||
        config->height > 16384)
      return invalid("the logical size has to be positive");
    if (config->target_fps <= 0)
      return invalid("target_fps has to be positive; use uncapped_fps for "
                     "an uncapped window");
    if (!finite_nonnegative(config->time_scale))
      return invalid("the time scale has to be finite and not negative");
    if (config->msaa_samples < 1 || config->hidpi_scale < 1)
      return invalid("sample counts and HiDPI scale start at one");
    if (config->window_flags & ~kWindowFlags)
      return invalid("unknown window flag bits");

    graphics::Config cfg;
    cfg.display = config->display == AH_DISPLAY_HEADLESS
                      ? graphics::DisplayMode::Headless
                      : graphics::DisplayMode::Windowed;
    cfg.width = config->width;
    cfg.height = config->height;
    cfg.title = config->title ? config->title : "Afterhours";
    cfg.time_scale = config->time_scale;
    cfg.uncapped_fps = config->uncapped_fps != 0;
    cfg.target_fps = config->target_fps;
    cfg.config_flags = window_flags_of(config->window_flags);
    cfg.enable_msaa = config->enable_msaa != 0;
    cfg.msaa_samples = config->msaa_samples;
    cfg.audio = config->audio != 0;
    cfg.hidpi = config->hidpi != 0;
    cfg.hidpi_scale = config->hidpi_scale;
    if (!graphics::init(cfg))
      return fail(AH_ERROR_BACKEND,
                  cfg.display == graphics::DisplayMode::Headless
                      ? "the headless graphics context couldn't start"
                      : "the window couldn't be created");
    gfx = {};
    gfx.initialized = true;
    gfx.config = *config;
    gfx.title = cfg.title;
    gfx.config.title = gfx.title.c_str();
    gfx.logical_width = config->width;
    gfx.logical_height = config->height;
    // The windowed backend sets a target fps and never reads
    // uncapped_fps, so the facade finishes that job here.
    if (config->uncapped_fps && !graphics::is_headless())
      graphics::set_target_fps(0);
    if (config->audio && raylib::IsAudioDeviceReady()) {
      audio_state.kind = AH_AUDIO_REAL;
      audio_state.session++;
      audio_state.opened_by_graphics = true;
    }
    return AH_OK;
  });
}

ah_result ah_graphics_shutdown(void) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (const ah_result r =
            need_closed("end the frame or render texture before shutdown");
        r != AH_OK)
      return r;
    const bool close_audio = audio_state.opened_by_graphics;
    graphics::shutdown();
    gfx = {};
    if (close_audio) {
      for (auto &slot : stream_slots)
        slot = {};
      audio_state.null_device.reset();
      audio_state.kind = AH_AUDIO_NONE;
      audio_state.opened_by_graphics = false;
      audio_state.session++;
    }
    return AH_OK;
  });
}

ah_result ah_graphics_info_query(ah_graphics_info *out_info) {
  return guarded([&]() -> ah_result {
    if (!out_info)
      return invalid("graphics info out parameter is NULL");
    if (out_info->struct_size < sizeof(ah_graphics_info))
      return invalid("ah_graphics_info.struct_size is too small");
    const uint32_t given = out_info->struct_size;
    *out_info = {};
    out_info->struct_size = given;
    out_info->context_epoch = graphics::context_epoch();
    out_info->initialized = gfx.initialized;
    if (!gfx.initialized)
      return AH_OK;
    out_info->display = gfx.config.display;
    out_info->is_headless = graphics::is_headless();
    out_info->logical_width = gfx.logical_width;
    out_info->logical_height = gfx.logical_height;
    out_info->screen_width = graphics::get_screen_width();
    out_info->screen_height = graphics::get_screen_height();
    out_info->render_width = graphics::get_render_width();
    out_info->render_height = graphics::get_render_height();
    out_info->render_scale = graphics::render_scale();
    out_info->target_fps = gfx.config.target_fps;
    out_info->time_scale = gfx.config.time_scale;
    out_info->audio_ready = raylib::IsAudioDeviceReady();
    out_info->frame_count = graphics::get_frame_count();
    return AH_OK;
  });
}

ah_bool ah_graphics_is_headless(void) {
  return gfx.initialized && graphics::is_headless() ? 1 : 0;
}
ah_bool ah_graphics_is_initialized(void) { return gfx.initialized ? 1 : 0; }
ah_bool ah_graphics_should_close(void) {
  return gfx.initialized && !graphics::is_headless() &&
                 graphics::window_should_close()
             ? 1
             : 0;
}
uint64_t ah_graphics_context_epoch(void) {
  return graphics::context_epoch();
}

ah_result ah_graphics_begin_frame(void) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (const ah_result r = need_closed(
            "a frame or render texture is already open, and targets "
            "don't nest here");
        r != AH_OK)
      return r;
    graphics::begin_frame();
    gfx.frame_open = true;
    return AH_OK;
  });
}

ah_result ah_graphics_end_frame(void) {
  return guarded([&]() -> ah_result {
    if (!gfx.frame_open)
      return bad_state("no frame is open");
    if (gfx.camera || gfx.batch || gfx.scissor)
      return bad_state("end the camera, batch, and scissor before the frame");
    graphics::end_frame();
    gfx.frame_open = false;
    return AH_OK;
  });
}

ah_result ah_graphics_present(void) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (graphics::is_headless())
      return fail(AH_ERROR_UNSUPPORTED,
                  "headless has no window to present into");
    if (const ah_result r = need_closed("end the frame before presenting");
        r != AH_OK)
      return r;
    const auto &texture = graphics::get_render_texture();
    const graphics::PresentedFrame frame = graphics::presented_frame(
        texture.texture.width, texture.texture.height,
        graphics::get_screen_width(), graphics::get_screen_height());
    graphics::begin_drawing();
    graphics::clear_background(Color{0, 0, 0, 255});
    present_render_texture(
        RectangleType{frame.dest_x, frame.dest_y, frame.dest_w, frame.dest_h});
    graphics::end_drawing();
    return AH_OK;
  });
}

ah_result ah_graphics_letterbox_dest(int32_t canvas_width,
                                     int32_t canvas_height,
                                     int32_t window_width,
                                     int32_t window_height, ah_rect *out_dest) {
  return guarded([&]() -> ah_result {
    if (!out_dest || canvas_width <= 0 || canvas_height <= 0 ||
        window_width <= 0 || window_height <= 0)
      return invalid("canvas and window sizes have to be positive");
    const graphics::PresentedFrame frame = graphics::presented_frame(
        canvas_width, canvas_height, window_width, window_height);
    *out_dest = {frame.dest_x, frame.dest_y, frame.dest_w, frame.dest_h};
    return AH_OK;
  });
}

ah_result ah_graphics_resize_render_target(int32_t logical_width,
                                           int32_t logical_height,
                                           int32_t scale) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (logical_width <= 0 || logical_height <= 0 || scale < 0)
      return invalid("the logical size has to be positive");
    if (const ah_result r = need_closed("end the target before resizing it");
        r != AH_OK)
      return r;
    if (!graphics::resize_render_target(logical_width, logical_height, scale))
      return fail(AH_ERROR_BACKEND, "the render target couldn't resize");
    gfx.logical_width = logical_width;
    gfx.logical_height = logical_height;
    return AH_OK;
  });
}

ah_result ah_graphics_set_target_fps(int32_t fps) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (fps < 0)
      return invalid("a target fps can't be negative");
    if (graphics::is_headless())
      return fail(AH_ERROR_UNSUPPORTED,
                  "the headless simulated dt comes from the init config, "
                  "so retargeting it here wouldn't change anything");
    graphics::set_target_fps(fps);
    gfx.config.target_fps = fps;
    return AH_OK;
  });
}

ah_result ah_graphics_set_exit_key(int32_t key) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (const ah_result r = check_key(key); r != AH_OK)
      return r;
    if (graphics::is_headless())
      return fail(AH_ERROR_UNSUPPORTED, "headless has no exit key");
    graphics::set_exit_key(key);
    return AH_OK;
  });
}

ah_result ah_graphics_set_cursor_mode(ah_cursor_mode mode) {
  return guarded([&]() -> ah_result {
    switch (mode) {
    case AH_CURSOR_FREE:
      graphics::set_cursor_mode(graphics::CursorMode::Free);
      return AH_OK;
    case AH_CURSOR_HIDDEN:
      graphics::set_cursor_mode(graphics::CursorMode::Hidden);
      return AH_OK;
    case AH_CURSOR_CAPTURED:
      graphics::set_cursor_mode(graphics::CursorMode::Captured);
      return AH_OK;
    }
    return invalid("unknown cursor mode");
  });
}

ah_cursor_mode ah_graphics_cursor_mode(void) {
  switch (graphics::get_cursor_mode()) {
  case graphics::CursorMode::Free:
    return AH_CURSOR_FREE;
  case graphics::CursorMode::Hidden:
    return AH_CURSOR_HIDDEN;
  case graphics::CursorMode::Captured:
    return AH_CURSOR_CAPTURED;
  }
  return AH_CURSOR_FREE;
}

ah_result ah_graphics_set_window_size(int32_t width, int32_t height) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (width <= 0 || height <= 0)
      return invalid("the window size has to be positive");
    if (graphics::is_headless())
      return fail(AH_ERROR_UNSUPPORTED, "headless has no window to size");
    graphics::set_window_size(width, height);
    return AH_OK;
  });
}

ah_result ah_graphics_toggle_fullscreen(void) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (graphics::is_headless())
      return fail(AH_ERROR_UNSUPPORTED, "headless has no window");
    graphics::toggle_fullscreen();
    return AH_OK;
  });
}

ah_result ah_draw_clear(ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    graphics::clear_background(color_of(color));
    return AH_OK;
  });
}

ah_result ah_draw_rectangle(ah_rect rect, ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_rect(rect))
      return invalid("that rectangle isn't finite");
    draw_rectangle(rect_of(rect), color_of(color));
    return AH_OK;
  });
}

ah_result ah_draw_rectangle_outline(ah_rect rect, float thickness,
                                    ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_rect(rect) || !finite_nonnegative(thickness))
      return invalid("that rectangle or thickness isn't finite");
    draw_rectangle_outline(rect_of(rect), color_of(color), thickness);
    return AH_OK;
  });
}

ah_result ah_draw_rectangle_gradient_v(ah_rect rect, ah_color top,
                                       ah_color bottom) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_rect(rect))
      return invalid("that rectangle isn't finite");
    draw_rectangle_gradient_v(rect_of(rect), color_of(top), color_of(bottom));
    return AH_OK;
  });
}

ah_result ah_draw_circle(ah_vec2 center, float radius, ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_vec(center) || !finite_nonnegative(radius))
      return invalid("that circle isn't finite");
    draw_circle_v(vec_of(center), radius, color_of(color));
    return AH_OK;
  });
}

ah_result ah_draw_circle_outline(ah_vec2 center, float radius,
                                 ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_vec(center) || !finite_nonnegative(radius))
      return invalid("that circle isn't finite");
    draw_circle_lines_v(vec_of(center), radius, color_of(color));
    return AH_OK;
  });
}

ah_result ah_draw_line(ah_vec2 from, ah_vec2 to, float thickness,
                       ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_vec(from) || !finite_vec(to) ||
        !finite_nonnegative(thickness))
      return invalid("that line isn't finite");
    draw_line_ex(vec_of(from), vec_of(to), thickness, color_of(color));
    return AH_OK;
  });
}

ah_result ah_draw_triangle(ah_vec2 a, ah_vec2 b, ah_vec2 c, ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_vec(a) || !finite_vec(b) || !finite_vec(c))
      return invalid("that triangle isn't finite");
    draw_triangle(vec_of(a), vec_of(b), vec_of(c), color_of(color));
    return AH_OK;
  });
}

ah_render_texture *ah_render_texture_create(int32_t width, int32_t height) {
  return guarded_value<ah_render_texture *>(nullptr, [&]() -> ah_render_texture * {
    if (need_graphics() != AH_OK)
      return nullptr;
    if (width <= 0 || height <= 0 || width > 16384 || height > 16384) {
      invalid("the render texture size has to be positive");
      return nullptr;
    }
    if (target_open()) {
      bad_state("render textures aren't created while a target is open");
      return nullptr;
    }
    auto texture = std::make_unique<ah_render_texture>();
    texture->texture = load_render_texture(width, height);
    if (texture->texture.id == 0) {
      fail(AH_ERROR_BACKEND, "the backend couldn't make that render texture");
      return nullptr;
    }
    texture->epoch = graphics::context_epoch();
    texture->width = width;
    texture->height = height;
    return texture.release();
  });
}

void ah_render_texture_destroy(ah_render_texture *texture) {
  if (!texture)
    return;
  last_error = {};
  if (gfx.open_texture == texture) {
    fail(AH_ERROR_INVALID_STATE,
         "that render texture is open; end it before destroying it");
    return;
  }
  if (gfx.initialized && texture->epoch == graphics::context_epoch())
    unload_render_texture(texture->texture);
  delete texture;
}

ah_result ah_render_texture_size(const ah_render_texture *texture,
                                 int32_t *out_width, int32_t *out_height) {
  return guarded([&]() -> ah_result {
    if (!texture || !out_width || !out_height)
      return invalid("texture and out parameters are required");
    *out_width = texture->width;
    *out_height = texture->height;
    return AH_OK;
  });
}

ah_result ah_render_texture_begin(ah_render_texture *texture) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_texture(texture); r != AH_OK)
      return r;
    if (const ah_result r = need_closed(
            "a frame or render texture is already open, and targets "
            "don't nest here");
        r != AH_OK)
      return r;
    begin_texture_mode(texture->texture);
    gfx.open_texture = texture;
    return AH_OK;
  });
}

ah_result ah_render_texture_end(void) {
  return guarded([&]() -> ah_result {
    if (!gfx.open_texture)
      return bad_state("no render texture is open");
    if (gfx.camera || gfx.batch || gfx.scissor)
      return bad_state("end the camera, batch, and scissor before the target");
    end_texture_mode();
    gfx.open_texture = nullptr;
    return AH_OK;
  });
}

ah_result ah_draw_render_texture(const ah_render_texture *texture, float x,
                                 float y, ah_color tint) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_texture(texture); r != AH_OK)
      return r;
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (gfx.open_texture == texture)
      return bad_state("a render texture can't draw into itself");
    if (!std::isfinite(x) || !std::isfinite(y))
      return invalid("that position isn't finite");
    draw_render_texture(texture->texture, x, y, color_of(tint));
    return AH_OK;
  });
}

void ah_image_free(ah_image *image) {
  if (!image)
    return;
  std::free(image->pixels);
  *image = {};
}

ah_result ah_graphics_capture_frame(ah_image *out_image) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = capture_ready(out_image); r != AH_OK)
      return r;
    return image_out(capture_render_texture_rgba(graphics::get_render_texture()),
                     out_image);
  });
}

ah_result ah_render_texture_capture(const ah_render_texture *texture,
                                    ah_image *out_image) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_texture(texture); r != AH_OK)
      return r;
    if (const ah_result r = capture_ready(out_image); r != AH_OK)
      return r;
    return image_out(capture_render_texture_rgba(texture->texture), out_image);
  });
}

ah_result ah_graphics_capture_frame_png(ah_buffer *out_png) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = capture_ready(out_png); r != AH_OK)
      return r;
    return png_out(capture_render_texture_png(graphics::get_render_texture()),
                   out_png);
  });
}

ah_result ah_render_texture_capture_png(const ah_render_texture *texture,
                                        ah_buffer *out_png) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_texture(texture); r != AH_OK)
      return r;
    if (const ah_result r = capture_ready(out_png); r != AH_OK)
      return r;
    return png_out(capture_render_texture_png(texture->texture), out_png);
  });
}

ah_result ah_graphics_capture_frame_to_file(const char *path) {
  return guarded([&]() -> ah_result {
    if (!path || !path[0])
      return invalid("a capture path is required");
    if (const ah_result r = capture_ready(const_cast<char *>(path));
        r != AH_OK)
      return r;
    return graphics::capture_frame(path)
               ? AH_OK
               : fail(AH_ERROR_BACKEND, "the frame capture couldn't be written");
  });
}

ah_result ah_render_texture_capture_to_file(const ah_render_texture *texture,
                                            const char *path) {
  return guarded([&]() -> ah_result {
    if (!path || !path[0])
      return invalid("a capture path is required");
    if (const ah_result r = check_texture(texture); r != AH_OK)
      return r;
    if (const ah_result r = capture_ready(const_cast<char *>(path));
        r != AH_OK)
      return r;
    return capture_render_texture(texture->texture, path)
               ? AH_OK
               : fail(AH_ERROR_BACKEND,
                      "the render texture capture couldn't be written");
  });
}

} // extern "C"

/* Assets, draw state, and cameras */

struct ah_font {
  Font font{};
  uint64_t epoch = 0;
  bool owned = true;
};

struct ah_texture {
  TextureType texture{};
  uint64_t epoch = 0;
};

struct ah_mesh {
  MeshType mesh{};
  CpuMesh cpu;
  uint64_t epoch = 0;
  int32_t triangles = 0;
};

struct ah_material {
  MaterialType material{};
  uint64_t epoch = 0;
};

namespace {

template <typename T> ah_result check_asset(const T *asset, const char *what) {
  if (!asset)
    return invalid((std::string(what) + " is NULL").c_str());
  if (const ah_result r = need_graphics(); r != AH_OK)
    return r;
  if (asset->epoch != graphics::context_epoch())
    return bad_state((std::string("that ") + what +
                      " belongs to a graphics session that already ended")
                         .c_str());
  return AH_OK;
}

ah_result need_3d() {
  if (const ah_result r = need_target(); r != AH_OK)
    return r;
  return gfx.camera == 3 ? AH_OK : bad_state("no 3D camera is open");
}

Vector3Type vec3_of(ah_vec3 v) { return {v.x, v.y, v.z}; }
bool finite_vec3(ah_vec3 v) {
  return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

MatrixType matrix_of(ah_mat4 m) {
  MatrixType out{};
  out.m0 = m.m[0];  out.m1 = m.m[1];  out.m2 = m.m[2];  out.m3 = m.m[3];
  out.m4 = m.m[4];  out.m5 = m.m[5];  out.m6 = m.m[6];  out.m7 = m.m[7];
  out.m8 = m.m[8];  out.m9 = m.m[9];  out.m10 = m.m[10]; out.m11 = m.m[11];
  out.m12 = m.m[12]; out.m13 = m.m[13]; out.m14 = m.m[14]; out.m15 = m.m[15];
  return out;
}
ah_mat4 mat4_of(MatrixType m) {
  return {{m.m0, m.m1, m.m2, m.m3, m.m4, m.m5, m.m6, m.m7, m.m8, m.m9, m.m10,
           m.m11, m.m12, m.m13, m.m14, m.m15}};
}

ah_mesh *upload(CpuMesh cpu) {
  if (cpu.vertices.empty() || cpu.indices.empty()) {
    fail(AH_ERROR_BACKEND, "the mesh builder produced no geometry");
    return nullptr;
  }
  auto mesh = std::make_unique<ah_mesh>();
  mesh->mesh = upload_mesh(cpu);
  if (mesh->mesh.vertexCount <= 0) {
    fail(AH_ERROR_BACKEND, "the backend couldn't upload that mesh");
    return nullptr;
  }
  mesh->triangles = cpu.triangle_count();
  mesh->cpu = std::move(cpu);
  mesh->epoch = graphics::context_epoch();
  return mesh.release();
}

} // namespace

extern "C" {

ah_mat4 ah_mat4_identity(void) { return mat4_of(matrix_identity()); }
ah_mat4 ah_mat4_translate(float x, float y, float z) {
  return mat4_of(matrix_translate(x, y, z));
}
ah_mat4 ah_mat4_scale(float x, float y, float z) {
  return mat4_of(matrix_scale(x, y, z));
}
ah_mat4 ah_mat4_rotate(ah_vec3 axis, float degrees) {
  return mat4_of(matrix_rotate(vec3_of(axis), degrees * DEG2RAD));
}
ah_mat4 ah_mat4_multiply(ah_mat4 left, ah_mat4 right) {
  return mat4_of(matrix_multiply(matrix_of(left), matrix_of(right)));
}

ah_font *ah_font_load(const char *path, int32_t pixel_size) {
  return guarded_value<ah_font *>(nullptr, [&]() -> ah_font * {
    if (need_graphics() != AH_OK)
      return nullptr;
    if (!path || !path[0] || pixel_size < 0) {
      invalid("a font path is required");
      return nullptr;
    }
    if (!files::file_exists(path)) {
      not_found("that font file isn't there");
      return nullptr;
    }
    Font loaded = load_font_from_file(path, pixel_size);
    if (!font_is_usable(loaded)) {
      if (loaded.glyphs)
        unload_font(loaded);
      fail(AH_ERROR_BACKEND, "the font loaded without a usable atlas");
      return nullptr;
    }
    return new ah_font{loaded, graphics::context_epoch(), true};
  });
}

ah_font *ah_font_load_memory(const void *bytes, size_t length,
                             const char *name, int32_t pixel_size) {
  return guarded_value<ah_font *>(nullptr, [&]() -> ah_font * {
    if (need_graphics() != AH_OK)
      return nullptr;
    if (!bytes || !length || pixel_size < 0) {
      invalid("font bytes are required");
      return nullptr;
    }
    Font loaded = load_font_from_memory(
        static_cast<const unsigned char *>(bytes),
        static_cast<int>(length), name ? name : "<memory font>", pixel_size);
    if (!font_is_usable(loaded)) {
      if (loaded.glyphs)
        unload_font(loaded);
      fail(AH_ERROR_BACKEND, "the font bytes didn't produce a usable atlas");
      return nullptr;
    }
    return new ah_font{loaded, graphics::context_epoch(), true};
  });
}

ah_font *ah_font_default(void) {
  return guarded_value<ah_font *>(nullptr, [&]() -> ah_font * {
    if (need_graphics() != AH_OK)
      return nullptr;
    Font loaded = get_default_font();
    if (!loaded.glyphs || loaded.glyphCount <= 0) {
      fail(AH_ERROR_BACKEND, "the backend has no default font");
      return nullptr;
    }
    return new ah_font{loaded, graphics::context_epoch(), false};
  });
}

void ah_font_destroy(ah_font *font) {
  if (!font)
    return;
  last_error = {};
  if (font->owned && gfx.initialized &&
      font->epoch == graphics::context_epoch())
    unload_font(font->font);
  delete font;
}

uint64_t ah_font_context_epoch(const ah_font *font) {
  return font ? font->epoch : 0;
}

ah_result ah_font_info(const ah_font *font, int32_t *out_base_size,
                       int32_t *out_glyph_count) {
  return guarded([&]() -> ah_result {
    if (!font || !out_base_size || !out_glyph_count)
      return invalid("font and out parameters are required");
    *out_base_size = font->font.baseSize;
    *out_glyph_count = font->font.glyphCount;
    return AH_OK;
  });
}

ah_bool ah_font_has_glyph(const ah_font *font, int32_t codepoint) {
  return font && font_has_glyph(font->font, codepoint) ? 1 : 0;
}

ah_result ah_font_measure(const ah_font *font, const char *text, float size,
                          float spacing, ah_vec2 *out_size) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(font, "font"); r != AH_OK)
      return r;
    if (!text || !out_size || !std::isfinite(size) || size <= 0 ||
        !std::isfinite(spacing))
      return invalid("text, a positive size, and an out parameter are "
                     "required");
    const auto measured = measure_text(font->font, text, size, spacing);
    *out_size = {measured.x, measured.y};
    return AH_OK;
  });
}

ah_result ah_draw_text(const ah_font *font, const char *text, ah_vec2 position,
                       float size, float spacing, ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(font, "font"); r != AH_OK)
      return r;
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!text || !finite_vec(position) || !std::isfinite(size) || size <= 0 ||
        !std::isfinite(spacing))
      return invalid("text and a positive size are required");
    if (font->font.texture.id == 0)
      return fail(AH_ERROR_BACKEND,
                  "that font has glyphs but no atlas, so it would draw "
                  "nothing");
    draw_text_ex(font->font, text, vec_of(position), size, spacing,
                 color_of(color));
    return AH_OK;
  });
}

ah_texture *ah_texture_load(const char *path) {
  return guarded_value<ah_texture *>(nullptr, [&]() -> ah_texture * {
    if (need_graphics() != AH_OK)
      return nullptr;
    if (!path || !path[0]) {
      invalid("a texture path is required");
      return nullptr;
    }
    if (!files::file_exists(path)) {
      not_found("that texture file isn't there");
      return nullptr;
    }
    TextureType loaded = load_texture(path);
    if (loaded.id == 0) {
      fail(AH_ERROR_BACKEND, "the backend couldn't load that texture");
      return nullptr;
    }
    return new ah_texture{loaded, graphics::context_epoch()};
  });
}

ah_texture *ah_texture_from_rgba(const unsigned char *pixels, size_t length,
                                 int32_t width, int32_t height) {
  return guarded_value<ah_texture *>(nullptr, [&]() -> ah_texture * {
    if (need_graphics() != AH_OK)
      return nullptr;
    if (!pixels || width <= 0 || height <= 0 ||
        length != static_cast<size_t>(width) * height * 4) {
      invalid("RGBA upload wants exactly width*height*4 bytes");
      return nullptr;
    }
    TextureType loaded = load_texture_from_rgba(pixels, width, height);
    if (loaded.id == 0) {
      fail(AH_ERROR_BACKEND, "the backend couldn't upload that texture");
      return nullptr;
    }
    return new ah_texture{loaded, graphics::context_epoch()};
  });
}

void ah_texture_destroy(ah_texture *texture) {
  if (!texture)
    return;
  last_error = {};
  if (gfx.initialized && texture->epoch == graphics::context_epoch())
    unload_texture(texture->texture);
  delete texture;
}

uint64_t ah_texture_context_epoch(const ah_texture *texture) {
  return texture ? texture->epoch : 0;
}

ah_result ah_texture_size(const ah_texture *texture, int32_t *out_width,
                          int32_t *out_height) {
  return guarded([&]() -> ah_result {
    if (!texture || !out_width || !out_height)
      return invalid("texture and out parameters are required");
    *out_width = texture->texture.width;
    *out_height = texture->texture.height;
    return AH_OK;
  });
}

ah_result ah_texture_set_filter(ah_texture *texture,
                                ah_texture_filter filter) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(texture, "texture"); r != AH_OK)
      return r;
    int value;
    switch (filter) {
    case AH_TEXTURE_POINT:
      value = raylib::TEXTURE_FILTER_POINT;
      break;
    case AH_TEXTURE_BILINEAR:
      value = TEXTURE_FILTER_BILINEAR;
      break;
    case AH_TEXTURE_TRILINEAR:
      value = TEXTURE_FILTER_TRILINEAR;
      break;
    default:
      return invalid("unknown texture filter");
    }
    set_texture_filter(texture->texture, value);
    return AH_OK;
  });
}

ah_result ah_texture_set_wrap(ah_texture *texture, ah_texture_wrap wrap) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(texture, "texture"); r != AH_OK)
      return r;
    int value;
    switch (wrap) {
    case AH_TEXTURE_REPEAT:
      value = TEXTURE_WRAP_REPEAT;
      break;
    case AH_TEXTURE_CLAMP:
      value = TEXTURE_WRAP_CLAMP;
      break;
    case AH_TEXTURE_MIRROR_REPEAT:
      value = TEXTURE_WRAP_MIRROR_REPEAT;
      break;
    default:
      return invalid("unknown texture wrap");
    }
    set_texture_wrap(texture->texture, value);
    return AH_OK;
  });
}

ah_result ah_texture_gen_mipmaps(ah_texture *texture) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(texture, "texture"); r != AH_OK)
      return r;
    gen_texture_mipmaps(texture->texture);
    return AH_OK;
  });
}

ah_result ah_texture_update_rgba(ah_texture *texture,
                                 const unsigned char *pixels, size_t length) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(texture, "texture"); r != AH_OK)
      return r;
    const size_t wanted = static_cast<size_t>(texture->texture.width) *
                          texture->texture.height * 4;
    if (!pixels || length != wanted)
      return invalid("a whole-texture update wants exactly width*height*4 "
                     "bytes");
    if (target_open())
      return bad_state("textures aren't updated while a target is open");
    return update_texture_rgba(texture->texture,
                               std::span<const uint8_t>(pixels, length))
               ? AH_OK
               : fail(AH_ERROR_BACKEND, "the texture update failed");
  });
}

ah_result ah_texture_read_rgba(const ah_texture *texture,
                               ah_image *out_image) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(texture, "texture"); r != AH_OK)
      return r;
    if (const ah_result r = capture_ready(out_image); r != AH_OK)
      return r;
    return image_out(read_texture_rgba(texture->texture), out_image);
  });
}

ah_result ah_draw_texture(const ah_texture *texture, ah_vec2 position,
                          ah_color tint) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(texture, "texture"); r != AH_OK)
      return r;
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_vec(position))
      return invalid("that position isn't finite");
    draw_texture(texture->texture, position.x, position.y, color_of(tint));
    return AH_OK;
  });
}

ah_result ah_draw_texture_rec(const ah_texture *texture, ah_rect source,
                              ah_vec2 position, ah_color tint) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(texture, "texture"); r != AH_OK)
      return r;
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_rect(source) || !finite_vec(position))
      return invalid("that source rect or position isn't finite");
    draw_texture_rec(texture->texture, rect_of(source), vec_of(position),
                     color_of(tint));
    return AH_OK;
  });
}

ah_result ah_draw_texture_pro(const ah_texture *texture, ah_rect source,
                              ah_rect dest, ah_vec2 origin, float rotation,
                              ah_color tint) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(texture, "texture"); r != AH_OK)
      return r;
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (!finite_rect(source) || !finite_rect(dest) || !finite_vec(origin) ||
        !std::isfinite(rotation))
      return invalid("those rects or that rotation aren't finite");
    draw_texture_pro(texture->texture, rect_of(source), rect_of(dest),
                     vec_of(origin), rotation, color_of(tint));
    return AH_OK;
  });
}

ah_mesh *ah_mesh_create(const ah_mesh_desc *desc) {
  return guarded_value<ah_mesh *>(nullptr, [&]() -> ah_mesh * {
    if (need_graphics() != AH_OK)
      return nullptr;
    if (!desc || desc->struct_size < sizeof(ah_mesh_desc) || !desc->vertices ||
        !desc->indices || !desc->vertex_count || !desc->index_count ||
        desc->index_count % 3) {
      invalid("a mesh wants vertices and a multiple of three indices");
      return nullptr;
    }
    for (size_t i = 0; i < desc->index_count; i++) {
      if (desc->indices[i] >= desc->vertex_count) {
        invalid("a mesh index points past the vertices");
        return nullptr;
      }
      if (desc->indices[i] > 65535) {
        invalid("upload narrows indices to 16 bits, so that index would "
                "truncate");
        return nullptr;
      }
    }
    CpuMesh cpu;
    cpu.vertices.reserve(desc->vertex_count);
    cpu.normals.reserve(desc->vertex_count);
    cpu.texcoords.reserve(desc->vertex_count);
    for (size_t i = 0; i < desc->vertex_count; i++) {
      cpu.vertices.push_back({desc->vertices[i * 3], desc->vertices[i * 3 + 1],
                              desc->vertices[i * 3 + 2]});
      cpu.normals.push_back(desc->normals
                                ? Vector3Type{desc->normals[i * 3],
                                              desc->normals[i * 3 + 1],
                                              desc->normals[i * 3 + 2]}
                                : Vector3Type{0, 1, 0});
      cpu.texcoords.push_back(
          desc->texcoords
              ? Vector2Type{desc->texcoords[i * 2], desc->texcoords[i * 2 + 1]}
              : Vector2Type{0, 0});
    }
    cpu.indices.assign(desc->indices, desc->indices + desc->index_count);
    return upload(std::move(cpu));
  });
}

ah_mesh *ah_mesh_cube(float width, float height, float length) {
  return guarded_value<ah_mesh *>(nullptr, [&]() -> ah_mesh * {
    if (need_graphics() != AH_OK)
      return nullptr;
    if (!finite_nonnegative(width) || !finite_nonnegative(height) ||
        !finite_nonnegative(length) || !width || !height || !length) {
      invalid("a cube wants positive sizes");
      return nullptr;
    }
    return upload(mesh_cube(width, height, length));
  });
}

ah_mesh *ah_mesh_plane(float width, float length, int32_t res_x,
                       int32_t res_z) {
  return guarded_value<ah_mesh *>(nullptr, [&]() -> ah_mesh * {
    if (need_graphics() != AH_OK)
      return nullptr;
    if (!finite_nonnegative(width) || !finite_nonnegative(length) || !width ||
        !length) {
      invalid("a plane wants positive sizes");
      return nullptr;
    }
    return upload(mesh_plane(width, length, res_x, res_z));
  });
}

ah_mesh *ah_mesh_sphere(float radius, int32_t rings, int32_t slices) {
  return guarded_value<ah_mesh *>(nullptr, [&]() -> ah_mesh * {
    if (need_graphics() != AH_OK)
      return nullptr;
    if (!finite_nonnegative(radius) || !radius) {
      invalid("a sphere wants a positive radius");
      return nullptr;
    }
    return upload(mesh_sphere(radius, rings, slices));
  });
}

void ah_mesh_destroy(ah_mesh *mesh) {
  if (!mesh)
    return;
  last_error = {};
  if (gfx.initialized && mesh->epoch == graphics::context_epoch())
    unload_mesh(mesh->mesh);
  delete mesh;
}

uint64_t ah_mesh_context_epoch(const ah_mesh *mesh) {
  return mesh ? mesh->epoch : 0;
}

ah_result ah_mesh_counts(const ah_mesh *mesh, int32_t *out_vertices,
                         int32_t *out_triangles) {
  return guarded([&]() -> ah_result {
    if (!mesh || !out_vertices || !out_triangles)
      return invalid("mesh and out parameters are required");
    *out_vertices = static_cast<int32_t>(mesh->cpu.vertices.size());
    *out_triangles = mesh->triangles;
    return AH_OK;
  });
}

ah_result ah_mesh_bounds(const ah_mesh *mesh, ah_vec3 *out_min,
                         ah_vec3 *out_max) {
  return guarded([&]() -> ah_result {
    if (!mesh || !out_min || !out_max)
      return invalid("mesh and out parameters are required");
    const BoundingBoxType bounds = mesh_bounds(mesh->cpu);
    *out_min = {bounds.min.x, bounds.min.y, bounds.min.z};
    *out_max = {bounds.max.x, bounds.max.y, bounds.max.z};
    return AH_OK;
  });
}

ah_result ah_mesh_set_draw_triangles(ah_mesh *mesh, int32_t triangles) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(mesh, "mesh"); r != AH_OK)
      return r;
    if (triangles < 0 || triangles > mesh->triangles)
      return invalid("that draw range is outside the mesh");
    mesh->mesh.triangleCount = triangles;
    return AH_OK;
  });
}

int32_t ah_mesh_draw_triangles(const ah_mesh *mesh) {
  return mesh ? mesh->mesh.triangleCount : 0;
}

ah_material *ah_material_create(void) {
  return guarded_value<ah_material *>(nullptr, [&]() -> ah_material * {
    if (need_graphics() != AH_OK)
      return nullptr;
    MaterialType material = load_material_default();
    if (!material.maps) {
      fail(AH_ERROR_BACKEND, "the backend couldn't make a material");
      return nullptr;
    }
    return new ah_material{material, graphics::context_epoch()};
  });
}

void ah_material_destroy(ah_material *material) {
  if (!material)
    return;
  last_error = {};
  if (gfx.initialized && material->epoch == graphics::context_epoch() &&
      material->material.maps) {
    // Raylib's unload takes the maps' textures with it, and those
    // belong to the caller. Clearing the slots is the difference
    // between freeing a material and freeing somebody's texture.
    material->material.maps[raylib::MATERIAL_MAP_DIFFUSE].texture = {};
    unload_material(material->material);
  }
  delete material;
}

uint64_t ah_material_context_epoch(const ah_material *material) {
  return material ? material->epoch : 0;
}

ah_result ah_material_set_diffuse_color(ah_material *material, ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(material, "material"); r != AH_OK)
      return r;
    material->material.maps[raylib::MATERIAL_MAP_DIFFUSE].color =
        color_of(color);
    return AH_OK;
  });
}

ah_result ah_material_set_diffuse_texture(ah_material *material,
                                          const ah_texture *texture) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(material, "material"); r != AH_OK)
      return r;
    if (texture) {
      if (const ah_result r = check_asset(texture, "texture"); r != AH_OK)
        return r;
    }
    material->material.maps[raylib::MATERIAL_MAP_DIFFUSE].texture =
        texture ? texture->texture : TextureType{};
    return AH_OK;
  });
}

ah_result ah_draw_begin_2d(ah_camera2d camera) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (gfx.camera)
      return bad_state("a camera is already open");
    if (!finite_vec(camera.offset) || !finite_vec(camera.target) ||
        !std::isfinite(camera.rotation) || !std::isfinite(camera.zoom) ||
        camera.zoom <= 0)
      return invalid("that 2D camera isn't finite, or its zoom isn't "
                     "positive");
    graphics::begin_mode_2d(graphics::Camera2D{
        vec_of(camera.offset), vec_of(camera.target), camera.rotation,
        camera.zoom});
    gfx.camera = 2;
    return AH_OK;
  });
}

ah_result ah_draw_end_2d(void) {
  return guarded([&]() -> ah_result {
    if (gfx.camera != 2)
      return bad_state("no 2D camera is open");
    if (gfx.batch)
      return bad_state("end the immediate batch first");
    graphics::end_mode_2d();
    gfx.camera = 0;
    return AH_OK;
  });
}

ah_result ah_draw_begin_3d(ah_camera3d camera) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (gfx.camera)
      return bad_state("a camera is already open");
    if (!finite_vec3(camera.position) || !finite_vec3(camera.target) ||
        !finite_vec3(camera.up) || !std::isfinite(camera.fovy) ||
        camera.fovy <= 0 ||
        (camera.projection != AH_PERSPECTIVE &&
         camera.projection != AH_ORTHOGRAPHIC))
      return invalid("that 3D camera isn't finite");
    Camera3D cam{vec3_of(camera.position), vec3_of(camera.target),
                 vec3_of(camera.up), camera.fovy, camera.projection};
    begin_3d(cam);
    gfx.camera = 3;
    return AH_OK;
  });
}

ah_result ah_draw_end_3d(void) {
  return guarded([&]() -> ah_result {
    if (gfx.camera != 3)
      return bad_state("no 3D camera is open");
    if (gfx.batch)
      return bad_state("end the immediate batch first");
    end_3d();
    gfx.camera = 0;
    return AH_OK;
  });
}

ah_result ah_camera2d_screen_to_world(ah_camera2d camera, ah_vec2 screen,
                                      ah_vec2 *out_world) {
  return guarded([&]() -> ah_result {
    if (!out_world || camera.zoom <= 0)
      return invalid("an out parameter and a positive zoom are required");
    const auto world = graphics::get_screen_to_world_2d(
        vec_of(screen), graphics::Camera2D{vec_of(camera.offset),
                                            vec_of(camera.target),
                                            camera.rotation, camera.zoom});
    *out_world = {world.x, world.y};
    return AH_OK;
  });
}

ah_result ah_camera2d_world_to_screen(ah_camera2d camera, ah_vec2 world,
                                      ah_vec2 *out_screen) {
  return guarded([&]() -> ah_result {
    if (!out_screen || camera.zoom <= 0)
      return invalid("an out parameter and a positive zoom are required");
    const auto screen = graphics::get_world_to_screen_2d(
        vec_of(world), graphics::Camera2D{vec_of(camera.offset),
                                           vec_of(camera.target),
                                           camera.rotation, camera.zoom});
    *out_screen = {screen.x, screen.y};
    return AH_OK;
  });
}

ah_result ah_draw_mesh(const ah_mesh *mesh, const ah_material *material,
                       ah_mat4 transform) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(mesh, "mesh"); r != AH_OK)
      return r;
    if (const ah_result r = check_asset(material, "material"); r != AH_OK)
      return r;
    if (const ah_result r = need_3d(); r != AH_OK)
      return r;
    // The library's draw takes mutable references it doesn't mutate.
    MeshType &uploaded = const_cast<MeshType &>(mesh->mesh);
    MaterialType &surface = const_cast<MaterialType &>(material->material);
    draw_mesh_material(uploaded, surface, matrix_of(transform));
    return AH_OK;
  });
}

ah_result ah_draw_mesh_tinted(const ah_mesh *mesh, ah_mat4 transform,
                              ah_color tint) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_asset(mesh, "mesh"); r != AH_OK)
      return r;
    if (const ah_result r = need_3d(); r != AH_OK)
      return r;
    MeshType &uploaded = const_cast<MeshType &>(mesh->mesh);
    draw_mesh(uploaded, matrix_of(transform), color_of(tint));
    return AH_OK;
  });
}

ah_result ah_draw_cube(ah_vec3 position, ah_vec3 size, ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_3d(); r != AH_OK)
      return r;
    if (!finite_vec3(position) || !finite_vec3(size))
      return invalid("that cube isn't finite");
    draw_cube_v(vec3_of(position), vec3_of(size), color_of(color));
    return AH_OK;
  });
}

ah_result ah_draw_sphere(ah_vec3 position, float radius, ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_3d(); r != AH_OK)
      return r;
    if (!finite_vec3(position) || !finite_nonnegative(radius))
      return invalid("that sphere isn't finite");
    draw_sphere(vec3_of(position), radius, color_of(color));
    return AH_OK;
  });
}

ah_result ah_draw_plane(ah_vec3 center, ah_vec2 size, ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_3d(); r != AH_OK)
      return r;
    if (!finite_vec3(center) || !finite_vec(size))
      return invalid("that plane isn't finite");
    draw_plane(vec3_of(center), vec_of(size), color_of(color));
    return AH_OK;
  });
}

ah_result ah_draw_line_3d(ah_vec3 from, ah_vec3 to, ah_color color) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_3d(); r != AH_OK)
      return r;
    if (!finite_vec3(from) || !finite_vec3(to))
      return invalid("that line isn't finite");
    draw_line_3d(vec3_of(from), vec3_of(to), color_of(color));
    return AH_OK;
  });
}

ah_result ah_draw_grid(int32_t slices, float spacing) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_3d(); r != AH_OK)
      return r;
    if (slices < 0 || !finite_nonnegative(spacing))
      return invalid("that grid isn't finite");
    draw_grid(slices, spacing);
    return AH_OK;
  });
}

ah_result ah_draw_set_blend_mode(ah_blend_mode mode) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    switch (mode) {
    case AH_BLEND_ALPHA:
      set_blend_mode(blend::Mode::Alpha);
      return AH_OK;
    case AH_BLEND_ADDITIVE:
      set_blend_mode(blend::Mode::Additive);
      return AH_OK;
    case AH_BLEND_MULTIPLIED:
      set_blend_mode(blend::Mode::Multiplied);
      return AH_OK;
    case AH_BLEND_ALPHA_PREMULTIPLY:
      set_blend_mode(blend::Mode::AlphaPremultiply);
      return AH_OK;
    case AH_BLEND_CUSTOM_SEPARATE:
      return fail(AH_ERROR_UNSUPPORTED,
                  "separate blend factors don't cross yet");
    }
    return invalid("unknown blend mode");
  });
}

ah_blend_mode ah_draw_blend_mode(void) {
  switch (blend::current()) {
  case blend::Mode::Alpha:
    return AH_BLEND_ALPHA;
  case blend::Mode::Additive:
    return AH_BLEND_ADDITIVE;
  case blend::Mode::Multiplied:
    return AH_BLEND_MULTIPLIED;
  case blend::Mode::AlphaPremultiply:
    return AH_BLEND_ALPHA_PREMULTIPLY;
  case blend::Mode::CustomSeparate:
    return AH_BLEND_CUSTOM_SEPARATE;
  }
  return AH_BLEND_ALPHA;
}

ah_result ah_draw_begin_scissor(int32_t x, int32_t y, int32_t width,
                                int32_t height) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (gfx.scissor)
      return bad_state("a scissor is already open");
    if (width < 0 || height < 0)
      return invalid("a scissor can't have a negative size");
    begin_scissor_mode(x, y, width, height);
    gfx.scissor = true;
    return AH_OK;
  });
}

ah_result ah_draw_end_scissor(void) {
  return guarded([&]() -> ah_result {
    if (!gfx.scissor)
      return bad_state("no scissor is open");
    end_scissor_mode();
    gfx.scissor = false;
    return AH_OK;
  });
}

ah_result ah_draw_set_depth_test(ah_bool enabled) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (enabled)
      enable_depth_test();
    else
      disable_depth_test();
    return AH_OK;
  });
}

ah_result ah_draw_set_depth_mask(ah_bool enabled) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (enabled)
      enable_depth_mask();
    else
      disable_depth_mask();
    return AH_OK;
  });
}

ah_result ah_draw_set_backface_culling(ah_bool enabled) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (enabled)
      enable_backface_culling();
    else
      disable_backface_culling();
    return AH_OK;
  });
}

ah_result ah_draw_set_clip_planes(float near_plane, float far_plane) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    if (!std::isfinite(near_plane) || !std::isfinite(far_plane) ||
        near_plane <= 0 || far_plane <= near_plane)
      return invalid("clip planes want 0 < near < far");
    set_clip_planes(near_plane, far_plane);
    return AH_OK;
  });
}

ah_result ah_draw_clip_planes(float *out_near, float *out_far) {
  return guarded([&]() -> ah_result {
    if (!out_near || !out_far)
      return invalid("clip plane out parameters are required");
    *out_near = get_cull_distance_near();
    *out_far = get_cull_distance_far();
    return AH_OK;
  });
}

ah_result ah_draw_flush(void) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_graphics(); r != AH_OK)
      return r;
    flush_draw_batch();
    return AH_OK;
  });
}

ah_result ah_draw_begin(ah_draw_mode mode) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_target(); r != AH_OK)
      return r;
    if (gfx.batch)
      return bad_state("an immediate batch is already open");
    DrawMode value;
    switch (mode) {
    case AH_DRAW_POINTS: value = DrawMode::Points; break;
    case AH_DRAW_LINES: value = DrawMode::Lines; break;
    case AH_DRAW_LINE_STRIP: value = DrawMode::LineStrip; break;
    case AH_DRAW_TRIANGLES: value = DrawMode::Triangles; break;
    case AH_DRAW_TRIANGLE_STRIP: value = DrawMode::TriangleStrip; break;
    case AH_DRAW_QUADS: value = DrawMode::Quads; break;
    default:
      return invalid("unknown draw mode");
    }
    begin_draw(value);
    gfx.batch = true;
    return AH_OK;
  });
}

ah_result ah_draw_end(void) {
  return guarded([&]() -> ah_result {
    if (!gfx.batch)
      return bad_state("no immediate batch is open");
    end_draw();
    gfx.batch = false;
    return AH_OK;
  });
}

ah_result ah_draw_vertex(ah_vec3 position) {
  return guarded([&]() -> ah_result {
    if (!gfx.batch)
      return bad_state("vertices need an immediate batch");
    if (!finite_vec3(position))
      return invalid("that vertex isn't finite");
    vertex3f(position.x, position.y, position.z);
    return AH_OK;
  });
}

ah_result ah_draw_vertex_color(ah_color color) {
  return guarded([&]() -> ah_result {
    if (!gfx.batch)
      return bad_state("vertex state needs an immediate batch");
    color4ub(color.r, color.g, color.b, color.a);
    return AH_OK;
  });
}

ah_result ah_draw_vertex_texcoord(float u, float v) {
  return guarded([&]() -> ah_result {
    if (!gfx.batch)
      return bad_state("vertex state needs an immediate batch");
    if (!std::isfinite(u) || !std::isfinite(v))
      return invalid("that texcoord isn't finite");
    tex_coord2f(u, v);
    return AH_OK;
  });
}

ah_result ah_draw_vertex_normal(ah_vec3 normal) {
  return guarded([&]() -> ah_result {
    if (!gfx.batch)
      return bad_state("vertex state needs an immediate batch");
    if (!finite_vec3(normal))
      return invalid("that normal isn't finite");
    normal3f(normal.x, normal.y, normal.z);
    return AH_OK;
  });
}

} // extern "C"

/* Audio */

struct ah_sound {
  int32_t kind = AH_AUDIO_NONE;
  uint64_t session = 0;
  SoundType real{};
  uint64_t voice = 0;
};
struct ah_music {
  int32_t kind = AH_AUDIO_NONE;
  uint64_t session = 0;
  MusicType real{};
  uint64_t voice = 0;
};
struct ah_audio_stream {
  int32_t kind = AH_AUDIO_NONE;
  uint64_t session = 0;
  AudioStreamType real{};
  uint64_t voice = 0;
  int slot = -1;
  int32_t channels = 0;
};

namespace {

template <typename T> ah_result check_audio(const T *handle, const char *what) {
  if (!handle)
    return invalid((std::string(what) + " is NULL").c_str());
  if (audio_state.kind == AH_AUDIO_NONE ||
      handle->session != audio_state.session || handle->kind != audio_state.kind)
    return bad_state((std::string("that ") + what +
                      " belongs to an audio session that already ended")
                         .c_str());
  return AH_OK;
}

ah_result need_audio() {
  return audio_state.kind == AH_AUDIO_NONE
             ? bad_state("no audio device is open")
             : AH_OK;
}
ah_result check_gain(float volume) {
  return finite_nonnegative(volume) ? AH_OK
                                     : invalid("a volume can't be negative");
}
ah_result check_pitch(float pitch) {
  return std::isfinite(pitch) && pitch > 0
             ? AH_OK
             : invalid("a pitch has to be positive");
}
ah_result check_pan(float pan) {
  return std::isfinite(pan) && pan >= 0 && pan <= 1
             ? AH_OK
             : invalid("logical pan runs 0 left to 1 right");
}

struct Decoded {
  std::vector<float> samples;
  int sample_rate = 0;
  int channels = 0;
};

// The backend decodes either way. Only where the samples go differs.
std::optional<Decoded> decode_audio_file(const char *path) {
  WaveType wave = afterhours::LoadWave(path);
  if (!wave.data || !wave.frameCount || !wave.channels || !wave.sampleRate) {
    if (wave.data)
      afterhours::UnloadWave(wave);
    return std::nullopt;
  }
  Decoded out;
  out.sample_rate = static_cast<int>(wave.sampleRate);
  out.channels = static_cast<int>(wave.channels);
  const size_t count = static_cast<size_t>(wave.frameCount) * wave.channels;
  out.samples.resize(count);
  bool ok = true;
  if (wave.sampleSize == 8) {
    const auto *data = static_cast<const unsigned char *>(wave.data);
    for (size_t i = 0; i < count; i++)
      out.samples[i] = data[i] / 127.5f - 1.f;
  } else if (wave.sampleSize == 16) {
    const auto *data = static_cast<const int16_t *>(wave.data);
    for (size_t i = 0; i < count; i++)
      out.samples[i] = data[i] / 32768.f;
  } else if (wave.sampleSize == 32) {
    const auto *data = static_cast<const float *>(wave.data);
    std::copy(data, data + count, out.samples.begin());
  } else {
    ok = false;
  }
  afterhours::UnloadWave(wave);
  if (!ok || out.channels > 2)
    return std::nullopt;
  return out;
}

template <int N> void stream_trampoline(void *buffer, unsigned int frames) {
  StreamSlot &slot = stream_slots[N];
  if (slot.fill)
    slot.fill(static_cast<float *>(buffer), static_cast<int32_t>(frames),
              slot.channels, slot.userdata);
  else if (buffer)
    std::memset(buffer, 0,
                static_cast<size_t>(frames) * std::max(1, slot.channels) *
                    sizeof(float));
}

StreamFillCallback trampoline_for(int slot) {
  static StreamFillCallback table[8] = {
      &stream_trampoline<0>, &stream_trampoline<1>, &stream_trampoline<2>,
      &stream_trampoline<3>, &stream_trampoline<4>, &stream_trampoline<5>,
      &stream_trampoline<6>, &stream_trampoline<7>};
  return table[slot];
}

} // namespace

extern "C" {

ah_result ah_audio_config_default(ah_audio_config *out_config) {
  return guarded([&]() -> ah_result {
    if (!out_config)
      return invalid("audio config out parameter is NULL");
    *out_config = {};
    out_config->struct_size = sizeof(ah_audio_config);
    out_config->kind = AH_AUDIO_REAL;
    out_config->sample_rate = 48000;
    out_config->channels = 2;
    return AH_OK;
  });
}

ah_result ah_audio_open(const ah_audio_config *config) {
  return guarded([&]() -> ah_result {
    if (!config || config->struct_size < sizeof(ah_audio_config))
      return invalid("an audio config with its struct size is required");
    if (audio_state.kind != AH_AUDIO_NONE)
      return bad_state("an audio device is already open");
    if (config->simulate_failure)
      return fail(AH_ERROR_BACKEND, "simulated missing audio device");
    if (config->kind == AH_AUDIO_NULL) {
      if (config->sample_rate <= 0 ||
          (config->channels != 1 && config->channels != 2))
        return invalid("a null device wants a positive rate and one or "
                       "two channels");
      audio_state.null_device = std::make_unique<null_audio::Device>(
          config->sample_rate, config->channels);
      audio_state.kind = AH_AUDIO_NULL;
    } else if (config->kind == AH_AUDIO_REAL) {
      afterhours::InitAudioDevice();
      if (!afterhours::IsAudioDeviceReady())
        return fail(AH_ERROR_BACKEND, "no audio device could be opened");
      audio_state.kind = AH_AUDIO_REAL;
    } else {
      return invalid("unknown audio device kind");
    }
    audio_state.session++;
    audio_state.opened_by_graphics = false;
    return AH_OK;
  });
}

ah_result ah_audio_close(void) {
  return guarded([&]() -> ah_result {
    if (audio_state.kind == AH_AUDIO_NONE)
      return bad_state("no audio device is open");
    if (audio_state.kind == AH_AUDIO_REAL)
      afterhours::CloseAudioDevice();
    for (auto &slot : stream_slots)
      slot = {};
    audio_state.null_device.reset();
    audio_state.kind = AH_AUDIO_NONE;
    audio_state.opened_by_graphics = false;
    audio_state.session++;
    return AH_OK;
  });
}

ah_result ah_audio_info_query(ah_audio_info *out_info) {
  return guarded([&]() -> ah_result {
    if (!out_info || out_info->struct_size < sizeof(ah_audio_info))
      return invalid("audio info wants its struct size set");
    const uint32_t given = out_info->struct_size;
    *out_info = {};
    out_info->struct_size = given;
    out_info->kind = audio_state.kind;
    out_info->session = audio_state.session;
    if (audio_state.kind == AH_AUDIO_NULL) {
      out_info->ready = 1;
      out_info->sample_rate = audio_state.null_device->sample_rate;
      out_info->channels = audio_state.null_device->channels;
      out_info->master_volume = audio_state.null_device->master_volume;
      out_info->frames_rendered = audio_state.null_device->frames_rendered;
    } else if (audio_state.kind == AH_AUDIO_REAL) {
      out_info->ready = afterhours::IsAudioDeviceReady();
      out_info->master_volume = afterhours::GetMasterVolume();
    }
    return AH_OK;
  });
}

ah_result ah_audio_set_master_volume(float volume) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = need_audio(); r != AH_OK)
      return r;
    if (const ah_result r = check_gain(volume); r != AH_OK)
      return r;
    if (audio_state.kind == AH_AUDIO_NULL)
      audio_state.null_device->master_volume = volume;
    else
      afterhours::SetMasterVolume(volume);
    return AH_OK;
  });
}

float ah_audio_master_volume(void) {
  if (audio_state.kind == AH_AUDIO_NULL)
    return audio_state.null_device->master_volume;
  return audio_state.kind == AH_AUDIO_REAL ? afterhours::GetMasterVolume() : 0.f;
}

ah_result ah_audio_render(float *interleaved, int32_t frames) {
  return guarded([&]() -> ah_result {
    if (!interleaved || frames < 0)
      return invalid("a buffer and a frame count are required");
    if (audio_state.kind != AH_AUDIO_NULL)
      return fail(AH_ERROR_UNSUPPORTED,
                  "only a null device renders blocks on request");
    audio_state.null_device->render(interleaved, frames);
    return AH_OK;
  });
}

ah_result ah_audio_export_wav(const char *path, const float *samples,
                              size_t length, int32_t sample_rate,
                              int32_t channels) {
  return guarded([&]() -> ah_result {
    if (!path || !samples || !length || sample_rate <= 0 || channels <= 0)
      return invalid("a path, samples, a rate, and channels are required");
    return export_wav(path, std::span<const float>(samples, length),
                      sample_rate, channels)
               ? AH_OK
               : fail(AH_ERROR_BACKEND, "the WAV couldn't be written");
  });
}

ah_sound *ah_sound_load(const char *path) {
  return guarded_value<ah_sound *>(nullptr, [&]() -> ah_sound * {
    if (need_audio() != AH_OK)
      return nullptr;
    if (!path || !path[0]) {
      invalid("a sound path is required");
      return nullptr;
    }
    if (!files::file_exists(path)) {
      not_found("that sound file isn't there");
      return nullptr;
    }
    auto sound = std::make_unique<ah_sound>();
    sound->kind = audio_state.kind;
    sound->session = audio_state.session;
    if (audio_state.kind == AH_AUDIO_NULL) {
      auto decoded = decode_audio_file(path);
      if (!decoded) {
        fail(AH_ERROR_BACKEND, "the backend couldn't decode that sound");
        return nullptr;
      }
      sound->voice = audio_state.null_device->add_voice(
          std::move(decoded->samples), decoded->sample_rate,
          decoded->channels, false);
      if (!sound->voice)
        return nullptr;
    } else {
      sound->real = afterhours::LoadSound(path);
      if (!sound->real.stream.buffer) {
        fail(AH_ERROR_BACKEND, "the backend couldn't load that sound");
        return nullptr;
      }
    }
    return sound.release();
  });
}

ah_sound *ah_sound_from_samples(const float *samples, size_t length,
                                int32_t sample_rate, int32_t channels) {
  return guarded_value<ah_sound *>(nullptr, [&]() -> ah_sound * {
    if (need_audio() != AH_OK)
      return nullptr;
    if (!samples || !length || sample_rate <= 0 || channels <= 0 ||
        channels > 2 || length % channels) {
      invalid("interleaved samples, a rate, and one or two channels are "
              "required");
      return nullptr;
    }
    auto sound = std::make_unique<ah_sound>();
    sound->kind = audio_state.kind;
    sound->session = audio_state.session;
    if (audio_state.kind == AH_AUDIO_NULL) {
      sound->voice = audio_state.null_device->add_voice(
          std::vector<float>(samples, samples + length), sample_rate,
          channels, false);
    } else {
      sound->real = load_sound_from_samples(
          std::span<const float>(samples, length), sample_rate, channels);
      if (!sound->real.stream.buffer) {
        fail(AH_ERROR_BACKEND, "the backend couldn't make that sound");
        return nullptr;
      }
    }
    return sound.release();
  });
}

void ah_sound_destroy(ah_sound *sound) {
  if (!sound)
    return;
  last_error = {};
  if (check_audio(sound, "sound") == AH_OK) {
    if (sound->kind == AH_AUDIO_NULL)
      audio_state.null_device->remove(sound->voice);
    else
      afterhours::UnloadSound(sound->real);
  }
  delete sound;
}

} // extern "C"

namespace {

template <typename T, typename Real, typename Null>
ah_result audio_op(T *handle, const char *what, Real &&real, Null &&null) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_audio(handle, what); r != AH_OK)
      return r;
    if (handle->kind == AH_AUDIO_NULL)
      return null(*audio_state.null_device) ? AH_OK
                                             : bad_state("that voice is gone");
    real();
    return AH_OK;
  });
}

} // namespace

extern "C" {

ah_result ah_sound_play(ah_sound *s) {
  return audio_op(s, "sound", [&] { afterhours::PlaySound(s->real); },
                  [&](auto &d) { return d.play(s->voice); });
}
ah_result ah_sound_stop(ah_sound *s) {
  return audio_op(s, "sound", [&] { afterhours::StopSound(s->real); },
                  [&](auto &d) { return d.stop(s->voice); });
}
ah_result ah_sound_pause(ah_sound *s) {
  return audio_op(s, "sound", [&] { afterhours::PauseSound(s->real); },
                  [&](auto &d) { return d.pause(s->voice); });
}
ah_result ah_sound_resume(ah_sound *s) {
  return audio_op(s, "sound", [&] { afterhours::ResumeSound(s->real); },
                  [&](auto &d) { return d.resume(s->voice); });
}
ah_bool ah_sound_is_playing(const ah_sound *s) {
  if (check_audio(s, "sound") != AH_OK)
    return 0;
  return (s->kind == AH_AUDIO_NULL
              ? audio_state.null_device->is_playing(s->voice)
              : afterhours::IsSoundPlaying(s->real))
             ? 1
             : 0;
}
ah_result ah_sound_set_volume(ah_sound *s, float v) {
  if (check_gain(v) != AH_OK)
    return last_error.code;
  return audio_op(s, "sound", [&] { afterhours::SetSoundVolume(s->real, v); },
                  [&](auto &d) { return d.set_volume(s->voice, v); });
}
ah_result ah_sound_set_pitch(ah_sound *s, float v) {
  if (check_pitch(v) != AH_OK)
    return last_error.code;
  return audio_op(s, "sound", [&] { afterhours::SetSoundPitch(s->real, v); },
                  [&](auto &d) { return d.set_pitch(s->voice, v); });
}
ah_result ah_sound_set_pan(ah_sound *s, float v) {
  if (check_pan(v) != AH_OK)
    return last_error.code;
  return audio_op(s, "sound", [&] { afterhours::SetSoundPan(s->real, 1.f - v); },
                  [&](auto &d) { return d.set_pan(s->voice, v); });
}

ah_music *ah_music_load(const char *path) {
  return guarded_value<ah_music *>(nullptr, [&]() -> ah_music * {
    if (need_audio() != AH_OK)
      return nullptr;
    if (!path || !path[0]) {
      invalid("a music path is required");
      return nullptr;
    }
    if (!files::file_exists(path)) {
      not_found("that music file isn't there");
      return nullptr;
    }
    auto music = std::make_unique<ah_music>();
    music->kind = audio_state.kind;
    music->session = audio_state.session;
    if (audio_state.kind == AH_AUDIO_NULL) {
      auto decoded = decode_audio_file(path);
      if (!decoded) {
        fail(AH_ERROR_BACKEND, "the backend couldn't decode that music");
        return nullptr;
      }
      music->voice = audio_state.null_device->add_voice(
          std::move(decoded->samples), decoded->sample_rate,
          decoded->channels, true);
    } else {
      music->real = afterhours::LoadMusicStream(path);
      if (!music->real.stream.buffer) {
        fail(AH_ERROR_BACKEND, "the backend couldn't load that music");
        return nullptr;
      }
    }
    return music.release();
  });
}

void ah_music_destroy(ah_music *music) {
  if (!music)
    return;
  last_error = {};
  if (check_audio(music, "music") == AH_OK) {
    if (music->kind == AH_AUDIO_NULL)
      audio_state.null_device->remove(music->voice);
    else
      afterhours::UnloadMusicStream(music->real);
  }
  delete music;
}

ah_result ah_music_play(ah_music *m) {
  return audio_op(m, "music", [&] { afterhours::PlayMusicStream(m->real); },
                  [&](auto &d) { return d.play(m->voice); });
}
ah_result ah_music_stop(ah_music *m) {
  return audio_op(m, "music", [&] { afterhours::StopMusicStream(m->real); },
                  [&](auto &d) { return d.stop(m->voice); });
}
ah_result ah_music_pause(ah_music *m) {
  return audio_op(m, "music", [&] { afterhours::PauseMusicStream(m->real); },
                  [&](auto &d) { return d.pause(m->voice); });
}
ah_result ah_music_resume(ah_music *m) {
  return audio_op(m, "music", [&] { afterhours::ResumeMusicStream(m->real); },
                  [&](auto &d) { return d.resume(m->voice); });
}
ah_result ah_music_update(ah_music *m) {
  return audio_op(m, "music", [&] { afterhours::UpdateMusicStream(m->real); },
                  [&](auto &d) { return d.exists(m->voice); });
}
ah_bool ah_music_is_playing(const ah_music *m) {
  if (check_audio(m, "music") != AH_OK)
    return 0;
  return (m->kind == AH_AUDIO_NULL
              ? audio_state.null_device->is_playing(m->voice)
              : afterhours::IsMusicStreamPlaying(m->real))
             ? 1
             : 0;
}
ah_result ah_music_set_looping(ah_music *m, ah_bool looping) {
  return audio_op(m, "music", [&] { m->real.looping = looping != 0; },
                  [&](auto &d) { return d.set_loop(m->voice, looping != 0); });
}
ah_result ah_music_set_volume(ah_music *m, float v) {
  if (check_gain(v) != AH_OK)
    return last_error.code;
  return audio_op(m, "music", [&] { afterhours::SetMusicVolume(m->real, v); },
                  [&](auto &d) { return d.set_volume(m->voice, v); });
}
ah_result ah_music_set_pitch(ah_music *m, float v) {
  if (check_pitch(v) != AH_OK)
    return last_error.code;
  return audio_op(m, "music", [&] { afterhours::SetMusicPitch(m->real, v); },
                  [&](auto &d) { return d.set_pitch(m->voice, v); });
}
ah_result ah_music_set_pan(ah_music *m, float v) {
  if (check_pan(v) != AH_OK)
    return last_error.code;
  return audio_op(m, "music", [&] { afterhours::SetMusicPan(m->real, 1.f - v); },
                  [&](auto &d) { return d.set_pan(m->voice, v); });
}
float ah_music_length_seconds(const ah_music *m) {
  if (check_audio(m, "music") != AH_OK)
    return 0.f;
  return m->kind == AH_AUDIO_NULL
             ? static_cast<float>(
                   audio_state.null_device->length_seconds(m->voice))
             : afterhours::GetMusicTimeLength(m->real);
}
float ah_music_time_played(const ah_music *m) {
  if (check_audio(m, "music") != AH_OK)
    return 0.f;
  return m->kind == AH_AUDIO_NULL
             ? static_cast<float>(
                   audio_state.null_device->position_seconds(m->voice))
             : afterhours::GetMusicTimePlayed(m->real);
}
ah_result ah_music_seek(ah_music *m, float seconds) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_audio(m, "music"); r != AH_OK)
      return r;
    if (!finite_nonnegative(seconds))
      return invalid("a seek position can't be negative");
    if (m->kind == AH_AUDIO_NULL)
      return audio_state.null_device->seek(m->voice, seconds)
                 ? AH_OK
                 : bad_state("that music voice is gone");
    afterhours::SeekMusicStream(m->real, seconds);
    return AH_OK;
  });
}

ah_audio_stream *ah_audio_stream_create(int32_t sample_rate, int32_t channels,
                                        ah_audio_fill_fn fill, void *userdata) {
  return guarded_value<ah_audio_stream *>(
      nullptr, [&]() -> ah_audio_stream * {
        if (need_audio() != AH_OK)
          return nullptr;
        if (!fill || sample_rate <= 0 || channels <= 0 || channels > 2) {
          invalid("a stream wants a callback, a rate, and one or two "
                  "channels");
          return nullptr;
        }
        auto stream = std::make_unique<ah_audio_stream>();
        stream->kind = audio_state.kind;
        stream->session = audio_state.session;
        stream->channels = channels;
        if (audio_state.kind == AH_AUDIO_NULL) {
          if (sample_rate != audio_state.null_device->sample_rate) {
            fail(AH_ERROR_UNSUPPORTED,
                 "the null mixer doesn't resample callbacks, so a stream "
                 "has to match the device rate");
            return nullptr;
          }
          stream->voice = audio_state.null_device->add_stream(
              channels, [fill, userdata](float *out, int frames, int count) {
                fill(out, frames, count, userdata);
              });
        } else {
          int slot = -1;
          for (int i = 0; i < 8; i++)
            if (!stream_slots[i].fill) {
              slot = i;
              break;
            }
          if (slot < 0) {
            fail(AH_ERROR_UNSUPPORTED,
                 "eight real streams are already open, which is the "
                 "trampoline pool");
            return nullptr;
          }
          stream_slots[slot] = {fill, userdata, channels};
          stream->real = afterhours::LoadAudioStream(
              static_cast<unsigned int>(sample_rate), 32,
              static_cast<unsigned int>(channels));
          if (!afterhours::IsAudioStreamValid(stream->real)) {
            stream_slots[slot] = {};
            fail(AH_ERROR_BACKEND, "the backend couldn't open that stream");
            return nullptr;
          }
          afterhours::SetAudioStreamCallback(stream->real, trampoline_for(slot));
          stream->slot = slot;
        }
        return stream.release();
      });
}

void ah_audio_stream_destroy(ah_audio_stream *stream) {
  if (!stream)
    return;
  last_error = {};
  if (check_audio(stream, "audio stream") == AH_OK) {
    if (stream->kind == AH_AUDIO_NULL) {
      audio_state.null_device->remove(stream->voice);
    } else {
      afterhours::StopAudioStream(stream->real);
      afterhours::UnloadAudioStream(stream->real);
      if (stream->slot >= 0)
        stream_slots[stream->slot] = {};
    }
  }
  delete stream;
}

ah_result ah_audio_stream_play(ah_audio_stream *s) {
  return audio_op(s, "audio stream", [&] { afterhours::PlayAudioStream(s->real); },
                  [&](auto &d) { return d.play(s->voice); });
}
ah_result ah_audio_stream_stop(ah_audio_stream *s) {
  return audio_op(s, "audio stream", [&] { afterhours::StopAudioStream(s->real); },
                  [&](auto &d) { return d.stop(s->voice); });
}
ah_result ah_audio_stream_pause(ah_audio_stream *s) {
  return audio_op(s, "audio stream", [&] { afterhours::PauseAudioStream(s->real); },
                  [&](auto &d) { return d.pause(s->voice); });
}
ah_result ah_audio_stream_resume(ah_audio_stream *s) {
  return audio_op(s, "audio stream", [&] { afterhours::ResumeAudioStream(s->real); },
                  [&](auto &d) { return d.resume(s->voice); });
}
ah_bool ah_audio_stream_is_playing(const ah_audio_stream *s) {
  if (check_audio(s, "audio stream") != AH_OK)
    return 0;
  return (s->kind == AH_AUDIO_NULL
              ? audio_state.null_device->is_playing(s->voice)
              : afterhours::IsAudioStreamPlaying(s->real))
             ? 1
             : 0;
}
ah_result ah_audio_stream_set_volume(ah_audio_stream *s, float v) {
  if (check_gain(v) != AH_OK)
    return last_error.code;
  return audio_op(s, "audio stream",
                  [&] { afterhours::SetAudioStreamVolume(s->real, v); },
                  [&](auto &d) { return d.set_volume(s->voice, v); });
}
ah_result ah_audio_stream_set_pitch(ah_audio_stream *s, float v) {
  return guarded([&]() -> ah_result {
    if (const ah_result r = check_audio(s, "audio stream"); r != AH_OK)
      return r;
    if (const ah_result r = check_pitch(v); r != AH_OK)
      return r;
    if (s->kind == AH_AUDIO_NULL)
      return v == 1.f ? AH_OK
                      : fail(AH_ERROR_UNSUPPORTED,
                             "the null mixer doesn't resample callbacks");
    afterhours::SetAudioStreamPitch(s->real, v);
    return AH_OK;
  });
}
ah_result ah_audio_stream_set_pan(ah_audio_stream *s, float v) {
  if (check_pan(v) != AH_OK)
    return last_error.code;
  return audio_op(s, "audio stream",
                  [&] { afterhours::SetAudioStreamPan(s->real, 1.f - v); },
                  [&](auto &d) { return d.set_pan(s->voice, v); });
}

} // extern "C"

// files.cpp rides in this unit, last, so the boundary stays one file
// to compile. Its Windows arm undefines the raylib backend for its own
// sake, which is another reason it goes after everything of ours.
#include "plugins/files.cpp"

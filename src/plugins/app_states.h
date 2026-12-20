#pragma once

#include <functional>
#include <type_traits>
#include <utility>
#include <vector>

#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../function_ref.h"
#include "../ecs.h"
#include "input_system.h"

namespace afterhours {

namespace app_states_detail {

// A state, once the enum is an int. Hooks are stored, so they stay
// std::function; what leaves is a copy of the set-and-notify body and of
// the transition loop for every game's enum pair. The id is wide enough
// for any underlying type an enum can have, and converting back through
// that type is what keeps a negative or large enumerator itself.
struct StateCore {
  long long current_value;
  std::vector<std::function<void(long long)>> enter_hooks;
  std::vector<std::function<void(long long)>> exit_hooks;

  explicit StateCore(long long initial) : current_value(initial) {}

  bool set(long long next) {
    if (next == current_value) return false;
    const long long old = current_value;
    for (auto &hook : exit_hooks) hook(old);
    current_value = next;
    for (auto &hook : enter_hooks) hook(next);
    return true;
  }
};

// A state that is not an enum or an integer keeps the template. Nothing in
// tree has one, and a string state is a legitimate thing to ask for, so
// this is an escape hatch rather than a static_assert.
template<typename E>
struct GenericState {
  E current_value;
  std::vector<std::function<void(E)>> enter_hooks;
  std::vector<std::function<void(E)>> exit_hooks;

  explicit GenericState(E initial) : current_value(initial) {}

  bool set(E next) {
    if (next == current_value) return false;
    const E old = current_value;
    for (auto &hook : exit_hooks) hook(old);
    current_value = next;
    for (auto &hook : enter_hooks) hook(next);
    return true;
  }
};

template<typename E>
long long to_id(E value) {
  if constexpr (std::is_enum_v<E>)
    return static_cast<long long>(
        static_cast<std::underlying_type_t<E>>(value));
  else
    return static_cast<long long>(value);
}

template<typename E>
E from_id(long long id) {
  if constexpr (std::is_enum_v<E>)
    return static_cast<E>(static_cast<std::underlying_type_t<E>>(id));
  else
    return static_cast<E>(id);
}

inline bool run_if_core(FunctionRef<bool(float)> pred, float dt) {
  return pred(dt);
}

struct ErasedTransition {
  long long from;
  int action;
  long long to;
};

// Transitions are read through a borrowed accessor rather than copied
// into an erased vector: the vector a caller can still mutate is the one
// that counts, and a frame should not allocate to find that out.
inline void run_transitions_core(
    StateCore &state, size_t count,
    FunctionRef<ErasedTransition(size_t)> transition_at) {
  for (size_t i = 0; i < count; i++) {
    const ErasedTransition transition = transition_at(i);
    if (state.current_value == transition.from &&
        input::is_pressed_id(transition.action)) {
      state.set(transition.to);
      return;
    }
  }
}

} // namespace app_states_detail

struct app_states : developer::Plugin {
  template<typename E, typename Action>
  struct TransitionSystem;

  template<typename E>
  struct State {
    using Hook = std::function<void(E)>;

    explicit State(E initial) : impl(make_impl(initial)) {}

    E current() const {
      if constexpr (ERASED)
        return app_states_detail::from_id<E>(impl.current_value);
      else
        return impl.current_value;
    }

    bool is(E wanted) const { return current() == wanted; }

    void on_enter(Hook hook) {
      if constexpr (ERASED)
        impl.enter_hooks.push_back(erased_hook(std::move(hook)));
      else
        impl.enter_hooks.push_back(std::move(hook));
    }

    void on_exit(Hook hook) {
      if constexpr (ERASED)
        impl.exit_hooks.push_back(erased_hook(std::move(hook)));
      else
        impl.exit_hooks.push_back(std::move(hook));
    }

    bool set(E next) {
      if constexpr (ERASED)
        return impl.set(app_states_detail::to_id(next));
      else
        return impl.set(next);
    }

   private:
    template<typename, typename>
    friend struct TransitionSystem;

    static constexpr bool ERASED =
        std::is_enum_v<E> || std::is_integral_v<E>;
    using Impl = std::conditional_t<ERASED, app_states_detail::StateCore,
                                    app_states_detail::GenericState<E>>;

    static Impl make_impl(E initial) {
      if constexpr (ERASED)
        return Impl(app_states_detail::to_id(initial));
      else
        return Impl(initial);
    }

    static std::function<void(long long)> erased_hook(Hook hook) {
      return [hook = std::move(hook)](long long id) {
        hook(app_states_detail::from_id<E>(id));
      };
    }

    app_states_detail::StateCore *core() {
      if constexpr (ERASED)
        return &impl;
      else
        return nullptr;
    }

    Impl impl;
  };

  template<typename E>
  struct InState {
    const State<E> *state;
    E wanted;

    bool operator()() const { return state->is(wanted); }
  };

  template<typename E>
  static InState<E> in_state(const State<E> &state, E wanted) {
    return InState<E>{&state, wanted};
  }

  template<typename Pred>
  static bool run_if(Pred &&pred, float dt = 0.f) {
    if constexpr (std::is_invocable_v<Pred, float>) {
      return app_states_detail::run_if_core(pred, dt);
    } else {
      return app_states_detail::run_if_core(
          [&](float) { return static_cast<bool>(pred()); }, dt);
    }
  }

  template<typename E>
  struct HasState : BaseComponent {
    State<E> state;

    HasState() : state(E{}) {}

    explicit HasState(E initial) : state(initial) {}
  };

  template<typename E, typename Action>
  struct Transition {
    E from;
    Action action;
    E to;
  };

  template<typename E, typename Action>
  struct TransitionSystem : System<> {
    std::vector<Transition<E, Action>> transitions;

    explicit TransitionSystem(std::vector<Transition<E, Action>> mapping)
        : transitions(std::move(mapping)) {}

    void once(const float) override {
      auto *has_state = EntityHelper::get_singleton_cmp<HasState<E>>();
      if (!has_state) return;
      if constexpr (std::is_enum_v<E> || std::is_integral_v<E>) {
        // An int action works here too, which is what AppStatesPlugin
        // defaults to and what is_pressed<Action> used to refuse.
        app_states_detail::run_transitions_core(
            *has_state->state.core(), transitions.size(), [&](size_t i) {
              const auto &transition = transitions[i];
              return app_states_detail::ErasedTransition{
                  app_states_detail::to_id(transition.from),
                  static_cast<int>(app_states_detail::to_id(transition.action)),
                  app_states_detail::to_id(transition.to)};
            });
      } else {
        for (auto &transition : transitions) {
          if (has_state->state.is(transition.from) &&
              input::is_pressed_id(
                  static_cast<int>(app_states_detail::to_id(transition.action)))) {
            has_state->state.set(transition.to);
            return;
          }
        }
      }
    }
  };

  static void add_singleton_components(Entity &) {}

  static void enforce_singletons(SystemManager &) {}

  static void register_update_systems(SystemManager &) {}

  template<typename E>
  static void add_singleton_components(Entity &entity, E initial) {
    entity.addComponent<HasState<E>>(initial);
    EntityHelper::registerSingleton<HasState<E>>(entity);
  }

  template<typename E>
  static void enforce_singletons(SystemManager &sm) {
    sm.register_update_system(
        std::make_unique<developer::EnforceSingleton<HasState<E>>>());
  }

  template<typename E, typename Action>
  static void register_update_systems(
      SystemManager &sm, std::vector<Transition<E, Action>> mapping) {
    sm.register_update_system(
        std::make_unique<TransitionSystem<E, Action>>(std::move(mapping)));
  }
};

static_assert(developer::PluginCore<app_states>,
              "app_states must implement the core plugin interface");

template <typename E, typename Action = int> struct AppStatesPlugin {
  E initial{};
  std::vector<app_states::Transition<E, Action>> transitions{};
  typename app_states::State<E>::Hook on_enter{};
  typename app_states::State<E>::Hook on_exit{};

  void install(PluginContext &ctx) const {
    const bool existed =
        ctx.collection.has_singleton<app_states::HasState<E>>();
    auto &has_state =
        ctx.ensure_singleton<app_states::HasState<E>>(initial);
    if (!existed) {
      if (on_enter) has_state.state.on_enter(on_enter);
      if (on_exit) has_state.state.on_exit(on_exit);
    }
    if (!transitions.empty()) {
      ctx.add_system(Stage::Update,
                     std::make_unique<app_states::TransitionSystem<E, Action>>(
                         transitions));
    }
  }
};

} // namespace afterhours

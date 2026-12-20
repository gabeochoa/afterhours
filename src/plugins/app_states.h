#pragma once

#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "../core/base_component.h"
#include "../core/system.h"
#include "../developer.h"
#include "../ecs.h"
#include "input_system.h"

namespace afterhours {

struct app_states : developer::Plugin {
  template<typename E>
  struct State {
    using Hook = std::function<void(E)>;

    explicit State(E initial) : current_value(initial) {}

    E current() const { return current_value; }

    bool is(E wanted) const { return current_value == wanted; }

    void on_enter(Hook hook) { enter_hooks.push_back(std::move(hook)); }

    void on_exit(Hook hook) { exit_hooks.push_back(std::move(hook)); }

    bool set(E next, std::string_view reason = {}) {
      return transition_to(next, reason);
    }

    // One return stack replaces per-screen return fields.
    bool push(E next, std::string_view reason = {}) {
      if (next == current_value) return false;
      return_stack.push_back(current_value);
      return transition_to(next, reason);
    }

    // Popping the root is a normal back press, so it just reports false.
    bool pop(std::string_view reason = {}) {
      if (return_stack.empty()) return false;
      const E next = return_stack.back();
      return_stack.pop_back();
      if (next == current_value) return true;
      return transition_to(next, reason);
    }

    bool replace(E next, std::string_view reason = {}) {
      return transition_to(next, reason);
    }

    bool reset(E next, std::string_view reason = {}) {
      return_stack.clear();
      pending.clear();
      return transition_to(next, reason);
    }

    [[nodiscard]] std::size_t stack_depth() const {
      return return_stack.size();
    }
    [[nodiscard]] const std::vector<E> &stack() const { return return_stack; }
    [[nodiscard]] std::optional<E> previous() const { return previous_value; }
    [[nodiscard]] const std::string &last_reason() const { return reason_value; }
    [[nodiscard]] int transition_count() const { return transitions_done; }

    // Deferred transitions: queued during update, applied in order at the
    // next frame boundary (apply_pending, or the plugin's PreUpdate system).
    void queue_set(E next, std::string_view reason = {}) {
      pending.push_back({PendingKind::Set, next, std::string(reason)});
    }
    void queue_push(E next, std::string_view reason = {}) {
      pending.push_back({PendingKind::Push, next, std::string(reason)});
    }
    void queue_replace(E next, std::string_view reason = {}) {
      pending.push_back({PendingKind::Replace, next, std::string(reason)});
    }
    void queue_pop(std::string_view reason = {}) {
      pending.push_back({PendingKind::Pop, std::nullopt, std::string(reason)});
    }
    [[nodiscard]] std::size_t pending_count() const { return pending.size(); }

    int apply_pending() {
      // Swap first: a hook that queues waits for the next boundary.
      std::vector<Pending> ready;
      ready.swap(pending);
      int applied = 0;
      for (const auto &item : ready) {
        bool ok = false;
        switch (item.kind) {
          case PendingKind::Set: ok = set(*item.target, item.reason); break;
          case PendingKind::Push: ok = push(*item.target, item.reason); break;
          case PendingKind::Replace:
            ok = replace(*item.target, item.reason);
            break;
          case PendingKind::Pop: ok = pop(item.reason); break;
        }
        if (ok) ++applied;
      }
      return applied;
    }

   private:
    enum class PendingKind { Set, Push, Replace, Pop };
    struct Pending {
      PendingKind kind;
      std::optional<E> target;
      std::string reason;
    };

    bool transition_to(E next, std::string_view reason) {
      if (next == current_value) return false;
      const E old = current_value;
      for (auto &hook : exit_hooks) hook(old);
      previous_value = old;
      current_value = next;
      reason_value = reason;
      ++transitions_done;
      for (auto &hook : enter_hooks) hook(next);
      return true;
    }

    E current_value;
    std::optional<E> previous_value;
    std::string reason_value;
    int transitions_done = 0;
    std::vector<E> return_stack;
    std::vector<Pending> pending;
    std::vector<Hook> enter_hooks;
    std::vector<Hook> exit_hooks;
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
      return static_cast<bool>(pred(dt));
    } else {
      return static_cast<bool>(pred());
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
      for (auto &transition : transitions) {
        if (has_state->state.is(transition.from) &&
            input::is_pressed<Action>(transition.action)) {
          has_state->state.set(transition.to, "input_transition");
          return;
        }
      }
    }
  };

  template<typename E>
  struct ApplyPendingSystem : System<> {
    void once(const float) override {
      if (auto *has_state = EntityHelper::get_singleton_cmp<HasState<E>>())
        has_state->state.apply_pending();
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
    sm.register_system(Stage::PreUpdate,
                       std::make_unique<ApplyPendingSystem<E>>());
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
    ctx.add_system(Stage::PreUpdate,
                   std::make_unique<app_states::ApplyPendingSystem<E>>());
    if constexpr (std::is_enum_v<Action>) {
      if (!transitions.empty()) {
      ctx.add_system(Stage::Update,
                     std::make_unique<app_states::TransitionSystem<E, Action>>(
                         transitions));
      }
    }
  }
};

} // namespace afterhours

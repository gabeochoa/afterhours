#pragma once

#include <bitset>
#include <cstdint>
#include <cstdlib>
#include <variant>

#include "../../ecs.h"
#include "component_init.h"
#include "components.h"
#include "context.h"

namespace afterhours {

namespace ui {

namespace imm {

// Handle, not a reference: storable, and live()/resolve() answer honestly.
struct ElementResult {
  ElementResult() = default;

  // no explicit on purpose
  ElementResult(bool val, Entity &ref) : result(val), identity(identify(ref)) {}
  ElementResult(bool val, Entity &ref, float data_)
      : result(val), identity(identify(ref)), data(data_) {}
  ElementResult(bool val, Entity &ref, int data_)
      : result(val), identity(identify(ref)), data(data_) {}
  ElementResult(bool val, Entity &ref, size_t data_)
      : result(val), identity(identify(ref)), data((int)data_) {}
  ElementResult(bool val, Entity &ref, bool data_)
      : result(val), identity(identify(ref)), data((bool)data_) {}

  template <size_t Size>
  ElementResult(bool val, Entity &ref, std::bitset<Size> data_)
      : result(val), identity(identify(ref)), data(data_.to_ulong()) {}

  ElementResult(Entity &ent) : result(true), identity(identify(ent)) {}

  operator bool() const { return result; }

  [[nodiscard]] EntityID id() const { return identity.id; }
  [[nodiscard]] EntityHandle handle() const { return identity.handle; }

  [[nodiscard]] OptEntity resolve() const {
    if (!identity.collection || identity.handle.is_invalid())
      return {};
    if (identity.collection->session_generation() != identity.session)
      return {};
    OptEntity found = identity.collection->resolve(identity.handle);
    if (!found.valid() || found.asE().id != identity.id)
      return {};
    return found;
  }

  [[nodiscard]] bool live() const {
    OptEntity found = resolve();
    return found.valid() && !found.asE().cleanup;
  }

  Entity &ent() const {
    OptEntity found = resolve();
    if (!found.valid()) {
      log_error("ElementResult::ent() on a result with no live element "
                "(id {}). It was default-constructed, or the widget has been "
                "retired since you stored it; ask live() or resolve() for a "
                "result you keep across frames.",
                identity.id);
      std::abort();
    }
    return found.asE();
  }
  UIComponent &cmp() const { return ent().get<UIComponent>(); }

  /// Apply a decorator to this element. The decorator is any callable
  /// that takes an Entity& and adds visual decorations as children.
  ///
  /// Plugins can define factory functions that return lambdas:
  /// ```cpp
  /// auto with_brackets(auto& ctx, Color c) {
  ///     return [&ctx, c](Entity& e) { /* add bracket divs */ };
  /// }
  /// ```
  ///
  /// Usage:
  /// ```cpp
  /// button(ctx, mk(parent, 1), config)
  ///     .decorate(with_brackets(ctx, teal))
  ///     .decorate(with_grid_bg(ctx, 32.0f, gray));
  /// ```
  template <typename Fn> ElementResult &decorate(Fn &&fn) {
    std::forward<Fn>(fn)(ent());
    return *this;
  }

  /// Overlay visual config onto this element. Applies only what the config
  /// explicitly set; layout enums and plain bools are not restylable because
  /// they have no "unset" value. Mainly for elements you did not create, like
  /// the regions vsplit/hsplit build for you:
  ///
  /// ```cpp
  /// auto [title, body] = vsplit(ctx, mk(e), {pixels(36), expand(1.f)});
  /// title.restyle(ctx, ComponentConfig{}.with_custom_background(navy));
  /// ```
  ///
  /// Call from the build pass only — never from state cached across frames.
  ElementResult &restyle(HasUIContext auto &ctx,
                         const ComponentConfig &config) {
    detail::apply_restyle(ctx, ent(), config);
    return *this;
  }

  template <typename T> T as() const { return std::get<T>(data); }

private:
  struct Identity {
    EntityCollection *collection = nullptr;
    EntityHandle handle = EntityHandle::invalid();
    EntityID id = -1;
    std::uint64_t session = 0;
  };

  static Identity identify(Entity &ref) {
    EntityCollection *owner = ref.ah_owner_collection;
    if (!owner) {
      log_warn("ElementResult for entity {} which no collection owns, so it "
               "cannot be resolved later. Create it through a collection "
               "if you mean to keep the result.",
               ref.id);
      return {.id = ref.id};
    }
    return {owner, owner->handle_for(ref), ref.id,
            owner->session_generation()};
  }

  bool result = false;
  Identity identity;
  std::variant<float, int, bool, unsigned long> data = 0.f;
};

} // namespace imm

} // namespace ui

} // namespace afterhours

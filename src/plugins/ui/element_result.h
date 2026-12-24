#pragma once

#include <bitset>
#include <variant>

#include "../../ecs.h"
#include "component_init.h"
#include "components.h"
#include "context.h"

namespace afterhours {

namespace ui {

namespace imm {

struct ElementResult {
  // no explicit on purpose
  ElementResult(bool val, Entity &ref) : result(val), element(ref) {}
  ElementResult(bool val, Entity &ref, float data_)
      : result(val), element(ref), data(data_) {}
  ElementResult(bool val, Entity &ref, int data_)
      : result(val), element(ref), data(data_) {}
  ElementResult(bool val, Entity &ref, size_t data_)
      : result(val), element(ref), data((int)data_) {}
  ElementResult(bool val, Entity &ref, bool data_)
      : result(val), element(ref), data((bool)data_) {}

  template <size_t Size>
  ElementResult(bool val, Entity &ref, std::bitset<Size> data_)
      : result(val), element(ref), data(data_.to_ulong()) {}

  ElementResult(Entity &ent) : result(true), element(ent) {}

  operator bool() const { return result; }
  EntityID id() const { return element.id; }
  Entity &ent() const { return element; }
  UIComponent &cmp() const { return element.get<UIComponent>(); }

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
    std::forward<Fn>(fn)(element);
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
    detail::apply_restyle(ctx, element, config);
    return *this;
  }

  // Pointer questions a plain div or container can answer without borrowing
  // a click listener (which would also make it a Tab stop) or hand-testing
  // the mouse against its rect (which knows nothing of render layers, modal
  // gates, or clips). Asking opts the element in for this frame's hit
  // resolution; ResolveHitTarget then answers from the very walk that picks
  // click targets, so these can never disagree with where a click lands.
  // Like button()'s result, the answer is last frame's resolution, read
  // while the screen rebuilds:
  //
  //   auto card = div(ctx, mk(parent, i), config);
  //   if (card.clicked()) select(i);
  //   held[i] = card.pressed_inside();  // style from it on the next build
  //
  // clicked() and pressed_inside() consume, in the sense a button does: the
  // element becomes a hit candidate, so a card on top takes the press a
  // button under it would have had, and a button inside the card still wins
  // its own area. A disabled card blocks what is under it and answers no,
  // matching a disabled button. Neither question makes the element
  // focusable -- use button() when the keyboard has to reach it.
  [[nodiscard]] bool clicked() const {
    auto &q = element.addComponentIfMissing<HasPointerQuery>();
    q.consuming_requested = true;
    return q.clicked;
  }
  // The press began on this element and the pointer is still inside its
  // clipped rect with the button down. Dragging off answers no; dragging
  // back on answers yes again, because the press still belongs to it.
  [[nodiscard]] bool pressed_inside() const {
    auto &q = element.addComponentIfMissing<HasPointerQuery>();
    q.consuming_requested = true;
    return q.pressed_inside;
  }
  // The inspector's spelling: is this the topmost element under the pointer
  // once render layer, paint order, clips, hidden/inert subtrees, and modal
  // input gates are all honoured? Asking does not make the element a hit
  // candidate, so an inspector can ask about every div on screen without
  // eating a single click. A disabled element can still be the answer,
  // because an inspector wants the element it can see; clicked() is the
  // question that says no for disabled.
  [[nodiscard]] bool pointer_inside_non_consuming() const {
    auto &q = element.addComponentIfMissing<HasPointerQuery>();
    q.inspector_requested = true;
    return q.pointer_inside_non_consuming;
  }

  template <typename T> T as() const { return std::get<T>(data); }

private:
  bool result = false;
  Entity &element;
  std::variant<float, int, bool, unsigned long> data = 0.f;
};

} // namespace imm

} // namespace ui

} // namespace afterhours

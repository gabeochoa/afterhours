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

/// What a widget call hands back: whether it did anything, whatever data it
/// carries, and which element it was.
///
/// The element is a generation-checked handle in the collection that owns
/// it, not a reference. A reference made this type neither default
/// constructible nor assignable, so six chips in a loop had to be unrolled
/// into six variables, and a result kept past its widget's retirement
/// dangled without saying so. Now it lives in a vector, an array or a map
/// entry, and `live()` answers honestly after the entity goes away:
///
/// ```cpp
/// std::array<ElementResult, 6> chips;
/// for (size_t i = 0; i < chips.size(); i++)
///   chips[i] = button(ctx, mk(row.ent(), i), chip_config(names[i]));
/// ```
///
/// `ent()` is still the ordinary door and every existing call site keeps
/// working. Ask `live()` or `resolve()` first only for a result you stored
/// somewhere a frame boundary, a screen change or a retirement sweep could
/// have crossed.
struct ElementResult {
  // No element yet. What an array slot or a map entry starts as, and what a
  // widget that built nothing could return if one ever needs to.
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

  // A text field's two facts, kept apart. The bool stays what it has always
  // been for these widgets -- the text changed during this call -- because
  // folding submit into it would make every existing `if (text_input(...))`
  // start firing on Enter as well.
  static ElementResult for_text_field(Entity &ref, bool changed,
                                      bool submitted) {
    ElementResult out{changed, ref};
    out.text_changed = changed;
    out.text_submitted = submitted;
    return out;
  }

  operator bool() const { return result; }

  /// The id the element had. Historical once `live()` goes false, since ids
  /// are reused, so it names the widget this result came from rather than
  /// whatever holds the id now.
  [[nodiscard]] EntityID id() const { return identity.id; }
  [[nodiscard]] EntityHandle handle() const { return identity.handle; }

  /// The element if the collection still holds it, and nothing if it
  /// doesn't. Empty for a default-constructed result, for one whose entity
  /// was swept, and for one from before a session reset -- including the case
  /// where a fresh entity has since taken both its id and its slot, which the
  /// generation is what catches.
  ///
  /// An entity marked for cleanup still resolves until the sweep runs. A
  /// toast fading out is read on exactly that frame, and it is a real entity
  /// until something removes it; `live()` is the stricter question.
  [[nodiscard]] OptEntity resolve() const {
    if (!identity.collection || identity.handle.is_invalid())
      return {};
    if (identity.collection->session_generation() != identity.session)
      return {};
    OptEntity found = identity.collection->resolve(identity.handle);
    // The id is a second opinion rather than the lookup. A bulk rebuild of
    // the slot table doesn't preserve handle values, so a slot can come back
    // holding somebody else at the same generation.
    if (!found.valid() || found.asE().id != identity.id)
      return {};
    return found;
  }

  /// Whether the widget is still part of the screen: it resolves, and
  /// nothing has marked it for cleanup.
  [[nodiscard]] bool live() const {
    OptEntity found = resolve();
    return found.valid() && !found.asE().cleanup;
  }

  /// The element, for the ordinary case where you just built it.
  ///
  /// A stale result aborts here instead of handing back a recycled shell or
  /// a reference into freed memory. That is loud on purpose: the reference
  /// this replaced failed silently, and a screen that read a retired chip's
  /// rect got a plausible number belonging to something else.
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

  // Text fields only, and only while the field is live. A default or
  // retired result answers no, like the pointer queries; a stored live
  // one still reports the call that built it.
  [[nodiscard]] bool changed() const { return live() && text_changed; }
  [[nodiscard]] bool submitted() const { return live() && text_submitted; }

  /// This element is being held, as of the last input pass -- the polled
  /// half of ComponentConfig::with_draggable(). A stale or default result
  /// answers no rather than aborting or reading a recycled shell.
  [[nodiscard]] bool drag_down() const {
    OptEntity found = resolve();
    return found.valid() && found.asE().has<HasDragListener>() &&
           found.asE().get<HasDragListener>().down;
  }

  /// The same press, once it has travelled past the drag threshold.
  [[nodiscard]] bool dragging() const {
    const OptEntity found = resolve();
    return found.valid() && found.asE().has<HasDragListener>() &&
           found.asE().get<HasDragListener>().dragging;
  }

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
    HasPointerQuery *q = pointer_query();
    if (!q)
      return false;
    q->consuming_requested = true;
    return q->clicked;
  }
  // The press began on this element and the pointer is still inside its
  // clipped rect with the button down. Dragging off answers no; dragging
  // back on answers yes again, because the press still belongs to it.
  [[nodiscard]] bool pressed_inside() const {
    HasPointerQuery *q = pointer_query();
    if (!q)
      return false;
    q->consuming_requested = true;
    return q->pressed_inside;
  }
  // The inspector's spelling: is this the topmost element under the pointer
  // once render layer, paint order, clips, hidden/inert subtrees, and modal
  // input gates are all honoured? Asking does not make the element a hit
  // candidate, so an inspector can ask about every div on screen without
  // eating a single click. A disabled element can still be the answer,
  // because an inspector wants the element it can see; clicked() is the
  // question that says no for disabled.
  [[nodiscard]] bool pointer_inside_non_consuming() const {
    HasPointerQuery *q = pointer_query();
    if (!q)
      return false;
    q->inspector_requested = true;
    return q->pointer_inside_non_consuming;
  }

  template <typename T> T as() const { return std::get<T>(data); }

private:
  // The query component, or nothing for a default or stale result. Asking
  // a retired card whether it was clicked answers no; it must not abort
  // like ent(), and it must not opt whatever recycled the shell into this
  // frame's hit walk.
  [[nodiscard]] HasPointerQuery *pointer_query() const {
    OptEntity found = resolve();
    return found.valid()
               ? &found.asE().addComponentIfMissing<HasPointerQuery>()
               : nullptr;
  }

  struct Identity {
    // The collection that owns the entity, because a handle on its own
    // doesn't say. Slot 3 generation 1 exists in the UI collection and in
    // the default one, and toasts live in the second while everything mk()
    // builds lives in the first, so resolving by trying one and then the
    // other can hand back a different widget that happens to be live.
    // Collections are process singletons here, or an app-owned one that has
    // to outlive its entities anyway.
    EntityCollection *collection = nullptr;
    EntityHandle handle = EntityHandle::invalid();
    EntityID id = -1;
    // A session reset clears the slot table outright, so slot and generation
    // both come back looking new. This is what tells the two sessions apart.
    std::uint64_t session = 0;
  };

  static Identity identify(Entity &ref) {
    EntityCollection *owner = ref.ah_owner_collection;
    if (!owner) {
      // Nothing owns it, so nothing can promise it will still be there. Say
      // that now rather than keeping a pointer that may outlive the entity;
      // every widget mk() or a plugin builds is in a collection.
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
  bool text_changed = false;
  bool text_submitted = false;
  Identity identity;
  std::variant<float, int, bool, unsigned long> data = 0.f;
};

} // namespace imm

} // namespace ui

} // namespace afterhours

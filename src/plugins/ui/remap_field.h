#pragma once

// One remap row: label, what it is bound to, and the capture itself.
//
//   imm::remap_field(ctx, mk(body, i), "Jump", Action::Jump, mapping, capture,
//                    [](int a) { return action_name(a); });
//
// Clicking listens; the button then says so, a conflict names the action
// that owns the key and offers the steal as the next click, and Escape
// cancels. Returns true on the frame a binding was accepted, which is the
// frame to save on.

#include <functional>
#include <string>

#include "../input_remap.h"
#include "imm_components.h"

namespace afterhours::ui::imm {

inline bool remap_field(HasUIContext auto &ctx, EntityParent ep_pair,
                        const std::string &label, int action,
                        key_remap::Mapping &mapping, key_remap::Capture &capture,
                        const std::function<std::string(int)> &name_of = {},
                        key_remap::Policy policy = key_remap::Policy::Refuse) {
  const bool mine = capture.action() == action;
  bool accepted = false;
  if (mine && capture.listening())
    accepted = capture.poll(mapping, policy) == key_remap::State::Accepted;

  std::string value = key_remap::binding_labels(mapping, action);
  if (mine && capture.listening())
    value = "Press a key...";
  else if (mine && capture.state() == key_remap::State::Conflict) {
    value = "Used by ";
    bool first = true;
    for (int other : capture.conflicts()) {
      if (!first)
        value += ", ";
      first = false;
      value += name_of ? name_of(other) : std::to_string(other);
    }
    value += " - click to take it";
  }

  auto [entity, parent] = deref(ep_pair);
  auto line = hstack(ctx, ep_pair,
                     ComponentConfig{}
                         .with_size(ComponentSize{percent(1.f), pixels(48)})
                         .with_gap(pixels(12))
                         .with_debug_name("remap_field"));
  imm::label(ctx, mk(line.ent(), 0), label,
        ComponentConfig{}
            .with_size(ComponentSize{expand(1.f), percent(1.f)})
            .with_font_size(22.f)
            .with_debug_name("remap_field_label"));
  const bool clicked = button(
      ctx, mk(line.ent(), 1),
      ComponentConfig{}
          .with_size(ComponentSize{pixels(320), pixels(42)})
          .with_label(value)
          .with_debug_name("remap_field_button"));
  if (clicked) {
    if (mine && capture.state() == key_remap::State::Conflict)
      accepted = capture.confirm_steal(mapping) == key_remap::State::Accepted;
    else if (!mine || !capture.listening())
      capture.begin(action);
  }
  (void)entity;
  (void)parent;
  return accepted;
}

} // namespace afterhours::ui::imm

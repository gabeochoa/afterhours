#pragma once

#include <array>
#include <optional>
#include <unordered_map>
#include <vector>

#if __has_include(<magic_enum/magic_enum.hpp>)
#include <magic_enum/magic_enum.hpp>
#else
#include "../../vendor/magic_enum/magic_enum.hpp"
#endif

#include "../core/base_component.h"
#include "animation.h"
#include "ui/context.h"
#include "ui/component_config.h"
#include "ui/components.h"
#include "ui/overlay.h"

namespace afterhours {
namespace ui_motion {

struct MotionProp {
  bool set = false;
  bool has_from = false;
  float from = 0.f;
  float to = 0.f;
  MotionProp() = default;
  MotionProp(float value) : set(true), to(value) {}
  MotionProp(float start, float end)
      : set(true), has_from(true), from(start), to(end) {}
  // Translate in design units: .translate_y = {h720(24), h720(0)} resolves
  // against the screen in the hook, instead of raw pixels that are wrong
  // at every resolution but the one they were tuned on.
  std::optional<ui::Size> from_size;
  std::optional<ui::Size> to_size;
  MotionProp(ui::Size value) : set(true), to_size(value) {}
  MotionProp(ui::Size start, ui::Size end)
      : set(true), has_from(true), from_size(start), to_size(end) {}
};

struct MotionColor {
  bool set = false;
  bool has_from = false;
  ColorType from{};
  ColorType to{};
  MotionColor() = default;
  MotionColor(ColorType value) : set(true), to(value) {}
  MotionColor(ColorType start, ColorType end)
      : set(true), has_from(true), from(start), to(end) {}
};

// A clip inset as five tracks, CSS order. Animating one side is a wipe;
// animating the feather with it is the soft version.
struct MotionClip {
  MotionProp top;
  MotionProp right;
  MotionProp bottom;
  MotionProp left;
  MotionProp feather;
};

struct MotionProps {
  MotionProp scale;
  MotionProp scale_x;
  MotionProp scale_y;
  MotionProp translate_x;
  MotionProp translate_y;
  MotionProp rotation;
  MotionProp opacity;
  MotionProp corner_radius;
  MotionProp blur;
  MotionProp skew_x;
  MotionProp skew_y;
  MotionProp rotate_x;
  MotionProp rotate_y;
  MotionProp perspective;
  MotionClip clip_inset;
  MotionColor background;
  MotionColor text;
  MotionColor border;
};

enum struct MotionProperty : size_t {
  Scale,
  ScaleX,
  ScaleY,
  TranslateX,
  TranslateY,
  Rotation,
  Opacity,
  CornerRadius,
  Blur,
  SkewX,
  SkewY,
  RotateX,
  RotateY,
  Perspective,
  ClipTop,
  ClipRight,
  ClipBottom,
  ClipLeft,
  ClipFeather
};
constexpr size_t kMotionProperties = magic_enum::enum_count<MotionProperty>();

enum struct MotionTrigger { Appear, State, Focus, Hover, Press, Change, Initial, Loop };

struct MotionRule {
  MotionTrigger trigger = MotionTrigger::Hover;
  MotionProps props;
  motion::Mode mode = motion::Spring::smooth();
  float delay = 0.f;
  bool state = false;
  size_t stamp = 0;
  // Runs under instant and reduced motion: a spinner, a hold timer, the
  // thing whose motion is the information.
  bool essential = false;
  // How it goes back, when that is not how it came (press fast, release
  // with a settle). Unset = mode.
  std::optional<motion::Mode> release{};
  // State rules: the off direction. Unset = mode.
  std::optional<motion::Mode> exit_mode{};
  // One property, its own mode: pop_in springs the scale and eases the
  // opacity instead of one mode for both.
  std::array<std::optional<motion::Mode>, kMotionProperties> property_modes{};
  std::optional<motion::Mode> background_mode{};
  // Appear rules: a new key is a new appearance (a recycled row, a reused
  // dialog) even though the entity never went away.
  size_t appear_key = 0;
  bool has_appear_key = false;

  MotionRule &with_mode(MotionProperty p, motion::Mode m) {
    property_modes[static_cast<size_t>(p)] = std::move(m);
    return *this;
  }
  MotionRule &with_release(motion::Mode m) {
    release = std::move(m);
    return *this;
  }
  MotionRule &as_essential(bool on = true) {
    essential = on;
    return *this;
  }
};

// Opacity and colour do not overshoot, and a spring knows when a pixel
// property is done in pixels rather than in thousandths of its travel.
inline motion::Mode sanitise_mode(motion::Mode mode, size_t i) {
  if (auto *sp = std::get_if<motion::Spring>(&mode)) {
    const auto prop = static_cast<MotionProperty>(i);
    if (prop == MotionProperty::Opacity)
      sp->bounce = std::min(sp->bounce, 0.f);
    if (sp->rest_delta == 0.f) {
      switch (prop) {
      case MotionProperty::Scale:
    case MotionProperty::ScaleX:
    case MotionProperty::ScaleY: sp->rest_delta = 0.001f; break;
      case MotionProperty::Opacity: sp->rest_delta = 0.005f; break;
      case MotionProperty::Rotation:
    case MotionProperty::SkewX:
    case MotionProperty::SkewY:
    case MotionProperty::RotateX:
    case MotionProperty::RotateY: sp->rest_delta = 0.05f; break;
      case MotionProperty::Blur: sp->rest_delta = 0.1f; break;
      default: sp->rest_delta = 0.5f; break; // translate / radius, px
      }
    }
  }
  return mode;
}
inline motion::Mode sanitise_colour_mode(motion::Mode mode) {
  if (auto *sp = std::get_if<motion::Spring>(&mode); sp && sp->bounce > 0.f) {
    warn_once(1, "ui_motion: a colour track was given a bouncy spring "
                 "(bounce {}); colours do not overshoot, clamped to 0",
              sp->bounce);
    sp->bounce = 0.f;
  }
  return mode;
}

inline const MotionProp &motion_prop(const MotionProps &p, size_t i) {
  switch (static_cast<MotionProperty>(i)) {
  case MotionProperty::Scale:
    return p.scale;
  case MotionProperty::ScaleX:
    return p.scale_x;
  case MotionProperty::ScaleY:
    return p.scale_y;
  case MotionProperty::TranslateX:
    return p.translate_x;
  case MotionProperty::TranslateY:
    return p.translate_y;
  case MotionProperty::Rotation:
    return p.rotation;
  case MotionProperty::CornerRadius:
    return p.corner_radius;
  case MotionProperty::Blur:
    return p.blur;
  case MotionProperty::SkewX:
    return p.skew_x;
  case MotionProperty::SkewY:
    return p.skew_y;
  case MotionProperty::RotateX:
    return p.rotate_x;
  case MotionProperty::RotateY:
    return p.rotate_y;
  case MotionProperty::Perspective:
    return p.perspective;
  case MotionProperty::ClipTop:
    return p.clip_inset.top;
  case MotionProperty::ClipRight:
    return p.clip_inset.right;
  case MotionProperty::ClipBottom:
    return p.clip_inset.bottom;
  case MotionProperty::ClipLeft:
    return p.clip_inset.left;
  case MotionProperty::ClipFeather:
    return p.clip_inset.feather;
  case MotionProperty::Opacity:
    break;
  }
  return p.opacity;
}

inline const MotionColor &motion_colour(const MotionProps &p, size_t i) {
  return i == 0 ? p.background : i == 1 ? p.text : p.border;
}
inline float motion_default_rest(size_t i) {
  const auto p = static_cast<MotionProperty>(i);
  return (p == MotionProperty::Scale || p == MotionProperty::ScaleX ||
          p == MotionProperty::ScaleY || p == MotionProperty::Opacity)
             ? 1.f
             : 0.f;
}

struct HasMotionState : BaseComponent {
  bool appeared = false;
  bool had_state = false;
  bool last_state = false;
  std::optional<size_t> appear_key;
  std::vector<std::optional<size_t>> stamps;
  std::array<float, kMotionProperties> rest{};
  std::array<motion::Mode, kMotionProperties> release_mode{};
  std::array<motion::Mode, 3> colour_release{motion::Spring::smooth(),
                                              motion::Spring::smooth(),
                                              motion::Spring::smooth()};
  std::array<std::optional<ColorType>, 3> colour_rest{};
  HasMotionState() {
    for (size_t i = 0; i < kMotionProperties; ++i) {
      rest[i] = motion_default_rest(i);
      release_mode[i] = motion::Spring::smooth();
    }
  }
};

struct MotionInputs {
  bool hot = false;
  bool active = false;
  bool focus = false;
  bool visual_focus = false;
};

struct MotionTarget {
  bool set = false;
  float value = 0.f;
  std::optional<float> reset_to;
  std::optional<float> pulse_rest;
  motion::Mode mode = motion::Spring::smooth();
  float delay = 0.f;
  bool essential = false;
  std::optional<float> initial;
};

struct MotionColorTarget {
  bool mentioned = false;
  bool set = false;
  ColorType value{};
  std::optional<ColorType> rest;
  std::optional<ColorType> reset_to;
  std::optional<ColorType> pulse_rest;
  motion::Mode mode = motion::Spring::smooth();
  float delay = 0.f;
  bool essential = false;
  std::optional<ColorType> initial;
};

struct MotionTargets {
  std::array<MotionTarget, kMotionProperties> props{};
  MotionColorTarget background;
  MotionColorTarget text;
  MotionColorTarget border;
  std::array<MotionColorTarget *, 3> colours() {
    return {&background, &text, &border};
  }
  std::array<const MotionColorTarget *, 3> colours() const {
    return {&background, &text, &border};
  }
  MotionTarget &operator[](size_t i) { return props[i]; }
  const MotionTarget &operator[](size_t i) const { return props[i]; }
};

inline MotionTargets resolve_motion(const std::vector<MotionRule> &rules,
                                    const MotionInputs &in,
                                    HasMotionState &st) {
  MotionTargets out{};
  std::array<bool, kMotionProperties> mentioned{};
  bool first_frame = !st.appeared;
  for (const MotionRule &r : rules)
    if (r.trigger == MotionTrigger::Appear && r.has_appear_key) {
      if (st.appear_key != r.appear_key)
        first_frame = true;
      st.appear_key = r.appear_key;
    }
  st.appeared = true;

  auto assign = [&](const MotionRule &r, auto value_of, bool with_delay,
                    bool with_reset,
                    std::optional<motion::Mode> base = std::nullopt) {
    const motion::Mode rule_mode = base.value_or(r.mode);
    for (size_t i = 0; i < kMotionProperties; ++i) {
      const MotionProp &p = motion_prop(r.props, i);
      if (!p.set)
        continue;
      MotionTarget &t = out[i];
      t.set = true;
      t.value = value_of(p, i);
      t.mode = sanitise_mode(r.property_modes[i].value_or(rule_mode), i);
      t.delay = with_delay ? r.delay : 0.f;
      t.essential = r.essential;
      if (with_reset && p.has_from)
        t.reset_to = p.from;
      st.release_mode[i] =
          sanitise_mode(r.release.value_or(r.property_modes[i].value_or(r.mode)), i);
    }
    for (size_t ci = 0; ci < 3; ++ci) {
      const MotionColor &c = motion_colour(r.props, ci);
      if (!c.set)
        continue;
      MotionColorTarget &t = *out.colours()[ci];
      t.set = true;
      t.value = c.to;
      t.mode = sanitise_colour_mode(
          ci == 0 ? r.background_mode.value_or(rule_mode) : rule_mode);
      t.delay = with_delay ? r.delay : 0.f;
      t.essential = r.essential;
      if (with_reset && c.has_from)
        t.reset_to = c.from;
      st.colour_release[ci] = sanitise_colour_mode(r.release.value_or(
          ci == 0 ? r.background_mode.value_or(r.mode) : r.mode));
    }
  };

  for (const MotionRule &r : rules) {
    if (r.trigger == MotionTrigger::Initial)
      continue;
    for (size_t i = 0; i < kMotionProperties; ++i)
      mentioned[i] = mentioned[i] || motion_prop(r.props, i).set;
    for (size_t ci = 0; ci < 3; ++ci)
      out.colours()[ci]->mentioned =
          out.colours()[ci]->mentioned || motion_colour(r.props, ci).set;
  }

  for (const MotionRule &r : rules) {
    if (r.trigger != MotionTrigger::Initial || !first_frame)
      continue;
    for (size_t i = 0; i < kMotionProperties; ++i)
      if (motion_prop(r.props, i).set)
        out[i].initial = motion_prop(r.props, i).to;
    for (size_t ci = 0; ci < 3; ++ci)
      if (motion_colour(r.props, ci).set) {
        out.colours()[ci]->initial = motion_colour(r.props, ci).to;
        out.colours()[ci]->mentioned = true;
      }
  }
  for (const MotionRule &r : rules)
    if (r.trigger == MotionTrigger::Loop)
      assign(r, [](const MotionProp &p, size_t) { return p.to; }, true, true);

  for (const MotionRule &r : rules) {
    if (r.trigger != MotionTrigger::Appear)
      continue;
    for (size_t i = 0; i < kMotionProperties; ++i)
      if (motion_prop(r.props, i).set)
        st.rest[i] = motion_prop(r.props, i).to;
    for (size_t ci = 0; ci < 3; ++ci)
      if (motion_colour(r.props, ci).set)
        st.colour_rest[ci] = motion_colour(r.props, ci).to;
    if (first_frame)
      assign(r, [](const MotionProp &p, size_t) { return p.to; }, true, true);
  }

  for (const MotionRule &r : rules) {
    if (r.trigger != MotionTrigger::State)
      continue;
    assign(
        r,
        [&](const MotionProp &p, size_t i) {
          if (r.state)
            return p.to;
          return p.has_from ? p.from : st.rest[i];
        },
        true, false,
        r.state ? std::nullopt
                : std::optional<motion::Mode>(r.exit_mode.value_or(r.mode)));
    if (!r.state)
      for (size_t ci = 0; ci < 3; ++ci) {
        const MotionColor &c = motion_colour(r.props, ci);
        if (!c.set)
          continue;
        if (c.has_from)
          out.colours()[ci]->value = c.from;
        else
          out.colours()[ci]->set = false;
      }
    st.had_state = true;
    st.last_state = r.state;
  }

  for (MotionTrigger trig :
       {MotionTrigger::Focus, MotionTrigger::Hover, MotionTrigger::Press}) {
    const bool on = trig == MotionTrigger::Focus   ? in.focus
                    : trig == MotionTrigger::Hover ? in.hot
                                                   : in.active;
    if (!on)
      continue;
    for (const MotionRule &r : rules)
      if (r.trigger == trig)
        assign(r, [](const MotionProp &p, size_t) { return p.to; }, true,
               false);
  }

  if (st.stamps.size() < rules.size())
    st.stamps.resize(rules.size());
  for (size_t idx = 0; idx < rules.size(); ++idx) {
    const MotionRule &r = rules[idx];
    if (r.trigger != MotionTrigger::Change)
      continue;
    std::optional<size_t> &seen = st.stamps[idx];
    const bool fired = seen.has_value() && *seen != r.stamp;
    seen = r.stamp;
    if (fired) {
      assign(r, [](const MotionProp &p, size_t) { return p.to; }, true, true);
      for (size_t i = 0; i < kMotionProperties; ++i) {
        const MotionProp &p = motion_prop(r.props, i);
        if (p.set && !p.has_from)
          out[i].pulse_rest = st.rest[i];
      }
      for (size_t ci = 0; ci < 3; ++ci)
        if (motion_colour(r.props, ci).set &&
            !motion_colour(r.props, ci).has_from &&
            st.colour_rest[ci].has_value())
          out.colours()[ci]->pulse_rest = st.colour_rest[ci];
    }
  }

  for (size_t i = 0; i < kMotionProperties; ++i) {
    if (out[i].set || !mentioned[i])
      continue;
    out[i].set = true;
    out[i].value = st.rest[i];
    out[i].mode = st.release_mode[i];
  }
  for (size_t ci = 0; ci < 3; ++ci) {
    MotionColorTarget &t = *out.colours()[ci];
    if (t.mentioned && !t.set)
      t.mode = st.colour_release[ci];
    t.rest = st.colour_rest[ci];
  }
  return out;
}

struct MotionRests {
  float corner_radius = 0.f;
  ColorType background{};
  ColorType text{};
  ColorType border{};
};

struct MotionValues {
  float scale = 1.f;
  float scale_x = 1.f;
  float scale_y = 1.f;
  float translate_x = 0.f;
  float translate_y = 0.f;
  float rotation = 0.f;
  float opacity = 1.f;
  std::optional<float> corner_radius;
  std::optional<float> blur;
  float skew_x = 0.f;
  float skew_y = 0.f;
  float rotate_x = 0.f;
  float rotate_y = 0.f;
  std::optional<float> perspective;
  std::optional<ui::ClipInset> clip_inset;
  std::optional<ColorType> background;
  std::optional<ColorType> text;
  std::optional<ColorType> border;
};

inline bool colors_match(ColorType a, ColorType b) {
  return a.r == b.r && a.g == b.g && a.b == b.b && a.a == b.a;
}

inline MotionValues apply_motion_inputs(MotionInputs in, Entity &entity,
                                        const std::vector<MotionRule> &rules,
                                        const MotionRests &rests = {}) {
  MotionValues out;
  if (rules.empty())
    return out;
  auto &st = entity.template addComponentIfMissing<HasMotionState>();
  auto &tracks = entity.template addComponentIfMissing<motion::HasTracks>();
  st.rest[static_cast<size_t>(MotionProperty::CornerRadius)] = rests.corner_radius;
  if (entity.has<ui::ShouldHide>()) {
    // Hidden is not appeared: showing it again plays the entrance.
    st.appeared = false;
    st.appear_key.reset();
    return out;
  }
  const MotionTargets targets = resolve_motion(rules, in, st);
  const bool reduced = motion::is_reduced();
  const motion::Mode fade = motion::ease(0.15f, motion::ease_out_strong());

  const std::array<ColorType, 3> colour_rests{rests.background, rests.text,
                                               rests.border};
  std::array<std::optional<ColorType> *, 3> colour_out{&out.background,
                                                        &out.text, &out.border};
  for (size_t ci = 0; ci < 3; ++ci) {
    const MotionColorTarget &t = *targets.colours()[ci];
    if (!t.mentioned && !t.initial.has_value())
      continue;
    auto &tr = tracks.track<ColorType>(ci);
    if (t.initial.has_value() && !tr.started())
      tr.from(*t.initial);
    if (!t.mentioned) {
      *colour_out[ci] = tr.value();
      continue;
    }
    tr.essential(t.essential).reduced_fade(true);
    const motion::Mode mode = reduced && !t.essential ? fade : t.mode;
    const ColorType goal = t.set ? t.value : t.rest.value_or(colour_rests[ci]);
    if (t.reset_to.has_value() && !tr.active())
      tr.from(*t.reset_to);
    else if (!tr.started())
      tr.from(colour_rests[ci]);
    if (t.pulse_rest.has_value() && t.set) {
      if (!tr.active() || (!colors_match(tr.target(), goal) &&
                           !colors_match(tr.target(), *t.pulse_rest))) {
        tr.to(goal, mode);
        tr.then(*t.pulse_rest, mode);
        if (t.delay > 0.f)
          tr.delay(t.delay);
      }
    } else if (!colors_match(tr.target(), goal)) {
      tr.to(goal, mode);
      if (t.delay > 0.f)
        tr.delay(t.delay);
    }
    *colour_out[ci] = tr.value();
  }

  for (size_t i = 0; i < kMotionProperties; ++i) {
    const MotionTarget &t = targets[i];
    if (t.initial.has_value() && !tracks.track<float>(i).started())
      tracks.track<float>(i).from(*t.initial);
    if (!t.set)
      continue;
    auto &tr = tracks.track<float>(i);
    const bool is_opacity =
        i == static_cast<size_t>(MotionProperty::Opacity);
    tr.essential(t.essential).reduced_fade(is_opacity);
    if (reduced && !t.essential && !is_opacity) {
      tr.from(t.pulse_rest.value_or(t.value)); // transforms land
      continue;
    }
    const motion::Mode mode = reduced && !t.essential ? fade : t.mode;
    if (t.reset_to.has_value() && !tr.active())
      tr.from(*t.reset_to);
    else if (!tr.started())
      tr.from(st.rest[i]);
    if (t.pulse_rest.has_value()) {
      if (!tr.active() || (tr.target() != t.value && tr.target() != *t.pulse_rest)) {
        tr.to(t.value, mode);
        tr.then(*t.pulse_rest, mode);
        if (t.delay > 0.f)
          tr.delay(t.delay);
      }
    } else if (tr.target() != t.value) {
      tr.to(t.value, mode);
      if (t.delay > 0.f)
        tr.delay(t.delay);
    }
  }

  auto read = [&](MotionProperty p, float &into, bool multiply) {
    auto it = tracks.floats.find(static_cast<size_t>(p));
    if (it == tracks.floats.end())
      return;
    if (multiply)
      into *= it->second.value();
    else
      into += it->second.value();
  };
  read(MotionProperty::Scale, out.scale, true);
  read(MotionProperty::ScaleX, out.scale_x, true);
  read(MotionProperty::ScaleY, out.scale_y, true);
  read(MotionProperty::TranslateX, out.translate_x, false);
  read(MotionProperty::TranslateY, out.translate_y, false);
  read(MotionProperty::Rotation, out.rotation, false);
  read(MotionProperty::Opacity, out.opacity, true);
  if (auto it = tracks.floats.find(static_cast<size_t>(MotionProperty::CornerRadius));
      it != tracks.floats.end())
    out.corner_radius = it->second.value();
  if (auto it = tracks.floats.find(static_cast<size_t>(MotionProperty::Blur));
      it != tracks.floats.end())
    out.blur = it->second.value();
  read(MotionProperty::SkewX, out.skew_x, false);
  read(MotionProperty::SkewY, out.skew_y, false);
  read(MotionProperty::RotateX, out.rotate_x, false);
  read(MotionProperty::RotateY, out.rotate_y, false);
  if (auto it =
          tracks.floats.find(static_cast<size_t>(MotionProperty::Perspective));
      it != tracks.floats.end())
    out.perspective = it->second.value();
  // One mentioned side makes the whole inset live, with the rest at zero:
  // a wipe from the left shouldn't need three tracks saying nothing.
  {
    ui::ClipInset clip;
    bool any = false;
    const auto side = [&](MotionProperty p, float &into) {
      auto it = tracks.floats.find(static_cast<size_t>(p));
      if (it != tracks.floats.end()) {
        any = true;
        into = it->second.value();
      }
    };
    side(MotionProperty::ClipTop, clip.top);
    side(MotionProperty::ClipRight, clip.right);
    side(MotionProperty::ClipBottom, clip.bottom);
    side(MotionProperty::ClipLeft, clip.left);
    side(MotionProperty::ClipFeather, clip.feather);
    if (any)
      out.clip_inset = clip;
  }
  return out;
}

template <typename Ctx>
inline MotionValues apply_motion(Ctx &ctx, Entity &entity,
                                 const std::vector<MotionRule> &rules,
                                 const MotionRests &rests = {}) {
  return apply_motion_inputs(
      {ctx.was_hot(entity.id), ctx.was_active(entity.id),
       ctx.has_focus(entity.id)},
      entity, rules, rests);
}

// Play it again: the next build is a first appearance.
inline void replay(Entity &entity) {
  if (entity.has<HasMotionState>()) {
    auto &st = entity.get<HasMotionState>();
    st.appeared = false;
    st.appear_key.reset();
  }
  if (entity.has<motion::HasTracks>()) {
    auto &t = entity.get<motion::HasTracks>();
    for (auto &[k, tr] : t.floats) tr.cancel();
    for (auto &[k, tr] : t.colors) tr.cancel();
  }
}

struct MotionExt {
  MotionExt &with_mode(MotionProperty p, motion::Mode m) {
    rule.with_mode(p, std::move(m));
    return *this;
  }
  MotionExt &with_release(motion::Mode m) {
    rule.with_release(std::move(m));
    return *this;
  }
  MotionExt &as_essential(bool on = true) {
    rule.as_essential(on);
    return *this;
  }
  MotionRule rule;
};

inline MotionExt on_appear(MotionProps props,
                           motion::Mode mode = motion::Spring::smooth(),
                           float delay = 0.f) {
  return {{MotionTrigger::Appear, props, std::move(mode), delay}};
}
inline MotionExt on_appear_keyed(size_t key, MotionProps props,
                                 motion::Mode mode = motion::Spring::smooth(),
                                 float delay = 0.f) {
  MotionExt e = on_appear(props, std::move(mode), delay);
  e.rule.appear_key = key;
  e.rule.has_appear_key = true;
  return e;
}
inline MotionExt on_hover(MotionProps props,
                          motion::Mode mode = motion::Spring::snappy(),
                          float delay = 0.f) {
  return {{MotionTrigger::Hover, props, std::move(mode), delay}};
}
inline MotionExt on_press(MotionProps props,
                          motion::Mode mode = motion::Spring::snappy(),
                          float delay = 0.f) {
  return {{MotionTrigger::Press, props, std::move(mode), delay}};
}
// Focus is a ring and a tint, not a move: a transform on focus shifts the
// thing the user is about to act on, and tabbing down a form makes it swim.
// The builder strips transforms and says so; a raw MotionRule is the escape
// hatch for the one screen that really means it.
inline MotionExt on_focus(MotionProps props,
                          motion::Mode mode = motion::Spring::snappy(),
                          float delay = 0.f) {
  if (props.scale.set || props.scale_x.set || props.scale_y.set ||
      props.translate_x.set || props.translate_y.set || props.rotation.set ||
      props.skew_x.set || props.skew_y.set || props.rotate_x.set ||
      props.rotate_y.set) {
    warn_once(1, "ui_motion: on_focus transform dropped (focus takes "
                 "background/opacity; use a raw MotionRule to mean it)");
    props.scale = {};
    props.scale_x = {};
    props.scale_y = {};
    props.translate_x = {};
    props.translate_y = {};
    props.rotation = {};
    props.skew_x = {};
    props.skew_y = {};
    props.rotate_x = {};
    props.rotate_y = {};
  }
  return {{MotionTrigger::Focus, props, std::move(mode), delay}};
}
inline MotionExt on_state(bool state, MotionProps props,
                          motion::Mode mode = motion::Spring::smooth(),
                          float delay = 0.f) {
  MotionRule r{MotionTrigger::State, props, std::move(mode), delay};
  r.state = state;
  return {r};
}
inline MotionExt on_state(bool state, MotionProps props, motion::Mode enter,
                          motion::Mode exit) {
  MotionExt e = on_state(state, props, std::move(enter));
  e.rule.exit_mode = std::move(exit);
  return e;
}
inline MotionExt on_change(size_t stamp, MotionProps props,
                           motion::Mode mode = motion::Spring::bouncy(),
                           float delay = 0.f) {
  MotionRule r{MotionTrigger::Change, props, std::move(mode), delay};
  r.stamp = stamp;
  return {r};
}

// The pose it is in before anything drives it. Snapped on the first
// build only; other rules move it from there.
inline MotionExt initial(MotionProps props) {
  return {{MotionTrigger::Initial, props}};
}
// A cycle: props are the from/to of each property, the timeline is the
// shape of one pass (Loop or PingPong; Once is taken as Loop, because a
// loop that plays once is an appear).
inline MotionExt loop(MotionProps props, motion::Timeline cycle) {
  if (cycle.repeat == motion::Timeline::Repeat::Once)
    cycle.repeat = motion::Timeline::Repeat::Loop;
  MotionRule r{MotionTrigger::Loop, props, std::move(cycle)};
  return {r};
}

// Where a placed overlay should grow from: the edge touching its anchor.
// Below the anchor it scales from its top, above from its bottom, and so
// on -- Placed.used already knows which side won the flip.
inline Vector2Type origin_for(ui::overlay::Placement used) {
  using P = ui::overlay::Placement;
  switch (used) {
  case P::Below: return {0.5f, 0.f};
  case P::Above: return {0.5f, 1.f};
  case P::Right: return {0.f, 0.5f};
  case P::Left: return {1.f, 0.5f};
  }
  return {0.5f, 0.5f};
}
inline Vector2Type origin_for(const ui::overlay::Placed &placed) {
  return origin_for(placed.used);
}
struct OriginExt {
  Vector2Type origin{0.5f, 0.5f};
};
inline OriginExt with_origin_from(const ui::overlay::Placed &placed) {
  return {origin_for(placed)};
}

// Parent says how its children arrive: .with(with_child_stagger(0.04f)) on
// the container, an ordinary on_appear on each child. Forward needs no
// count; Reverse/CenterOut/Random rank against a total, so pass it.
struct ChildStaggerExt {
  float step = 0.04f;
  motion::StaggerOrder order = motion::StaggerOrder::Forward;
  size_t count = 0;
  size_t seed = 0;
};
struct HasChildStagger : BaseComponent {
  ChildStaggerExt cfg;
};
inline ChildStaggerExt with_child_stagger(
    float step, motion::StaggerOrder order = motion::StaggerOrder::Forward,
    size_t count = 0, size_t seed = 0) {
  return {step, order, count, seed};
}

inline std::vector<MotionRule> motion_rules(const ui::imm::ComponentConfig &config) {
  std::vector<MotionRule> rules;
  for (const MotionExt *ext : ui::imm::extensions_all<MotionExt>(config))
    rules.push_back(ext->rule);
  for (const MotionRule *ext : ui::imm::extensions_all<MotionRule>(config))
    rules.push_back(*ext);
  return rules;
}


// One ring for the whole UI, so its track lives on the motion root and
// AdvanceTracks drives it like every other track. The target is read during
// the build from last frame's layout, which is a frame behind a resize and
// exactly right for a focus change: the new widget was laid out before focus
// moved to it.
enum struct FocusRingTrack { Rect };
inline void update_traveling_focus_ring(MotionInputs in, Entity &entity) {
  if (!in.visual_focus || !entity.has<ui::UIComponent>() ||
      !entity.has<ui::HasThemeSnapshot>())
    return;
  const ui::Theme &theme = entity.get<ui::HasThemeSnapshot>().theme;
  if (!theme.focus_ring_motion) {
    entity.removeComponentIfExists<ui::HasTravelingFocusRing>();
    return;
  }
  const auto &cmp = entity.get<ui::UIComponent>();
  if (cmp.rect().width <= 0.f || cmp.rect().height <= 0.f)
    return; // never laid out yet
  // Screen space, matrix included: the ring travels between widgets, so
  // its target is the box the new one actually occupies, skew, perspective
  // and layout animation and all.
  const RectangleType target = ui::detail::screen_bounds(
      entity, cmp.focus_rect(
                  cmp.focus_ring_offset.value_or(theme.focus_ring_offset)));

  auto &track = motion::anim<RectangleType>(FocusRingTrack::Rect);
  if (!track.started() || motion::is_reduced() || motion::is_instant()) {
    track.from(target); // first ring, or motion the user turned down
  } else if (motion::Components<RectangleType>::to(track.target()) !=
             motion::Components<RectangleType>::to(target)) {
    // move(), not a bouncy preset: a ring that overshoots points at the
    // wrong widget on its way past it.
    track.to(target, motion::Spring::move());
  }
  if (track.active())
    entity.addComponentIfMissing<ui::HasTravelingFocusRing>().rect =
        track.value();
  else
    entity.removeComponentIfExists<ui::HasTravelingFocusRing>();
}
// ---------------------------------------------------------------------
// Layout animation (FLIP) and shared elements
//
// A widget that asks for this glides when autolayout moves it, instead of
// arriving. Nothing about layout changes: the new rect is final on the
// first frame, and a transform holds the widget where it used to be while
// a track walks that transform back to nothing. That's why a list can
// reorder without a single row knowing what a reorder is, and why the
// text inside a resizing card stretches for a moment, which is the trade
// FLIP always makes and the reason animate_size is a knob.
//
// A shared id is the same move with the start rect remembered by name
// rather than by entity, so a thumbnail on one screen can become the
// hero on the next even though they're different widgets.

struct LayoutAnimationExt {
  motion::Mode mode = motion::Spring::smooth();
  bool animate_size = true;
  std::string shared_key;
};

inline LayoutAnimationExt
with_layout_animation(motion::Mode mode = motion::Spring::smooth(),
                      bool animate_size = true) {
  return {std::move(mode), animate_size, {}};
}
// The same move, started from wherever this key was last seen. The
// destination has to exist: there's no ghost kept alive for a widget
// whose replacement never arrives, because a library that invents one
// has to also invent where it goes.
inline LayoutAnimationExt
with_shared_id(std::string key, motion::Mode mode = motion::Spring::smooth(),
               bool animate_size = true) {
  return {std::move(mode), animate_size, std::move(key)};
}

struct HasLayoutMotion : BaseComponent {
  LayoutAnimationExt cfg;
  // Built this frame, not yet laid out. A widget nobody built isn't
  // moved, however long its entity lingers.
  bool pending = false;
  std::optional<RectangleType> last_layout;
  std::string active_key;
  long long last_seen_frame = -1;
};

// Reserved so a caller's own rect tracks can't land on it.
inline constexpr size_t LAYOUT_TRACK = 0x464c4950u; // "FLIP"

struct SharedElement {
  RectangleType rect{};
  EntityID owner = -1;
};
inline std::unordered_map<std::string, SharedElement> &shared_elements() {
  static std::unordered_map<std::string, SharedElement> v;
  return v;
}
// Forget every remembered rect: a new game, a new save, a test. Without
// it the first card of a fresh run flies in from wherever the last run
// left one.
inline void clear_shared_elements() { shared_elements().clear(); }

inline long long &layout_animation_frame() {
  static long long v = 0;
  return v;
}

inline void apply_layout_animations() {
  const long long this_frame = layout_animation_frame()++;
  std::vector<Entity *> pending;
  for (auto &e : ui::UICollectionHolder::get().collection.get_entities())
    if (e && e->has<HasLayoutMotion>() && e->get<HasLayoutMotion>().pending)
      pending.push_back(e.get());
  if (pending.empty())
    return;
  // Parents first, because a child has to know what correction its
  // ancestors already applied before it works out its own.
  const auto depth = [](const Entity *e) {
    int n = 0;
    while (e && e->has<ui::UIComponent>() && n < 64) {
      OptEntity parent = ui::UICollectionHolder::getEntityForID(
          e->get<ui::UIComponent>().parent);
      if (!parent.valid())
        break;
      e = &parent.asE();
      ++n;
    }
    return n;
  };
  std::stable_sort(pending.begin(), pending.end(),
                   [&](Entity *a, Entity *b) { return depth(a) < depth(b); });

  for (Entity *entity : pending) {
    auto &state = entity->get<HasLayoutMotion>();
    state.pending = false;
    if (!entity->has<ui::UIComponent>())
      continue;
    if (entity->has<ui::ShouldHide>()) {
      // Hidden isn't a place. Showing it again starts fresh rather than
      // gliding in from wherever it was three screens ago.
      state.last_layout.reset();
      continue;
    }
    const RectangleType layout = entity->get<ui::UIComponent>().rect();
    if (layout.width <= 0.f || layout.height <= 0.f)
      continue;
    auto &track = entity->addComponentIfMissing<motion::HasTracks>()
                      .track<RectangleType>(LAYOUT_TRACK);
    motion::Mode mode = state.cfg.mode;
    if (auto *sp = std::get_if<motion::Spring>(&mode);
        sp && sp->rest_delta == 0.f)
      sp->rest_delta = 0.5f; // pixels

    // An entity nobody built last frame is arriving, however familiar
    // its rect looks. Going back to a list is the ordinary case: the
    // thumbnail's layout hasn't changed since you left, and it should
    // still fly home from the hero.
    const bool arriving = !state.last_layout ||
                          state.last_seen_frame < this_frame - 1 ||
                          state.active_key != state.cfg.shared_key;
    state.last_seen_frame = this_frame;
    if (motion::is_reduced()) {
      track.from(layout); // transforms land
    } else if (arriving) {
      const auto remembered = state.cfg.shared_key.empty()
                                  ? shared_elements().end()
                                  : shared_elements().find(state.cfg.shared_key);
      if (remembered != shared_elements().end() &&
          remembered->second.owner != entity->id) {
        track.from(remembered->second.rect);
        track.to(layout, mode);
      } else {
        track.from(layout); // a first appearance isn't a move
      }
    } else if (layout.x != state.last_layout->x ||
               layout.y != state.last_layout->y ||
               layout.width != state.last_layout->width ||
               layout.height != state.last_layout->height) {
      // Retarget rather than restart, so a list shuffled twice in quick
      // succession keeps the velocity it already had.
      track.to(layout, mode);
    }
    state.last_layout = layout;
    state.active_key = state.cfg.shared_key;

    RectangleType shown = track.started() ? track.value() : layout;
    if (!state.cfg.animate_size) {
      shown.width = layout.width;
      shown.height = layout.height;
    }
    shown.width = std::max(shown.width, 0.f);
    shown.height = std::max(shown.height, 0.f);
    if (!state.cfg.shared_key.empty())
      shared_elements()[state.cfg.shared_key] = {shown, entity->id};

    const bool settled = !track.active() && shown.x == layout.x &&
                         shown.y == layout.y && shown.width == layout.width &&
                         shown.height == layout.height;
    if (settled)
      continue; // no transform at all, so the fast path stays fast

    Transform2D flip =
        Transform2D::translation(shown.x, shown.y) *
        Transform2D::scaling(shown.width / layout.width,
                             shown.height / layout.height) *
        Transform2D::translation(-layout.x, -layout.y);
    // A child of a gliding parent also changed layout, because its parent
    // moved it. Correcting both in full would move it twice, so the
    // child only carries what's left over after its ancestors' share.
    Transform2D ancestors;
    EntityID pid = entity->get<ui::UIComponent>().parent;
    for (int guard = 0; pid >= 0 && guard < 64; ++guard) {
      OptEntity parent = ui::UICollectionHolder::getEntityForID(pid);
      if (!parent.valid() || !parent.asE().has<ui::UIComponent>())
        break;
      if (parent.asE().has<ui::HasUIModifiers>())
        if (const auto &outer =
                parent.asE().get<ui::HasUIModifiers>().layout_transform)
          ancestors = *outer * ancestors;
      pid = parent.asE().get<ui::UIComponent>().parent;
    }
    if (!ancestors.is_identity())
      if (const auto inv = ancestors.inverse())
        flip = *inv * flip;
    entity->addComponentIfMissing<ui::HasUIModifiers>().layout_transform = flip;
  }
}

struct LayoutAnimationSystem : System<> {
  bool should_iterate() const override { return false; }
  void once(float) override { apply_layout_animations(); }
};

inline void apply_motion_hook_inputs(MotionInputs in, Entity &entity,
                                     const ui::imm::ComponentConfig &config) {
  if (const ChildStaggerExt *ext =
          ui::imm::extensions_of<ChildStaggerExt>(config))
    entity.addComponentIfMissing<HasChildStagger>().cfg = *ext;
  if (const LayoutAnimationExt *ext =
          ui::imm::extensions_of<LayoutAnimationExt>(config)) {
    auto &state = entity.addComponentIfMissing<HasLayoutMotion>();
    state.cfg = *ext;
    state.pending = true;
  }
  std::vector<MotionRule> rules = motion_rules(config);
  // Theme and widget interaction feedback become ordinary rules, in front of
  // the caller's own so an explicit on_hover or on_press still wins. A widget
  // only gets the theme's when it can actually be hot or active, which a
  // plain div never is; asking per widget is itself the signal.
  {
    std::vector<MotionRule> feedback;
    const ui::Theme *theme = entity.has<ui::HasThemeSnapshot>()
                                 ? &entity.get<ui::HasThemeSnapshot>().theme
                                 : nullptr;
    const bool interactive = entity.has_any<ui::HasClickListener,
                                            ui::HasDragListener, ui::Hoverable>();
    const auto *press = ui::imm::extensions_of<ui::imm::PressScale>(config);
    const float scale = press ? press->scale
                              : (theme && interactive ? theme->press_scale : 1.f);
    if (!config.disabled && std::isfinite(scale) && scale != 1.f)
      feedback.push_back(on_press({.scale = scale}, motion::Spring::press()).rule);
    const auto *hover = ui::imm::extensions_of<ui::imm::HoverMotion>(config);
    const float seconds =
        hover ? hover->seconds
              : (theme && interactive ? theme->hover_motion_seconds : 0.f);
    // A gradient keeps its own hover: a flat colour track under it would only
    // turn the hover off, because the motion paint skips the hover override.
    if (!config.disabled && seconds > 0.f && entity.has<HasColor>() &&
        !entity.has<ui::HasGradient>() &&
        !entity.get<HasColor>().skip_hover_override &&
        (!theme || theme->highlight_mode == ui::HighlightMode::Split))
      feedback.push_back(on_hover({.background = entity.get<HasColor>().hover_bg()},
                                  motion::ease(seconds,
                                               motion::ease_out_strong()))
                             .rule);
    rules.insert(rules.begin(), feedback.begin(), feedback.end());
  }
  if (rules.empty()) {
    update_traveling_focus_ring(in, entity);
    return;
  }
  if (entity.has<ui::UIComponent>()) {
    const EntityID pid = entity.get<ui::UIComponent>().parent;
    if (auto parent = ui::UICollectionHolder::getEntityForID(pid);
        parent.has_value() && parent.asE().has<HasChildStagger>() &&
        parent.asE().has<ui::UIComponent>()) {
      const auto &cfg = parent.asE().get<HasChildStagger>().cfg;
      const auto &kids = parent.asE().get<ui::UIComponent>().children;
      size_t index = 0;
      for (size_t i = 0; i < kids.size(); ++i)
        if (kids[i] == entity.id)
          index = i;
      const size_t count = cfg.count ? cfg.count : index + 1;
      const float extra =
          motion::stagger_delay(index, count, cfg.step, cfg.order, cfg.seed);
      for (auto &r : rules)
        if (r.trigger == MotionTrigger::Appear)
          r.delay += extra;
    }
  }
  // Design-unit translation resolves here, against the same screen and
  // scaling the config's own translate used.
  {
    float sw = 1280.f, sh = 720.f;
    if (EntityHelper::has_singleton<window_manager::ProvidesCurrentResolution>())
      if (auto *pcr = EntityHelper::get_singleton_cmp<
              window_manager::ProvidesCurrentResolution>()) {
      sw = float(pcr->current_resolution.width);
      sh = float(pcr->current_resolution.height);
    }
    const auto scaling = entity.has<ui::UIComponent>()
                             ? entity.get<ui::UIComponent>().resolved_scaling_mode
                             : ui::ScalingMode::Proportional;
    const float uis = entity.has<ui::HasThemeSnapshot>()
                          ? entity.get<ui::HasThemeSnapshot>().theme.ui_scale
                          : 1.f;
    for (auto &r : rules)
      for (auto [prop, dim] : {std::pair{&r.props.translate_x, sw},
                               std::pair{&r.props.translate_y, sh}}) {
        if (prop->from_size)
          prop->from = ui::resolve_to_pixels(*prop->from_size, dim, scaling,
                                              uis, sh, sw);
        if (prop->to_size)
          prop->to = ui::resolve_to_pixels(*prop->to_size, dim, scaling, uis, sh, sw);
      }
  }
  MotionRests rests;
  rests.corner_radius = config.corner_radius.value_or(0.f);
  if (entity.has<HasColor>())
    rests.background = entity.get<HasColor>().color();
  if (entity.has<ui::HasLabel>() &&
      entity.get<ui::HasLabel>().explicit_text_color.has_value())
    rests.text = *entity.get<ui::HasLabel>().explicit_text_color;
  else if (config.custom_text_color.has_value())
    rests.text = *config.custom_text_color;
  if (entity.has<ui::HasBorder>())
    rests.border = entity.get<ui::HasBorder>().border.uniform_color();
  const MotionValues mv = apply_motion_inputs(in, entity, rules, rests);
  auto &mods = entity.addComponentIfMissing<ui::HasUIModifiers>();
  mods.scale *= mv.scale;
  mods.scale_x *= mv.scale_x;
  mods.scale_y *= mv.scale_y;
  mods.translate_x += mv.translate_x;
  mods.translate_y += mv.translate_y;
  mods.rotation += mv.rotation;
  mods.skew_x += mv.skew_x;
  mods.skew_y += mv.skew_y;
  mods.rotate_x += mv.rotate_x;
  mods.rotate_y += mv.rotate_y;
  if (mv.perspective.has_value())
    mods.perspective = *mv.perspective;
  if (mv.clip_inset.has_value()) {
    // Motion insets add to a static one, so a panel can sit clipped and
    // still wipe further.
    ui::ClipInset clip = mods.clip_inset.value_or(ui::ClipInset{});
    clip.top += mv.clip_inset->top;
    clip.right += mv.clip_inset->right;
    clip.bottom += mv.clip_inset->bottom;
    clip.left += mv.clip_inset->left;
    clip.feather += mv.clip_inset->feather;
    mods.clip_inset = clip;
  }
  if (mv.opacity != 1.f)
    entity.addComponentIfMissing<ui::HasOpacity>().value *= mv.opacity;
  if (mv.corner_radius.has_value()) {
    auto &rc = entity.addComponentIfMissing<ui::HasRoundedCorners>();
    if (!rc.rounded_corners.any())
      rc.set(std::bitset<4>().set());
    rc.set_radius_px(*mv.corner_radius);
    rc.corner_radii.reset(); // or motion writes a value nothing reads
  }
  if (mv.background.has_value()) {
    auto &hc = entity.addComponentIfMissing<HasColor>(*mv.background);
    hc.set(*mv.background);
    hc.skip_hover_override = true;
  }
  if (const OriginExt *oe = ui::imm::extensions_of<OriginExt>(config)) {
    mods.origin_x = oe->origin.x;
    mods.origin_y = oe->origin.y;
  }
  if (mv.text.has_value() && entity.has<ui::HasLabel>())
    entity.get<ui::HasLabel>().set_explicit_text_color(*mv.text);
  if (mv.border.has_value() && entity.has<ui::HasBorder>()) {
    auto &border = entity.get<ui::HasBorder>().border;
    border.top.color = border.right.color = border.bottom.color =
        border.left.color = *mv.border;
  }
  if (mv.blur.has_value()) {
    // 64 is the theme's own ceiling; reduced motion skips blur entirely,
    // because a blurred panel is vestibular load with no information in it.
    const float radius = std::isfinite(*mv.blur)
                             ? std::clamp(*mv.blur, 0.f, 64.f)
                             : 0.f;
    if (radius != *mv.blur)
      warn_once(1, "ui_motion: blur radius {} clamped to {}", *mv.blur,
                radius);
    if (motion::is_reduced() || radius == 0.f)
      entity.toggleComponent<ui::HasBlur>(false);
    else
      entity.toggleComponent<ui::HasBlur>(true)->radius = radius;
  }
  else if (config.blur == 0.f)
    entity.toggleComponent<ui::HasBlur>(false);
  // After the modifiers, so a pressed widget's ring aims at the scaled box.
  update_traveling_focus_ring(in, entity);
}

template <typename Ctx>
inline void apply_motion_hook(Ctx &ctx, Entity &entity,
                              const ui::imm::ComponentConfig &config) {
  apply_motion_hook_inputs(
      {ctx.was_hot(entity.id), ctx.was_active(entity.id),
       ctx.has_focus(entity.id), ctx.visual_focus_id == entity.id},
      entity, config);
}


inline bool &bridge_registered() {
  static bool v = false;
  return v;
}
inline void ensure_bridge() {
  if (bridge_registered())
    return;
  bridge_registered() = true;
  ui::imm::register_post_init_hook([](void *, Entity &entity,
                                 const ui::imm::ComponentConfig &config) {
    const auto in = ui::imm::current_init_inputs();
    apply_motion_hook_inputs({in.hot, in.active, in.focus, in.visual_focus}, entity, config);
  });
  // The imm widgets may already have installed it; two copies would advance
  // every track twice a frame.
  if (!ui::imm::track_advance_registered()) {
    ui::imm::track_advance_registered() = true;
    ui::imm::register_ui_extension_system(
        [] { return std::make_unique<motion::AdvanceTracks>(); });
  }
  ui::imm::register_ui_post_layout_system(
      [] { return std::make_unique<LayoutAnimationSystem>(); });
}
// Including this header is the registration. Before, a consumer that used
// on_hover without calling register_bridge<TheirContext>() got tracks that
// never advanced and no word about why.
inline const bool MOTION_BRIDGE_AUTO_REGISTERED = [] {
  ensure_bridge();
  return true;
}();

template <typename Ctx> inline void register_bridge() { ensure_bridge(); }

} // namespace ui_motion
} // namespace afterhours

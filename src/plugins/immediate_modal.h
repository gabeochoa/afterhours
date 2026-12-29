#pragma once

// A modal you drive yourself, for an app with no ECS (plant G3).
//
// modal.h is the fancy path and it should stay that way: stacked dialogs,
// focus traps, enter and exit motion, a UI context to put them in. Plant
// needed a research prompt over a callback app and hand-rolled panels plus
// click hitboxes, which its own milestone spec had told it not to do. This
// is the dumb second renderer for that job -- title, body, a row of choices,
// drawn with the raw draw calls and the default font, with the rectangles
// shared between drawing and hit testing because there's only one layout.
//
// You own the state and you call row() once a frame while it's open:
//
//   immediate_modal::State state;
//   auto out = immediate_modal::row(state, spec, {0, 0, w, h});
//   if (out.status == immediate_modal::Status::Chosen) do_thing(out.choice);
//
// Nothing is retained between frames except what's in State, so closing a
// modal is stopping calling it. There's no animation, no focus to restore
// and no backdrop stacking, and I'd rather keep it that way than grow a
// second modal plugin by accident: a game that wants those wants modal.h.
//
// Honest note on includes: this needs no entity or UI context at runtime,
// but drawing_helpers.h reaches developer.h, which reaches the ECS core
// headers, so the compile-time dependency is still there. Untangling that
// is a backend-header job, not a modal one.

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <vector>

#include "../drawing_helpers.h"
#include "key_codes.h"

namespace afterhours::immediate_modal {

enum class Status { Open, Chosen, Cancelled };

struct Spec {
  std::string title;
  std::string body;
  std::vector<std::string> choices;
  // Escape reports Cancelled with this as the choice, or -1 when the modal
  // has no cancel button to point at.
  int cancel_choice = -1;
  // Off by default, matching modal.h's CloseRequest: a stray click on the
  // world behind a prompt shouldn't answer it.
  bool dismiss_on_backdrop = false;
  bool escape_cancels = true;
};

struct Style {
  // Unset means the backend's default font, resolved each frame rather than
  // captured here, since that font reloads across a GL shutdown.
  std::optional<Font> font;
  float title_size = 28.f;
  float body_size = 20.f;
  float choice_size = 20.f;
  float panel_width = 460.f;
  float padding = 24.f;
  float gap = 12.f;
  float choice_height = 46.f;
  Color backdrop{8, 10, 18, 170};
  Color panel{246, 243, 236, 255};
  Color border{38, 42, 54, 255};
  Color text{28, 31, 40, 255};
  Color choice{225, 220, 208, 255};
  Color selected{38, 92, 168, 255};
  Color selected_text{255, 255, 255, 255};
};

// What the player did this frame, in the caller's coordinates. row() fills
// this in from the raw input when there's a backend; pass your own when the
// mouse needs letterbox mapping first, or when input comes from somewhere
// else entirely.
struct Input {
  Vector2Type mouse{-1e6f, -1e6f};
  bool mouse_pressed = false;
  bool left = false;
  bool right = false;
  bool accept = false;
  bool cancel = false;
};

struct State {
  int selected = 0;
  int hovered = -1;
  // Keyboard and mouse would otherwise fight: a stationary cursor sitting
  // on a button re-selects it every frame, so arrows look broken. Hover
  // only takes the selection when the cursor actually moved.
  Vector2Type last_mouse{-1e6f, -1e6f};
  bool seen_mouse = false;
};

struct Layout {
  RectangleType panel{};
  std::vector<RectangleType> choices;
  std::vector<std::string> body_lines;
  float title_y = 0.f;
  float body_y = 0.f;
};

struct Result {
  Status status = Status::Open;
  int choice = -1;
  Layout layout;
  bool open() const { return status == Status::Open; }
};

inline bool contains(RectangleType r, Vector2Type p) {
  return p.x >= r.x && p.y >= r.y && p.x < r.x + r.width &&
         p.y < r.y + r.height;
}

namespace detail {
inline Font font_of(const Style &style) {
  return style.font ? *style.font : get_default_font();
}

// Word wrap on spaces, honouring the caller's own newlines. A word longer
// than the panel keeps its own line and gets clipped when drawn, because
// breaking it mid-identifier reads worse than seeing it run to the edge.
inline std::vector<std::string> wrap(Font font, const std::string &text,
                                     float size, float width) {
  std::vector<std::string> lines;
  size_t start = 0;
  while (start <= text.size()) {
    size_t nl = text.find('\n', start);
    std::string para =
        text.substr(start, nl == std::string::npos ? nl : nl - start);
    std::string line;
    size_t i = 0;
    while (i < para.size()) {
      size_t sp = para.find(' ', i);
      std::string word =
          para.substr(i, sp == std::string::npos ? sp : sp - i);
      i = sp == std::string::npos ? para.size() : sp + 1;
      if (word.empty()) continue;
      std::string candidate = line.empty() ? word : line + " " + word;
      if (!line.empty() &&
          measure_text(font, candidate.c_str(), size, 1.f).x > width) {
        lines.push_back(line);
        line = word;
      } else {
        line = candidate;
      }
    }
    lines.push_back(line);
    if (nl == std::string::npos) break;
    start = nl + 1;
  }
  while (lines.size() > 1 && lines.back().empty()) lines.pop_back();
  return lines;
}
} // namespace detail

// The one layout. Drawing and hit testing both read it, which is the entire
// reason this helper is worth having over hand-rolled rectangles.
inline Layout layout(const Spec &spec, RectangleType bounds,
                     const Style &style = {}) {
  const Font font = detail::font_of(style);
  Layout out;
  const float width =
      std::max(0.f, std::min(style.panel_width, bounds.width - 32.f));
  const float inner = std::max(0.f, width - 2.f * style.padding);
  out.body_lines = spec.body.empty()
                       ? std::vector<std::string>{}
                       : detail::wrap(font, spec.body, style.body_size, inner);
  const float title_h = spec.title.empty() ? 0.f : style.title_size + 10.f;
  const float body_h =
      out.body_lines.empty()
          ? 0.f
          : static_cast<float>(out.body_lines.size()) *
                    (style.body_size + 6.f) +
                8.f;
  const float row_h = spec.choices.empty() ? 0.f : style.choice_height;
  const float height = std::min(
      bounds.height, 2.f * style.padding + title_h + body_h + row_h);
  out.panel = {bounds.x + (bounds.width - width) * 0.5f,
               bounds.y + (bounds.height - height) * 0.5f, width, height};
  out.title_y = out.panel.y + style.padding;
  out.body_y = out.title_y + title_h;
  if (!spec.choices.empty()) {
    const float n = static_cast<float>(spec.choices.size());
    const float w = (inner - style.gap * (n - 1.f)) / n;
    const float y = out.panel.y + height - style.padding - style.choice_height;
    for (size_t i = 0; i < spec.choices.size(); ++i)
      out.choices.push_back({out.panel.x + style.padding +
                                 static_cast<float>(i) * (w + style.gap),
                             y, std::max(0.f, w), style.choice_height});
  }
  return out;
}

#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
// Raw backend input, which is also where injected test input lands. The
// mouse comes back in window space, so a letterboxed game should map it and
// pass its own Input rather than letting the hit test drift.
inline Input read_input() {
  Input in;
  auto mouse = graphics::get_mouse_position();
  in.mouse = {mouse.x, mouse.y};
  in.mouse_pressed = graphics::is_mouse_button_pressed(0);
  in.left = graphics::is_key_pressed(keys::LEFT) ||
            graphics::is_key_pressed(keys::A);
  in.right = graphics::is_key_pressed(keys::RIGHT) ||
             graphics::is_key_pressed(keys::D) ||
             graphics::is_key_pressed(keys::TAB);
  in.accept = graphics::is_key_pressed(keys::ENTER) ||
              graphics::is_key_pressed(keys::KP_ENTER) ||
              graphics::is_key_pressed(keys::SPACE);
  in.cancel = graphics::is_key_pressed(keys::ESCAPE);
  return in;
}
#else
inline Input read_input() { return {}; }
#endif

inline Result row(State &state, const Spec &spec, RectangleType bounds,
                  const Input &input, const Style &style = {}) {
  Result out;
  out.layout = layout(spec, bounds, style);
  const int n = static_cast<int>(spec.choices.size());
  state.selected = n ? std::clamp(state.selected, 0, n - 1) : 0;

  // --- input -----------------------------------------------------------
  state.hovered = -1;
  for (int i = 0; i < n; ++i)
    if (contains(out.layout.choices[static_cast<size_t>(i)], input.mouse))
      state.hovered = i;
  const bool moved = !state.seen_mouse ||
                     std::fabs(input.mouse.x - state.last_mouse.x) > 0.5f ||
                     std::fabs(input.mouse.y - state.last_mouse.y) > 0.5f;
  state.last_mouse = input.mouse;
  state.seen_mouse = true;
  if (moved && state.hovered >= 0) state.selected = state.hovered;
  if (n) {
    // Wrap, because a row of three shouldn't have dead ends.
    if (input.left) state.selected = (state.selected + n - 1) % n;
    if (input.right) state.selected = (state.selected + 1) % n;
  }

  if (input.cancel && spec.escape_cancels) {
    out.status = Status::Cancelled;
    out.choice = spec.cancel_choice;
  } else if (input.mouse_pressed && state.hovered >= 0) {
    out.status = Status::Chosen;
    out.choice = state.hovered;
    state.selected = state.hovered;
  } else if (input.mouse_pressed && spec.dismiss_on_backdrop &&
             !contains(out.layout.panel, input.mouse)) {
    out.status = Status::Cancelled;
    out.choice = spec.cancel_choice;
  } else if (input.accept && n) {
    out.status = Status::Chosen;
    out.choice = state.selected;
  }

  // --- draw ------------------------------------------------------------
  // Drawn even on the frame it closes: the caller decides what the next
  // frame looks like, and a panel that vanishes a frame early reads as the
  // click having missed.
  const Font font = detail::font_of(style);
  draw_rectangle(bounds, style.backdrop);
  draw_rectangle_rounded_px(out.layout.panel, 14.f, style.panel);
  draw_rectangle_rounded_lines_px(out.layout.panel, 14.f, 2.f, style.border);
  {
    const auto &p = out.layout.panel;
    ScopedScissor clip(static_cast<int>(p.x), static_cast<int>(p.y),
                       static_cast<int>(p.width), static_cast<int>(p.height));
    if (!spec.title.empty())
      draw_text_ex(font, spec.title.c_str(),
                   {p.x + style.padding, out.layout.title_y},
                   style.title_size, 1.f, style.text);
    float y = out.layout.body_y;
    for (const auto &line : out.layout.body_lines) {
      draw_text_ex(font, line.c_str(), {p.x + style.padding, y},
                   style.body_size, 1.f, style.text);
      y += style.body_size + 6.f;
    }
    for (int i = 0; i < n; ++i) {
      const auto r = out.layout.choices[static_cast<size_t>(i)];
      const bool on = i == state.selected;
      draw_rectangle_rounded_px(r, 9.f, on ? style.selected : style.choice);
      draw_rectangle_rounded_lines_px(r, 9.f, on ? 3.f : 1.5f, style.border);
      const auto &label = spec.choices[static_cast<size_t>(i)];
      const float w =
          measure_text(font, label.c_str(), style.choice_size, 1.f).x;
      draw_text_ex(font, label.c_str(),
                   {r.x + (r.width - w) * 0.5f,
                    r.y + (r.height - style.choice_size) * 0.5f},
                   style.choice_size, 1.f,
                   on ? style.selected_text : style.text);
    }
  }
  return out;
}

inline Result row(State &state, const Spec &spec, RectangleType bounds,
                  const Style &style = {}) {
  return row(state, spec, bounds, read_input(), style);
}

} // namespace afterhours::immediate_modal

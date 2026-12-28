#pragma once

// The inspector, drawn over the game.
//
// Direct draw rather than imm widgets on purpose: a debug panel must work
// in a game that never adopted the UI plugin, and it must not enter the
// game's focus order. Input arrives as a small struct so the host decides
// what toggles it and tests can drive it without a window; poll_input() is
// the usual wiring.

#include <optional>
#include <string>
#include <vector>

#include "../../drawing_helpers.h"
#include "../../graphics.h"
#include "../inspector.h"
#include "../key_codes.h"
#include "theme.h"

namespace afterhours::inspector {

struct PanelInput {
  std::optional<Vector2Type> click;
  std::string typed;
  bool backspace = false;
  bool enter = false;
  bool escape = false;
};

inline PanelInput poll_input() {
  PanelInput in;
  if (graphics::is_mouse_button_pressed(0))
    in.click = graphics::get_mouse_position();
  while (const int c = graphics::get_char_pressed())
    if (c >= 32 && c < 127) in.typed.push_back(static_cast<char>(c));
  in.backspace = graphics::is_key_pressed(keys::BACKSPACE);
  in.enter = graphics::is_key_pressed(keys::ENTER);
  in.escape = graphics::is_key_pressed(keys::ESCAPE);
  return in;
}

struct Panel {
  RectangleType rect{500, 16, 284, 468};
  // Assign the game's theme when it has one; the defaults are the dark
  // debug panel a game with no UI plugin still gets.
  ui::Theme theme;
  float row_height = 26.f;
  std::optional<std::pair<std::string, std::string>> editing;
  std::string buffer;
  std::string error;

  // Returns true when an edit landed this frame.
  bool draw(Inspector &inspector, EntityCollection &world, const Font font,
            const PanelInput &input = {}) {
    if (!inspector.enabled)
      return false;
    bool landed = false;
    draw_rectangle_rounded_px(rect, 12.f,
                              colors::set_opacity(theme.background, 238));
    const float x = rect.x + 16.f;
    float y = rect.y + 14.f;
    const Color ink = theme.font;
    const Color muted = theme.font_muted;
    const Color heading =
        colors::ensure_contrast(theme.accent, theme.background, 4.5f);
    const Color problem =
        colors::ensure_contrast(theme.error, theme.background, 4.5f);
    const Color watched =
        colors::ensure_contrast(theme.success, theme.background, 4.5f);
    const Tree tree = inspector.tree(world);
    draw_text_ex(font,
                 tree.entity >= 0
                     ? ("Entity " + std::to_string(tree.entity)).c_str()
                     : "Nothing selected",
                 {x, y}, 22.f, 1.f, ink);
    y += 36.f;

    std::string component;
    for (const Row &row : tree.rows) {
      if (row.component != component) {
        component = row.component;
        draw_text_ex(font, component.c_str(), {x, y}, 17.f, 1.f,
                     heading);
        y += row_height;
      }
      const RectangleType line{rect.x + 8.f, y - 3.f, rect.width - 16.f,
                               row_height};
      const bool active =
          editing && editing->first == row.component &&
          editing->second == row.field;
      if (active)
        draw_rectangle_rounded_px(line, 6.f, theme.secondary);
      draw_text_ex(font, row.field.c_str(), {x + 10.f, y}, 17.f, 1.f, muted);
      const std::string shown = active ? buffer + "|" : row.value;
      draw_text_ex(font, shown.c_str(), {rect.x + 150.f, y}, 17.f, 1.f,
                   row.read_only ? muted : ink);
      if (input.click && !row.read_only &&
          input.click->x >= line.x && input.click->x <= line.x + line.width &&
          input.click->y >= line.y && input.click->y <= line.y + line.height) {
        if (row.kind == Kind::Bool) {
          landed = inspector.edit(world, row.component, row.field,
                                  row.value == "true" ? "false" : "true");
          editing.reset();
        } else {
          editing = std::pair{row.component, row.field};
          buffer = row.value;
          error.clear();
        }
      }
      y += row_height;
      if (y > rect.y + rect.height - 90.f)
        break;
    }
    if (tree.unregistered_components > 0) {
      draw_text_ex(font,
                   (std::to_string(tree.unregistered_components) +
                    " undescribed component(s)")
                       .c_str(),
                   {x, y + 4.f}, 15.f, 1.f, muted);
      y += row_height;
    }

    if (editing) {
      buffer += input.typed;
      if (input.backspace && !buffer.empty())
        buffer.pop_back();
      if (input.escape) {
        editing.reset();
        error.clear();
      } else if (input.enter) {
        if (inspector.edit(world, editing->first, editing->second, buffer)) {
          landed = true;
          editing.reset();
          error.clear();
        } else {
          error = "not a value that field takes";
        }
      }
    }
    if (!error.empty())
      draw_text_ex(font, error.c_str(), {x, rect.y + rect.height - 78.f},
                   15.f, 1.f, problem);

    // The watch list is pinned under the tree: the numbers you opened the
    // inspector to see stay visible while you click other entities.
    float watch_y = rect.y + rect.height - 56.f;
    if (!inspector.watches.empty())
      draw_text_ex(font, "Watch", {x, watch_y - 22.f}, 15.f, 1.f, muted);
    for (const Watch &w : inspector.watches) {
      const auto value =
          inspector.value_of(world, w.entity, w.component, w.field);
      draw_text_ex(font,
                   (w.component + "." + w.field + "  " +
                    (value ? *value : std::string("-")))
                       .c_str(),
                   {x, watch_y}, 16.f, 1.f, watched);
      watch_y += 20.f;
    }
    return landed;
  }
};

} // namespace afterhours::inspector

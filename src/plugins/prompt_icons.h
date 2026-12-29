#pragma once

// Controller prompts that look like the controller in the player's hands.
//
// The library used to answer every pad with Xbox asset names ("TODO for now
// just use the xbox ones") and a Windows key on a Mac. Two halves here:
// names, for games with an icon atlas of their own, and a vector drawing
// for games without one -- PlayStation shapes are shapes, so they draw
// exactly; Xbox and Switch face buttons are letters in their colours;
// Command is drawn, because the bundled face has no U+2318 glyph.
//
// Button codes are raylib's GamepadButton numbering, which the sokol and
// none input backends already mirror.

#include <algorithm>
#include <cctype>
#include <string>
#include <string_view>

#include "../drawing_helpers.h"

namespace afterhours {
namespace prompt_icons {

enum struct ControllerKind { Xbox, PlayStation, Switch, Generic };

inline ControllerKind kind_from_name(std::string_view name) {
  std::string lower;
  for (char c : name)
    lower += char(std::tolower((unsigned char)c));
  const auto has = [&](std::string_view needle) {
    return lower.find(needle) != std::string::npos;
  };
  if (has("dualsense") || has("dualshock") || has("playstation") ||
      has("sony") || has("ps4") || has("ps5") || has("wireless controller"))
    return ControllerKind::PlayStation;
  if (has("nintendo") || has("switch") || has("joy-con") || has("joycon") ||
      has("pro controller"))
    return ControllerKind::Switch;
  if (has("xbox") || has("xinput") || has("microsoft"))
    return ControllerKind::Xbox;
  return ControllerKind::Generic;
}

// 1..17, raylib order. Switch face buttons really are swapped against
// Xbox: the bottom button is B, the right one A.
inline std::string name_for_button(int button, ControllerKind kind) {
  static constexpr const char *common[] = {
      "Unknown", "D-Pad Up", "D-Pad Right", "D-Pad Down", "D-Pad Left"};
  if (button >= 0 && button <= 4)
    return common[button];
  const char *face[4];
  const char *rest[9];
  switch (kind) {
  case ControllerKind::PlayStation: {
    const char *f[] = {"Triangle", "Circle", "Cross", "Square"};
    const char *r[] = {"L1", "L2", "R1", "R2", "Create",
                       "PS", "Options", "L3", "R3"};
    std::copy(f, f + 4, face);
    std::copy(r, r + 9, rest);
    break;
  }
  case ControllerKind::Switch: {
    const char *f[] = {"X", "A", "B", "Y"};
    const char *r[] = {"L", "ZL", "R", "ZR", "Minus",
                       "Home", "Plus", "Left Stick", "Right Stick"};
    std::copy(f, f + 4, face);
    std::copy(r, r + 9, rest);
    break;
  }
  default: {
    const char *f[] = {"Y", "B", "A", "X"};
    const char *r[] = {"LB", "LT", "RB", "RT", "View",
                       "Guide", "Menu", "Left Stick", "Right Stick"};
    std::copy(f, f + 4, face);
    std::copy(r, r + 9, rest);
    break;
  }
  }
  if (button >= 5 && button <= 8)
    return face[button - 5];
  if (button >= 9 && button <= 17)
    return rest[button - 9];
  return "Button " + std::to_string(button);
}

// Atlas names in the convention the Xbox ones already used, so a game
// adding PlayStation art names its files the obvious thing.
inline std::string icon_for_button(int button, ControllerKind kind) {
  const std::string prefix = kind == ControllerKind::PlayStation ? "ps_"
                             : kind == ControllerKind::Switch    ? "switch_"
                                                                 : "xbox_";
  static constexpr const char *dpad[] = {"dpad_up", "dpad_right", "dpad_down",
                                         "dpad_left"};
  if (button >= 1 && button <= 4)
    return prefix + dpad[button - 1];
  if (kind == ControllerKind::PlayStation) {
    static constexpr const char *names[] = {
        "triangle", "circle", "cross", "square", "l1", "l2", "r1",
        "r2", "create", "ps", "options", "l3", "r3"};
    if (button >= 5 && button <= 17)
      return prefix + names[button - 5];
  }
  if (button >= 5 && button <= 8) {
    std::string letter = name_for_button(button, kind);
    letter[0] = char(std::tolower((unsigned char)letter[0]));
    return prefix + "button_color_" + letter;
  }
  static constexpr const char *names[] = {"button_lb", "button_lt", "button_rb",
                                          "button_rt", "button_view", "guide",
                                          "button_menu", "stick_left",
                                          "stick_right"};
  if (button >= 9 && button <= 17)
    return prefix + names[button - 9];
  return prefix + "button_" + std::to_string(button);
}

inline std::string icon_for_super_key(bool macos) {
  return macos ? "keyboard_command" : "keyboard_win";
}

// The Command looped square, drawn: four loops and the square between.
inline void draw_command_symbol(RectangleType r, Color color,
                                float thickness = 2.f) {
  const float loop = std::min(r.width, r.height) * 0.22f;
  const float x0 = r.x + loop, x1 = r.x + r.width - loop;
  const float y0 = r.y + loop, y1 = r.y + r.height - loop;
  for (Vector2Type c : {Vector2Type{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}})
    draw_circle_lines_v(c, loop, color);
  (void)thickness;
  draw_line_ex({x0, y0 - loop}, {x1, y0 - loop}, thickness, color);
  draw_line_ex({x1 + loop, y0}, {x1 + loop, y1}, thickness, color);
  draw_line_ex({x1, y1 + loop}, {x0, y1 + loop}, thickness, color);
  draw_line_ex({x0 - loop, y1}, {x0 - loop, y0}, thickness, color);
}

// One prompt, centred in `r`. Face buttons get their shape or letter;
// everything else gets its short name in a pill, which is what an atlas
// would have shown anyway.
inline void draw_prompt_icon(int button, ControllerKind kind, RectangleType r,
                             Color ink = Color{240, 244, 250, 255},
                             Color plate = Color{32, 38, 52, 255}) {
  const float s = std::min(r.width, r.height);
  const Vector2Type c{r.x + r.width / 2.f, r.y + r.height / 2.f};
  draw_circle_v(c, s / 2.f, plate);
  const float t = std::max(2.f, s * 0.07f);
  const float g = s * 0.24f; // glyph half-size
  if (kind == ControllerKind::PlayStation && button >= 5 && button <= 8) {
    const Color colours[] = {Color{64, 224, 178, 255}, Color{255, 99, 105, 255},
                             Color{110, 160, 255, 255}, Color{255, 150, 200, 255}};
    const Color colour = colours[button - 5];
    if (button == 5) { // triangle
      draw_line_ex({c.x, c.y - g}, {c.x + g, c.y + g * 0.8f}, t, colour);
      draw_line_ex({c.x + g, c.y + g * 0.8f}, {c.x - g, c.y + g * 0.8f}, t, colour);
      draw_line_ex({c.x - g, c.y + g * 0.8f}, {c.x, c.y - g}, t, colour);
    } else if (button == 6) { // circle
      draw_circle_lines_v(c, g, colour);
    } else if (button == 7) { // cross
      draw_line_ex({c.x - g, c.y - g}, {c.x + g, c.y + g}, t, colour);
      draw_line_ex({c.x + g, c.y - g}, {c.x - g, c.y + g}, t, colour);
    } else { // square
      draw_rectangle_outline({c.x - g, c.y - g, g * 2, g * 2}, colour, t);
    }
    return;
  }
  if (button >= 1 && button <= 4) { // d-pad arrow
    const Vector2Type dir = button == 1   ? Vector2Type{0, -1}
                            : button == 2 ? Vector2Type{1, 0}
                            : button == 3 ? Vector2Type{0, 1}
                                          : Vector2Type{-1, 0};
    const Vector2Type side{-dir.y, dir.x};
    draw_triangle({c.x + dir.x * g, c.y + dir.y * g},
                  {c.x - dir.x * g * 0.7f + side.x * g * 0.8f,
                   c.y - dir.y * g * 0.7f + side.y * g * 0.8f},
                  {c.x - dir.x * g * 0.7f - side.x * g * 0.8f,
                   c.y - dir.y * g * 0.7f - side.y * g * 0.8f},
                  ink);
    return;
  }
  std::string label = name_for_button(button, kind);
  if (label == "Left Stick") label = "LS";
  if (label == "Right Stick") label = "RS";
  Color colour = ink;
  if (kind == ControllerKind::Xbox && button >= 5 && button <= 8) {
    const Color colours[] = {Color{255, 210, 64, 255}, Color{255, 99, 105, 255},
                             Color{110, 230, 140, 255}, Color{110, 160, 255, 255}};
    colour = colours[button - 5];
  }
  const float size = label.size() <= 1   ? s * 0.55f
                     : label.size() <= 3 ? s * 0.36f
                                         : s * 0.24f;
  draw_text_centered(get_default_font(), label.c_str(), c.x, c.y - size / 2.f,
                     size, colour);
}

} // namespace prompt_icons
} // namespace afterhours

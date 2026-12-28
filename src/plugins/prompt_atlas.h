#pragma once

// Key and gamepad prompts as texture regions, with text always attached.
//
// `input::icon_for_key` answers a sprite name and stops there, so a game
// still had to vendor art, build a name registry, and write its own
// fallback for anything missing. An `Atlas` is that registry: register
// regions of a sheet you loaded, by key code, button code, or the icon
// name your manifest uses, and resolution hands back the texture and
// source rect, or no sprite and the text to draw instead. Nothing here
// invents new names. Name lookups go through `icon_for_key` and
// `icon_for_button`, so richer controller families slot in by registering
// their names and asking `name()` for them.
//
// Games without art can call `generate()`. It draws every key and button
// into a render target at runtime and uploads the result as an ordinary
// texture, so the library ships no image and there's no licence to track.
// The gamepad art is positional on purpose: a highlighted d-pad arm or
// face position doesn't pretend to know which pad the player holds.

#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>

#include "../drawing_helpers.h"
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
#include "../graphics.h"
#endif
#include "../warn_once.h"
#include "input_prompts.h"

namespace afterhours {
namespace prompt_atlas {

namespace detail {
template <typename Button = input::GamepadButton>
int code_of(Button button) {
  if constexpr (std::is_enum_v<Button>)
    return static_cast<int>(button);
  else
    return button.value;
}
template <typename Button = input::GamepadButton>
Button button_of(int code) {
  if constexpr (std::is_enum_v<Button>)
    return static_cast<Button>(code);
  else
    return Button(code);
}
} // namespace detail

struct Sprite {
  TextureType texture{};
  RectangleType source{};
};

struct Resolved {
  std::optional<Sprite> sprite;
  std::string text;
};

class Atlas {
public:
  Atlas() = default;
  explicit Atlas(TextureType texture) : borrowed(texture) {}
  Atlas(const Atlas &) = delete;
  Atlas &operator=(const Atlas &) = delete;
  Atlas(Atlas &&) = default;
  Atlas &operator=(Atlas &&) = default;

  [[nodiscard]] TextureType texture() const {
    return owned.valid() ? owned.handle : borrowed;
  }
  [[nodiscard]] bool valid() const {
    const TextureType tex = texture();
    return tex.width > 0 && tex.height > 0;
  }
  [[nodiscard]] std::size_t size() const {
    return key_regions.size() + button_regions.size() + name_regions.size();
  }

  bool add_key(int key, RectangleType source) {
    return add(key_regions, key, source);
  }
  bool add_button(int button, RectangleType source) {
    return add(button_regions, button, source);
  }
  bool add_name(std::string_view icon, RectangleType source) {
    if (icon.empty() || !usable(source))
      return false;
    return name_regions.emplace(std::string(icon), source).second;
  }

  // A code entry wins over a name entry, since the code says exactly which
  // control this is while a name may cover a whole family.
  [[nodiscard]] Resolved key(int code) const {
    Resolved out{std::nullopt, input_prompts::key_label(code)};
    if (auto it = key_regions.find(code); it != key_regions.end())
      out.sprite = Sprite{texture(), it->second};
    else
      out.sprite = by_icon_name(icon_name_for_key(code));
    return out;
  }

  [[nodiscard]] Resolved button(int code) const {
    Resolved out{std::nullopt,
                 input_prompts::format_binding(detail::button_of(code))};
    if (auto it = button_regions.find(code); it != button_regions.end())
      out.sprite = Sprite{texture(), it->second};
    else
      out.sprite = by_icon_name(icon_name_for_button(code));
    return out;
  }

  [[nodiscard]] Resolved name(std::string_view icon,
                              std::string_view fallback = {}) const {
    return {by_icon_name(icon),
            fallback.empty() ? std::string(icon) : std::string(fallback)};
  }

  // A chord with modifiers, a stick, and a mouse axis have no honest single
  // sprite, so they resolve to their text. Drawing "S" for Ctrl+S would
  // advertise a control that doesn't do the thing.
  [[nodiscard]] Resolved
  binding(const input::AnyInput &value) const {
    if (const auto *chord = std::get_if<input::KeyChord>(&value)) {
      if (chord->required_modifiers == 0)
        return key(chord->key);
    } else if (value.index() == 2) {
      return button(detail::code_of(std::get<2>(value)));
    }
    return {std::nullopt, input_prompts::format_binding(value)};
  }

  [[nodiscard]] Resolved
  prompt(const input_prompts::Prompt &value) const {
    Resolved out = binding(value.binding);
    out.text = value.label;
    return out;
  }

private:
  template <typename Map, typename Key>
  bool add(Map &map, Key code, RectangleType source) {
    if (!usable(source))
      return false;
    return map.emplace(code, source).second;
  }

  [[nodiscard]] bool usable(RectangleType source) const {
    if (!valid() || source.width <= 0.f || source.height <= 0.f ||
        source.x < 0.f || source.y < 0.f)
      return false;
    const TextureType tex = texture();
    return source.x + source.width <= static_cast<float>(tex.width) + 0.5f &&
           source.y + source.height <= static_cast<float>(tex.height) + 0.5f;
  }

  [[nodiscard]] std::optional<Sprite>
  by_icon_name(std::string_view icon) const {
    if (icon.empty())
      return std::nullopt;
    auto it = name_regions.find(icon);
    if (it == name_regions.end())
      return std::nullopt;
    return Sprite{texture(), it->second};
  }

  static std::string icon_name_for_key(int code) {
#ifdef AFTER_HOURS_USE_RAYLIB
    return code > 0 ? input::icon_for_key(code) : std::string{};
#else
    (void)code;
    return {};
#endif
  }
  static std::string icon_name_for_button(int code) {
#ifdef AFTER_HOURS_USE_RAYLIB
    return code > 0 ? input::icon_for_button(detail::button_of(code)) : std::string{};
#else
    (void)code;
    return {};
#endif
  }

  OwnedTexture owned;
  TextureType borrowed{};
  std::map<int, RectangleType> key_regions;
  std::map<int, RectangleType> button_regions;
  std::map<std::string, RectangleType, std::less<>> name_regions;

  friend std::optional<Atlas> generate(struct Style);
};

struct Style {
  std::optional<Font> font;
  Color cap{238, 240, 245, 255};
  Color edge{150, 158, 172, 255};
  Color text{28, 34, 46, 255};
  Color accent{37, 99, 235, 255};
  Color quiet{196, 202, 214, 255};
};

namespace detail {

inline constexpr std::array<int, 96> ALL_KEYS = {{
    keys::SPACE, keys::APOSTROPHE, keys::COMMA, keys::MINUS, keys::PERIOD,
    keys::SLASH, keys::ZERO, keys::ONE, keys::TWO, keys::THREE, keys::FOUR,
    keys::FIVE, keys::SIX, keys::SEVEN, keys::EIGHT, keys::NINE,
    keys::SEMICOLON, keys::EQUAL, keys::A, keys::B, keys::C, keys::D,
    keys::E, keys::F, keys::G, keys::H, keys::I, keys::J, keys::K, keys::L,
    keys::M, keys::N, keys::O, keys::P, keys::Q, keys::R, keys::S, keys::T,
    keys::U, keys::V, keys::W, keys::X, keys::Y, keys::Z,
    keys::LEFT_BRACKET, keys::BACKSLASH, keys::RIGHT_BRACKET, keys::GRAVE,
    keys::ESCAPE, keys::ENTER, keys::TAB, keys::BACKSPACE, keys::INSERT,
    keys::DELETE_KEY, keys::RIGHT, keys::LEFT, keys::DOWN, keys::UP,
    keys::PAGE_UP, keys::PAGE_DOWN, keys::HOME, keys::END, keys::CAPS_LOCK,
    keys::SCROLL_LOCK, keys::NUM_LOCK, keys::PRINT_SCREEN, keys::PAUSE,
    keys::F1, keys::F2, keys::F3, keys::F4, keys::F5, keys::F6, keys::F7,
    keys::F8, keys::F9, keys::F10, keys::F11, keys::F12, keys::KP_0,
    keys::KP_1, keys::KP_2, keys::KP_3, keys::KP_4, keys::KP_5, keys::KP_6,
    keys::KP_7, keys::KP_8, keys::KP_9, keys::KP_DECIMAL, keys::KP_DIVIDE,
    keys::KP_MULTIPLY, keys::KP_SUBTRACT, keys::KP_ADD, keys::KP_ENTER,
    keys::KP_EQUAL,
}};
inline constexpr std::array<int, 9> MODIFIER_KEYS = {{
    keys::LEFT_SHIFT, keys::LEFT_CONTROL, keys::LEFT_ALT, keys::LEFT_SUPER,
    keys::RIGHT_SHIFT, keys::RIGHT_CONTROL, keys::RIGHT_ALT,
    keys::RIGHT_SUPER, keys::KB_MENU,
}};

inline std::string cap_label(int key) {
  switch (key) {
  case keys::LEFT_SHIFT: return "L Shift";
  case keys::RIGHT_SHIFT: return "R Shift";
  case keys::LEFT_CONTROL: return "L Ctrl";
  case keys::RIGHT_CONTROL: return "R Ctrl";
  case keys::LEFT_ALT: return "L Alt";
  case keys::RIGHT_ALT: return "R Alt";
  case keys::LEFT_SUPER: return "L Super";
  case keys::RIGHT_SUPER: return "R Super";
  case keys::PRINT_SCREEN: return "PrtSc";
  case keys::SCROLL_LOCK: return "Scroll";
  case keys::CAPS_LOCK: return "Caps";
  case keys::NUM_LOCK: return "Num";
  case keys::BACKSPACE: return "Back";
  case keys::DELETE_KEY: return "Del";
  case keys::PAGE_UP: return "PgUp";
  case keys::PAGE_DOWN: return "PgDn";
  default: break;
  }
  if (key >= keys::KP_0 && key <= keys::KP_EQUAL) {
    std::string label = input_prompts::key_label(key);
    if (label.starts_with("Keypad "))
      return "KP " + label.substr(7);
    return label;
  }
  return input_prompts::key_label(key);
}

inline void arrow(Vector2Type center, float size, int direction, Color color) {
  const float x = center.x, y = center.y;
  if (direction == 0)
    draw_triangle({x, y - size}, {x - size, y + size * 0.7f},
                  {x + size, y + size * 0.7f}, color);
  else if (direction == 1)
    draw_triangle({x + size, y}, {x - size * 0.7f, y - size},
                  {x - size * 0.7f, y + size}, color);
  else if (direction == 2)
    draw_triangle({x, y + size}, {x + size, y - size * 0.7f},
                  {x - size, y - size * 0.7f}, color);
  else
    draw_triangle({x - size, y}, {x + size * 0.7f, y + size},
                  {x + size * 0.7f, y - size}, color);
}

} // namespace detail

// Draws every key in key_codes.h plus buttons 1..17 into one texture.
// Call it after graphics init and after loading a font on sokol, which has
// no bundled default face; without measurable text it refuses rather than
// handing back blank keycaps. Cells are generous, but each source rect is
// trimmed to the art, so a wide Enter and a square W keep their shapes.
inline std::optional<Atlas> generate(Style style = {}) {
#if defined(AFTER_HOURS_USE_RAYLIB) || defined(AFTER_HOURS_SOKOL)
  const Font font = style.font.value_or(get_default_font());
  constexpr float FONT_SIZE = 30.f;
  if (measure_text(font, "W", FONT_SIZE, 1.f).x <= 0.f) {
    log_error("prompt_atlas::generate: no measurable font; load one first "
              "or pass Style::font");
    return std::nullopt;
  }
  constexpr int CELL_W = 192, CELL_H = 80, COLUMNS = 8;
  constexpr int KEY_COUNT =
      static_cast<int>(detail::ALL_KEYS.size() + detail::MODIFIER_KEYS.size());
  constexpr int COUNT = KEY_COUNT + 17;
  constexpr int ROWS = (COUNT + COLUMNS - 1) / COLUMNS;
  RenderTarget target;
  target.ensure(CELL_W * COLUMNS, CELL_H * ROWS);
  if (!target.valid())
    return std::nullopt;

  std::array<RectangleType, COUNT> rects{};
  int index = 0;
  const auto cell = [&](int i) {
    return Vector2Type{static_cast<float>(i % COLUMNS * CELL_W),
                       static_cast<float>(i / COLUMNS * CELL_H)};
  };

  begin_texture_mode(target.rt);
  graphics::clear_background(Color{0, 0, 0, 0});
  const auto draw_key = [&](int key) {
    const Vector2Type origin = cell(index);
    const bool is_arrow = key == keys::UP || key == keys::RIGHT ||
                          key == keys::DOWN || key == keys::LEFT;
    const std::string label = detail::cap_label(key);
    const float text_w =
        is_arrow ? 30.f : measure_text(font, label.c_str(), FONT_SIZE, 1.f).x;
    const float width = std::clamp(text_w + 36.f, 64.f, CELL_W - 8.f);
    const RectangleType cap{origin.x + (CELL_W - width) / 2.f, origin.y + 8.f,
                            width, 64.f};
    draw_rectangle_rounded_px(RectangleType{cap.x, cap.y + 4.f, cap.width, cap.height},
                              12.f, style.edge);
    draw_rectangle_rounded_px(cap, 12.f, style.cap);
    if (is_arrow) {
      const int direction = key == keys::UP ? 0 : key == keys::RIGHT ? 1
                            : key == keys::DOWN ? 2 : 3;
      detail::arrow({cap.x + cap.width / 2.f, cap.y + 32.f}, 14.f, direction,
                    style.text);
    } else {
      draw_text_centered(font, label.c_str(), cap.x + cap.width / 2.f,
                         cap.y + 17.f, FONT_SIZE, style.text);
    }
    rects[static_cast<size_t>(index++)] =
        RectangleType{cap.x, cap.y, cap.width, cap.height + 4.f};
  };
  for (int key : detail::ALL_KEYS)
    draw_key(key);
  for (int key : detail::MODIFIER_KEYS)
    draw_key(key);

  const auto pill = [&](const char *label, float width = 76.f) {
    const Vector2Type origin = cell(index);
    const RectangleType cap{origin.x + (CELL_W - width) / 2.f, origin.y + 14.f,
                            width, 52.f};
    draw_rectangle_rounded_px(cap, 26.f, style.cap);
    draw_rectangle_rounded_lines_px(cap, 26.f, 3.f, style.edge);
    draw_text_centered(font, label, cap.x + cap.width / 2.f, cap.y + 11.f,
                       FONT_SIZE, style.text);
    rects[static_cast<size_t>(index++)] = cap;
  };
  for (int button = 1; button <= 17; button++) {
    const Vector2Type origin = cell(index);
    const Vector2Type center{origin.x + CELL_W / 2.f, origin.y + 40.f};
    if (button <= 4) {
      draw_rectangle_rounded_px(RectangleType{center.x - 13.f, center.y - 34.f, 26.f, 68.f},
                                6.f, style.quiet);
      draw_rectangle_rounded_px(RectangleType{center.x - 34.f, center.y - 13.f, 68.f, 26.f},
                                6.f, style.quiet);
      const Vector2Type arms[4] = {{center.x, center.y - 22.f},
                                   {center.x + 22.f, center.y},
                                   {center.x, center.y + 22.f},
                                   {center.x - 22.f, center.y}};
      draw_circle_v(arms[button - 1], 12.f, style.accent);
      detail::arrow(arms[button - 1], 7.f, button - 1, Color{255, 255, 255, 255});
      rects[static_cast<size_t>(index++)] =
          RectangleType{center.x - 36.f, center.y - 36.f, 72.f, 72.f};
    } else if (button <= 8) {
      const Vector2Type spots[4] = {{center.x, center.y - 22.f},
                                    {center.x + 22.f, center.y},
                                    {center.x, center.y + 22.f},
                                    {center.x - 22.f, center.y}};
      for (int i = 0; i < 4; i++)
        draw_circle_v(spots[i], 13.f, i == button - 5 ? style.accent : style.quiet);
      rects[static_cast<size_t>(index++)] =
          RectangleType{center.x - 36.f, center.y - 36.f, 72.f, 72.f};
    } else if (button <= 12) {
      const char *labels[4] = {"L1", "L2", "R1", "R2"};
      pill(labels[button - 9]);
    } else if (button <= 15) {
      const char *labels[3] = {"View", "Home", "Menu"};
      pill(labels[button - 13], 92.f);
    } else {
      draw_circle_v(center, 32.f, style.cap);
      draw_circle_lines_v(center, 32.f, style.edge);
      draw_circle_v(center, 23.f, style.quiet);
      draw_text_centered(font, button == 16 ? "L" : "R", center.x,
                         center.y - 15.f, FONT_SIZE, style.text);
      rects[static_cast<size_t>(index++)] =
          RectangleType{center.x - 34.f, center.y - 34.f, 68.f, 68.f};
    }
  }
  end_texture_mode();

  auto pixels = capture_render_texture_rgba(target.rt);
  target.reset();
  if (!pixels)
    return std::nullopt;
  Atlas atlas;
  atlas.owned = OwnedTexture::from_rgba(pixels->pixels, pixels->width,
                                         pixels->height);
  if (!atlas.valid())
    return std::nullopt;
  int i = 0;
  for (int key : detail::ALL_KEYS)
    atlas.add_key(key, rects[static_cast<size_t>(i++)]);
  for (int key : detail::MODIFIER_KEYS)
    atlas.add_key(key, rects[static_cast<size_t>(i++)]);
  for (int button = 1; button <= 17; button++)
    atlas.add_button(button, rects[static_cast<size_t>(i++)]);
  return atlas;
#else
  (void)style;
  warn_once(0, "@notimplemented prompt_atlas::generate on this backend (no "
               "raylib/sokol render texture); register a sheet or use text");
  return std::nullopt;
#endif
}

} // namespace prompt_atlas
} // namespace afterhours

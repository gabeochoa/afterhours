#pragma once

// Directional closed captions for sound_system. Attach the queue once and
// every captioned sound the game already registered shows up on its own:
//
//   closed_captions::attach();
//   sounds.set_caption("chirp", "[birdsong]", 2.6f);
//   closed_captions::draw(width, height);   // once a frame, screen space
//
// Repeats merge into "[birdsong] x3" instead of stacking, music can't push
// an important sound off screen, and a positional play gets a chevron
// pointing left, right, ahead or behind the listener. Games can also push
// captions for sounds they play themselves, which is how cartographer's
// sound_captions.h channel calls map onto this.

#include <algorithm>
#include <bitset>
#include <chrono>
#include <cstddef>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../drawing_helpers.h"
#include "math3d.h"
#include "sound_system.h"

namespace afterhours {
namespace closed_captions {

enum class Direction { None, Left, Right, Ahead, Behind };

struct Config {
  float min_duration = 1.2f; // a blink isn't readable
  float max_duration = 6.f;
  std::size_t max_visible = 4;
  std::size_t max_queued = 8;
  float near_distance = 1.25f; // closer than this, direction means nothing
};

struct Entry {
  std::string channel;
  std::string text;
  std::optional<Vector3Type> position;
  int count = 1;
  float priority = 1.f;
  float shown_at = 0.f;
  float expires_at = 0.f;

  [[nodiscard]] std::string display_text() const {
    return count > 1 ? std::format("{} x{}", text, count) : text;
  }
};

struct Queue {
  Config config;
  bool enabled = true; // the game's captions setting, mirrored here

  Queue() = default;
  explicit Queue(Config cfg) : config(cfg) {}

  // Seconds. Tests inject a fake clock; a game with a pausable clock
  // should hand that in too, so captions don't age through a pause menu.
  void set_clock(std::function<float()> fn) { clock = std::move(fn); }

  [[nodiscard]] float now() const {
    return clock ? clock()
                 : std::chrono::duration<float>(
                       std::chrono::steady_clock::now().time_since_epoch())
                       .count();
  }

  void clear() { entries.clear(); }

  // False when the queue is off, the text is empty, or a full queue holds
  // nothing this caption outranks. Ambience losing that contest is the point.
  bool push(std::string_view channel, std::string_view text,
            std::optional<Vector3Type> position = std::nullopt,
            float duration = 2.6f, float priority = 1.f) {
    if (!enabled || text.empty())
      return false;
    const float at = now();
    prune(at);
    const float held =
        std::clamp(duration, config.min_duration, config.max_duration);
    for (Entry &entry : entries) {
      if (entry.channel != channel)
        continue;
      if (entry.text != text) {
        // Same source, new sound: the breeze becoming a gust replaces the
        // line rather than counting as another breeze.
        entry.text = text;
        entry.count = 1;
        entry.shown_at = at;
        entry.expires_at = at + held;
      } else {
        entry.count++;
        entry.expires_at =
            std::min(std::max(entry.expires_at, at + held),
                     at + config.max_duration);
      }
      entry.position = position;
      entry.priority = std::max(entry.priority, priority);
      return true;
    }
    if (entries.size() >= config.max_queued) {
      auto weakest = std::min_element(
          entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
            return a.priority != b.priority ? a.priority < b.priority
                                            : a.expires_at < b.expires_at;
          });
      if (weakest == entries.end() || priority <= weakest->priority)
        return false;
      entries.erase(weakest);
    }
    entries.push_back(Entry{std::string(channel), std::string(text), position,
                            1, priority, at, at + held});
    return true;
  }

  // Everything still alive, important first. Entries past max_visible keep
  // ageing rather than waiting their turn: they name sounds that already
  // happened, so a late caption would describe the wrong moment.
  [[nodiscard]] std::vector<Entry> visible() {
    prune(now());
    std::vector<Entry> out = entries;
    std::sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) {
      return a.priority != b.priority ? a.priority > b.priority
                                      : a.shown_at > b.shown_at;
    });
    if (out.size() > config.max_visible)
      out.resize(config.max_visible);
    return out;
  }

  [[nodiscard]] std::size_t size() {
    prune(now());
    return entries.size();
  }

  // Substring over the live text, which is what expect_caption wants.
  [[nodiscard]] bool contains(std::string_view text) {
    prune(now());
    return std::any_of(entries.begin(), entries.end(), [&](const Entry &e) {
      return e.text.find(text) != std::string::npos;
    });
  }

private:
  std::vector<Entry> entries;
  std::function<float()> clock;

  void prune(float at) {
    std::erase_if(entries,
                  [&](const Entry &e) { return at >= e.expires_at; });
  }
};

inline Queue &queue() {
  static Queue shared;
  return shared;
}

// Wire a queue to sound_system. The sink holds the queue by reference, so an
// owned queue has to outlive the attachment; attach() with no argument uses
// the shared one and has no lifetime to think about.
inline void attach(Queue &target) {
  sound_system::SoundLibrary::get().set_caption_sink(
      [&target](const std::string &name,
                const sound_system::SoundLibrary::Caption &caption,
                std::optional<Vector3Type> position) {
        target.push(name, caption.text, position, caption.duration,
                    caption.priority);
      });
}

inline void attach() { attach(queue()); }

inline Direction direction_of(const Queue &target,
                              const sound_system::Listener &listener,
                              std::optional<Vector3Type> position) {
  if (!position)
    return Direction::None;
  const Vec3 to = vector3_subtract(*position, listener.position);
  const float distance = vector3_length(to);
  if (distance < target.config.near_distance)
    return Direction::None;
  // sound_system already owns the left/right convention, pan included, so
  // the chevron can't end up disagreeing with the ear.
  const float side = sound_system::spatial_gain(listener, *position,
                                                distance + 1.f)
                         .side;
  if (side < -0.34f)
    return Direction::Left;
  if (side > 0.34f)
    return Direction::Right;
  const float ahead = vector3_dot_product(
      vector3_scale(to, 1.f / distance), vector3_normalize(listener.forward));
  return ahead < -0.45f ? Direction::Behind : Direction::Ahead;
}

struct Style {
  float font_size = 18.f;
  float row_height = 34.f;
  float row_gap = 6.f;
  float bottom_margin = 48.f;
  Color background{20, 40, 32, 214};
  Color border{168, 148, 96, 214};
  Color text{244, 238, 218, 255};
  Color accent{242, 206, 118, 255};
};

inline Color faded(Color color, float fade) {
  color.a = static_cast<unsigned char>(static_cast<float>(color.a) *
                                       std::clamp(fade, 0.f, 1.f));
  return color;
}

inline void draw_chevron(Direction direction, float cx, float cy, float size,
                         Color color) {
  switch (direction) {
  case Direction::Left:
    draw_triangle({cx - size, cy}, {cx + size * 0.6f, cy + size * 0.8f},
                  {cx + size * 0.6f, cy - size * 0.8f}, color);
    break;
  case Direction::Right:
    draw_triangle({cx + size, cy}, {cx - size * 0.6f, cy - size * 0.8f},
                  {cx - size * 0.6f, cy + size * 0.8f}, color);
    break;
  case Direction::Ahead:
    draw_triangle({cx, cy - size * 0.85f}, {cx - size * 0.8f, cy + size * 0.65f},
                  {cx + size * 0.8f, cy + size * 0.65f}, color);
    break;
  case Direction::Behind:
    draw_triangle({cx, cy + size * 0.85f}, {cx + size * 0.8f, cy - size * 0.65f},
                  {cx - size * 0.8f, cy - size * 0.65f}, color);
    break;
  case Direction::None:
    break;
  }
}

// A plain draw helper rather than UI widgets: captions sit over a finished
// frame, and a game that wants themed widgets can read visible() instead.
inline void draw(Queue &target, float screen_width, float screen_height,
                 const sound_system::Listener &listener = sound_system::listener(),
                 Style style = {}) {
  if (!target.enabled)
    return;
  const std::vector<Entry> shown = target.visible();
  const float at = target.now();
  for (std::size_t i = 0; i < shown.size(); i++) {
    const Entry &entry = shown[i];
    const float fade = (entry.expires_at - at) / 0.35f;
    const Direction direction = direction_of(target, listener, entry.position);
    const std::string text = entry.display_text();
    const float chevron = direction == Direction::None ? 0.f : 22.f;
    const float width = measure_text(get_default_font(), text.c_str(),
                                     style.font_size, 1.f)
                                .x +
                        26.f + chevron;
    const float x = (screen_width - width) * 0.5f;
    const float y = screen_height - style.bottom_margin - style.row_height -
                    static_cast<float>(i) * (style.row_height + style.row_gap);
    const RectangleType pill{x, y, width, style.row_height};
    draw_rectangle_rounded(pill, 0.35f, 8, faded(style.background, fade),
                           std::bitset<4>().set());
    draw_rectangle_rounded_lines_ex(pill, 0.35f, 8, 1.f,
                                    faded(style.border, fade));
    float text_x = x + 13.f;
    if (direction == Direction::Right) {
      draw_chevron(direction, x + width - 16.f, y + style.row_height / 2, 6.2f,
                   faded(style.accent, fade));
    } else if (direction != Direction::None) {
      draw_chevron(direction, x + 16.f, y + style.row_height / 2, 6.2f,
                   faded(style.accent, fade));
      text_x += chevron;
    }
    draw_text(text.c_str(), text_x, y + (style.row_height - style.font_size) / 2,
              style.font_size, faded(style.text, fade));
  }
}

inline void draw(float screen_width, float screen_height, Style style = {}) {
  draw(queue(), screen_width, screen_height, sound_system::listener(), style);
}

} // namespace closed_captions
} // namespace afterhours

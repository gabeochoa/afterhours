#pragma once

// Directions are where light travels, not where the body sits.

#include <algorithm>
#include <cmath>
#include <vector>

#include "../ecs.h"
#include "../plugin.h"
#include "color.h"
#include "math3d.h"
#if !defined(AFTER_HOURS_USE_NONE) && !defined(AFTER_HOURS_USE_PSX)
#include "effects.h"
#endif
#if defined(AFTER_HOURS_ENABLE_E2E_TESTING)
#include <format>
#include <span>
#include <string>
#include <string_view>

#include "terminal/arguments.h"
#endif

namespace afterhours {

struct DayColors {
  Color sky_top{70, 130, 200, 255};
  Color sky_bottom{170, 205, 230, 255};
  Color sun{255, 245, 230, 255};
  Color moon{90, 110, 150, 255};
  Color ambient{110, 120, 140, 255};
  Color fog{135, 190, 230, 255};
};

struct DayKeyframe {
  float hour = 12.f;
  DayColors colors;
};

inline std::vector<DayKeyframe> default_day_keyframes() {
  const auto key = [](float hour, Color top, Color bottom, Color sun,
                      Color ambient, Color fog) {
    return DayKeyframe{hour, {top, bottom, sun, {90, 110, 150, 255}, ambient, fog}};
  };
  return {
      key(0.f, {8, 12, 32, 255}, {24, 32, 58, 255}, {0, 0, 0, 255},
          {34, 42, 66, 255}, {20, 28, 48, 255}),
      key(5.5f, {30, 40, 72, 255}, {90, 80, 90, 255}, {40, 30, 30, 255},
          {52, 58, 80, 255}, {70, 72, 90, 255}),
      key(7.f, {90, 130, 190, 255}, {250, 180, 120, 255}, {255, 190, 130, 255},
          {100, 100, 115, 255}, {220, 180, 150, 255}),
      key(12.f, {70, 130, 200, 255}, {170, 205, 230, 255}, {255, 245, 230, 255},
          {110, 120, 140, 255}, {135, 190, 230, 255}),
      key(17.5f, {80, 125, 190, 255}, {190, 200, 215, 255}, {255, 230, 200, 255},
          {105, 112, 130, 255}, {160, 180, 205, 255}),
      key(19.5f, {55, 65, 125, 255}, {245, 140, 85, 255}, {255, 160, 100, 255},
          {80, 78, 98, 255}, {200, 140, 115, 255}),
      key(21.f, {16, 22, 52, 255}, {50, 50, 82, 255}, {0, 0, 0, 255},
          {42, 50, 74, 255}, {36, 42, 66, 255}),
  };
}

struct TimeOfDay : BaseComponent {
  float hour = 12.f;
  int day = 1;
  float day_length_seconds = 600.f;
  float timescale = 1.f;
  bool paused = false;
  float sunrise = 6.f;
  float sunset = 20.f;
  std::vector<DayKeyframe> keyframes = default_day_keyframes();

  void set_hour(float value) { hour = wrap(value, 0.f, 24.f); }

  void advance(float dt) {
    if (paused || day_length_seconds <= 0.f) return;
    const float total =
        hour + dt * timescale * 24.f / day_length_seconds;
    day += static_cast<int>(std::floor(total / 24.f));
    set_hour(total);
  }

  [[nodiscard]] bool is_day() const {
    return hour >= sunrise && hour < sunset;
  }

  // 0 at sunrise, pi at sunset, continuous through the night.
  [[nodiscard]] float sun_angle() const {
    const float day_span = std::max(sunset - sunrise, 0.01f);
    if (is_day()) return PI * (hour - sunrise) / day_span;
    const float night_span = std::max(24.f - day_span, 0.01f);
    const float into_night = wrap(hour - sunset, 0.f, 24.f);
    return PI + PI * into_night / night_span;
  }

  [[nodiscard]] float sun_elevation() const { return std::sin(sun_angle()); }

  [[nodiscard]] float moon_elevation() const { return -sun_elevation(); }

  [[nodiscard]] Vector3Type sun_direction() const {
    const float a = sun_angle();
    const Vector3Type toward{std::cos(a), std::sin(a), 0.35f * std::sin(a)};
    return vector3_negate(vector3_normalize(toward));
  }

  [[nodiscard]] Vector3Type moon_direction() const {
    return vector3_negate(sun_direction());
  }

  [[nodiscard]] DayColors colors() const {
    std::vector<DayKeyframe> keys =
        keyframes.empty() ? default_day_keyframes() : keyframes;
    for (DayKeyframe &k : keys) k.hour = wrap(k.hour, 0.f, 24.f);
    std::sort(keys.begin(), keys.end(),
              [](const DayKeyframe &a, const DayKeyframe &b) {
                return a.hour < b.hour;
              });
    if (keys.size() == 1) return keys[0].colors;
    size_t next = 0;
    while (next < keys.size() && keys[next].hour <= hour) next++;
    const DayKeyframe &b = keys[next % keys.size()];
    const DayKeyframe &a = keys[(next + keys.size() - 1) % keys.size()];
    const float span = wrap(b.hour - a.hour, 0.f, 24.f);
    const float t = span > 0.f ? wrap(hour - a.hour, 0.f, 24.f) / span : 0.f;
    const auto mix = [t](Color x, Color y) { return colors::lerp(x, y, t); };
    return {mix(a.colors.sky_top, b.colors.sky_top),
            mix(a.colors.sky_bottom, b.colors.sky_bottom),
            mix(a.colors.sun, b.colors.sun),
            mix(a.colors.moon, b.colors.moon),
            mix(a.colors.ambient, b.colors.ambient),
            mix(a.colors.fog, b.colors.fog)};
  }

  [[nodiscard]] Color clear_color() const { return colors().sky_bottom; }

#if !defined(AFTER_HOURS_USE_NONE) && !defined(AFTER_HOURS_USE_PSX)
  // Moon takes the directional slot at night; points/fog range/camera stay.
  void apply_to(effects::SceneLights &lights) const {
    const DayColors c = colors();
    const bool sun_up = sun_elevation() >= 0.f;
    lights.sun_direction = sun_up ? sun_direction() : moon_direction();
    lights.sun = sun_up ? c.sun : c.moon;
    lights.ambient = c.ambient;
    lights.fog = c.fog;
  }
#endif
};

#if defined(AFTER_HOURS_ENABLE_E2E_TESTING)
namespace time_of_day_e2e {

inline bool parse_hour(std::string_view text, float &out) {
  const size_t colon = text.find(':');
  if (colon == std::string_view::npos) {
    const std::string word(text);
    const auto value = terminal::Arguments(std::span(&word, 1)).get<float>(0);
    if (!value) return false;
    out = *value;
    return true;
  }
  const std::string parts[] = {std::string(text.substr(0, colon)),
                               std::string(text.substr(colon + 1))};
  const terminal::Arguments args(parts);
  const auto hour = args.get<int>(0);
  const auto minute = args.get<int>(1);
  if (!hour || !minute || *minute < 0 || *minute >= 60) return false;
  out = static_cast<float>(*hour) + static_cast<float>(*minute) / 60.f;
  return true;
}

inline TimeOfDay *clock_or_fail(testing::PendingE2ECommand &cmd) {
  TimeOfDay *clock = EntityHelper::has_singleton<TimeOfDay>()
                         ? EntityHelper::get_singleton_cmp<TimeOfDay>()
                         : nullptr;
  if (!clock)
    cmd.fail(std::format("{} needs the TimeOfDay plugin installed", cmd.name));
  return clock;
}

inline void add_commands(PluginContext &ctx) {
  ctx.add_e2e_command("set_time", [](testing::PendingE2ECommand &cmd) {
    float hour = 0.f;
    if (cmd.args.size() != 1 || !parse_hour(cmd.arg(0), hour)) {
      cmd.fail("set_time requires: HH:MM or decimal hours (e.g. 14:30 or 14.5)");
      return;
    }
    if (TimeOfDay *clock = clock_or_fail(cmd)) {
      clock->set_hour(hour);
      cmd.consume();
    }
  });
  ctx.add_e2e_command("expect_time", [](testing::PendingE2ECommand &cmd) {
    float hour = 0.f;
    if (!cmd.has_args(1) || cmd.args.size() > 2 || !parse_hour(cmd.arg(0), hour)) {
      cmd.fail("expect_time requires: HH:MM or decimal hours [tolerance]");
      return;
    }
    TimeOfDay *clock = clock_or_fail(cmd);
    if (!clock) return;
    const float tolerance = cmd.arg_as<float>(1, 0.5f);
    const float apart =
        std::abs(wrap(clock->hour - hour + 12.f, 0.f, 24.f) - 12.f);
    cmd.expect(apart <= tolerance,
               std::format("time is {:.2f}, expected {:.2f} (tolerance {:.2f})",
                           clock->hour, wrap(hour, 0.f, 24.f), tolerance));
  });
  ctx.add_e2e_command<float>(
      "set_timescale", [](testing::PendingE2ECommand &cmd, float scale) {
        if (TimeOfDay *clock = clock_or_fail(cmd)) {
          clock->timescale = scale;
          cmd.consume();
        }
      });
}

} // namespace time_of_day_e2e
#endif

struct TimeOfDayPlugin {
  float hour = 12.f;
  float day_length_seconds = 600.f;
  float timescale = 1.f;
  bool paused = false;
  float sunrise = 6.f;
  float sunset = 20.f;
  std::vector<DayKeyframe> keyframes; // empty keeps the defaults

  void install(PluginContext &ctx) const {
    TimeOfDay &clock = ctx.ensure_singleton<TimeOfDay>();
    clock.set_hour(hour);
    clock.day_length_seconds = day_length_seconds;
    clock.timescale = timescale;
    clock.paused = paused;
    clock.sunrise = sunrise;
    clock.sunset = sunset;
    if (!keyframes.empty()) clock.keyframes = keyframes;
    ctx.add_system(Stage::Update, [](float dt) {
      if (TimeOfDay *c = EntityHelper::get_singleton_cmp<TimeOfDay>())
        c->advance(dt);
    });
#if defined(AFTER_HOURS_ENABLE_E2E_TESTING)
    time_of_day_e2e::add_commands(ctx);
#endif
  }
};
static_assert(InstallablePlugin<TimeOfDayPlugin>);

}

#pragma once

// The cards every game rebuilds: a logo, a powered-by, a loading screen.
//
// IntroSequence already owned the timing; the scenes were still per-game.
// These are steps, themed by colour and a caller-supplied font, with no
// asset assumptions beyond an optional texture:
//
//   intro::Loading loading;
//   IntroSequence seq;
//   seq.add(intro::logo_card(theme, "Pub Panic!", "a tiny bar"));
//   seq.add(intro::engine_card(theme));
//   seq.add(intro::loading_scene(theme, loading));
//   // as preload runs:
//   loading.set(seq, done / total, "Loading furniture");
//
// Artwork and brand timing stay the game's. Text is drawn with the font it
// is handed, which after G-P10 is a real face even headless and before any
// game font has loaded -- the exact moment these scenes run.

#include <algorithm>
#include <functional>
#include <string>

#include "../drawing_helpers.h"
#include "color.h"
#include "intro_sequence.h"

namespace afterhours::intro {

struct Theme {
  Font font{};
  std::function<Vector2Type()> viewport;
  Color background{16, 19, 28, 255};
  Color ink{238, 240, 248, 255};
  Color muted{155, 165, 185, 255};
  Color accent{90, 200, 140, 255};
  float fade_in = 0.35f;
  float hold = 1.4f;
  float fade_out = 0.35f;

  [[nodiscard]] Vector2Type size() const {
    return viewport ? viewport() : Vector2Type{1280, 720};
  }
};

namespace detail {
inline Color faded(Color c, float alpha) {
  c.a = static_cast<unsigned char>(
      c.a * std::clamp(alpha, 0.f, 1.f));
  return c;
}
inline void backdrop(const Theme &theme, float alpha) {
  const Vector2Type size = theme.size();
  // The background does not fade with the card: fading a near-black rect
  // over last frame's game is a flash of the game, not a fade.
  (void)alpha;
  draw_rectangle({0, 0, size.x, size.y}, theme.background);
}
inline void centred(const Theme &theme, const std::string &text, float y,
                    float font_size, Color color, float alpha) {
  if (!text.empty())
    draw_text_centered(theme.font, text.c_str(), theme.size().x * 0.5f, y,
                       font_size, faded(color, alpha));
}
inline IntroSequence::Step step(const Theme &theme,
                                std::function<void(float)> draw,
                                bool wait_for_progress = false) {
  IntroSequence::Step s;
  s.fade_in = theme.fade_in;
  s.hold = theme.hold;
  s.fade_out = theme.fade_out;
  s.wait_for_progress = wait_for_progress;
  s.draw = std::move(draw);
  return s;
}
} // namespace detail

inline IntroSequence::Step logo_card(Theme theme, std::string title,
                                     std::string subtitle = {}) {
  return detail::step(theme, [theme, title, subtitle](float alpha) {
    detail::backdrop(theme, alpha);
    const Vector2Type size = theme.size();
    detail::centred(theme, title, size.y * 0.42f, 56.f, theme.ink, alpha);
    detail::centred(theme, subtitle, size.y * 0.42f + 76.f, 22.f,
                    theme.muted, alpha);
  });
}

// A texture card, fitted inside the viewport with its aspect kept. The
// caller owns the texture; a logo with transparency is the whole point.
inline IntroSequence::Step texture_card(Theme theme, TextureType texture,
                                        RectangleType source,
                                        std::string caption = {}) {
  return detail::step(theme, [theme, texture, source, caption](float alpha) {
    detail::backdrop(theme, alpha);
    const Vector2Type size = theme.size();
    if (source.width > 0.f && source.height > 0.f) {
      const float scale = std::min(size.x * 0.6f / source.width,
                                   size.y * 0.55f / source.height);
      const RectangleType dest{(size.x - source.width * scale) * 0.5f,
                               size.y * 0.22f, source.width * scale,
                               source.height * scale};
      draw_texture_pro(texture, source, dest, {0, 0}, 0.f,
                       detail::faded(Color{255, 255, 255, 255}, alpha));
    }
    detail::centred(theme, caption, size.y * 0.82f, 20.f, theme.muted, alpha);
  });
}

inline IntroSequence::Step engine_card(Theme theme,
                                       std::string engine = "afterhours") {
  return detail::step(theme, [theme, engine](float alpha) {
    detail::backdrop(theme, alpha);
    const Vector2Type size = theme.size();
    detail::centred(theme, "powered by", size.y * 0.40f, 20.f, theme.muted,
                    alpha);
    detail::centred(theme, engine, size.y * 0.40f + 36.f, 44.f, theme.accent,
                    alpha);
  });
}

struct Loading {
  float progress = 0.f;
  std::string status;
  // One call keeps the bar and the sequence's hold in agreement.
  void set(IntroSequence &sequence, float p, std::string what = {}) {
    progress = std::clamp(p, 0.f, 1.f);
    if (!what.empty())
      status = std::move(what);
    sequence.set_progress(progress);
  }
};

inline IntroSequence::Step loading_scene(Theme theme, Loading &loading,
                                         std::string title = {}) {
  return detail::step(
      theme,
      [theme, &loading, title](float alpha) {
        detail::backdrop(theme, alpha);
        const Vector2Type size = theme.size();
        detail::centred(theme, title, size.y * 0.36f, 34.f, theme.ink, alpha);
        const float w = std::min(520.f, size.x * 0.7f);
        const RectangleType bar{(size.x - w) * 0.5f, size.y * 0.54f, w, 18.f};
        draw_rectangle_rounded_px(bar, 9.f,
                                  detail::faded(Color{42, 50, 70, 255}, alpha));
        if (loading.progress > 0.f)
          draw_rectangle_rounded_px(
              {bar.x + 3.f, bar.y + 3.f, (bar.width - 6.f) * loading.progress,
               bar.height - 6.f},
              6.f, detail::faded(theme.accent, alpha));
        detail::centred(theme, loading.status, bar.y + 34.f, 19.f,
                        theme.muted, alpha);
        detail::centred(
            theme,
            std::to_string(static_cast<int>(loading.progress * 100.f)) + "%",
            bar.y + 66.f, 17.f, theme.muted, alpha);
      },
      true);
}

} // namespace afterhours::intro

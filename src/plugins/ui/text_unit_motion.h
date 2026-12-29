#pragma once

#include <algorithm>
#include <array>
#include <optional>
#include <cstddef>
#include <string>
#include <vector>

#include "../../core/base_component.h"
#include "../animation.h"
#include "text_units.h"

namespace afterhours {
namespace ui {

enum struct StaggerOrder { Forward, Reverse, CenterOut, Random };

struct TextUnitMotion {
  TextUnit unit = TextUnit::Char;
  float from_x = 0.f;
  float from_y = 8.f;
  float from_opacity = 0.f;
  float from_scale = 1.f;
  float duration = 0.35f;
  float stagger = 0.04f;
  StaggerOrder order = StaggerOrder::Forward;
  // How a unit travels. Unset keeps the timeline this always used --
  // ease_out_quad over `duration` -- so the default flip can stay a
  // separate decision. Set it and a spring springs, a timeline plays as
  // written, and `duration` stops applying because the mode carries its
  // own idea of how long things take.
  std::optional<motion::Mode> mode;
  // The whole stagger may not take longer than this, in seconds. At the
  // default step a 2000-character label used to need 80 seconds before
  // its last letter even started; past the cap the step shrinks instead,
  // which keeps the order and loses only the spacing. Zero or less means
  // no cap, for a caller who really wants the long version.
  float max_total = 1.f;
};

inline float stagger_delay(size_t index, size_t count, float step, StaggerOrder order,
                           size_t seed = 0, float max_total = 0.f) {
  if (count == 0)
    return 0.f;
  size_t rank = index;
  switch (order) {
  case StaggerOrder::Forward:
    break;
  case StaggerOrder::Reverse:
    rank = count - 1 - index;
    break;
  case StaggerOrder::CenterOut: {
    const float centre = (static_cast<float>(count) - 1.f) / 2.f;
    rank = static_cast<size_t>(std::lround(std::fabs(static_cast<float>(index) - centre)));
    break;
  }
  case StaggerOrder::Random: {
    size_t state = seed * 0x9e3779b97f4a7c15ULL + count * 131u + 0x2545F4914F6CDD1DULL;
    const auto next = [&state] {
      state += 0x9e3779b97f4a7c15ULL;
      size_t h = state;
      h = (h ^ (h >> 30)) * 0xbf58476d1ce4e5b9ULL;
      h = (h ^ (h >> 27)) * 0x94d049bb133111ebULL;
      return h ^ (h >> 31);
    };
    std::vector<size_t> order(count);
    for (size_t i = 0; i < count; ++i)
      order[i] = i;
    for (size_t i = count - 1; i > 0; --i)
      std::swap(order[i], order[next() % (i + 1)]);
    for (size_t i = 0; i < count; ++i)
      if (order[i] == index)
        rank = i;
    break;
  }
  }
  // Centre-out's furthest unit is half the run away, so capping against
  // count-1 would shrink its step twice as much as it needed.
  const size_t furthest =
      order == StaggerOrder::CenterOut ? count / 2 : count - 1;
  if (max_total > 0.f && furthest > 0 &&
      step * static_cast<float>(furthest) > max_total)
    step = max_total / static_cast<float>(furthest);
  return step * static_cast<float>(rank);
}

enum struct UnitProp : size_t { X, Y, Opacity, Scale };
constexpr size_t kUnitKeyBase = 1000;
// Leaving units get keys of their own, well clear of the index keys a
// label would need: an exit and the unit that replaced it are alive at
// the same time, which is the entire point of a crossfade.
constexpr size_t EXIT_KEY_BASE = 1000000;
inline size_t unit_key(size_t index, UnitProp prop) {
  return kUnitKeyBase + index * 4 + static_cast<size_t>(prop);
}

// A unit the text no longer has, fading where it stood. `before` holds
// the gaps and units that preceded it as the separate pieces the renderer
// measured, because measuring their concatenation instead would put the
// ghost a few pixels from where the unit actually was.
struct ExitingUnit {
  std::string text;
  std::vector<std::string> before;
  size_t key = 0;
};

struct HasTextUnitMotion : BaseComponent {
  TextUnitMotion cfg;
  TextUnitCache cache;
  std::vector<UnitSpan> spans;
  std::vector<std::string> units;
  std::vector<std::string> last;
  std::vector<UnitSpan> last_spans;
  std::string last_label;
  TextUnit last_unit = TextUnit::Char;
  std::vector<ExitingUnit> exits;
  size_t next_exit = 0;
  bool primed = false;
  size_t seed = 0;
};

namespace text_unit_detail {

// Which old unit each new unit is, or -1 for one that's genuinely new.
//
// Common prefix and suffix first, because that's what typing and a
// changed number actually look like, then a longest common subsequence
// over what's left so an inserted word in the middle doesn't make every
// unit after it look changed. Index comparison did exactly that: adding
// a word at the front re-animated the whole line.
inline std::vector<int> diff_units(const std::vector<std::string> &old_units,
                                   const std::vector<std::string> &new_units) {
  const size_t n = old_units.size(), m = new_units.size();
  std::vector<int> from(m, -1);
  size_t head = 0;
  while (head < n && head < m && old_units[head] == new_units[head])
    head++;
  size_t tail = 0;
  while (tail < n - head && tail < m - head &&
         old_units[n - 1 - tail] == new_units[m - 1 - tail])
    tail++;
  for (size_t i = 0; i < head; i++)
    from[i] = static_cast<int>(i);
  for (size_t i = 0; i < tail; i++)
    from[m - 1 - i] = static_cast<int>(n - 1 - i);

  const size_t a = n - head - tail, b = m - head - tail;
  if (a == 0 || b == 0)
    return from;
  // The table is a*b, and a label isn't a document. Past this the middle
  // is a wholesale replacement anyway, so nothing in it claims identity
  // rather than the frame paying for a table nobody will read.
  if (a * b > 4000000)
    return from;
  std::vector<int> table((a + 1) * (b + 1), 0);
  const auto at = [&](size_t i, size_t j) -> int & {
    return table[i * (b + 1) + j];
  };
  for (size_t i = a; i-- > 0;)
    for (size_t j = b; j-- > 0;)
      at(i, j) = old_units[head + i] == new_units[head + j]
                     ? at(i + 1, j + 1) + 1
                     : std::max(at(i + 1, j), at(i, j + 1));
  size_t i = 0, j = 0;
  while (i < a && j < b) {
    if (old_units[head + i] == new_units[head + j]) {
      from[head + j] = static_cast<int>(head + i);
      i++;
      j++;
    } else if (at(i + 1, j) >= at(i, j + 1)) {
      i++;
    } else {
      j++;
    }
  }
  return from;
}

} // namespace text_unit_detail

struct UnitDraw {
  float x = 0.f;
  float y = 0.f;
  float opacity = 1.f;
  float scale = 1.f;
};

inline void update_text_units(Entity &entity, const std::string &label) {
  auto &st = entity.get<HasTextUnitMotion>();
  auto &tracks = entity.addComponentIfMissing<motion::HasTracks>();

  // Ghosts whose fade finished leave, tracks and all, or a label that
  // changes every second would accumulate them forever.
  std::erase_if(st.exits, [&](const ExitingUnit &exit) {
    auto it = tracks.floats.find(exit.key + static_cast<size_t>(UnitProp::Opacity));
    const bool done = it == tracks.floats.end() || !it->second.active();
    if (done)
      for (size_t p = 0; p < 4; p++)
        tracks.floats.erase(exit.key + p);
    return done;
  });
  // This runs every frame for every animated label, and nearly always
  // with the same text. Diffing that would be work with one possible
  // answer.
  if (st.primed && st.last_label == label && st.last_unit == st.cfg.unit)
    return;

  st.spans = st.cache.get(label, st.cfg.unit);
  st.units.clear();
  for (const UnitSpan &sp : st.spans)
    st.units.push_back(label.substr(sp.begin, sp.size()));

  const motion::Mode mode =
      st.cfg.mode.value_or(motion::Mode{motion::Timeline{
          .keys = {{0.f, 0.f}, {st.cfg.duration, 1.f}},
          .curve = motion::curves::ease_out_quad}});

  const std::vector<int> matched =
      st.primed ? text_unit_detail::diff_units(st.last, st.units)
                : std::vector<int>(st.units.size(), -1);
  std::vector<bool> kept(st.last.size(), false);
  for (int old : matched)
    if (old >= 0)
      kept[static_cast<size_t>(old)] = true;

  // Take every old track out before writing any new one, or a unit moving
  // from 3 to 5 would be overwritten by whatever moved into 3.
  std::vector<std::array<std::optional<motion::Track<float>>, 4>> carried(
      st.last.size());
  for (size_t i = 0; i < st.last.size(); i++)
    for (size_t p = 0; p < 4; p++) {
      auto it = tracks.floats.find(unit_key(i, static_cast<UnitProp>(p)));
      if (it != tracks.floats.end()) {
        carried[i][p] = std::move(it->second);
        tracks.floats.erase(it);
      }
    }

  // Removed units fade where they stood. Under instant -- which is what
  // reduced motion and e2e both turn on -- there's no ghost at all: the
  // settled text is simply there.
  std::vector<size_t> removed;
  for (size_t i = 0; i < st.last.size(); i++)
    if (!kept[i])
      removed.push_back(i);
  if (!motion::is_instant()) {
    size_t rank = 0;
    for (size_t i : removed) {
      ExitingUnit exit;
      exit.text = st.last[i];
      size_t prev_end = 0;
      for (size_t k = 0; k < i; k++) {
        if (st.last_spans[k].begin > prev_end)
          exit.before.push_back(st.last_label.substr(
              prev_end, st.last_spans[k].begin - prev_end));
        exit.before.push_back(st.last[k]);
        prev_end = st.last_spans[k].begin + st.last[k].size();
      }
      if (st.last_spans[i].begin > prev_end)
        exit.before.push_back(st.last_label.substr(
            prev_end, st.last_spans[i].begin - prev_end));
      exit.key = EXIT_KEY_BASE + (st.next_exit++) * 4;
      const float delay = stagger_delay(rank++, removed.size(), st.cfg.stagger,
                                        st.cfg.order, st.seed, st.cfg.max_total);
      // The enter in reverse, starting from wherever the unit had got to:
      // a word deleted mid-flight fades from half, not from full.
      const std::array<float, 4> settled{0.f, 0.f, 1.f, 1.f};
      const std::array<float, 4> gone{st.cfg.from_x, st.cfg.from_y, 0.f,
                                      st.cfg.from_scale};
      for (size_t p = 0; p < 4; p++) {
        auto &tr = tracks.track<float>(exit.key + p);
        tr = carried[i][p].value_or(motion::Track<float>{});
        if (!carried[i][p])
          tr.from(settled[p]);
        tr.to(gone[p], mode).delay(delay);
      }
      st.exits.push_back(std::move(exit));
    }
  }

  std::vector<size_t> entered;
  for (size_t i = 0; i < st.units.size(); i++) {
    if (matched[i] < 0) {
      entered.push_back(i);
      continue;
    }
    // The same unit in a new place keeps its tracks, so one that's still
    // arriving doesn't start again because a word landed in front of it.
    for (size_t p = 0; p < 4; p++)
      if (carried[static_cast<size_t>(matched[i])][p])
        tracks.floats[unit_key(i, static_cast<UnitProp>(p))] =
            std::move(*carried[static_cast<size_t>(matched[i])][p]);
  }
  size_t rank = 0;
  for (size_t i : entered) {
    const float delay = stagger_delay(rank++, entered.size(), st.cfg.stagger,
                                      st.cfg.order, st.seed, st.cfg.max_total);
    auto start = [&](UnitProp prop, float from_value, float to_value) {
      tracks.track<float>(unit_key(i, prop))
          .from(from_value)
          .to(to_value, mode)
          .delay(delay);
    };
    start(UnitProp::X, st.cfg.from_x, 0.f);
    start(UnitProp::Y, st.cfg.from_y, 0.f);
    start(UnitProp::Opacity, st.cfg.from_opacity, 1.f);
    start(UnitProp::Scale, st.cfg.from_scale, 1.f);
  }

  st.primed = true;
  st.last = st.units;
  st.last_spans = st.spans;
  st.last_label = label;
  st.last_unit = st.cfg.unit;
}

inline void restart_text_units(Entity &entity) {
  if (entity.has<HasTextUnitMotion>()) {
    auto &st = entity.get<HasTextUnitMotion>();
    st.primed = false;
    st.last.clear();
    st.last_spans.clear();
    st.last_label.clear();
    ++st.seed;
  }
}

inline UnitDraw unit_draw_at(const Entity &entity, size_t base_key) {
  UnitDraw d;
  if (!entity.has<motion::HasTracks>())
    return d;
  const auto &floats = entity.get<motion::HasTracks>().floats;
  const auto read = [&](UnitProp p, float fallback) {
    auto it = floats.find(base_key + static_cast<size_t>(p));
    return it == floats.end() ? fallback : it->second.value_or(fallback);
  };
  d.x = read(UnitProp::X, 0.f);
  d.y = read(UnitProp::Y, 0.f);
  // A bouncy spring may overshoot the travel and the scale, which is the
  // point of asking for one. Opacity past its ends isn't a look, though.
  d.opacity = std::clamp(read(UnitProp::Opacity, 1.f), 0.f, 1.f);
  d.scale = read(UnitProp::Scale, 1.f);
  return d;
}

inline UnitDraw unit_draw(const Entity &entity, size_t index) {
  return unit_draw_at(entity, unit_key(index, UnitProp::X));
}

inline bool text_units_active(const Entity &entity) {
  if (!entity.has<HasTextUnitMotion>() || !entity.has<motion::HasTracks>())
    return false;
  const auto &floats = entity.get<motion::HasTracks>().floats;
  for (const auto &[key, track] : floats)
    if (key >= kUnitKeyBase && track.active())
      return true;
  return false;
}

} // namespace ui
} // namespace afterhours

// E2E Testing Framework - Visible Text Registry
// Track rendered text for assertions, and what was painted over it
#pragma once

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

#include "../../logging.h"

namespace afterhours {
namespace testing {

// Clipping and occlusion are not the same question. A label inside
// every clip it has can still be under an opaque popover, a modal, or
// a card, and a registry that only knew about clips called those
// words fully visible -- so a script asserting a surface had closed
// passed on the text underneath whatever was covering it.
//
// So an entry carries its render layer, its entity, and where it came
// in paint order, and opaque draws register as occluders in the same
// order. Paint order is the one that decides: the renderers have
// already sorted by layer and then document order by the time they
// draw, so a later sequence is on top whether it got there by layer
// or by being a later sibling, and a layer number alone would miss
// the second. Callers registering their own draws owe the same
// honesty -- register in the order you paint.
//
// What an occluder is, stated plainly. The UI renderers register a
// widget's background fill, flat or gradient, when every stop ended
// up opaque after hover and effective opacity, clipped to the same
// scissor the fill was drawn under. A translucent fill is not an
// occluder: a scrim dims the words behind it and they still show, so
// expect_text passes and a pixel assertion is the tool for whether
// they can be read. A rounded fill registers the cross it certainly
// covers -- the strip between the corner radii each way -- so text
// under the curve of a corner may read as surviving, which is the
// conservative direction for an assertion about reading. Rotated,
// shaded, blended, and blurred fills, images and textures (whose
// alpha nobody here knows), borders, shadows, and custom draws are
// not registered; a custom draw that does cover its rect can say so
// with register_occluder.
//
// The rect judged is the label bounds the registry has always used,
// intersected with its clips, not the glyphs. Partial coverage is
// therefore about the box: a popover over the empty half of a wide
// label makes it not fully visible, and contains() still finds it.
enum struct TextCoverage {
  Visible,           // nothing opaque painted over the clipped bounds
  PartiallyOccluded, // some of it survives
  Occluded,          // none of it does
};

class VisibleTextRegistry {
public:
  struct TextEntry {
    std::string text;
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f; // 0x0 = position unknown
    // The bounds after every clip, which is the part an occluder can
    // take away. The unclipped bounds stay above because joining two
    // labels on a line is about where they were laid out.
    float clipped_x = 0.f, clipped_y = 0.f, clipped_w = 0.f, clipped_h = 0.f;
    bool fully_visible = true; // inside every clip; occlusion is separate
    int layer = 0;
    int entity_id = -1;
    std::size_t sequence = 0;
  };
  struct Occluder {
    float x = 0.f, y = 0.f, w = 0.f, h = 0.f;
    int layer = 0;
    int entity_id = -1;
    std::size_t sequence = 0;
  };

  static VisibleTextRegistry &instance() {
    static VisibleTextRegistry inst;
    return inst;
  }

  void clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    entries_.clear();
    occluders_.clear();
    coverage_cache_.clear();
    sequence_ = 0;
    generation_++;
  }

  /// Bumped by clear(), which runs once per render pass. An assertion that
  /// needs fresh data waits for this to change rather than counting frames:
  /// an app is free to tick many times per rendered frame, and only a render
  /// refills the registry.
  size_t generation() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return generation_;
  }

  /// How much text was painted, occluded or not. "A render arrived"
  /// and "something can be read" stopped being the same answer when
  /// a modal could cover the lot, and expect_no_text needs the first.
  size_t painted_count() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_.size();
  }

  void register_text(const std::string &text) {
    if (text.empty())
      return;
    std::lock_guard<std::mutex> lock(mutex_);
    TextEntry entry;
    entry.text = text;
    entry.sequence = sequence_++;
    entries_.push_back(std::move(entry));
    coverage_cache_.clear();
  }

  /// Register text only if its bounding rect is at least partially visible
  /// within the viewport. Off-screen text is silently skipped.
  void register_text_if_visible(const std::string &text, float rect_x,
                                float rect_y, float rect_w, float rect_h,
                                float viewport_w, float viewport_h,
                                int layer = 0, int entity_id = -1) {
    register_text_in_clip(text, rect_x, rect_y, rect_w, rect_h, 0.f, 0.f,
                          viewport_w, viewport_h, layer, entity_id);
  }

  void register_text_in_clip(const std::string &text, float x, float y,
                             float w, float h, float clip_x, float clip_y,
                             float clip_w, float clip_h, int layer = 0,
                             int entity_id = -1) {
    if (text.empty() || w <= 0.f || h <= 0.f || clip_w <= 0.f || clip_h <= 0.f)
      return;
    const float left = std::max(x, clip_x);
    const float top = std::max(y, clip_y);
    const float right = std::min(x + w, clip_x + clip_w);
    const float bottom = std::min(y + h, clip_y + clip_h);
    if (right - left < 1.f || bottom - top < 1.f) return;
    std::lock_guard<std::mutex> lock(mutex_);
    TextEntry entry;
    entry.text = text;
    entry.x = x;
    entry.y = y;
    entry.w = w;
    entry.h = h;
    entry.clipped_x = left;
    entry.clipped_y = top;
    entry.clipped_w = right - left;
    entry.clipped_h = bottom - top;
    entry.fully_visible =
        (left == x && top == y && right == x + w && bottom == y + h);
    entry.layer = layer;
    entry.entity_id = entity_id;
    entry.sequence = sequence_++;
    entries_.push_back(std::move(entry));
    coverage_cache_.clear();
  }

  /// An opaque rect, in paint order. The renderers call this for a
  /// widget's fill; a custom draw that covers what it draws over can
  /// call it for itself, while it is drawing rather than afterwards.
  void register_occluder(float x, float y, float w, float h, int layer = 0,
                         int entity_id = -1) {
    if (w <= 0.f || h <= 0.f) return;
    std::lock_guard<std::mutex> lock(mutex_);
    occluders_.push_back({x, y, w, h, layer, entity_id, sequence_++});
    coverage_cache_.clear();
  }

  /// The part of a rounded rect that certainly covers what is under
  /// it: the full-height strip between the radii, the full-width
  /// one, and the rect whose corners sit on the curves, at one paint
  /// sequence. That last one is what a pill or a circle has, where
  /// both strips are degenerate. The curves beyond it are left out,
  /// so a corner never takes away text a reader might still have.
  void register_rounded_occluder(float x, float y, float w, float h,
                                 float radius, int layer = 0,
                                 int entity_id = -1) {
    if (w <= 0.f || h <= 0.f) return;
    const float r = std::clamp(radius, 0.f, std::min(w, h) * 0.5f);
    if (r <= 0.f) {
      register_occluder(x, y, w, h, layer, entity_id);
      return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    const std::size_t sequence = sequence_++;
    if (w > 2.f * r)
      occluders_.push_back(
          {x + r, y, w - 2.f * r, h, layer, entity_id, sequence});
    if (h > 2.f * r)
      occluders_.push_back(
          {x, y + r, w, h - 2.f * r, layer, entity_id, sequence});
    const float inset = r * (1.f - 0.70710678f);
    occluders_.push_back({x + inset, y + inset, w - 2.f * inset,
                          h - 2.f * inset, layer, entity_id, sequence});
    coverage_cache_.clear();
  }

  std::vector<TextEntry> entries() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return entries_;
  }
  std::vector<Occluder> occluders() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return occluders_;
  }

  /// What is left of one entry after everything painted over it. A
  /// positionless entry has no bounds to take away and reads visible,
  /// which is what it always did.
  TextCoverage coverage(const TextEntry &entry) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return coverage_locked(entry);
  }

  bool contains_fully_visible(const std::string &needle) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto &coverages = coverages_locked();
    for (size_t i = 0; i < entries_.size(); ++i) {
      if (entries_[i].fully_visible &&
          coverages[i] == TextCoverage::Visible &&
          entries_[i].text.find(needle) != std::string::npos)
        return true;
    }
    return contains_joined(needle, /*fully_only=*/true,
                           [](const std::string &s, const std::string &n) {
                             return s.find(n) != std::string::npos;
                           });
  }

  bool contains(const std::string &needle) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto &coverages = coverages_locked();
    for (size_t i = 0; i < entries_.size(); ++i) {
      if (coverages[i] != TextCoverage::Occluded &&
          entries_[i].text.find(needle) != std::string::npos)
        return true;
    }
    return contains_joined(needle, /*fully_only=*/false,
                           [](const std::string &s, const std::string &n) {
                             return s.find(n) != std::string::npos;
                           });
  }

  // Case-insensitive substring. Game text is routinely styled to a different
  // case than the string in the source, so a test asserting the source spelling
  // fails for a reason that has nothing to do with what it is testing.
  bool contains_ignoring_case(const std::string &needle) const {
    const std::string want = fold(needle);
    std::lock_guard<std::mutex> lock(mutex_);
    const auto &coverages = coverages_locked();
    for (size_t i = 0; i < entries_.size(); ++i) {
      if (coverages[i] != TextCoverage::Occluded &&
          fold(entries_[i].text).find(want) != std::string::npos)
        return true;
    }
    return contains_joined(want, /*fully_only=*/false,
                           [](const std::string &s, const std::string &n) {
                             return fold(s).find(n) != std::string::npos;
                           });
  }

  bool has_exact(const std::string &needle) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto &coverages = coverages_locked();
    for (size_t i = 0; i < entries_.size(); ++i) {
      if (coverages[i] != TextCoverage::Occluded && entries_[i].text == needle)
        return true;
    }
    return false;
  }

  std::string get_all() const {
    std::string result;
    for (const std::string &text : get_texts()) {
      if (!result.empty())
        result += " | ";
      result += text;
    }
    return result;
  }

  // The text a reader still has some of, which is what a failure
  // dump should list: naming the words under the modal as visible is
  // how the old registry sent people looking at the wrong screen.
  std::vector<std::string> get_texts() const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto &coverages = coverages_locked();
    std::vector<std::string> out;
    for (size_t i = 0; i < entries_.size(); ++i)
      if (coverages[i] != TextCoverage::Occluded)
        out.push_back(entries_[i].text);
    return out;
  }

private:
  struct Rect {
    float x, y, w, h;
  };

  TextCoverage coverage_locked(const TextEntry &entry) const {
    if (entry.clipped_w <= 0.f || entry.clipped_h <= 0.f)
      return TextCoverage::Visible;
    std::vector<Rect> surviving{
        {entry.clipped_x, entry.clipped_y, entry.clipped_w, entry.clipped_h}};
    bool touched = false;
    for (const Occluder &occluder : occluders_) {
      if (occluder.sequence <= entry.sequence) continue;
      std::vector<Rect> next;
      for (const Rect &rect : surviving) {
        const float left = std::max(rect.x, occluder.x);
        const float top = std::max(rect.y, occluder.y);
        const float right = std::min(rect.x + rect.w, occluder.x + occluder.w);
        const float bottom =
            std::min(rect.y + rect.h, occluder.y + occluder.h);
        if (right <= left || bottom <= top) {
          next.push_back(rect);
          continue;
        }
        touched = true;
        // What the occluder left of this piece: at most four rects,
        // and several occluders between them can cover a label no
        // one of them covers alone, which is a popover beside a card.
        if (left > rect.x)
          next.push_back({rect.x, rect.y, left - rect.x, rect.h});
        if (right < rect.x + rect.w)
          next.push_back({right, rect.y, rect.x + rect.w - right, rect.h});
        if (top > rect.y)
          next.push_back({left, rect.y, right - left, top - rect.y});
        if (bottom < rect.y + rect.h)
          next.push_back(
              {left, bottom, right - left, rect.y + rect.h - bottom});
      }
      surviving = std::move(next);
      if (surviving.empty()) return TextCoverage::Occluded;
    }
    return touched ? TextCoverage::PartiallyOccluded : TextCoverage::Visible;
  }

  // Every entry against every occluder, once per frame rather than
  // once per assertion: a retrying expect_text asks again each frame,
  // and a transcript is thousands of both.
  const std::vector<TextCoverage> &coverages_locked() const {
    if (coverage_cache_.size() != entries_.size()) {
      coverage_cache_.clear();
      coverage_cache_.reserve(entries_.size());
      for (const TextEntry &entry : entries_)
        coverage_cache_.push_back(coverage_locked(entry));
    }
    return coverage_cache_;
  }

  static std::string fold(std::string v) {
    for (char &c : v)
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return v;
  }

  // Two consecutive entries join when they sit on the same line and the
  // second starts where the first ends (within one layout gap): the
  // filename + path case, two labels on one row. Entries without a rect
  // (typed text, position unknown) never join, and entries on different
  // lines or far apart stay separate, so unrelated labels cannot fuse
  // into a false match.
  static bool joins_with(const TextEntry &a, const TextEntry &b,
                         std::string &joined) {
    if (a.w <= 0.f || a.h <= 0.f || b.w <= 0.f || b.h <= 0.f) return false;
    if (std::abs(a.y - b.y) > 2.f) return false;
    const float gap = b.x - (a.x + a.w);
    if (gap < -2.f || gap > 32.f) return false;
    joined = a.text + (gap > 0.5f ? " " : "") + b.text;
    return true;
  }

  template <typename Match>
  bool contains_joined(const std::string &needle, bool fully_only,
                       Match match) const {
    const auto &coverages = coverages_locked();
    for (size_t i = 0; i + 1 < entries_.size(); i++) {
      const auto &a = entries_[i];
      const auto &b = entries_[i + 1];
      // Half a filename under a popover is not the filename.
      if (coverages[i] == TextCoverage::Occluded ||
          coverages[i + 1] == TextCoverage::Occluded)
        continue;
      if (fully_only &&
          (!a.fully_visible || !b.fully_visible ||
           coverages[i] != TextCoverage::Visible ||
           coverages[i + 1] != TextCoverage::Visible))
        continue;
      std::string joined;
      if (joins_with(a, b, joined) && match(joined, needle)) return true;
    }
    return false;
  }

  VisibleTextRegistry() = default;
  mutable std::mutex mutex_;
  std::vector<TextEntry> entries_;
  std::vector<Occluder> occluders_;
  mutable std::vector<TextCoverage> coverage_cache_;
  std::size_t sequence_ = 0;
  size_t generation_ = 0;
};

} // namespace testing
} // namespace afterhours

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

// Paint order decides occlusion (later sequence on top, layer or
// sibling); register draws in paint order. Opaque renderer fills only:
// translucent/rotated/shaded/blended/blurred/image/border/shadow/
// custom draws excluded (custom: register_occluder). Judged on clipped
// label bounds, not glyphs; rounded fills register the certain cross.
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

  /// Painted, occluded or not (expect_no_text render check).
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

  void register_occluder(float x, float y, float w, float h, int layer = 0,
                         int entity_id = -1) {
    if (w <= 0.f || h <= 0.f) return;
    std::lock_guard<std::mutex> lock(mutex_);
    occluders_.push_back({x, y, w, h, layer, entity_id, sequence_++});
    coverage_cache_.clear();
  }

  /// Certainly-covered cross of a rounded rect, one sequence; curves out.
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

  // Cached per frame, not per retrying assertion.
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

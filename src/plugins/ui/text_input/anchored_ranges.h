#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace afterhours::text_input {

// One mutation of a text buffer, described before it happens. A replace is
// the removal and then the insertion at the same offset, in that order.
struct TextEdit {
  size_t pos = 0;
  size_t removed = 0;
  std::string_view inserted;

  static TextEdit insert(size_t at, std::string_view text) {
    return {at, 0, text};
  }
  static TextEdit remove(size_t at, size_t length) { return {at, length, {}}; }
  static TextEdit replace(size_t at, size_t length, std::string_view text) {
    return {at, length, text};
  }
};

// Fired before every mutation, undo and redo included, with the text the edit
// is about to change. The hook re-anchors marks; it must not mutate the buffer.
using PreEditHook = std::function<void(std::string_view, const TextEdit &)>;

inline void apply_text_edit(std::string &text, TextEdit edit,
                            const PreEditHook &hook = {}) {
  const std::string inserted(edit.inserted);
  edit.inserted = inserted;
  edit.pos = std::min(edit.pos, text.size());
  edit.removed = std::min(edit.removed, text.size() - edit.pos);
  if (hook)
    hook(text, edit);
  text.erase(edit.pos, edit.removed);
  text.insert(edit.pos, inserted);
}

// Where an endpoint lands when text arrives exactly at it: Left stays before
// the inserted text, Right moves after it.
enum class Gravity { Left, Right };

// A deletion mark must not swallow text typed inside it, while a styled word
// grows around a typo fix. Gravity alone cannot tell those apart.
enum class InteriorInsert { Expand, KeepLength };

// Chips orphan on any overlapping deletion; styles and links keep what's left.
enum class OverlappingDelete { Clip, Drop };

struct RangePolicy {
  Gravity start = Gravity::Right;
  Gravity end = Gravity::Left;
  InteriorInsert interior_insert = InteriorInsert::KeepLength;
  OverlappingDelete overlapping_delete = OverlappingDelete::Clip;
};

// A byte range that follows its text through edits. `expected` opts into
// verification: submit the current text to verify() and a mark whose text no
// longer matches goes quiet instead of colouring the wrong words.
struct AnchoredRange {
  size_t start = 0;
  size_t end = 0;
  RangePolicy policy;
  std::optional<std::string> expected;
  bool alive = true;
  bool verified = true;

  AnchoredRange() = default;
  AnchoredRange(size_t from, size_t to, RangePolicy how = {},
                std::optional<std::string> text = std::nullopt)
      : start(std::min(from, to)), end(std::max(from, to)), policy(how),
        expected(std::move(text)), alive(end > start) {}

  [[nodiscard]] size_t size() const { return alive ? end - start : 0; }
  [[nodiscard]] bool active() const { return alive && verified; }

  bool apply(const TextEdit &edit) {
    if (!alive)
      return false;
    if (edit.removed > 0 && !apply_removal(edit.pos, edit.removed))
      return false;
    if (!edit.inserted.empty())
      apply_insertion(edit.pos, edit.inserted);
    return alive;
  }

  [[nodiscard]] bool matches(std::string_view text) const {
    if (!alive || end > text.size())
      return false;
    if (!expected)
      return true;
    return text.substr(start, end - start) == *expected;
  }

  // Recomputed, never latched: undo can bring a stale mark's text back.
  bool verify(std::string_view text) {
    verified = matches(text);
    return verified;
  }

private:
  bool apply_removal(size_t pos, size_t length) {
    const size_t del_end = pos + length;
    if (del_end <= start) {
      start -= length;
      end -= length;
      return true;
    }
    if (pos >= end)
      return true;
    if (policy.overlapping_delete == OverlappingDelete::Drop) {
      alive = false;
      return false;
    }
    if (expected && expected->size() == end - start) {
      const size_t from = std::max(start, pos) - start;
      expected->erase(from, std::min(end, del_end) - std::max(start, pos));
    }
    const size_t before = start < pos ? pos - start : 0;
    const size_t after = end > del_end ? end - del_end : 0;
    start = start < pos ? start : pos;
    end = start + before + after;
    alive = end > start;
    return alive;
  }

  void apply_insertion(size_t pos, std::string_view inserted) {
    if (start < pos && pos < end &&
        policy.interior_insert == InteriorInsert::KeepLength)
      return;
    const bool included =
        (start < pos && pos < end) ||
        (pos == start && policy.start == Gravity::Left) ||
        (pos == end && policy.end == Gravity::Right);
    if (included && expected && expected->size() == end - start)
      expected->insert(pos - start, inserted);
    if (pos < start || (pos == start && policy.start == Gravity::Right))
      start += inserted.size();
    if (pos < end || (pos == end && policy.end == Gravity::Right))
      end += inserted.size();
  }
};

// A single offset, like a bookmark or a record of text that is already gone.
// A deletion covering it clamps it to the deletion's start; it never dies,
// because rejecting the record has to put the text back somewhere.
struct AnchoredPoint {
  size_t offset = 0;
  Gravity gravity = Gravity::Right;

  void apply(const TextEdit &edit) {
    if (edit.removed > 0) {
      const size_t del_end = edit.pos + edit.removed;
      if (offset >= del_end)
        offset -= edit.removed;
      else if (offset > edit.pos)
        offset = edit.pos;
    }
    if (edit.pos < offset ||
        (edit.pos == offset && gravity == Gravity::Right))
      offset += edit.inserted.size();
  }
};

inline void adjust_ranges(std::vector<AnchoredRange> &ranges,
                          const TextEdit &edit) {
  std::erase_if(ranges,
                [&](AnchoredRange &r) { return !r.apply(edit); });
}

inline void adjust_points(std::vector<AnchoredPoint> &points,
                          const TextEdit &edit) {
  for (AnchoredPoint &p : points)
    p.apply(edit);
}

} // namespace afterhours::text_input

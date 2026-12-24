#pragma once

#include "disclosure.h"
#include "systems.h"
#include "text_input/component.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace afterhours {
namespace ui {
namespace imm {

struct FindEntry {
  std::string id;
  std::string text;
  std::function<void()> before_match;
  std::optional<EntityHandle> element;
};

struct FindMatch {
  std::string entry;
  size_t begin = 0; // UTF-8 byte offsets into the entry's text
  size_t end = 0;
  bool operator==(const FindMatch &) const = default;
};

// Surfaces register text (tree-walking misses virtual/folded rows); ASCII-only case fold.
class FindSession {
public:
  void add(FindEntry entry) {
    if (entry.id.empty())
      return;
    const auto existing = std::find_if(
        registrations_.begin(), registrations_.end(),
        [&](const FindEntry &held) { return held.id == entry.id; });
    if (existing != registrations_.end())
      *existing = std::move(entry);
    else
      registrations_.push_back(std::move(entry));
  }

  void add_text(std::string id, std::string text,
                std::function<void()> before_match = {}) {
    add(FindEntry{.id = std::move(id),
                  .text = std::move(text),
                  .before_match = std::move(before_match)});
  }

  void add_element(std::string id, std::string text, Entity &element,
                   std::function<void()> before_match = {}) {
    add(FindEntry{.id = std::move(id),
                  .text = std::move(text),
                  .before_match = std::move(before_match),
                  .element = UICollectionHolder::handle_for(element)});
  }

  void clear_registrations() { registrations_.clear(); }

  void open() {
    if (!open_) {
      open_ = true;
      opening_ = true;
      reveal_when_refreshed_ = true;
    }
    closing_ = false;
    controller_.request_focus().select_all();
  }

  void close() {
    if (!open_)
      return;
    open_ = false;
    opening_ = false;
    closing_ = true;
    controller_.clear_requests();
  }

  [[nodiscard]] bool is_open() const { return open_; }
  [[nodiscard]] const std::string &query() const { return query_; }
  void set_query(std::string query) { query_ = std::move(query); }

  void set_case_sensitive(bool sensitive) {
    if (case_sensitive_ != sensitive) {
      case_sensitive_ = sensitive;
      search_dirty_ = true;
    }
  }
  [[nodiscard]] bool case_sensitive() const { return case_sensitive_; }

  [[nodiscard]] const std::vector<FindMatch> &matches() const {
    return matches_;
  }
  [[nodiscard]] std::optional<size_t> current_index() const {
    return current_;
  }
  [[nodiscard]] std::optional<FindMatch> current() const {
    if (!current_ || *current_ >= matches_.size())
      return std::nullopt;
    return matches_[*current_];
  }

  [[nodiscard]] std::vector<FindMatch>
  matches_for(std::string_view id) const {
    std::vector<FindMatch> out;
    for (const FindMatch &match : matches_)
      if (match.entry == id)
        out.push_back(match);
    return out;
  }

  [[nodiscard]] bool is_current(const FindMatch &match) const {
    const auto held = current();
    return held.has_value() && *held == match;
  }

  bool next() { return move(1); }
  bool previous() { return move(-1); }

  [[nodiscard]] std::vector<TextSpan> spans_for(std::string_view id,
                                                 std::string_view text,
                                                 Color plain, Color matched,
                                                 Color current_color) const {
    if (!open_ || text.empty())
      return {TextSpan{std::string(text), plain}};
    std::vector<TextSpan> spans;
    size_t at = 0;
    for (const FindMatch &match : matches_for(id)) {
      const size_t begin = std::min(match.begin, text.size());
      const size_t end = std::min(match.end, text.size());
      if (begin < at || end <= begin)
        continue;
      if (begin > at)
        spans.push_back(
            TextSpan{std::string(text.substr(at, begin - at)), plain});
      const bool here = is_current(match);
      spans.push_back(TextSpan{std::string(text.substr(begin, end - begin)),
                               here ? current_color : matched,
                               here ? colors::FontWeight::Bold
                                    : colors::FontWeight::Regular});
      at = end;
    }
    if (at < text.size())
      spans.push_back(TextSpan{std::string(text.substr(at)), plain});
    if (spans.empty())
      spans.push_back(TextSpan{std::string(text), plain});
    return spans;
  }

  void take_registrations() {
    entries_ = std::move(registrations_);
    registrations_.clear();
  }

  bool refresh_matches() {
    const bool search_changed =
        search_dirty_ || !searched_query_.has_value() ||
        *searched_query_ != query_;
    const std::optional<FindMatch> was = current();
    const std::optional<size_t> was_index = current_;

    matches_.clear();
    if (!query_.empty()) {
      for (const FindEntry &entry : entries_) {
        size_t at = 0;
        while (at + query_.size() <= entry.text.size()) {
          const size_t found = find_from(entry.text, at);
          if (found == std::string::npos)
            break;
          matches_.push_back(
              FindMatch{entry.id, found, found + query_.size()});
          at = found + query_.size();
        }
      }
    }
    searched_query_ = query_;
    search_dirty_ = false;

    if (matches_.empty()) {
      current_.reset();
    } else if (search_changed || !was) {
      current_ = 0;
    } else if (const auto kept =
                   std::find(matches_.begin(), matches_.end(), *was);
               kept != matches_.end()) {
      current_ = static_cast<size_t>(kept - matches_.begin());
    } else {
      current_ = std::min(was_index.value_or(0), matches_.size() - 1);
    }

    if (open_ && current_ && (search_changed || reveal_when_refreshed_))
      reveal_current();
    reveal_when_refreshed_ = false;
    return search_changed;
  }

  [[nodiscard]] std::string &query_text() { return query_; }
  [[nodiscard]] TextInputController &controller() { return controller_; }
  [[nodiscard]] bool take_opening() {
    const bool was = opening_;
    opening_ = false;
    return was;
  }
  [[nodiscard]] bool take_closing() {
    const bool was = closing_;
    closing_ = false;
    return was;
  }
  void remember_focus(EntityHandle handle) { restore_focus_ = handle; }
  [[nodiscard]] std::optional<EntityHandle> remembered_focus() const {
    return restore_focus_;
  }

private:
  bool move(int direction) {
    if (matches_.empty())
      return false;
    const long count = static_cast<long>(matches_.size());
    const long at = static_cast<long>(current_.value_or(0));
    current_ = static_cast<size_t>(((at + direction) % count + count) % count);
    reveal_current();
    return true;
  }

  void reveal_current() {
    const auto match = current();
    if (!match)
      return;
    const auto entry = std::find_if(
        entries_.begin(), entries_.end(),
        [&](const FindEntry &held) { return held.id == match->entry; });
    if (entry == entries_.end())
      return;
    if (entry->before_match)
      entry->before_match();
    if (entry->element) {
      if (auto element = UICollectionHolder::resolve(*entry->element);
          element.has_value())
        scroll_to_entity(element.asE());
    }
  }

  [[nodiscard]] size_t find_from(std::string_view text, size_t at) const {
    if (case_sensitive_)
      return text.find(query_, at);
    const auto lower = [](unsigned char c) { return std::tolower(c); };
    const auto it = std::search(
        text.begin() + at, text.end(), query_.begin(), query_.end(),
        [&](char a, char b) { return lower(a) == lower(b); });
    return it == text.end() ? std::string::npos : size_t(it - text.begin());
  }

  std::vector<FindEntry> registrations_;
  std::vector<FindEntry> entries_;
  std::vector<FindMatch> matches_;
  std::optional<size_t> current_;
  std::string query_;
  std::optional<std::string> searched_query_;
  bool search_dirty_ = true;
  bool case_sensitive_ = false;
  bool open_ = false;
  bool opening_ = false;
  bool closing_ = false;
  bool reveal_when_refreshed_ = false;
  TextInputController controller_;
  std::optional<EntityHandle> restore_focus_;
};

struct FindBarConfig {
  std::string placeholder = "Find";
  bool shortcut = true;
  bool show_count = true;
  ComponentConfig field;
  ComponentConfig button;
};

namespace detail {

inline bool find_chord_pressed(int key, uint8_t modifiers) {
  return input::get_current_modifiers() == modifiers &&
         input::is_key_pressed(key);
}

inline uint8_t find_primary_modifier() {
#if defined(__APPLE__)
  return input::KeyChord::MOD_SUPER;
#else
  return input::KeyChord::MOD_CTRL;
#endif
}

template <typename Action>
bool find_action_pressed(auto &ctx, std::string_view name, int key,
                         uint8_t modifiers) {
  if (const auto action = magic_enum::enum_cast<Action>(name))
    return ctx.pressed(*action);
  return find_chord_pressed(key, modifiers);
}

} // namespace detail

ElementResult find_bar(HasUIContext auto &ctx, EntityParent ep_pair,
                       FindSession &session,
                       FindBarConfig options = FindBarConfig{},
                       ComponentConfig config = ComponentConfig()) {
  auto [entity, parent] = deref(ep_pair);
  using Action = typename std::remove_reference_t<decltype(ctx)>::value_type;
  const uint8_t primary = detail::find_primary_modifier();
  const uint8_t shift = input::KeyChord::MOD_SHIFT;

  const auto give_focus_back = [&] {
    const auto remembered = session.remembered_focus();
    if (!remembered || !ctx.restore_focus(*remembered))
      ctx.set_focus(ctx.FAKE);
  };
  session.take_registrations();

  if (options.shortcut &&
      detail::find_action_pressed<Action>(ctx, "Find", keys::F, primary))
    session.open();

  if (session.take_closing()) {
    if (ctx.focus_in_subtree(entity.id)) {
      give_focus_back();
    }
  }

  if (session.is_open() && ctx.focus_in_subtree(entity.id)) {
    bool escape = false;
    if constexpr (magic_enum::enum_contains<Action>("MenuBack"))
      escape = ctx.pressed(Action::MenuBack);
    else
      escape = detail::find_chord_pressed(keys::ESCAPE, 0);
    if (escape) {
      session.close();
      (void)session.take_closing();
      give_focus_back();
    }
  }

  if (!session.is_open()) {
    session.refresh_matches();
    return div(ctx, ep_pair,
               ComponentConfig{}
                   .with_size(ComponentSize{pixels(0.f), pixels(0.f)})
                   .with_transparent_bg()
                   .with_hidden(true)
                   .with_skip_tabbing(true)
                   .with_debug_name(config.debug_name.empty()
                                        ? "find_bar"
                                        : config.debug_name));
  }

  if (session.take_opening())
    session.remember_focus(ctx.focus_in_subtree(entity.id)
                               ? EntityHandle::invalid()
                               : ctx.capture_focus());

  const std::string name =
      config.debug_name.empty() ? "find_bar" : config.debug_name;
  if (config.size.is_default)
    config.with_size(ComponentSize{pixels(470.f), pixels(54.f)});
  if (config.color_usage == Theme::Usage::Default)
    config.with_background(Theme::Usage::Surface);
  config.with_flex_direction(FlexDirection::Row)
      .with_align_items(AlignItems::Center)
      .with_padding(Padding::all(pixels(8.f)))
      .with_gap(pixels(6.f))
      .with_debug_name(name);
  auto bar = div(ctx, ep_pair, config);

  auto field_config = ComponentConfig::inherit_from(config, name + "_field")
                          .with_size(ComponentSize{expand(), pixels(38.f)})
                          .with_placeholder(options.placeholder)
                          .with_escape_blurs(false)
                          .with_accessible_name("Find");
  field_config = field_config.apply_overrides(options.field);
  field_config.with_debug_name(name + "_field").with_escape_blurs(false);
  auto field = text_input(ctx, mk(bar.ent(), 0), session.query_text(),
                          session.controller(), field_config);

  const bool search_changed = session.refresh_matches();

  const bool submitted = field.ent().template has<text_input::IsSubmittable>() &&
                         field.ent().template get<text_input::IsSubmittable>().submitted;
  if (submitted && !search_changed) {
    if (input::get_current_modifiers() & shift)
      session.previous();
    else
      session.next();
  }
  if (detail::find_action_pressed<Action>(ctx, "FindNext", keys::G, primary))
    session.next();
  if (detail::find_action_pressed<Action>(
          ctx, "FindPrevious", keys::G,
          static_cast<uint8_t>(primary | shift)))
    session.previous();

  if (options.show_count) {
    std::string count;
    if (!session.query().empty())
      count = session.matches().empty()
                  ? "0 / 0"
                  : std::to_string(session.current_index().value_or(0) + 1) +
                        " / " + std::to_string(session.matches().size());
    div(ctx, mk(bar.ent(), 1),
        ComponentConfig::inherit_from(config, name + "_count")
            .with_size(ComponentSize{pixels(62.f), pixels(38.f)})
            .with_transparent_bg()
            .without_border()
            .with_label(count)
            .with_alignment(TextAlignment::Center)
            .with_custom_text_color(
                session.matches().empty() && !session.query().empty()
                    ? ctx.theme.error
                    : ctx.theme.font_muted)
            .with_skip_tabbing(true));
  }

  auto make_button = [&](int index, const char *label, const char *what,
                         bool enabled) {
    auto button_config =
        ComponentConfig::inherit_from(config, name + "_" + what)
            .with_size(ComponentSize{pixels(36.f), pixels(38.f)})
            .with_label(label)
            .with_button_variant(ButtonVariant::Ghost)
            .with_accessible_name(what)
            .with_disabled(!enabled);
    button_config = button_config.apply_overrides(options.button);
    button_config.with_debug_name(name + "_" + what)
        .with_label(label)
        .with_disabled(!enabled);
    return button(ctx, mk(bar.ent(), index), button_config);
  };

  const bool any = !session.matches().empty();
  if (make_button(2, "<", "previous", any) && any)
    session.previous();
  if (make_button(3, ">", "next", any) && any)
    session.next();
  if (make_button(4, "x", "close", true)) {
    session.close();
    (void)session.take_closing();
    give_focus_back();
  }

  return ElementResult{session.is_open(), bar.ent(),
                       static_cast<int>(session.matches().size())};
}

template <typename BodyFn>
ElementResult searchable_disclosure(
    HasUIContext auto &ctx, EntityParent ep_pair, FindSession &session,
    std::string id, const std::string &label, std::string body_text,
    BodyFn &&body, DisclosureConfig disclosure_config = {},
    ComponentConfig config = ComponentConfig()) {
  auto result = disclosure(ctx, ep_pair, label, std::forward<BodyFn>(body),
                           disclosure_config, config);
  const EntityHandle handle = UICollectionHolder::handle_for(result.ent());
  session.add(FindEntry{
      .id = std::move(id),
      .text = std::move(body_text),
      .before_match =
          [handle] {
            if (auto entity = UICollectionHolder::resolve(handle);
                entity.has_value() &&
                entity.asE().template has<HasDisclosureState>())
              entity.asE().template get<HasDisclosureState>().expanded = true;
          },
      .element = handle});
  return result;
}

} // namespace imm
} // namespace ui
} // namespace afterhours

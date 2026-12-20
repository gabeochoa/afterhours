#pragma once

#include <algorithm>
#include <format>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "command_picker/picker.h"
#include "input_prompts.h"

namespace afterhours::command_catalog {

template <typename Id> struct CommandSpec {
  Id id{};
  std::string key;
  std::string label;
  std::string category;
  std::string description;
  input::ValidInputs bindings;
  std::vector<std::string> search_terms;
  std::function<bool()> enabled;
  std::function<bool()> checked;
  bool radio = false;
  bool in_palette = true;
};

namespace detail {

inline std::string fold(std::string_view text) {
  std::string out(text);
  for (char &c : out)
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
  return out;
}

inline bool word_prefix(std::string_view text, std::string_view query) {
  if (query.empty()) return false;
  for (size_t at = text.find(query); at != std::string_view::npos;
       at = text.find(query, at + 1)) {
    if (at == 0 || std::string_view(" -_/").find(text[at - 1]) !=
                       std::string_view::npos)
      return true;
  }
  return false;
}

// A bare key and an explicit-zero key collect together, so they conflict.
inline bool same_binding(const input::AnyInput &a, const input::AnyInput &b) {
  const auto *left = std::get_if<input::KeyChord>(&a);
  const auto *right = std::get_if<input::KeyChord>(&b);
  if (left && right)
    return left->key == right->key &&
           left->required_modifiers == right->required_modifiers;
  return a == b;
}

} // namespace detail

template <typename Id> class CommandCatalog {
  static_assert(std::is_enum_v<Id> || std::is_integral_v<Id>,
                "CommandCatalog ids ride through the input mapping and menu "
                "items as ints, so Id must be an enum or an integer");

 public:
  using Spec = CommandSpec<Id>;

  explicit CommandCatalog(std::vector<Spec> specs,
                          input_prompts::BindingFormatter formatter = {})
      : commands(std::move(specs)), format_binding_text(std::move(formatter)) {
    if (!format_binding_text)
      format_binding_text = [](const input::AnyInput &binding) {
        return input_prompts::format_binding(binding);
      };
  }

  const std::vector<Spec> &specs() const { return commands; }

  const Spec *find(Id id) const {
    for (const auto &spec : commands)
      if (spec.id == id) return &spec;
    return nullptr;
  }

  const Spec *find(std::string_view key) const {
    for (const auto &spec : commands)
      if (spec.key == key) return &spec;
    return nullptr;
  }

  static bool enabled(const Spec &spec) {
    return !spec.enabled || spec.enabled();
  }

  static std::optional<bool> checked(const Spec &spec) {
    if (!spec.checked) return std::nullopt;
    return spec.checked();
  }

  std::string shortcut_text(
      const Spec &spec,
      input::Device device = input::Device::KeyboardMouse) const {
    if (spec.bindings.empty()) return {};
    if (const auto prompt =
            input_prompts::prompt_for(spec.bindings, device, format_binding_text))
      return prompt->label;
    return format_binding_text(spec.bindings.front());
  }

  std::string shortcut_text(
      Id id, input::Device device = input::Device::KeyboardMouse) const {
    const Spec *spec = find(id);
    return spec ? shortcut_text(*spec, device) : std::string{};
  }

  bool set_bindings(Id id, input::ValidInputs bindings) {
    for (auto &spec : commands) {
      if (spec.id != id) continue;
      spec.bindings = std::move(bindings);
      return true;
    }
    return false;
  }

  std::optional<Id> binding_owner(const input::AnyInput &binding,
                                  std::optional<Id> ignore = {}) const {
    for (const auto &spec : commands) {
      if (ignore && spec.id == *ignore) continue;
      for (const auto &held : spec.bindings)
        if (detail::same_binding(held, binding)) return spec.id;
    }
    return std::nullopt;
  }

  std::vector<std::string> problems() const {
    std::vector<std::string> out;
    for (size_t i = 0; i < commands.size(); ++i) {
      const auto &spec = commands[i];
      if (spec.key.empty())
        out.push_back(std::format("command '{}' has no key", spec.label));
      if (spec.label.empty())
        out.push_back(std::format("command '{}' has no label", spec.key));
      for (size_t j = 0; j < i; ++j) {
        if (commands[j].id == spec.id)
          out.push_back(std::format("duplicate id {}: '{}' and '{}'",
                                    static_cast<int>(spec.id), commands[j].key,
                                    spec.key));
        if (!spec.key.empty() && commands[j].key == spec.key)
          out.push_back(std::format("duplicate key '{}'", spec.key));
      }
      for (size_t b = 0; b < spec.bindings.size(); ++b) {
        const auto &binding = spec.bindings[b];
        if (const auto *chord = std::get_if<input::KeyChord>(&binding);
            chord && chord->key == 0) {
          out.push_back(
              std::format("'{}' has a binding with no key", spec.key));
          continue;
        }
        for (size_t earlier = 0; earlier < b; ++earlier)
          if (detail::same_binding(spec.bindings[earlier], binding))
            out.push_back(std::format("'{}' binds {} twice", spec.key,
                                      format_binding_text(binding)));
        for (size_t j = 0; j < i; ++j)
          for (const auto &held : commands[j].bindings)
            if (detail::same_binding(held, binding))
              out.push_back(std::format("{} is bound to both '{}' and '{}'",
                                        format_binding_text(binding), commands[j].key,
                                        spec.key));
      }
    }
    return out;
  }

  input::ProvidesInputMapping::GameMapping input_mapping() const {
    input::ProvidesInputMapping::GameMapping mapping;
    for (const auto &spec : commands)
      if (!spec.bindings.empty())
        mapping[static_cast<int>(spec.id)] = spec.bindings;
    return mapping;
  }

  std::vector<command_picker::Entry> picker_entries(
      input::Device device = input::Device::KeyboardMouse) const {
    std::vector<command_picker::Entry> out;
    for (const auto &spec : commands) {
      if (!spec.in_palette || spec.key.empty() || !enabled(spec)) continue;
      std::string terms;
      for (const auto &term : spec.search_terms) {
        if (!terms.empty()) terms += ' ';
        terms += term;
      }
      out.push_back({spec.key, spec.label, spec.category,
                     shortcut_text(spec, device), std::move(terms),
                     spec.description, static_cast<int>(spec.id)});
    }
    return out;
  }

  std::vector<Id> search(std::string_view raw_query) const {
    std::string query = detail::fold(raw_query);
    const size_t first = query.find_first_not_of(" \t");
    if (first == std::string::npos) {
      std::vector<Id> all;
      for (const auto &spec : commands) all.push_back(spec.id);
      return all;
    }
    query = query.substr(first, query.find_last_not_of(" \t") - first + 1);
    std::vector<std::pair<int, Id>> hits;
    for (const auto &spec : commands) {
      const std::string label = detail::fold(spec.label);
      int score = 0;
      if (label == query)
        score = 1000;
      else if (label.starts_with(query))
        score = 800;
      else if (detail::word_prefix(label, query))
        score = 600;
      else if (label.find(query) != std::string::npos ||
               detail::fold(spec.key).find(query) != std::string::npos)
        score = 400;
      for (const auto &term : spec.search_terms) {
        const std::string folded = detail::fold(term);
        if (detail::word_prefix(folded, query))
          score = std::max(score, 300);
        else if (folded.find(query) != std::string::npos)
          score = std::max(score, 200);
      }
      if (detail::fold(spec.category).find(query) != std::string::npos)
        score = std::max(score, 120);
      if (detail::fold(spec.description).find(query) != std::string::npos)
        score = std::max(score, 60);
      if (score > 0) hits.emplace_back(score, spec.id);
    }
    std::stable_sort(hits.begin(), hits.end(),
                     [](const auto &a, const auto &b) { return a.first > b.first; });
    std::vector<Id> out;
    for (const auto &[score, id] : hits) out.push_back(id);
    return out;
  }

 private:
  std::vector<Spec> commands;
  input_prompts::BindingFormatter format_binding_text;
};

} // namespace afterhours::command_catalog

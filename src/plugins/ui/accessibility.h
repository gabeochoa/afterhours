#pragma once

#include <string>
#include <string_view>
#include <utility>

#include "../../ecs.h"
#include "../../enum_table.h"

namespace afterhours {

namespace ui {

enum struct AccessibleRole {
  None,
  Button,
  Checkbox,
  Radio,
  Slider,
  Switch,
  Stepper,
  Dropdown,
  TextInput,
  Text,
  Group,
  Image,
  ProgressBar,
  Tab,
  Link,
};
// Every role, for name round-trips.
inline constexpr AccessibleRole accessible_roles[] = {
    AccessibleRole::Button,   AccessibleRole::Checkbox,
    AccessibleRole::Radio,    AccessibleRole::Slider,
    AccessibleRole::Switch,   AccessibleRole::Stepper,
    AccessibleRole::Dropdown, AccessibleRole::TextInput,
    AccessibleRole::Text,     AccessibleRole::Group,
    AccessibleRole::Image,    AccessibleRole::ProgressBar,
    AccessibleRole::Tab,      AccessibleRole::Link,
    AccessibleRole::None};

// The spellings test scripts and dumps use, snake case as written rather
// than derived from the enumerator at runtime.
inline constexpr enum_table::Entry<AccessibleRole> ACCESSIBLE_ROLE_NAMES[] = {
    {AccessibleRole::None, "none"},
    {AccessibleRole::Button, "button"},
    {AccessibleRole::Checkbox, "checkbox"},
    {AccessibleRole::Radio, "radio"},
    {AccessibleRole::Slider, "slider"},
    {AccessibleRole::Switch, "switch"},
    {AccessibleRole::Stepper, "stepper"},
    {AccessibleRole::Dropdown, "dropdown"},
    {AccessibleRole::TextInput, "text_input"},
    {AccessibleRole::Text, "text"},
    {AccessibleRole::Group, "group"},
    {AccessibleRole::Image, "image"},
    {AccessibleRole::ProgressBar, "progress_bar"},
    {AccessibleRole::Tab, "tab"},
    {AccessibleRole::Link, "link"},
};

inline std::string accessible_role_name(AccessibleRole role) {
  return std::string(enum_table::name_of(ACCESSIBLE_ROLE_NAMES, role));
}

inline bool accessible_role_from_name(std::string_view s,
                                      AccessibleRole &out) {
  for (auto r : accessible_roles) {
    if (s == accessible_role_name(r)) { out = r; return true; }
  }
  return false;
}

inline bool accessible_is_blank(std::string_view s) {
  for (char c : s)
    if (c != ' ' && c != '\t' && c != '\n' && c != '\r') return false;
  return true;
}
struct AccessibleConfig {
  AccessibleRole role = AccessibleRole::None;
  std::string name;
  std::string value;
  std::string description;
  bool empty() const {
    return role == AccessibleRole::None && name.empty() && value.empty() &&
           description.empty();
  }
};
struct HasAccessibility : BaseComponent {
  AccessibleRole role = AccessibleRole::None;
  std::string name;
  std::string value;
  std::string description;
  HasAccessibility() = default;
  HasAccessibility(AccessibleRole r, std::string n, std::string v = "",
                   std::string d = "")
      : role(r), name(std::move(n)), value(std::move(v)),
        description(std::move(d)) {}
  bool empty() const {
    return role == AccessibleRole::None && name.empty() && value.empty() &&
           description.empty();
  }
};
inline std::string resolve_accessible_name(std::string_view explicit_name,
                                           std::string_view label,
                                           std::string_view tooltip) {
  if (!accessible_is_blank(explicit_name)) return std::string(explicit_name);
  if (!accessible_is_blank(label)) return std::string(label);
  if (!accessible_is_blank(tooltip)) return std::string(tooltip);
  return "";
}
} // namespace ui

} // namespace afterhours

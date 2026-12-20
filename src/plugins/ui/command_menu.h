#pragma once

#include <optional>
#include <string_view>
#include <vector>

#include "../command_catalog.h"
#include "menu.h"

namespace afterhours::command_catalog {

template <typename Id>
ui::imm::MenuItem menu_item(const CommandCatalog<Id> &catalog,
                            const CommandSpec<Id> &spec,
                            input::Device device = input::Device::KeyboardMouse) {
  ui::imm::MenuItem item;
  item.label = spec.label;
  item.shortcut = catalog.shortcut_text(spec, device);
  item.disabled = !catalog.enabled(spec);
  item.id = static_cast<int>(spec.id);
  if (const auto checked = catalog.checked(spec)) {
    item.mark = spec.radio ? ui::imm::MenuMark::Radio : ui::imm::MenuMark::Check;
    item.checked = *checked;
  }
  return item;
}

template <typename Id>
std::vector<ui::imm::MenuItem> menu_items(
    const CommandCatalog<Id> &catalog, std::string_view category,
    input::Device device = input::Device::KeyboardMouse) {
  std::vector<ui::imm::MenuItem> out;
  for (const auto &spec : catalog.specs())
    if (spec.category == category) out.push_back(menu_item(catalog, spec, device));
  return out;
}

// Rows the app added itself have no id, so they answer nothing here.
template <typename Id>
std::optional<Id> chosen_id(const std::vector<ui::imm::MenuItem> &items, int index) {
  if (index < 0 || static_cast<size_t>(index) >= items.size()) return std::nullopt;
  const auto id = items[static_cast<size_t>(index)].id;
  if (!id) return std::nullopt;
  return static_cast<Id>(*id);
}

} // namespace afterhours::command_catalog

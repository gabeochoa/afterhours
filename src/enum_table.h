#pragma once

// Names for enums, written down.
//
// magic_enum is for enums a game supplies, where the library cannot know the
// enumerators. For its own it scans -128 to 128 in every unit that asks for
// a name, and in the lite runtime profile it is not there at all. A table
// beside the enum costs nothing to instantiate and says what the spellings
// are, which matters where they reach a theme file or a test script.
//
// A game's own action enum is the same problem one level up, and gets the
// same answer in the lite profile: declare the table next to the enum,
// before anything builds a UIContext from it.
//
//   enum struct MyAction { None, WidgetNext, WidgetPress, Jump };
//   template <> struct afterhours::enum_table_for<MyAction> {
//     static constexpr afterhours::enum_table::Entry<MyAction> values[] = {
//         {MyAction::None, "None"},
//         {MyAction::WidgetNext, "WidgetNext"},
//         {MyAction::WidgetPress, "WidgetPress"},
//         {MyAction::Jump, "Jump"},
//     };
//   };
//
// Known names need no table at all. Whether an enum carries WidgetNext is
// requires { InputAction::WidgetNext; }, which is what the tabbing, menu,
// and colour code ask. The table is for what a name cannot answer: how many
// actions there are, which bit one is, and the action a runtime string
// names. Ordinary builds keep answering those with magic_enum, so declaring
// a table is only owed by a lite build. See enum_reflection.h.

#include <cstddef>
#include <optional>
#include <string_view>

namespace afterhours {

template <typename E> struct enum_table_for;

namespace enum_table {

template <typename E> struct Entry {
  E value;
  std::string_view name;
};

// Empty for a value the table does not hold, as magic_enum answered.
template <typename E, std::size_t N>
constexpr std::string_view name_of(const Entry<E> (&table)[N], E value) {
  for (const auto &entry : table)
    if (entry.value == value)
      return entry.name;
  return {};
}

template <typename E, std::size_t N>
constexpr std::size_t index_of(const Entry<E> (&table)[N], E value) {
  for (std::size_t i = 0; i < N; i++)
    if (table[i].value == value)
      return i;
  return 0;
}

template <typename E, std::size_t N>
constexpr std::optional<std::size_t> find_index(const Entry<E> (&table)[N],
                                                E value) {
  for (std::size_t i = 0; i < N; i++)
    if (table[i].value == value)
      return i;
  return std::nullopt;
}

template <typename E, std::size_t N>
constexpr std::optional<E> from_name(const Entry<E> (&table)[N],
                                     std::string_view name) {
  for (const auto &entry : table)
    if (entry.name == name)
      return entry.value;
  return std::nullopt;
}

} // namespace enum_table
} // namespace afterhours

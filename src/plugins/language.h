#pragma once

// Lightweight home for the translation Language enum, split out of
// translation.h so headers that only need the enum (e.g. ui/theme.h, pulled by
// most of the UI plugin) don't drag in translation.h's heavy fmt dependency
// (<fmt/args.h> + <fmt/format.h>, ~0.4s to parse per TU). translation.h itself
// includes this, so existing users are unaffected.

#include <string_view>

#include "../enum_table.h"

namespace afterhours {
namespace translation {

enum struct Language { English, Korean, Japanese, Thai, Arabic };

inline constexpr enum_table::Entry<Language> LANGUAGE_NAMES[] = {
    {Language::English, "English"},
    {Language::Korean, "Korean"},
    {Language::Japanese, "Japanese"},
    {Language::Thai, "Thai"},
    {Language::Arabic, "Arabic"},
};

inline constexpr std::string_view language_name(Language language) {
  return enum_table::name_of(LANGUAGE_NAMES, language);
}

} // namespace translation
} // namespace afterhours

#pragma once

// Lightweight home for the translation Language enum, split out of
// translation.h so headers that only need the enum (e.g. ui/theme.h, pulled by
// most of the UI plugin) don't drag in translation.h's heavy fmt dependency
// (<fmt/args.h> + <fmt/format.h>, ~0.4s to parse per TU). translation.h itself
// includes this, so existing users are unaffected.

namespace afterhours {
namespace translation {

enum struct Language { English, Korean, Japanese, Thai, Arabic };

enum struct PluralCategory { Zero, One, Two, Few, Many, Other };

// CLDR cardinal rules for integer counts. fbtee delegates these to
// Intl.PluralRules; five languages need no ICU. CLDR reads the absolute
// value, so -1 coin is still One.
inline PluralCategory plural_category(Language language, long long count) {
  const unsigned long long n =
      count < 0 ? 0ULL - static_cast<unsigned long long>(count)
                : static_cast<unsigned long long>(count);
  switch (language) {
  case Language::English:
    return n == 1 ? PluralCategory::One : PluralCategory::Other;
  case Language::Korean:
  case Language::Japanese:
  case Language::Thai:
    return PluralCategory::Other;
  case Language::Arabic:
    if (n == 0)
      return PluralCategory::Zero;
    if (n == 1)
      return PluralCategory::One;
    if (n == 2)
      return PluralCategory::Two;
    if (n % 100 >= 3 && n % 100 <= 10)
      return PluralCategory::Few;
    if (n % 100 >= 11)
      return PluralCategory::Many;
    return PluralCategory::Other;
  }
  return PluralCategory::Other;
}

} // namespace translation
} // namespace afterhours

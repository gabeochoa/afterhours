#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace afterhours {
namespace look {

inline constexpr int A = 0;
inline constexpr int B = 1;
inline constexpr int C = 2;
inline constexpr int D = 3;

struct Decision {
    std::string name;
    std::string description;
    int default_level = C;
    int current_level = C;
};

namespace detail {

inline std::vector<Decision>& registry() {
    static std::vector<Decision> items;
    return items;
}

inline std::unordered_map<std::string, size_t>& index_map() {
    static std::unordered_map<std::string, size_t> map;
    return map;
}

inline uint64_t& generation_slot() {
    static uint64_t gen = 1;
    return gen;
}

}  // namespace detail

inline std::optional<int> parse_letter(std::string_view s) {
    if (s.size() != 1) return std::nullopt;
    char c = static_cast<char>(std::tolower(static_cast<unsigned char>(s[0])));
    if (c >= 'a' && c <= 'd') return c - 'a';
    return std::nullopt;
}

inline char letter_of(int level) {
    int clamped = std::clamp(level, A, D);
    return static_cast<char>('a' + clamped);
}

inline bool define(std::string_view name, std::string_view description,
                   int default_level = C) {
    auto& map = detail::index_map();
    std::string key(name);
    if (map.contains(key)) return false;
    int clamped = std::clamp(default_level, A, D);
    map[key] = detail::registry().size();
    detail::registry().push_back(
        Decision{key, std::string(description), clamped, clamped});
    ++detail::generation_slot();
    return true;
}

inline int level(std::string_view name) {
    auto& map = detail::index_map();
    auto it = map.find(std::string(name));
    if (it == map.end()) return A;
    return detail::registry()[it->second].current_level;
}

inline char letter(std::string_view name) { return letter_of(level(name)); }

inline bool is_control(std::string_view name) { return level(name) == A; }

template <typename T>
inline T pick(std::string_view name, const T& a, const T& b, const T& c,
              const T& d) {
    switch (level(name)) {
        case A: return a;
        case B: return b;
        case C: return c;
        default: return d;
    }
}

inline bool set(std::string_view name, int new_level) {
    auto& map = detail::index_map();
    auto it = map.find(std::string(name));
    if (it == map.end()) return false;
    int clamped = std::clamp(new_level, A, D);
    Decision& dec = detail::registry()[it->second];
    if (dec.current_level != clamped) {
        dec.current_level = clamped;
        ++detail::generation_slot();
    }
    return true;
}

inline bool set_letter(std::string_view name, std::string_view letter_str) {
    std::optional<int> parsed = parse_letter(letter_str);
    if (!parsed.has_value()) return false;
    return set(name, *parsed);
}

inline void reset_to_defaults() {
    bool changed = false;
    for (Decision& dec : detail::registry()) {
        if (dec.current_level != dec.default_level) {
            dec.current_level = dec.default_level;
            changed = true;
        }
    }
    if (changed) ++detail::generation_slot();
}

inline bool undefine(std::string_view name) {
    auto& map = detail::index_map();
    auto it = map.find(std::string(name));
    if (it == map.end()) return false;
    auto& items = detail::registry();
    items.erase(items.begin() + static_cast<long>(it->second));
    map.clear();
    for (size_t i = 0; i < items.size(); ++i) map[items[i].name] = i;
    ++detail::generation_slot();
    return true;
}

// The current choices as the same name=letter spec apply_overrides reads, so
// a saved look is one string in whatever settings file the game already has.
inline std::string serialize() {
    std::string out;
    for (const Decision& dec : detail::registry()) {
        if (!out.empty()) out.push_back(',');
        out += dec.name;
        out.push_back('=');
        out.push_back(letter_of(dec.current_level));
    }
    return out;
}

// Unknown names are ignored rather than failing the load, since a save can
// outlive the decision it mentions. Returns how many choices landed.
inline size_t deserialize(std::string_view spec) {
    size_t applied = 0;
    size_t pos = 0;
    while (pos < spec.size()) {
        size_t comma = spec.find(',', pos);
        std::string_view pair = comma == std::string_view::npos
                                    ? spec.substr(pos)
                                    : spec.substr(pos, comma - pos);
        if (size_t eq = pair.find('='); eq != std::string_view::npos)
            if (set_letter(pair.substr(0, eq), pair.substr(eq + 1))) ++applied;
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
    return applied;
}

inline uint64_t generation() { return detail::generation_slot(); }

inline const std::vector<Decision>& all() { return detail::registry(); }

inline std::string expand_path(std::string_view path) {
    std::string out;
    out.reserve(path.size());
    size_t i = 0;
    while (i < path.size()) {
        size_t start = path.find('@', i);
        if (start == std::string_view::npos) {
            out.append(path.substr(i));
            break;
        }
        size_t end = path.find('@', start + 1);
        if (end == std::string_view::npos) {
            out.append(path.substr(i));
            break;
        }
        out.append(path.substr(i, start - i));
        std::string_view token = path.substr(start + 1, end - start - 1);
        out.push_back(letter(token));
        i = end + 1;
    }
    return out;
}

inline void apply_overrides(std::string_view spec) {
    size_t pos = 0;
    while (pos < spec.size()) {
        size_t comma = spec.find(',', pos);
        std::string_view pair = (comma == std::string_view::npos)
                                    ? spec.substr(pos)
                                    : spec.substr(pos, comma - pos);
        size_t eq = pair.find('=');
        if (eq != std::string_view::npos) {
            std::string_view k = pair.substr(0, eq);
            std::string_view v = pair.substr(eq + 1);
            if (auto lv = parse_letter(v); lv.has_value()) {
                if (k == "all") {
                    for (const Decision& dec : detail::registry()) {
                        set(dec.name, *lv);
                    }
                } else {
                    set(k, *lv);
                }
            }
        }
        if (comma == std::string_view::npos) break;
        pos = comma + 1;
    }
}

}  // namespace look
}  // namespace afterhours

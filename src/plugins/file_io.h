#pragma once


#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "../config.h"

namespace afterhours {
namespace file_io {

namespace fs = std::filesystem;

// Sweep never deletes caller's .tmp.
inline constexpr const char *TEMP_SUFFIX = ".afh-tmp";

// Callbacks before disk; nullopt falls through.
using LoadDataCallback =
    std::function<std::optional<std::vector<std::uint8_t>>(const fs::path &)>;
using LoadTextCallback =
    std::function<std::optional<std::string>(const fs::path &)>;

LoadDataCallback &load_data_callback();

LoadTextCallback &load_text_callback();

std::optional<std::vector<std::uint8_t>> read_bytes(const fs::path &path);

std::optional<std::string> read_string(const fs::path &path);

bool write_string_atomic(const fs::path &path, std::string_view content);

namespace detail {

// Caller says what failure means.
std::string sync_dir(const fs::path &dir);

bool process_alive(long pid);

}
}
}

#ifndef AH_COMPILED
#include "file_io_impl.h"
#endif

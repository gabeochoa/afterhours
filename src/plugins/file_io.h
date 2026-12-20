#pragma once

// The small file-I/O seam under the files plugin and theme loading:
// read a whole file, replace one atomically, and the virtual-file
// callbacks that get to answer first.
//
// It is its own header because theme_io, which ui.h pulls in, needs
// exactly this and nothing else from files. Before the seam, every UI
// unit parsed the files plugin, its POSIX and Win32 bodies and its
// streams, and the only thing keeping files.cpp off a UI game's link
// line was that the bodies were inline. Core, in the optional library,
// for the colour reason: the UI and the files plugin both call it, so
// it cannot live in a group either of them can leave out. It names no
// ECS, no singleton and no platform folders.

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

// Suffix for in-progress writes. Distinctive so the sweep never deletes a
// caller's own .tmp file.
inline constexpr const char *TEMP_SUFFIX = ".afh-tmp";

// Virtual-file seam: registered callbacks serve bytes/text for paths
// before disk is consulted (asset packs, embedded resources). Return
// nullopt to fall through to disk. The callbacks live here rather than
// in the files plugin so a theme served from a pack is still served,
// whichever spelling registered them.
using LoadDataCallback =
    std::function<std::optional<std::vector<std::uint8_t>>(const fs::path &)>;
using LoadTextCallback =
    std::function<std::optional<std::string>(const fs::path &)>;

LoadDataCallback &load_data_callback();

LoadTextCallback &load_text_callback();

std::optional<std::vector<std::uint8_t>> read_bytes(const fs::path &path);

// Whole file, or nullopt if missing/unreadable.
std::optional<std::string> read_string(const fs::path &path);

bool write_string_atomic(const fs::path &path, std::string_view content);

namespace detail {

// The two platform pieces the files plugin's group journal and temp
// sweep also need, so the POSIX and Win32 spelling has one home. Both
// return an empty string or a plain answer rather than logging: what a
// failed directory sync means is the caller's to say.
std::string sync_dir(const fs::path &dir);

bool process_alive(long pid);

} // namespace detail
} // namespace file_io
} // namespace afterhours

#ifndef AH_COMPILED
#include "file_io_impl.h"
#endif

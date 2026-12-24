#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace afterhours {

// What a pack reader has to answer, whatever format sits underneath. A game
// with compression, checksums, or a loose-file fallback keeps that policy
// and still speaks the same interface as AssetPack.
struct AssetReader {
    virtual ~AssetReader() = default;
    virtual bool contains(std::string_view key) const = 0;
    virtual std::optional<std::vector<uint8_t>> read(
        std::string_view key) const = 0;
    virtual std::vector<std::string> keys() const = 0;
    virtual size_t size() const = 0;
    std::optional<std::string> read_text(std::string_view key) const {
        auto bytes = read(key);
        if (!bytes) return std::nullopt;
        return std::string(bytes->begin(), bytes->end());
    }
};

// The APAK v1 pack: one header, one index, then file bytes with no
// compression and no timestamps, so the same inputs always produce the same
// pack. Integers are little-endian. On every platform this library runs on
// that's the same byte order the format started with, but writing it out
// explicitly is what lets tools/pack_assets.py produce identical bytes.
//
//   "APAK", u32 version (1), u32 count,
//   count times { u32 name_len, name, u64 offset, u64 size },
//   file bytes. Offsets are relative to the start of the pack, not the
//   start of the file. That one choice is what makes embedding possible.
//
// An embedded pack sits somewhere inside a larger file, usually appended to
// a copy of the executable, and a 24-byte footer directly after it says
// where: 8-byte magic, u64 pack_offset, u64 pack_length. Plain packs carry
// no footer and start at zero, so packs written before the footer existed
// still open unchanged. The reader scans the tail of the file for the footer
// rather than demanding it at EOF, because a signer may append its own bytes
// after the overlay; a candidate only counts when its bounds land exactly
// on an APAK header.
class AssetPack : public AssetReader {
   public:
    static constexpr char MAGIC[4] = {'A', 'P', 'A', 'K'};
    static constexpr uint32_t VERSION = 1;
    static constexpr uint64_t FOOTER_SIZE = 24;

    struct Entry {
        uint64_t offset = 0;  // relative to the start of the pack
        uint64_t size = 0;
    };

    // Why an open didn't produce a pack. Discovery code needs the
    // difference: an executable with no overlay is NotAPack and the search
    // moves on to a sidecar, while an Invalid pack that somebody shipped on
    // purpose shouldn't be silently replaced by different assets.
    enum class OpenStatus { Ok, Missing, NotAPack, Invalid, Unsupported };

    // Keys are relative POSIX paths. Backslashes become slashes, "." and
    // empty segments drop out, and a ".." that stays inside the pack
    // resolves. Absolute paths, drive letters, NULs, and a ".." that would
    // climb above the root are refused rather than repaired, because a key
    // like that is either a bug or an attempt to name a file outside the
    // pack, and guessing helps neither. With allow_root, "." and friends
    // name the root itself and come back as an empty string.
    static std::optional<std::string> normalize_key(std::string_view raw,
                                                    bool allow_root = false) {
        if (raw.find('\0') != std::string_view::npos) return std::nullopt;
        if (raw.starts_with('/') || raw.starts_with('\\')) return std::nullopt;
        if (raw.size() >= 2 && raw[1] == ':' &&
            ((raw[0] >= 'a' && raw[0] <= 'z') ||
             (raw[0] >= 'A' && raw[0] <= 'Z'))) {
            return std::nullopt;
        }
        std::vector<std::string_view> parts;
        size_t i = 0;
        while (i < raw.size()) {
            while (i < raw.size() && (raw[i] == '/' || raw[i] == '\\')) i++;
            const size_t start = i;
            while (i < raw.size() && raw[i] != '/' && raw[i] != '\\') i++;
            if (i == start) break;
            const std::string_view seg = raw.substr(start, i - start);
            if (seg == ".") continue;
            if (seg == "..") {
                if (parts.empty()) return std::nullopt;
                parts.pop_back();
                continue;
            }
            parts.push_back(seg);
        }
        if (parts.empty()) {
            if (allow_root && !raw.empty()) return std::string{};
            return std::nullopt;
        }
        std::string out;
        for (size_t n = 0; n < parts.size(); n++) {
            if (n) out += '/';
            out += parts[n];
        }
        return out;
    }

    static bool write(
        const std::string& path,
        const std::vector<std::pair<std::string, std::vector<uint8_t>>>&
            files) {
        const auto entries = prepare(files);
        if (!entries) return false;
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        return write_pack(out, *entries).has_value() && out.good();
    }

    // Append a pack and its footer to an existing file, which should be a
    // copy of the executable rather than the executable itself. A file that
    // already carries a readable pack is refused, since stacking a second
    // overlay would bloat the copy and shadow the first. Any failure
    // truncates the file back to its original size.
    static bool append_to(
        const std::string& path,
        const std::vector<std::pair<std::string, std::vector<uint8_t>>>&
            files) {
        const auto entries = prepare(files);
        if (!entries) return false;
        std::error_code ec;
        if (!std::filesystem::is_regular_file(path, ec)) return false;
        const uint64_t original = std::filesystem::file_size(path, ec);
        if (ec) return false;
        AssetPack probe;
        if (probe.try_open(path) == OpenStatus::Ok) return false;

        bool ok = false;
        {
            std::ofstream out(path, std::ios::binary | std::ios::app);
            if (out) {
                if (const auto length = write_pack(out, *entries)) {
                    const auto magic = footer_magic();
                    out.write(reinterpret_cast<const char*>(magic.data()),
                              static_cast<std::streamsize>(magic.size()));
                    write_u64(out, original);
                    write_u64(out, *length);
                    out.flush();
                    ok = out.good();
                }
            }
        }
        if (!ok) std::filesystem::resize_file(path, original, ec);
        return ok;
    }

    OpenStatus try_open(const std::string& path) {
        close();
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) return OpenStatus::Missing;
        if (!std::filesystem::is_regular_file(path, ec))
            return OpenStatus::Invalid;
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) return OpenStatus::Invalid;
        const auto end = in.tellg();
        if (end < 0) return OpenStatus::Invalid;
        const uint64_t file_size = static_cast<uint64_t>(end);

        if (file_size >= FOOTER_SIZE) {
            if (const auto found = open_from_footer(in, file_size);
                found != OpenStatus::NotAPack) {
                if (found == OpenStatus::Ok) path_ = path;
                return found;
            }
        }
        const OpenStatus plain = parse_pack(in, 0, file_size);
        if (plain == OpenStatus::Ok) {
            path_ = path;
            has_footer_ = false;
        } else {
            close();
        }
        return plain;
    }

    bool open(const std::string& path) {
        return try_open(path) == OpenStatus::Ok;
    }

    void close() {
        index_.clear();
        sorted_keys_.clear();
        path_.clear();
        pack_offset_ = 0;
        pack_length_ = 0;
        has_footer_ = false;
    }

    bool contains(std::string_view key) const override {
        const auto norm = normalize_key(key);
        return norm && index_.contains(*norm);
    }

    std::optional<std::vector<uint8_t>> read(
        std::string_view key) const override {
        const auto norm = normalize_key(key);
        if (!norm) return std::nullopt;
        const auto it = index_.find(*norm);
        if (it == index_.end()) return std::nullopt;
        // A fresh stream per read keeps concurrent reads safe without a
        // lock, which matters when a job pool decodes images through the
        // raylib callbacks. Mounting and closing still belong to one thread.
        std::ifstream in(path_, std::ios::binary);
        if (!in) return std::nullopt;
        in.seekg(static_cast<std::streamoff>(pack_offset_ + it->second.offset));
        if (!in) return std::nullopt;
        std::vector<uint8_t> buf(static_cast<size_t>(it->second.size));
        if (!buf.empty()) {
            in.read(reinterpret_cast<char*>(buf.data()),
                    static_cast<std::streamsize>(buf.size()));
            if (!in) return std::nullopt;
        }
        return buf;
    }

    std::vector<std::string> keys() const override { return sorted_keys_; }
    const std::vector<std::string>& sorted_keys() const { return sorted_keys_; }
    size_t size() const override { return index_.size(); }

    const std::string& path() const { return path_; }
    uint64_t pack_offset() const { return pack_offset_; }
    uint64_t pack_length() const { return pack_length_; }
    // True when a footer located the pack, as opposed to a plain pack at
    // offset zero. Discovery uses this to tell an embedded overlay from an
    // executable that happens to be a pack.
    bool has_footer() const { return has_footer_; }

   private:
    using Prepared =
        std::vector<std::pair<std::string, const std::vector<uint8_t>*>>;

    // Decoded at runtime so the magic never sits verbatim in a binary's
    // read-only data, where the tail scan of an unmerged executable could
    // mistake the library's own constant for an overlay.
    static std::array<uint8_t, 8> footer_magic() {
        static constexpr std::array<uint8_t, 8> MASKED = {
            'A' ^ 0x5A, 'P' ^ 0x5A, 'A' ^ 0x5A, 'K' ^ 0x5A,
            'F' ^ 0x5A, 'T' ^ 0x5A, 'R' ^ 0x5A, '1' ^ 0x5A};
        std::array<uint8_t, 8> out{};
        for (size_t i = 0; i < MASKED.size(); i++)
            out[i] = static_cast<uint8_t>(MASKED[i] ^ 0x5A);
        return out;
    }

    static void write_u32(std::ofstream& out, uint32_t value) {
        char bytes[4];
        for (int i = 0; i < 4; i++)
            bytes[i] = static_cast<char>((value >> (8 * i)) & 0xFF);
        out.write(bytes, 4);
    }
    static void write_u64(std::ofstream& out, uint64_t value) {
        char bytes[8];
        for (int i = 0; i < 8; i++)
            bytes[i] = static_cast<char>((value >> (8 * i)) & 0xFF);
        out.write(bytes, 8);
    }
    static uint32_t decode_u32(const uint8_t* p) {
        uint32_t value = 0;
        for (int i = 0; i < 4; i++)
            value |= static_cast<uint32_t>(p[i]) << (8 * i);
        return value;
    }
    static uint64_t decode_u64(const uint8_t* p) {
        uint64_t value = 0;
        for (int i = 0; i < 8; i++)
            value |= static_cast<uint64_t>(p[i]) << (8 * i);
        return value;
    }
    static bool read_exact(std::ifstream& in, void* dst, uint64_t size) {
        if (size == 0) return true;
        in.read(reinterpret_cast<char*>(dst),
                static_cast<std::streamsize>(size));
        return in.good();
    }
    template <typename T>
    static bool read_int(std::ifstream& in, T& value) {
        uint8_t bytes[sizeof(T)];
        if (!read_exact(in, bytes, sizeof(T))) return false;
        if constexpr (sizeof(T) == 4) {
            value = decode_u32(bytes);
        } else {
            value = decode_u64(bytes);
        }
        return true;
    }
    static bool add(uint64_t& total, uint64_t part) {
        if (part > std::numeric_limits<uint64_t>::max() - total) return false;
        total += part;
        return true;
    }

    static std::optional<Prepared> prepare(
        const std::vector<std::pair<std::string, std::vector<uint8_t>>>&
            files) {
        if (files.size() > std::numeric_limits<uint32_t>::max())
            return std::nullopt;
        Prepared entries;
        entries.reserve(files.size());
        std::unordered_map<std::string, bool> seen;
        uint64_t total = 12;
        for (const auto& [name, data] : files) {
            auto norm = normalize_key(name);
            if (!norm ||
                norm->size() > std::numeric_limits<uint32_t>::max() ||
                !seen.emplace(*norm, true).second ||
                !add(total, 4 + norm->size() + 16) || !add(total, data.size())) {
                return std::nullopt;
            }
            entries.emplace_back(std::move(*norm), &data);
        }
        return entries;
    }

    // The pack body, shared by the plain writer and the appender so the two
    // can't drift into different formats. Returns the pack length.
    static std::optional<uint64_t> write_pack(std::ofstream& out,
                                              const Prepared& entries) {
        out.write(MAGIC, 4);
        write_u32(out, VERSION);
        write_u32(out, static_cast<uint32_t>(entries.size()));
        uint64_t cursor = 12;
        for (const auto& [name, _] : entries) cursor += 4 + name.size() + 16;
        for (const auto& [name, data] : entries) {
            write_u32(out, static_cast<uint32_t>(name.size()));
            out.write(name.data(), static_cast<std::streamsize>(name.size()));
            write_u64(out, cursor);
            write_u64(out, data->size());
            cursor += data->size();
        }
        for (const auto& [_, data] : entries) {
            if (!data->empty()) {
                out.write(reinterpret_cast<const char*>(data->data()),
                          static_cast<std::streamsize>(data->size()));
            }
        }
        if (!out) return std::nullopt;
        return cursor;
    }

    OpenStatus parse_pack(std::ifstream& in, uint64_t offset, uint64_t length) {
        close();
        if (length < 4) return OpenStatus::NotAPack;
        in.clear();
        in.seekg(static_cast<std::streamoff>(offset));
        char magic[4] = {};
        if (!in || !read_exact(in, magic, 4)) return OpenStatus::Invalid;
        if (std::memcmp(magic, MAGIC, 4) != 0) return OpenStatus::NotAPack;
        if (length < 12) return OpenStatus::Invalid;
        uint32_t version = 0;
        uint32_t count = 0;
        if (!read_int(in, version) || !read_int(in, count))
            return OpenStatus::Invalid;
        if (version != VERSION) return OpenStatus::Unsupported;
        // The smallest index record is 21 bytes: a one-byte name plus its
        // length, offset, and size. A count that can't fit is corrupt, and
        // saying so here keeps a hostile count from sizing an allocation.
        if (count > (length - 12) / 21 && count != 0)
            return OpenStatus::Invalid;

        uint64_t pos = 12;
        std::unordered_map<std::string, Entry> index;
        for (uint32_t i = 0; i < count; i++) {
            if (length - pos < 4) return OpenStatus::Invalid;
            uint32_t name_len = 0;
            if (!read_int(in, name_len)) return OpenStatus::Invalid;
            pos += 4;
            // Bounds first, allocation second. The old reader sized a string
            // from name_len before checking it against the file.
            if (name_len == 0 || length - pos < 16 ||
                name_len > length - pos - 16) {
                return OpenStatus::Invalid;
            }
            std::string raw(name_len, '\0');
            if (!read_exact(in, raw.data(), name_len)) return OpenStatus::Invalid;
            pos += name_len;
            Entry entry{};
            if (!read_int(in, entry.offset) || !read_int(in, entry.size))
                return OpenStatus::Invalid;
            pos += 16;
            auto name = normalize_key(raw);
            if (!name || index.contains(*name)) return OpenStatus::Invalid;
            index.emplace(std::move(*name), entry);
        }
        const uint64_t header_end = pos;
        for (const auto& [_, entry] : index) {
            // Data lives after the index and inside this pack. A range
            // pointing into the header, into the host executable, or past
            // the pack makes the whole pack untrustworthy, not just that
            // entry. Overlapping ranges stay legal, since a packer may
            // share bytes between identical files.
            if (entry.offset < header_end || entry.offset > length ||
                entry.size > length - entry.offset) {
                return OpenStatus::Invalid;
            }
        }
        index_ = std::move(index);
        sorted_keys_.reserve(index_.size());
        for (const auto& [name, _] : index_) sorted_keys_.push_back(name);
        std::sort(sorted_keys_.begin(), sorted_keys_.end());
        pack_offset_ = offset;
        pack_length_ = length;
        return OpenStatus::Ok;
    }

    OpenStatus open_from_footer(std::ifstream& in, uint64_t file_size) {
        static constexpr uint64_t TAIL_SCAN = 256 * 1024;
        const uint64_t scan_len = std::min(file_size, TAIL_SCAN);
        const uint64_t scan_start = file_size - scan_len;
        std::vector<uint8_t> tail(static_cast<size_t>(scan_len));
        in.clear();
        in.seekg(static_cast<std::streamoff>(scan_start));
        if (!in || !read_exact(in, tail.data(), scan_len))
            return OpenStatus::Invalid;
        const auto magic = footer_magic();
        // Latest footer first. A candidate whose bounds don't land exactly
        // on an APAK header is treated as coincidence and the scan
        // continues, except at EOF, where a footer with broken bounds is a
        // damaged overlay rather than random bytes.
        for (uint64_t i = scan_len - FOOTER_SIZE + 1; i-- > 0;) {
            if (std::memcmp(tail.data() + i, magic.data(), magic.size()) != 0)
                continue;
            const uint64_t footer_at = scan_start + i;
            const uint64_t offset = decode_u64(tail.data() + i + 8);
            const uint64_t length = decode_u64(tail.data() + i + 16);
            const bool at_eof = footer_at + FOOTER_SIZE == file_size;
            if (length < 12 || offset > footer_at || length != footer_at - offset) {
                if (at_eof) return OpenStatus::Invalid;
                continue;
            }
            const OpenStatus status = parse_pack(in, offset, length);
            if (status == OpenStatus::NotAPack) {
                if (at_eof) return OpenStatus::Invalid;
                continue;
            }
            if (status == OpenStatus::Ok) has_footer_ = true;
            else close();
            return status;
        }
        return OpenStatus::NotAPack;
    }

    std::string path_;
    std::unordered_map<std::string, Entry> index_;
    std::vector<std::string> sorted_keys_;
    uint64_t pack_offset_ = 0;
    uint64_t pack_length_ = 0;
    bool has_footer_ = false;
};

}  // namespace afterhours

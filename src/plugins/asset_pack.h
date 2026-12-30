#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <optional>
#include <span>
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

class AssetPack : public AssetReader {
   public:
    static constexpr char MAGIC[4] = {'A', 'P', 'A', 'K'};
    static constexpr uint32_t VERSION = 1;

    struct Entry {
        uint64_t offset = 0;
        uint64_t size = 0;
    };

    static bool write(
        const std::string& path,
        const std::vector<std::pair<std::string, std::vector<uint8_t>>>&
            files) {
        std::unordered_map<std::string, bool> seen;
        for (const auto& [name, _] : files)
            if (name.empty() || !seen.emplace(name, true).second) return false;
        std::ofstream out(path, std::ios::binary);
        if (!out) return false;
        out.write(MAGIC, 4);
        uint32_t ver = VERSION;
        uint32_t count = static_cast<uint32_t>(files.size());
        out.write(reinterpret_cast<const char*>(&ver), sizeof(ver));
        out.write(reinterpret_cast<const char*>(&count), sizeof(count));

        uint64_t header_bytes = 4 + 4 + 4;
        for (const auto& [name, _] : files) {
            header_bytes += 4 + name.size() + 8 + 8;
        }
        uint64_t cursor = header_bytes;
        for (const auto& [name, data] : files) {
            uint32_t len = static_cast<uint32_t>(name.size());
            uint64_t sz = static_cast<uint64_t>(data.size());
            out.write(reinterpret_cast<const char*>(&len), sizeof(len));
            out.write(name.data(), static_cast<std::streamsize>(len));
            out.write(reinterpret_cast<const char*>(&cursor), sizeof(cursor));
            out.write(reinterpret_cast<const char*>(&sz), sizeof(sz));
            cursor += sz;
        }
        for (const auto& [_, data] : files) {
            if (!data.empty()) {
                out.write(reinterpret_cast<const char*>(data.data()),
                          static_cast<std::streamsize>(data.size()));
            }
        }
        out.close();
        return out.good();
    }

    bool open(const std::string& path) {
        close();
        std::ifstream in(path, std::ios::binary | std::ios::ate);
        if (!in) return false;
        const auto file_size = static_cast<uint64_t>(in.tellg());
        in.seekg(0);
        char magic[4] = {};
        uint32_t ver = 0;
        uint32_t count = 0;
        in.read(magic, 4);
        in.read(reinterpret_cast<char*>(&ver), sizeof(ver));
        in.read(reinterpret_cast<char*>(&count), sizeof(count));
        if (!in || std::memcmp(magic, MAGIC, 4) != 0 || ver != VERSION) {
            return false;
        }
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t len = 0;
            in.read(reinterpret_cast<char*>(&len), sizeof(len));
            std::string name(len, '\0');
            in.read(name.data(), static_cast<std::streamsize>(len));
            Entry e{};
            in.read(reinterpret_cast<char*>(&e.offset), sizeof(e.offset));
            in.read(reinterpret_cast<char*>(&e.size), sizeof(e.size));
            // A truncated table, a duplicate path, or a range outside the
            // file makes the whole pack untrustworthy, not just that entry.
            if (!in || name.empty() || index_.contains(name) ||
                e.offset > file_size || e.size > file_size - e.offset) {
                close();
                return false;
            }
            index_.emplace(std::move(name), e);
        }
        path_ = path;
        return true;
    }

    void close() {
        index_.clear();
        path_.clear();
    }

    bool contains(std::string_view key) const override {
        return index_.contains(std::string(key));
    }

    std::optional<std::vector<uint8_t>> read(
        std::string_view key) const override {
        auto it = index_.find(std::string(key));
        if (it == index_.end()) return std::nullopt;
        std::ifstream in(path_, std::ios::binary);
        if (!in) return std::nullopt;
        in.seekg(static_cast<std::streamoff>(it->second.offset));
        std::vector<uint8_t> buf(static_cast<size_t>(it->second.size));
        if (!buf.empty()) {
            in.read(reinterpret_cast<char*>(buf.data()),
                    static_cast<std::streamsize>(buf.size()));
        }
        if (!in) return std::nullopt;
        return buf;
    }

    std::vector<std::string> keys() const override {
        std::vector<std::string> out;
        out.reserve(index_.size());
        for (const auto& [name, _] : index_) out.push_back(name);
        std::sort(out.begin(), out.end());
        return out;
    }

    size_t size() const override { return index_.size(); }

   private:
    std::string path_;
    std::unordered_map<std::string, Entry> index_;
};

}  // namespace afterhours

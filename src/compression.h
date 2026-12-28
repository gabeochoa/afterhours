#pragma once

// Raw DEFLATE (RFC 1951) compression, byte-compatible with raylib's
// CompressData/DecompressData (which emit raw DEFLATE, not the zlib
// wrapper): data written by either implementation reads back through
// the other. The compressor emits stored (uncompressed) blocks — valid
// DEFLATE, larger than raylib's output; the inflater handles stored,
// fixed-Huffman and dynamic-Huffman blocks. Zlib-wrapped input is also
// accepted (header + Adler-32 verified) for interop with zlib writers.

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

#include "config.h"

namespace afterhours {

// Raw DEFLATE stream of stored blocks (max 65535 bytes each), matching
// raylib CompressData's format.
std::vector<std::uint8_t> compress_data(std::span<const std::uint8_t> data);

// Inflates a raw DEFLATE stream (stored/fixed/dynamic blocks), as
// raylib CompressData emits. Zlib-wrapped input (CMF/FLG header +
// Adler-32 trailer) is also accepted and its checksum verified.
// Returns nullopt on corruption.
std::optional<std::vector<std::uint8_t>>
decompress_data(std::span<const std::uint8_t> data);

} // namespace afterhours

#ifndef AH_COMPILED
#include "compression_impl.h"
#endif

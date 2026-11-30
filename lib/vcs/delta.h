#pragma once

// Binary delta encoding in the spirit of Subversion's svndiff / xdelta.
//
// A delta turns a source string into a target string with three instructions:
//   COPY_SOURCE(offset, len)  copy bytes from the source,
//   COPY_TARGET(back, len)    copy bytes already produced in the target,
//                             `back` bytes behind the write position (may
//                             overlap the write position, giving run-length
//                             encoding for free),
//   NEW(len, bytes)           insert literal bytes.
//
// Differences from svndiff that make deltas smaller for text histories:
//   - the common prefix and suffix are emitted as single copies up front,
//   - the encoder finds COPY_TARGET matches (svn's xdelta only copies from the
//     source; svn uses target copies only inside vdelta windows),
//   - source offsets are stored relative to the end of the previous source
//     copy, so nearby copies cost one or two bytes,
//   - no 100 KB window limit: the whole source is indexed at once.
//
// Wire format: varint sourceLen, varint targetLen, then instructions; each
// instruction is varint (len << 2 | op), followed by a zigzag varint relative
// source offset (COPY_SOURCE), a varint back distance (COPY_TARGET) or `len`
// literal bytes (NEW).

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace vcs {

struct DeltaOptions {
    // Granularity of the source index; matches shorter than this are never
    // found, matches of at least 2 * blockSize - 1 bytes always are.
    std::size_t blockSize = 16;
};

// Encodes `target` as a delta against `source`.
std::string encodeDelta(std::string_view source, std::string_view target, const DeltaOptions& options = {});

// Reconstructs the target from `source` and a delta produced by encodeDelta.
// Throws vcs::Error if the delta is malformed or `source` has the wrong length.
std::string applyDelta(std::string_view source, std::string_view delta);

// Length of the source / target a delta was built for, read from its header.
std::uint64_t deltaSourceSize(std::string_view delta);
std::uint64_t deltaTargetSize(std::string_view delta);

}  // namespace vcs

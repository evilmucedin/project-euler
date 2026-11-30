#pragma once

// Append-only byte storage backing a Repository: either an in-memory buffer
// or a single log file. Reads are positional, so concurrent readers never
// share a file cursor.

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

namespace vcs {

class Storage {
public:
    virtual ~Storage() = default;

    virtual std::uint64_t size() const = 0;
    // Appends bytes and returns the offset they were written at.
    virtual std::uint64_t append(std::string_view bytes) = 0;
    // Reads exactly `length` bytes at `offset`; throws vcs::Error otherwise.
    virtual std::string read(std::uint64_t offset, std::uint64_t length) const = 0;
    // Drops everything from `length` onwards (used to discard a torn write).
    virtual void truncate(std::uint64_t length) = 0;
};

std::unique_ptr<Storage> makeMemoryStorage();

// Opens (creating if needed) an append-only file. With `sync`, every append is
// followed by fsync so a commit that returned survives a crash.
std::unique_ptr<Storage> makeFileStorage(const std::string& path, bool sync);

}  // namespace vcs

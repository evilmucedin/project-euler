#pragma once

// Low-level helpers shared by the vcs library: error type, LEB128 varints,
// fixed-width little-endian integers and a 64-bit FNV-1a checksum.

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace vcs {

class Error : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

inline void putVarint(std::string& out, std::uint64_t v) {
    while (v >= 0x80) {
        out.push_back(static_cast<char>((v & 0x7F) | 0x80));
        v >>= 7;
    }
    out.push_back(static_cast<char>(v));
}

inline void putFixed64(std::string& out, std::uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        out.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
    }
}

inline void putString(std::string& out, std::string_view s) {
    putVarint(out, s.size());
    out.append(s.data(), s.size());
}

inline std::uint64_t zigzag(std::int64_t v) {
    return (static_cast<std::uint64_t>(v) << 1) ^ static_cast<std::uint64_t>(v >> 63);
}

inline std::int64_t unzigzag(std::uint64_t v) {
    return static_cast<std::int64_t>(v >> 1) ^ -static_cast<std::int64_t>(v & 1);
}

// Bounds-checked sequential reader over a byte buffer; throws vcs::Error on
// malformed or truncated input.
class Reader {
public:
    explicit Reader(std::string_view data) : data_(data) {}
    // The reader only views its input; refuse temporaries it would outlive.
    explicit Reader(std::string&&) = delete;

    bool done() const { return pos_ == data_.size(); }
    std::size_t pos() const { return pos_; }
    std::size_t remaining() const { return data_.size() - pos_; }

    std::uint64_t varint() {
        std::uint64_t result = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (pos_ >= data_.size()) {
                throw Error("vcs: truncated varint");
            }
            const auto byte = static_cast<unsigned char>(data_[pos_++]);
            result |= static_cast<std::uint64_t>(byte & 0x7F) << shift;
            if ((byte & 0x80) == 0) {
                return result;
            }
        }
        throw Error("vcs: varint too long");
    }

    std::uint64_t fixed64() {
        need(8);
        std::uint64_t v = 0;
        for (int i = 0; i < 8; ++i) {
            v |= static_cast<std::uint64_t>(static_cast<unsigned char>(data_[pos_ + i])) << (8 * i);
        }
        pos_ += 8;
        return v;
    }

    std::uint8_t byte() {
        need(1);
        return static_cast<std::uint8_t>(data_[pos_++]);
    }

    std::string_view bytes(std::uint64_t n) {
        need(n);
        std::string_view result = data_.substr(pos_, static_cast<std::size_t>(n));
        pos_ += static_cast<std::size_t>(n);
        return result;
    }

    std::string string() { return std::string(bytes(varint())); }

private:
    void need(std::uint64_t n) const {
        if (n > data_.size() - pos_) {
            throw Error("vcs: truncated input");
        }
    }

    std::string_view data_;
    std::size_t pos_ = 0;
};

inline std::uint64_t fnv1a64(std::string_view data, std::uint64_t h = 0xcbf29ce484222325ULL) {
    for (const char c : data) {
        h ^= static_cast<unsigned char>(c);
        h *= 0x100000001b3ULL;
    }
    return h;
}

}  // namespace vcs

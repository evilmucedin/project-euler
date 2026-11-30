#include "lib/vcs/delta.h"

#include "lib/vcs/encoding.h"

#include <algorithm>
#include <cstring>
#include <vector>

namespace vcs {

namespace {

enum Op : std::uint64_t {
    kNew = 0,
    kCopySource = 1,
    kCopyTarget = 2,
};

constexpr std::uint32_t kEmpty = 0xFFFFFFFFu;

// Adler-32 style rolling checksum over a fixed-size block, as in svn's xdelta.
class RollingHash {
public:
    RollingHash(const unsigned char* data, std::size_t blockSize) : blockSize_(static_cast<std::uint32_t>(blockSize)) {
        for (std::size_t i = 0; i < blockSize; ++i) {
            a_ += data[i];
            b_ += a_;
        }
    }

    void roll(unsigned char out, unsigned char in) {
        a_ += static_cast<std::uint32_t>(in) - out;
        b_ += a_ - blockSize_ * out;
    }

    std::uint32_t value() const { return (b_ << 16) ^ (a_ & 0xFFFF) ^ (b_ >> 16); }

private:
    std::uint32_t blockSize_;
    std::uint32_t a_ = 0;
    std::uint32_t b_ = 0;
};

std::uint32_t blockHash(const unsigned char* data, std::size_t blockSize) {
    return RollingHash(data, blockSize).value();
}

// Single-slot hash table from block checksum to block start offset.
class BlockTable {
public:
    explicit BlockTable(std::size_t expectedBlocks) {
        std::size_t size = 16;
        while (size < 2 * expectedBlocks) {
            size <<= 1;
        }
        slots_.assign(size, kEmpty);
        mask_ = size - 1;
    }

    void insert(std::uint32_t hash, std::uint32_t pos) { slots_[slot(hash)] = pos; }
    std::uint32_t find(std::uint32_t hash) const { return slots_[slot(hash)]; }

private:
    std::size_t slot(std::uint32_t hash) const {
        std::uint64_t h = hash * 0x9E3779B97F4A7C15ULL;
        return static_cast<std::size_t>(h >> 32) & mask_;
    }

    std::vector<std::uint32_t> slots_;
    std::size_t mask_ = 0;
};

class Emitter {
public:
    Emitter(std::string& out, std::string_view target) : out_(out), target_(target) {}

    void copySource(std::uint64_t offset, std::uint64_t len, std::uint64_t at) {
        if (len == 0) {
            return;
        }
        flushLiteral(at);
        if (lastOp_ == kCopySource && offset == sourceEnd_) {
            pendingLen_ += len;
        } else {
            flushCopy();
            lastOp_ = kCopySource;
            pendingOffset_ = offset;
            pendingLen_ = len;
        }
        sourceEnd_ = offset + len;
        literalStart_ = at + len;
    }

    void copyTarget(std::uint64_t from, std::uint64_t len, std::uint64_t at) {
        if (len == 0) {
            return;
        }
        flushLiteral(at);
        flushCopy();
        lastOp_ = kCopyTarget;
        pendingOffset_ = at - from;
        pendingLen_ = len;
        literalStart_ = at + len;
    }

    // Emits target[literalStart, upTo) as NEW data.
    void flushLiteral(std::uint64_t upTo) {
        if (upTo <= literalStart_) {
            return;
        }
        flushCopy();
        const std::uint64_t len = upTo - literalStart_;
        putVarint(out_, (len << 2) | kNew);
        out_.append(target_.data() + literalStart_, static_cast<std::size_t>(len));
        literalStart_ = upTo;
    }

    void finish(std::uint64_t end) {
        flushLiteral(end);
        flushCopy();
    }

    std::uint64_t literalStart() const { return literalStart_; }

private:
    void flushCopy() {
        if (lastOp_ == kCopySource) {
            putVarint(out_, (pendingLen_ << 2) | kCopySource);
            putVarint(out_, zigzag(static_cast<std::int64_t>(pendingOffset_) - static_cast<std::int64_t>(emittedSourceEnd_)));
            emittedSourceEnd_ = pendingOffset_ + pendingLen_;
        } else if (lastOp_ == kCopyTarget) {
            putVarint(out_, (pendingLen_ << 2) | kCopyTarget);
            putVarint(out_, pendingOffset_);
        }
        lastOp_ = kNew;
    }

    std::string& out_;
    std::string_view target_;
    std::uint64_t literalStart_ = 0;
    std::uint64_t lastOp_ = kNew;  // kNew means "no pending copy"
    std::uint64_t pendingOffset_ = 0;
    std::uint64_t pendingLen_ = 0;
    std::uint64_t sourceEnd_ = 0;
    std::uint64_t emittedSourceEnd_ = 0;
};

struct Match {
    std::size_t targetStart = 0;  // where the match begins in the target
    std::size_t from = 0;         // where it begins in the source / target
    std::size_t len = 0;
};

}  // namespace

std::string encodeDelta(std::string_view source, std::string_view target, const DeltaOptions& options) {
    if (source.size() >= kEmpty || target.size() >= kEmpty) {
        throw Error("vcs: delta inputs must be smaller than 4 GiB");
    }
    const std::size_t block = std::max<std::size_t>(options.blockSize, 4);
    const auto* src = reinterpret_cast<const unsigned char*>(source.data());
    const auto* tgt = reinterpret_cast<const unsigned char*>(target.data());
    const std::size_t srcLen = source.size();
    const std::size_t tgtLen = target.size();

    std::string out;
    putVarint(out, srcLen);
    putVarint(out, tgtLen);
    Emitter emit(out, target);

    // Common prefix and suffix.
    const std::size_t common = std::min(srcLen, tgtLen);
    std::size_t prefix = 0;
    while (prefix < common && src[prefix] == tgt[prefix]) {
        ++prefix;
    }
    std::size_t suffix = 0;
    while (suffix < common - prefix && src[srcLen - 1 - suffix] == tgt[tgtLen - 1 - suffix]) {
        ++suffix;
    }
    emit.copySource(0, prefix, 0);
    const std::size_t end = tgtLen - suffix;  // the middle is target[prefix, end)

    if (end - prefix >= block) {
        BlockTable sourceTable(srcLen / block + 1);
        for (std::size_t pos = 0; pos + block <= srcLen; pos += block) {
            sourceTable.insert(blockHash(src + pos, block), static_cast<std::uint32_t>(pos));
        }
        BlockTable targetTable(tgtLen / block + 1);
        std::size_t nextTargetBlock = 0;

        std::size_t p = prefix;
        RollingHash hash(tgt + p, block);
        while (p + block <= end) {
            // Index target blocks that lie entirely before p.
            while (nextTargetBlock + block <= p) {
                targetTable.insert(blockHash(tgt + nextTargetBlock, block), static_cast<std::uint32_t>(nextTargetBlock));
                nextTargetBlock += block;
            }
            const std::uint32_t h = hash.value();
            const std::size_t literalStart = static_cast<std::size_t>(emit.literalStart());
            Match best;
            bool bestFromSource = true;

            auto consider = [&](const unsigned char* base, std::size_t baseLen, std::size_t cand, bool fromSource) {
                if (cand == kEmpty || std::memcmp(base + cand, tgt + p, block) != 0) {
                    return;
                }
                std::size_t fwd = block;
                const std::size_t maxFwd = std::min(baseLen - cand, end - p);
                while (fwd < maxFwd && base[cand + fwd] == tgt[p + fwd]) {
                    ++fwd;
                }
                std::size_t back = 0;
                while (back < cand && back < p - literalStart && base[cand - back - 1] == tgt[p - back - 1]) {
                    ++back;
                }
                if (fwd + back > best.len) {
                    best = Match{p - back, cand - back, fwd + back};
                    bestFromSource = fromSource;
                }
            };
            consider(src, srcLen, sourceTable.find(h), true);
            // Target copies may read up to the current position (overlap is fine).
            consider(tgt, tgtLen, targetTable.find(h), false);

            if (best.len >= block) {
                if (bestFromSource) {
                    emit.copySource(best.from, best.len, best.targetStart);
                } else {
                    emit.copyTarget(best.from, best.len, best.targetStart);
                }
                p = best.targetStart + best.len;
                if (p + block <= end) {
                    hash = RollingHash(tgt + p, block);
                }
                continue;
            }
            if (p + block < end) {
                hash.roll(tgt[p], tgt[p + block]);
            }
            ++p;
        }
    }
    emit.flushLiteral(end);
    emit.copySource(srcLen - suffix, suffix, end);
    emit.finish(tgtLen);
    return out;
}

std::string applyDelta(std::string_view source, std::string_view delta) {
    Reader in(delta);
    const std::uint64_t srcLen = in.varint();
    const std::uint64_t tgtLen = in.varint();
    if (srcLen != source.size()) {
        throw Error("vcs: delta source length mismatch");
    }
    if (tgtLen > (std::uint64_t{1} << 40)) {
        throw Error("vcs: delta target too large");
    }
    std::string out;
    out.reserve(static_cast<std::size_t>(tgtLen));
    std::uint64_t sourceEnd = 0;
    while (!in.done()) {
        const std::uint64_t head = in.varint();
        const std::uint64_t op = head & 3;
        const std::uint64_t len = head >> 2;
        if (len > tgtLen - out.size()) {
            throw Error("vcs: delta overflows target");
        }
        if (op == kNew) {
            const std::string_view bytes = in.bytes(len);
            out.append(bytes.data(), bytes.size());
        } else if (op == kCopySource) {
            const std::int64_t offset = static_cast<std::int64_t>(sourceEnd) + unzigzag(in.varint());
            if (offset < 0 || static_cast<std::uint64_t>(offset) > srcLen || len > srcLen - static_cast<std::uint64_t>(offset)) {
                throw Error("vcs: delta source copy out of range");
            }
            out.append(source.data() + offset, static_cast<std::size_t>(len));
            sourceEnd = static_cast<std::uint64_t>(offset) + len;
        } else if (op == kCopyTarget) {
            const std::uint64_t back = in.varint();
            if (back == 0 || back > out.size()) {
                throw Error("vcs: delta target copy out of range");
            }
            std::size_t from = out.size() - static_cast<std::size_t>(back);
            if (back >= len) {
                out.append(out, from, static_cast<std::size_t>(len));
            } else {
                for (std::uint64_t i = 0; i < len; ++i) {
                    out.push_back(out[from++]);
                }
            }
        } else {
            throw Error("vcs: unknown delta instruction");
        }
    }
    if (out.size() != tgtLen) {
        throw Error("vcs: delta target length mismatch");
    }
    return out;
}

std::uint64_t deltaSourceSize(std::string_view delta) {
    Reader in(delta);
    return in.varint();
}

std::uint64_t deltaTargetSize(std::string_view delta) {
    Reader in(delta);
    in.varint();
    return in.varint();
}

}  // namespace vcs

#include "lib/vcs/diff.h"

#include <algorithm>
#include <unordered_map>

namespace vcs {

namespace {

using Index = std::ptrdiff_t;

// Marks deleted elements of `a` and inserted elements of `b`; whatever stays
// unmarked is the longest common subsequence.
class Myers {
public:
    Myers(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b,
          std::vector<char>& deleted, std::vector<char>& inserted)
        : a_(a), b_(b), deleted_(deleted), inserted_(inserted) {}

    void compare(Index aLo, Index aHi, Index bLo, Index bHi) {
        while (aLo < aHi && bLo < bHi && a_[aLo] == b_[bLo]) {
            ++aLo;
            ++bLo;
        }
        while (aLo < aHi && bLo < bHi && a_[aHi - 1] == b_[bHi - 1]) {
            --aHi;
            --bHi;
        }
        if (aLo == aHi) {
            std::fill(inserted_.begin() + bLo, inserted_.begin() + bHi, 1);
            return;
        }
        if (bLo == bHi) {
            std::fill(deleted_.begin() + aLo, deleted_.begin() + aHi, 1);
            return;
        }
        Index x = 0;
        Index y = 0;
        if (!middleSnake(aLo, aHi, bLo, bHi, x, y)) {
            std::fill(deleted_.begin() + aLo, deleted_.begin() + aHi, 1);
            std::fill(inserted_.begin() + bLo, inserted_.begin() + bHi, 1);
            return;
        }
        compare(aLo, aLo + x, bLo, bLo + y);
        compare(aLo + x, aHi, bLo + y, bHi);
    }

private:
    // Finds a point (x, y), relative to (aLo, bLo), on an optimal edit path by
    // running the forward and reverse searches until they overlap.
    bool middleSnake(Index aLo, Index aHi, Index bLo, Index bHi, Index& splitX, Index& splitY) {
        const Index n = aHi - aLo;
        const Index m = bHi - bLo;
        const Index maxD = (n + m + 1) / 2;
        const Index offset = maxD;
        const Index length = 2 * maxD + 2;
        forward_.assign(static_cast<std::size_t>(length), -1);
        reverse_.assign(static_cast<std::size_t>(length), -1);
        forward_[offset + 1] = 0;
        reverse_[offset + 1] = 0;
        const Index delta = n - m;
        const bool front = (delta % 2) != 0;
        Index k1Start = 0;
        Index k1End = 0;
        Index k2Start = 0;
        Index k2End = 0;
        for (Index d = 0; d < maxD; ++d) {
            for (Index k1 = -d + k1Start; k1 <= d - k1End; k1 += 2) {
                const Index k1Offset = offset + k1;
                Index x1;
                if (k1 == -d || (k1 != d && forward_[k1Offset - 1] < forward_[k1Offset + 1])) {
                    x1 = forward_[k1Offset + 1];
                } else {
                    x1 = forward_[k1Offset - 1] + 1;
                }
                Index y1 = x1 - k1;
                while (x1 < n && y1 < m && a_[aLo + x1] == b_[bLo + y1]) {
                    ++x1;
                    ++y1;
                }
                forward_[k1Offset] = x1;
                if (x1 > n) {
                    k1End += 2;
                } else if (y1 > m) {
                    k1Start += 2;
                } else if (front) {
                    const Index k2Offset = offset + delta - k1;
                    if (k2Offset >= 0 && k2Offset < length && reverse_[k2Offset] != -1) {
                        const Index x2 = n - reverse_[k2Offset];
                        if (x1 >= x2) {
                            splitX = x1;
                            splitY = y1;
                            return true;
                        }
                    }
                }
            }
            for (Index k2 = -d + k2Start; k2 <= d - k2End; k2 += 2) {
                const Index k2Offset = offset + k2;
                Index x2;
                if (k2 == -d || (k2 != d && reverse_[k2Offset - 1] < reverse_[k2Offset + 1])) {
                    x2 = reverse_[k2Offset + 1];
                } else {
                    x2 = reverse_[k2Offset - 1] + 1;
                }
                Index y2 = x2 - k2;
                while (x2 < n && y2 < m && a_[aHi - x2 - 1] == b_[bHi - y2 - 1]) {
                    ++x2;
                    ++y2;
                }
                reverse_[k2Offset] = x2;
                if (x2 > n) {
                    k2End += 2;
                } else if (y2 > m) {
                    k2Start += 2;
                } else if (!front) {
                    const Index k1Offset = offset + delta - k2;
                    if (k1Offset >= 0 && k1Offset < length && forward_[k1Offset] != -1) {
                        const Index x1 = forward_[k1Offset];
                        const Index y1 = offset + x1 - k1Offset;
                        if (x1 >= n - x2) {
                            splitX = x1;
                            splitY = y1;
                            return true;
                        }
                    }
                }
            }
        }
        return false;
    }

    const std::vector<std::uint32_t>& a_;
    const std::vector<std::uint32_t>& b_;
    std::vector<char>& deleted_;
    std::vector<char>& inserted_;
    std::vector<Index> forward_;
    std::vector<Index> reverse_;
};

void pushOp(std::vector<DiffOp>& ops, DiffOp::Kind kind, std::size_t oldStart, std::size_t newStart) {
    if (!ops.empty() && ops.back().kind == kind) {
        ++ops.back().count;
    } else {
        ops.push_back(DiffOp{kind, oldStart, newStart, 1});
    }
}

}  // namespace

std::vector<std::string_view> splitLines(std::string_view text) {
    std::vector<std::string_view> lines;
    std::size_t start = 0;
    while (start < text.size()) {
        const std::size_t nl = text.find('\n', start);
        const std::size_t end = nl == std::string_view::npos ? text.size() : nl + 1;
        lines.push_back(text.substr(start, end - start));
        start = end;
    }
    return lines;
}

std::vector<DiffOp> diffSequences(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    std::vector<char> deleted(a.size(), 0);
    std::vector<char> inserted(b.size(), 0);
    Myers(a, b, deleted, inserted).compare(0, static_cast<Index>(a.size()), 0, static_cast<Index>(b.size()));

    std::vector<DiffOp> ops;
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < a.size() || j < b.size()) {
        if (i < a.size() && deleted[i]) {
            pushOp(ops, DiffOp::Delete, i, j);
            ++i;
        } else if (j < b.size() && inserted[j]) {
            pushOp(ops, DiffOp::Insert, i, j);
            ++j;
        } else {
            pushOp(ops, DiffOp::Equal, i, j);
            ++i;
            ++j;
        }
    }
    return ops;
}

std::vector<DiffOp> diffLines(std::string_view oldText, std::string_view newText) {
    const std::vector<std::string_view> oldLines = splitLines(oldText);
    const std::vector<std::string_view> newLines = splitLines(newText);
    std::unordered_map<std::string_view, std::uint32_t> ids;
    auto intern = [&ids](const std::vector<std::string_view>& lines) {
        std::vector<std::uint32_t> result;
        result.reserve(lines.size());
        for (const std::string_view line : lines) {
            result.push_back(ids.emplace(line, static_cast<std::uint32_t>(ids.size())).first->second);
        }
        return result;
    };
    const std::vector<std::uint32_t> a = intern(oldLines);
    const std::vector<std::uint32_t> b = intern(newLines);
    return diffSequences(a, b);
}

DiffStats diffStats(const std::vector<DiffOp>& ops) {
    DiffStats stats;
    for (const DiffOp& op : ops) {
        if (op.kind == DiffOp::Insert) {
            stats.added += op.count;
        } else if (op.kind == DiffOp::Delete) {
            stats.removed += op.count;
        }
    }
    return stats;
}

std::string unifiedDiff(std::string_view oldText, std::string_view newText, std::string_view oldLabel,
                        std::string_view newLabel, std::size_t context) {
    const std::vector<std::string_view> oldLines = splitLines(oldText);
    const std::vector<std::string_view> newLines = splitLines(newText);
    const std::vector<DiffOp> ops = diffLines(oldText, newText);

    // One entry per line of the edit script.
    struct Line {
        DiffOp::Kind kind;
        std::size_t oldIndex;
        std::size_t newIndex;
    };
    std::vector<Line> script;
    for (const DiffOp& op : ops) {
        for (std::size_t i = 0; i < op.count; ++i) {
            script.push_back(Line{op.kind, op.oldStart + (op.kind == DiffOp::Insert ? 0 : i),
                                  op.newStart + (op.kind == DiffOp::Delete ? 0 : i)});
        }
    }

    std::string out;
    auto appendLine = [&out](char marker, std::string_view line) {
        out.push_back(marker);
        out.append(line.data(), line.size());
        if (line.empty() || line.back() != '\n') {
            out.append("\n\\ No newline at end of file\n");
        }
    };

    std::size_t pos = 0;
    while (pos < script.size()) {
        while (pos < script.size() && script[pos].kind == DiffOp::Equal) {
            ++pos;
        }
        if (pos == script.size()) {
            break;
        }
        if (out.empty()) {
            out.append("--- ").append(oldLabel.data(), oldLabel.size()).append("\n");
            out.append("+++ ").append(newLabel.data(), newLabel.size()).append("\n");
        }
        // Extend the hunk while the gaps between changes are at most 2 * context.
        const std::size_t begin = pos >= context ? pos - context : 0;
        std::size_t lastChange = pos;
        std::size_t scan = pos;
        while (scan < script.size()) {
            if (script[scan].kind != DiffOp::Equal) {
                lastChange = scan;
            } else if (scan - lastChange > 2 * context) {
                break;
            }
            ++scan;
        }
        const std::size_t end = std::min(script.size(), lastChange + context + 1);

        std::size_t oldCount = 0;
        std::size_t newCount = 0;
        for (std::size_t i = begin; i < end; ++i) {
            oldCount += script[i].kind != DiffOp::Insert;
            newCount += script[i].kind != DiffOp::Delete;
        }
        const std::size_t oldStart = script[begin].oldIndex + (oldCount > 0 ? 1 : 0);
        const std::size_t newStart = script[begin].newIndex + (newCount > 0 ? 1 : 0);
        out.append("@@ -").append(std::to_string(oldStart));
        if (oldCount != 1) {
            out.append(",").append(std::to_string(oldCount));
        }
        out.append(" +").append(std::to_string(newStart));
        if (newCount != 1) {
            out.append(",").append(std::to_string(newCount));
        }
        out.append(" @@\n");
        for (std::size_t i = begin; i < end; ++i) {
            const Line& line = script[i];
            if (line.kind == DiffOp::Equal) {
                appendLine(' ', oldLines[line.oldIndex]);
            } else if (line.kind == DiffOp::Delete) {
                appendLine('-', oldLines[line.oldIndex]);
            } else {
                appendLine('+', newLines[line.newIndex]);
            }
        }
        pos = end;
    }
    return out;
}

}  // namespace vcs

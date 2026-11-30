#pragma once

// Line-oriented diff: Myers' O(ND) algorithm with the linear-space
// "middle snake" refinement, common prefix / suffix trimming and line
// interning, plus unified-diff formatting (the output `svn diff` produces).

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace vcs {

struct DiffOp {
    enum Kind { Equal, Delete, Insert };
    Kind kind;
    std::size_t oldStart;  // index of the first line in the old sequence
    std::size_t newStart;  // index of the first line in the new sequence
    std::size_t count;     // number of lines
};

// Splits text into lines; each line keeps its trailing '\n'. The last line
// has no '\n' if the text does not end with one. Empty text has no lines.
std::vector<std::string_view> splitLines(std::string_view text);

// Minimal edit script between two sequences of symbols. Consecutive ops of the
// same kind are merged; Delete runs precede Insert runs within a change.
std::vector<DiffOp> diffSequences(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b);

// Minimal line edit script between two texts.
std::vector<DiffOp> diffLines(std::string_view oldText, std::string_view newText);

struct DiffStats {
    std::size_t added = 0;
    std::size_t removed = 0;
};
DiffStats diffStats(const std::vector<DiffOp>& ops);

// Unified diff with `context` lines of context, e.g.
//   --- a.txt (revision 1)
//   +++ a.txt (revision 2)
//   @@ -1,3 +1,3 @@
// Returns an empty string when the texts are equal.
std::string unifiedDiff(std::string_view oldText, std::string_view newText, std::string_view oldLabel,
                        std::string_view newLabel, std::size_t context = 3);

}  // namespace vcs

#include "lib/vcs/diff.h"

#include "gtest/gtest.h"

#include <random>
#include <string>
#include <vector>

namespace {

std::size_t lcsLength(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b) {
    std::vector<std::vector<std::size_t>> dp(a.size() + 1, std::vector<std::size_t>(b.size() + 1, 0));
    for (std::size_t i = 1; i <= a.size(); ++i) {
        for (std::size_t j = 1; j <= b.size(); ++j) {
            dp[i][j] = a[i - 1] == b[j - 1] ? dp[i - 1][j - 1] + 1 : std::max(dp[i - 1][j], dp[i][j - 1]);
        }
    }
    return dp[a.size()][b.size()];
}

// Checks that the script turns a into b and returns its edit count.
std::size_t checkScript(const std::vector<std::uint32_t>& a, const std::vector<std::uint32_t>& b,
                        const std::vector<vcs::DiffOp>& ops) {
    std::vector<std::uint32_t> rebuilt;
    std::size_t i = 0;
    std::size_t j = 0;
    std::size_t edits = 0;
    for (const vcs::DiffOp& op : ops) {
        EXPECT_GT(op.count, 0u);
        EXPECT_EQ(op.oldStart, i);
        EXPECT_EQ(op.newStart, j);
        for (std::size_t k = 0; k < op.count; ++k) {
            if (op.kind == vcs::DiffOp::Equal) {
                EXPECT_EQ(a[i], b[j]);
                rebuilt.push_back(a[i]);
                ++i;
                ++j;
            } else if (op.kind == vcs::DiffOp::Delete) {
                ++i;
                ++edits;
            } else {
                rebuilt.push_back(b[j]);
                ++j;
                ++edits;
            }
        }
    }
    EXPECT_EQ(i, a.size());
    EXPECT_EQ(j, b.size());
    EXPECT_EQ(rebuilt, b);
    return edits;
}

}  // namespace

TEST(SplitLines, KeepsNewlines) {
    EXPECT_TRUE(vcs::splitLines("").empty());
    const auto lines = vcs::splitLines("a\nbb\n\nc");
    ASSERT_EQ(lines.size(), 4u);
    EXPECT_EQ(lines[0], "a\n");
    EXPECT_EQ(lines[1], "bb\n");
    EXPECT_EQ(lines[2], "\n");
    EXPECT_EQ(lines[3], "c");
}

TEST(Diff, MinimalOnRandomSequences) {
    std::mt19937_64 rng(11);
    for (int iter = 0; iter < 2000; ++iter) {
        const int alphabet = 1 + iter % 6;
        std::vector<std::uint32_t> a(rng() % 25);
        std::vector<std::uint32_t> b(rng() % 25);
        for (auto& x : a) {
            x = static_cast<std::uint32_t>(rng() % alphabet);
        }
        for (auto& x : b) {
            x = static_cast<std::uint32_t>(rng() % alphabet);
        }
        const std::vector<vcs::DiffOp> ops = vcs::diffSequences(a, b);
        const std::size_t edits = checkScript(a, b, ops);
        EXPECT_EQ(edits, a.size() + b.size() - 2 * lcsLength(a, b)) << "iteration " << iter;
    }
}

TEST(Diff, LargeInputsWithFewEdits) {
    std::mt19937_64 rng(5);
    std::vector<std::uint32_t> a(20000);
    for (auto& x : a) {
        x = static_cast<std::uint32_t>(rng());
    }
    std::vector<std::uint32_t> b = a;
    b.erase(b.begin() + 100, b.begin() + 110);
    b.insert(b.begin() + 5000, 7u);
    b[15000] = 1u;
    const std::vector<vcs::DiffOp> ops = vcs::diffSequences(a, b);
    EXPECT_EQ(checkScript(a, b, ops), 10u + 1u + 2u);
}

TEST(Diff, LineDiffAndStats) {
    const auto ops = vcs::diffLines("a\nb\nc\n", "a\nx\nc\nd\n");
    const vcs::DiffStats stats = vcs::diffStats(ops);
    EXPECT_EQ(stats.added, 2u);
    EXPECT_EQ(stats.removed, 1u);
    EXPECT_TRUE(vcs::diffLines("same\n", "same\n").size() == 1u);
}

TEST(UnifiedDiff, Format) {
    const std::string oldText = "1\n2\n3\n4\n5\n6\n7\n8\n9\n10\n11\n12\n";
    const std::string newText = "1\n2\nthree\n4\n5\n6\n7\n8\n9\n10\n11\n12\n13\n";
    const std::string expected =
        "--- old\n"
        "+++ new\n"
        "@@ -1,6 +1,6 @@\n"
        " 1\n"
        " 2\n"
        "-3\n"
        "+three\n"
        " 4\n"
        " 5\n"
        " 6\n"
        "@@ -10,3 +10,4 @@\n"
        " 10\n"
        " 11\n"
        " 12\n"
        "+13\n";
    EXPECT_EQ(vcs::unifiedDiff(oldText, newText, "old", "new"), expected);
    EXPECT_EQ(vcs::unifiedDiff(oldText, oldText, "old", "new"), "");
}

TEST(UnifiedDiff, MergesCloseHunksAndHandlesMissingNewline) {
    EXPECT_EQ(vcs::unifiedDiff("a\nb\nc", "a\nB\nc", "x", "y", 1),
              "--- x\n+++ y\n@@ -1,3 +1,3 @@\n a\n-b\n+B\n c\n\\ No newline at end of file\n");
    EXPECT_EQ(vcs::unifiedDiff("", "new\n", "x", "y"), "--- x\n+++ y\n@@ -0,0 +1 @@\n+new\n");
    EXPECT_EQ(vcs::unifiedDiff("gone\n", "", "x", "y"), "--- x\n+++ y\n@@ -1 +0,0 @@\n-gone\n");
    // Two changes separated by exactly 2 * context equal lines share a hunk.
    EXPECT_EQ(vcs::unifiedDiff("a\n1\n2\nb\n", "A\n1\n2\nB\n", "x", "y", 1),
              "--- x\n+++ y\n@@ -1,4 +1,4 @@\n-a\n+A\n 1\n 2\n-b\n+B\n");
}

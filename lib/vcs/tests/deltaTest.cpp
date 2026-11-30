#include "lib/vcs/delta.h"
#include "lib/vcs/encoding.h"

#include "gtest/gtest.h"

#include <random>
#include <string>

namespace {

std::string randomText(std::mt19937_64& rng, std::size_t n, int alphabet = 26) {
    std::string s(n, ' ');
    for (char& c : s) {
        c = static_cast<char>('a' + rng() % alphabet);
    }
    return s;
}

// Applies random insertions, deletions and replacements.
std::string mutate(std::mt19937_64& rng, std::string s, int edits) {
    for (int e = 0; e < edits; ++e) {
        const std::size_t pos = s.empty() ? 0 : rng() % (s.size() + 1);
        const std::size_t len = rng() % 40;
        switch (rng() % 3) {
            case 0:
                s.insert(pos, randomText(rng, len));
                break;
            case 1:
                s.erase(pos, len);
                break;
            default:
                s.replace(pos, len, randomText(rng, len));
                break;
        }
    }
    return s;
}

void expectRoundTrip(const std::string& source, const std::string& target, const vcs::DeltaOptions& options = {}) {
    const std::string delta = vcs::encodeDelta(source, target, options);
    EXPECT_EQ(vcs::deltaSourceSize(delta), source.size());
    EXPECT_EQ(vcs::deltaTargetSize(delta), target.size());
    EXPECT_EQ(vcs::applyDelta(source, delta), target);
}

}  // namespace

TEST(Varint, RoundTrip) {
    std::string buf;
    const std::uint64_t values[] = {0, 1, 127, 128, 300, 1ULL << 35, ~0ULL};
    for (const std::uint64_t v : values) {
        vcs::putVarint(buf, v);
    }
    vcs::putFixed64(buf, 0x0123456789ABCDEFULL);
    vcs::Reader in(buf);
    for (const std::uint64_t v : values) {
        EXPECT_EQ(in.varint(), v);
    }
    EXPECT_EQ(in.fixed64(), 0x0123456789ABCDEFULL);
    EXPECT_TRUE(in.done());
    EXPECT_THROW(in.varint(), vcs::Error);
    for (const std::int64_t v : {0LL, 1LL, -1LL, 1234567LL, -9876543210LL}) {
        EXPECT_EQ(vcs::unzigzag(vcs::zigzag(v)), v);
    }
}

TEST(Delta, EdgeCases) {
    expectRoundTrip("", "");
    expectRoundTrip("", "hello");
    expectRoundTrip("hello", "");
    expectRoundTrip("hello", "hello");
    expectRoundTrip("abc", "xyz");
    expectRoundTrip(std::string(1000, 'a'), std::string(1000, 'a') + "b");
    expectRoundTrip("prefix-and-suffix", "prefix-suffix");
}

TEST(Delta, RandomEditsRoundTrip) {
    std::mt19937_64 rng(42);
    for (int iter = 0; iter < 300; ++iter) {
        const std::string source = randomText(rng, rng() % 3000, 2 + iter % 25);
        const std::string target = mutate(rng, source, 1 + iter % 10);
        vcs::DeltaOptions options;
        options.blockSize = 4 + iter % 29;
        expectRoundTrip(source, target, options);
        expectRoundTrip(target, source, options);
    }
}

TEST(Delta, UnrelatedInputsRoundTrip) {
    std::mt19937_64 rng(7);
    for (int iter = 0; iter < 50; ++iter) {
        expectRoundTrip(randomText(rng, rng() % 5000), randomText(rng, rng() % 5000));
    }
}

TEST(Delta, SmallEditOfLargeTextIsSmall) {
    std::mt19937_64 rng(1);
    const std::string source = randomText(rng, 100000);
    std::string target = source;
    target.replace(50000, 10, "0123456789");
    target.insert(20000, "inserted text");
    target.erase(80000, 100);
    const std::string delta = vcs::encodeDelta(source, target);
    EXPECT_LT(delta.size(), 120u);
    EXPECT_EQ(vcs::applyDelta(source, delta), target);
}

TEST(Delta, MovedBlocksAreCopied) {
    std::mt19937_64 rng(2);
    const std::string a = randomText(rng, 5000);
    const std::string b = randomText(rng, 5000);
    const std::string c = randomText(rng, 5000);
    const std::string delta = vcs::encodeDelta(a + b + c, c + a + b);
    EXPECT_LT(delta.size(), 40u);
    EXPECT_EQ(vcs::applyDelta(a + b + c, delta), c + a + b);
}

TEST(Delta, RepetitionsUseTargetCopies) {
    std::mt19937_64 rng(3);
    const std::string unit = randomText(rng, 200);
    std::string target;
    for (int i = 0; i < 100; ++i) {
        target += unit;
    }
    // Against an empty source the only way to be small is copying from the target.
    const std::string delta = vcs::encodeDelta("", target);
    EXPECT_LT(delta.size(), unit.size() + 20);
    EXPECT_EQ(vcs::applyDelta("", delta), target);

    const std::string runs = std::string(10000, 'x') + std::string(10000, 'y');
    const std::string runDelta = vcs::encodeDelta("", runs);
    EXPECT_LT(runDelta.size(), 100u);
    EXPECT_EQ(vcs::applyDelta("", runDelta), runs);
}

TEST(Delta, BinaryData) {
    std::mt19937_64 rng(4);
    std::string source(4096, '\0');
    for (char& c : source) {
        c = static_cast<char>(rng());
    }
    std::string target = source;
    target[100] = '\0';
    target.insert(2000, std::string(17, '\xFF'));
    expectRoundTrip(source, target);
}

TEST(Delta, MalformedDeltasThrow) {
    const std::string source = "the quick brown fox jumps over the lazy dog";
    const std::string target = "the quick brown cat jumps over the lazy dog!";
    const std::string delta = vcs::encodeDelta(source, target);
    EXPECT_THROW(vcs::applyDelta("wrong source length", delta), vcs::Error);
    for (std::size_t cut = 0; cut < delta.size(); ++cut) {
        EXPECT_THROW(vcs::applyDelta(source, delta.substr(0, cut)), vcs::Error) << cut;
    }
    std::string badCopy;
    vcs::putVarint(badCopy, 3);
    vcs::putVarint(badCopy, 10);
    vcs::putVarint(badCopy, (10 << 2) | 1);  // copy 10 bytes from a 3-byte source
    vcs::putVarint(badCopy, 0);
    EXPECT_THROW(vcs::applyDelta("abc", badCopy), vcs::Error);
    std::string badBack;
    vcs::putVarint(badBack, 0);
    vcs::putVarint(badBack, 4);
    vcs::putVarint(badBack, (4 << 2) | 2);  // target copy with nothing written yet
    vcs::putVarint(badBack, 1);
    EXPECT_THROW(vcs::applyDelta("", badBack), vcs::Error);
}

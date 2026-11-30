#include "lib/vcs/repository.h"
#include "lib/vcs/encoding.h"

#include "gtest/gtest.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <unistd.h>
#include <vector>

namespace {

std::string tempPath(const std::string& name) {
    const char* dir = std::getenv("TMPDIR");
    std::string path = std::string(dir != nullptr ? dir : "/tmp") + "/vcsTest-" + std::to_string(::getpid()) + "-" + name;
    std::remove(path.c_str());
    return path;
}

std::string readFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

void writeFile(const std::string& path, const std::string& data) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << data;
}

std::string numberedLines(int from, int to) {
    std::string s;
    for (int i = from; i <= to; ++i) {
        s += "line " + std::to_string(i) + "\n";
    }
    return s;
}

}  // namespace

TEST(Repository, StartsAtRevisionZero) {
    vcs::Repository repo = vcs::Repository::inMemory();
    EXPECT_EQ(repo.head(), 0u);
    EXPECT_TRUE(repo.list().empty());
    EXPECT_FALSE(repo.read("a").has_value());
    EXPECT_TRUE(repo.log().empty());
    EXPECT_THROW(repo.read("a", 1), vcs::Error);
}

TEST(Repository, CommitAndReadAnyRevision) {
    vcs::Repository repo = vcs::Repository::inMemory();
    vcs::Transaction t1;
    t1.put("a.txt", "one\n").put("dir/b.txt", "bee\n");
    EXPECT_EQ(repo.commit(t1, "alice", "initial", 1000), 1u);
    EXPECT_EQ(repo.commitFile("a.txt", "one\ntwo\n", "bob", "append"), 2u);
    vcs::Transaction t3;
    t3.remove("dir/b.txt").put("c.txt", "see\n");
    EXPECT_EQ(repo.commit(t3, "alice", "move things", 3000), 3u);

    EXPECT_EQ(repo.head(), 3u);
    EXPECT_EQ(repo.read("a.txt", 1), "one\n");
    EXPECT_EQ(repo.read("a.txt", 2), "one\ntwo\n");
    EXPECT_EQ(repo.read("a.txt"), "one\ntwo\n");
    EXPECT_EQ(repo.read("dir/b.txt", 2), "bee\n");
    EXPECT_FALSE(repo.read("dir/b.txt", 3).has_value());
    EXPECT_FALSE(repo.exists("c.txt", 2));
    EXPECT_TRUE(repo.exists("c.txt", 3));
    EXPECT_FALSE(repo.exists("a.txt", 0));

    EXPECT_EQ(repo.list(1), (std::vector<std::string>{"a.txt", "dir/b.txt"}));
    EXPECT_EQ(repo.list(), (std::vector<std::string>{"a.txt", "c.txt"}));
    EXPECT_EQ(repo.list(2, "dir/"), (std::vector<std::string>{"dir/b.txt"}));
    EXPECT_TRUE(repo.list(3, "dir/").empty());

    const auto info = repo.stat("a.txt", 3);
    ASSERT_TRUE(info.has_value());
    EXPECT_EQ(info->size, 8u);
    EXPECT_EQ(info->checksum, vcs::fnv1a64("one\ntwo\n"));
    EXPECT_EQ(info->lastChanged, 2u);
}

TEST(Repository, LogFollowsSvnSemantics) {
    vcs::Repository repo = vcs::Repository::inMemory();
    repo.commitFile("a", "1\n", "u1", "m1");
    repo.commitFile("b", "1\n", "u2", "m2");
    repo.commitFile("a", "2\n", "u3", "m3");
    vcs::Transaction t;
    t.remove("a");
    repo.commit(t, "u4", "m4");

    const auto all = repo.log();
    ASSERT_EQ(all.size(), 4u);
    EXPECT_EQ(all.front().revision, 4u);
    EXPECT_EQ(all.back().revision, 1u);

    const auto aLog = repo.log("a");
    ASSERT_EQ(aLog.size(), 3u);
    EXPECT_EQ(aLog[0].revision, 4u);
    EXPECT_EQ(aLog[0].changes.at(0).kind, vcs::ChangeKind::Delete);
    EXPECT_EQ(aLog[1].revision, 3u);
    EXPECT_EQ(aLog[1].changes.at(0).kind, vcs::ChangeKind::Modify);
    EXPECT_EQ(aLog[1].author, "u3");
    EXPECT_EQ(aLog[1].message, "m3");
    EXPECT_EQ(aLog[2].changes.at(0).kind, vcs::ChangeKind::Add);

    const auto ascending = repo.log("a", 1, vcs::kHead);
    ASSERT_EQ(ascending.size(), 3u);
    EXPECT_EQ(ascending[0].revision, 1u);
    const auto limited = repo.log("", vcs::kHead, 0, 2);
    ASSERT_EQ(limited.size(), 2u);
    EXPECT_EQ(limited[1].revision, 3u);
    EXPECT_EQ(repo.log("a", 2, 2).size(), 0u);
    EXPECT_EQ(repo.history("a"), (std::vector<vcs::Revision>{1, 3, 4}));
    EXPECT_EQ(vcs::changeKindLetter(vcs::ChangeKind::Delete), 'D');
}

TEST(Repository, TransactionRules) {
    vcs::Repository repo = vcs::Repository::inMemory();
    vcs::Transaction bad;
    bad.remove("missing");
    EXPECT_THROW(repo.commit(bad, "u", "m"), vcs::Error);
    EXPECT_EQ(repo.head(), 0u);
    EXPECT_THROW(vcs::Transaction().put("", "x"), vcs::Error);

    // Later edits of the same path win.
    vcs::Transaction t;
    t.put("f", "first").put("f", "second");
    repo.commit(t, "u", "m");
    EXPECT_EQ(repo.read("f"), "second");

    // Unchanged puts are dropped; the revision is still created.
    const vcs::Revision r = repo.commitFile("f", "second", "u", "noop");
    EXPECT_EQ(r, 2u);
    EXPECT_TRUE(repo.revisionInfo(r).changes.empty());
    EXPECT_EQ(repo.history("f"), (std::vector<vcs::Revision>{1}));

    // Delete then re-add starts a new line of history for blame.
    vcs::Transaction del;
    del.remove("f");
    repo.commit(del, "u", "delete");
    repo.commitFile("f", "again\n", "v", "re-add");
    EXPECT_EQ(repo.log("f").front().changes.at(0).kind, vcs::ChangeKind::Add);
    const auto blame = repo.blame("f");
    ASSERT_EQ(blame.size(), 1u);
    EXPECT_EQ(blame[0].revision, 4u);
    EXPECT_THROW(repo.blame("f", 3), vcs::Error);
}

TEST(Repository, DiffAndDiffRevision) {
    vcs::Repository repo = vcs::Repository::inMemory();
    repo.commitFile("a.txt", "alpha\nbeta\ngamma\n", "u", "m");
    vcs::Transaction t;
    t.put("a.txt", "alpha\nBETA\ngamma\n").put("new.txt", "fresh\n");
    repo.commit(t, "u", "m");

    EXPECT_EQ(repo.diff("a.txt", 1, 2),
              "--- a.txt\t(revision 1)\n+++ a.txt\t(revision 2)\n"
              "@@ -1,3 +1,3 @@\n alpha\n-beta\n+BETA\n gamma\n");
    EXPECT_EQ(repo.diff("a.txt", 2, 2), "");
    EXPECT_EQ(repo.diff("new.txt", 1, 2),
              "--- new.txt\t(nonexistent)\n+++ new.txt\t(revision 2)\n@@ -0,0 +1 @@\n+fresh\n");
    const std::string full = repo.diffRevision(2);
    EXPECT_NE(full.find("Index: a.txt\n"), std::string::npos);
    EXPECT_NE(full.find("Index: new.txt\n"), std::string::npos);
    EXPECT_NE(full.find("+BETA\n"), std::string::npos);
}

TEST(Repository, Blame) {
    vcs::Repository repo = vcs::Repository::inMemory();
    repo.commitFile("f", "a\nb\nc\n", "alice", "1");
    repo.commitFile("f", "a\nB\nc\nd\n", "bob", "2");
    repo.commitFile("other", "x\n", "carol", "3");
    repo.commitFile("f", "z\na\nB\nd\n", "dave", "4");

    const auto blame = repo.blame("f");
    ASSERT_EQ(blame.size(), 4u);
    EXPECT_EQ(blame[0].revision, 4u);
    EXPECT_EQ(blame[0].author, "dave");
    EXPECT_EQ(blame[0].line, "z\n");
    EXPECT_EQ(blame[1].revision, 1u);
    EXPECT_EQ(blame[1].author, "alice");
    EXPECT_EQ(blame[2].revision, 2u);
    EXPECT_EQ(blame[3].revision, 2u);
    EXPECT_EQ(blame[3].line, "d\n");

    const auto old = repo.blame("f", 3);
    ASSERT_EQ(old.size(), 4u);
    EXPECT_EQ(old[2].revision, 1u);
}

TEST(Repository, SkipDeltaChainsStayShort) {
    vcs::Repository repo = vcs::Repository::inMemory();
    std::vector<std::string> versions;
    std::string text = numberedLines(1, 200);
    for (int i = 0; i < 1500; ++i) {
        text.insert(text.size() / 2, "edit " + std::to_string(i) + "\n");
        versions.push_back(text);
        repo.commitFile("big.txt", text, "u", "edit");
    }
    for (std::size_t i = 0; i < versions.size(); i += 97) {
        EXPECT_EQ(repo.read("big.txt", i + 1), versions[i]);
    }
    EXPECT_EQ(repo.read("big.txt"), versions.back());

    const vcs::RepositoryStats stats = repo.stats();
    EXPECT_EQ(stats.revisions, 1500u);
    EXPECT_EQ(stats.representations, 1500u);
    // Linear for the low 4 bits, skip-delta above: at most 15 + popcount(n >> 4).
    EXPECT_LE(stats.maxChainLength, 15u + 11u);
    // The walk limit forces an occasional fulltext.
    EXPECT_GE(stats.selfContained, 2u);
    // Deltas are a small fraction of the fulltexts.
    EXPECT_LT(stats.deltaBytes * 50, stats.fulltextBytes);
}

TEST(Repository, LinearOnlyWhenConfigured) {
    vcs::RepositoryOptions options;
    options.maxLinearDeltification = 1;  // pure skip-delta, as in pre-1.8 FSFS
    vcs::Repository repo = vcs::Repository::inMemory(options);
    std::string text;
    for (int i = 0; i < 300; ++i) {
        text += "row " + std::to_string(i) + "\n";
        repo.commitFile("f", text, "u", "m");
    }
    EXPECT_LE(repo.stats().maxChainLength, 9u);  // popcount(n) + 1 for n < 512
    std::string expected;
    for (int i = 0; i < 150; ++i) {
        expected += "row " + std::to_string(i) + "\n";
    }
    EXPECT_EQ(repo.read("f", 150), expected);
}

TEST(Repository, RepSharingStoresIdenticalContentOnce) {
    vcs::Repository repo = vcs::Repository::inMemory();
    const std::string blob = numberedLines(1, 1000);
    repo.commitFile("a", blob, "u", "m");
    vcs::Transaction t;
    t.put("b", blob).put("c", "small").put("d", "small");
    repo.commit(t, "u", "m");
    repo.commitFile("a", "changed", "u", "m");
    repo.commitFile("a", blob, "u", "revert");

    const vcs::RepositoryStats stats = repo.stats();
    EXPECT_EQ(stats.representations, 3u);  // blob, "small", "changed"
    EXPECT_EQ(stats.sharedReuses, 3u);     // b, d, the revert of a
    EXPECT_EQ(repo.read("b"), blob);
    EXPECT_EQ(repo.read("d"), "small");
    EXPECT_EQ(repo.read("a"), blob);

    vcs::RepositoryOptions noSharing;
    noSharing.repSharing = false;
    vcs::Repository plain = vcs::Repository::inMemory(noSharing);
    plain.commitFile("a", blob, "u", "m");
    plain.commitFile("b", blob, "u", "m");
    EXPECT_EQ(plain.stats().representations, 2u);
}

TEST(Repository, PersistsAcrossReopen) {
    const std::string path = tempPath("persist");
    std::mt19937_64 rng(9);
    std::vector<std::string> versions;
    {
        vcs::Repository repo = vcs::Repository::open(path);
        std::string text = numberedLines(1, 50);
        for (int i = 0; i < 100; ++i) {
            text.replace(rng() % text.size(), 3, "~" + std::to_string(i) + "~");
            versions.push_back(text);
            vcs::Transaction t;
            t.put("doc.txt", text);
            if (i % 10 == 0) {
                t.put("copy" + std::to_string(i), text);
            }
            repo.commit(t, "user" + std::to_string(i % 3), "edit " + std::to_string(i), i * 1000);
        }
    }
    vcs::Repository repo = vcs::Repository::open(path);
    EXPECT_EQ(repo.head(), 100u);
    for (std::size_t i = 0; i < versions.size(); ++i) {
        ASSERT_EQ(repo.read("doc.txt", i + 1), versions[i]) << i;
    }
    const vcs::LogEntry e = repo.revisionInfo(42);
    EXPECT_EQ(e.author, "user2");
    EXPECT_EQ(e.message, "edit 41");
    EXPECT_EQ(e.timestampMicros, 41000);
    EXPECT_EQ(repo.read("copy50"), versions[50]);
    EXPECT_EQ(repo.list().size(), 11u);

    // Appending after reopen works and is visible after another reopen.
    repo.commitFile("doc.txt", "final\n", "me", "done");
    EXPECT_EQ(vcs::Repository::open(path).read("doc.txt"), "final\n");
    std::remove(path.c_str());
}

TEST(Repository, RecoversFromTornLastRecord) {
    const std::string path = tempPath("torn");
    {
        vcs::Repository repo = vcs::Repository::open(path);
        repo.commitFile("f", "one\n", "u", "1");
        repo.commitFile("f", "two\n", "u", "2");
    }
    const std::string full = readFile(path);
    {
        vcs::Repository repo = vcs::Repository::open(path);
        repo.commitFile("f", "three\n", "u", "3");
    }
    const std::string withThird = readFile(path);
    ASSERT_GT(withThird.size(), full.size());
    for (std::size_t cut = full.size() + 1; cut < withThird.size(); cut += 3) {
        writeFile(path, withThird.substr(0, cut));
        vcs::Repository repo = vcs::Repository::open(path);
        EXPECT_EQ(repo.head(), 2u) << cut;
        EXPECT_EQ(repo.read("f"), "two\n");
        // The torn bytes were dropped, so new commits land cleanly.
        repo.commitFile("f", "again\n", "u", "3");
        EXPECT_EQ(vcs::Repository::open(path).read("f"), "again\n");
    }
    std::remove(path.c_str());
}

TEST(Repository, DetectsCorruption) {
    const std::string path = tempPath("corrupt");
    {
        vcs::Repository repo = vcs::Repository::open(path);
        repo.commitFile("f", numberedLines(1, 100), "u", "1");
        repo.commitFile("f", numberedLines(1, 101), "u", "2");
    }
    std::string data = readFile(path);
    data[data.size() / 3] ^= 0x55;  // inside the first record, not the last
    writeFile(path, data);
    EXPECT_THROW(vcs::Repository::open(path), vcs::Error);

    writeFile(path, "definitely not a repository");
    EXPECT_THROW(vcs::Repository::open(path), vcs::Error);
    std::remove(path.c_str());
}

TEST(Repository, RandomizedAgainstModel) {
    std::mt19937_64 rng(2024);
    vcs::Repository repo = vcs::Repository::inMemory();
    std::vector<std::map<std::string, std::string>> snapshots(1);
    const std::vector<std::string> names = {"a", "b", "c/d", "c/e", "f"};
    for (int rev = 1; rev <= 400; ++rev) {
        std::map<std::string, std::string> state = snapshots.back();
        vcs::Transaction t;
        const int edits = 1 + static_cast<int>(rng() % 3);
        for (int e = 0; e < edits; ++e) {
            const std::string& name = names[rng() % names.size()];
            if (snapshots.back().count(name) && state.count(name) && rng() % 5 == 0) {
                state.erase(name);
                t.remove(name);
            } else {
                std::string text = state.count(name) ? state[name] : "";
                const std::size_t pos = text.empty() ? 0 : rng() % text.size();
                text.insert(pos, "r" + std::to_string(rev) + (rng() % 2 ? "\n" : ""));
                if (rng() % 4 == 0 && text.size() > 10) {
                    text.erase(rng() % (text.size() - 5), 5);
                }
                state[name] = text;
                t.put(name, text);
            }
        }
        // Edits of the same path within a transaction collapse to the last one.
        ASSERT_EQ(repo.commit(t, "u", "m"), static_cast<vcs::Revision>(rev));
        snapshots.push_back(state);
    }
    for (std::size_t rev = 0; rev < snapshots.size(); rev += 7) {
        std::vector<std::string> expectedList;
        for (const auto& [name, text] : snapshots[rev]) {
            expectedList.push_back(name);
            ASSERT_EQ(repo.read(name, rev), text) << name << "@" << rev;
        }
        EXPECT_EQ(repo.list(rev), expectedList);
    }
}

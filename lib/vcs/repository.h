#pragma once

// A small Subversion-like versioned store of text (or binary) files.
//
//   vcs::Repository repo = vcs::Repository::open("history.vcs");
//   vcs::Transaction txn;
//   txn.put("notes.txt", "hello\n").remove("old.txt");
//   vcs::Revision r = repo.commit(txn, "alice", "first draft");
//   std::optional<std::string> text = repo.read("notes.txt", r);
//   for (const vcs::LogEntry& e : repo.log("notes.txt")) { ... }
//
// Model (as in SVN): commits are atomic and create global, monotonically
// increasing revision numbers; revision 0 is the empty tree. Every file can be
// read at any revision, and the log, diff and blame of any path are available.
//
// Storage (as in SVN's FSFS backend):
//   - each file version is a "representation" stored as a binary delta
//     (see delta.h) against an earlier version of the same file,
//   - the delta base is chosen with FSFS's skip-delta scheme: version n is
//     deltified against version n with its lowest set bit cleared, so reading
//     any version applies O(log n) deltas; short histories use linear deltas
//     (`maxLinearDeltification`), and very long walks restart from a fulltext
//     (`maxDeltificationWalk`), both with FSFS's defaults,
//   - identical contents are stored once (rep-sharing, keyed by checksum and
//     verified byte for byte),
//   - every representation carries a checksum verified on read.
// On top of that, a delta that would be larger than a self-contained encoding
// of the text is replaced by the latter, and chains are hard-capped at
// `maxChainLength` deltas.
//
// The on-disk form is one append-only log file of checksummed revision records.
// A record torn by a crash is detected and discarded on the next open; any
// other corruption raises vcs::Error. Revision data is read lazily with
// positional reads; only indexes are kept in memory.
//
// Thread safety: const member functions may run concurrently with each other;
// commit() requires exclusive access. One process should write a file at a time.

#include "lib/vcs/delta.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vcs {

using Revision = std::uint64_t;

// Stands for the youngest revision wherever a Revision argument is accepted.
constexpr Revision kHead = ~Revision{0};

enum class ChangeKind : std::uint8_t {
    Add = 0,
    Modify = 1,
    Delete = 2,
};

// 'A', 'M' or 'D', as printed by `svn log -v`.
char changeKindLetter(ChangeKind kind);

struct PathChange {
    std::string path;
    ChangeKind kind;
};

struct LogEntry {
    Revision revision = 0;
    std::string author;
    std::string message;
    std::int64_t timestampMicros = 0;  // microseconds since the Unix epoch
    std::vector<PathChange> changes;   // sorted by path
};

struct FileInfo {
    std::uint64_t size = 0;
    std::uint64_t checksum = 0;   // FNV-1a 64 of the content
    Revision lastChanged = 0;     // youngest revision <= the queried one that changed the file
};

struct BlameLine {
    Revision revision;  // revision that last changed the line
    std::string author;
    std::string line;   // including its trailing '\n', if any
};

struct RepositoryStats {
    Revision revisions = 0;            // == head()
    std::size_t paths = 0;             // paths ever committed
    std::size_t representations = 0;   // distinct stored file versions
    std::size_t selfContained = 0;     // representations that need no base
    std::size_t sharedReuses = 0;      // file versions served by rep-sharing
    std::size_t maxChainLength = 0;    // longest delta chain
    std::uint64_t fulltextBytes = 0;   // total size of all distinct versions
    std::uint64_t deltaBytes = 0;      // total size of their stored deltas
    std::uint64_t storageBytes = 0;    // size of the log including metadata
};

struct RepositoryOptions {
    DeltaOptions delta;
    std::size_t maxLinearDeltification = 16;  // FSFS default
    std::size_t maxDeltificationWalk = 1023;  // FSFS default
    std::size_t maxChainLength = 128;
    bool repSharing = true;
    bool sync = true;  // fsync after each commit (file repositories only)
};

// A set of edits applied atomically by Repository::commit. Later edits of the
// same path replace earlier ones.
class Transaction {
public:
    Transaction& put(std::string path, std::string content);
    Transaction& remove(std::string path);

    bool empty() const { return edits_.empty(); }
    std::size_t size() const { return edits_.size(); }

private:
    friend class Repository;
    std::map<std::string, std::optional<std::string>> edits_;  // nullopt = delete
};

class Repository {
public:
    static Repository inMemory(const RepositoryOptions& options = {});
    // Opens the log file at `path`, creating an empty repository if needed.
    static Repository open(const std::string& path, const RepositoryOptions& options = {});

    Repository(Repository&&) noexcept;
    Repository& operator=(Repository&&) noexcept;
    ~Repository();

    Revision head() const;

    // Applies the transaction as a new revision and returns its number.
    // Puts of unchanged content are dropped; removing a missing path throws.
    // An empty transaction still creates a (change-less) revision.
    Revision commit(const Transaction& txn, std::string_view author, std::string_view message,
                    std::optional<std::int64_t> timestampMicros = std::nullopt);
    Revision commitFile(std::string path, std::string content, std::string_view author, std::string_view message);

    bool exists(std::string_view path, Revision revision = kHead) const;
    // Content of `path` at `revision`, or nullopt if it does not exist there.
    std::optional<std::string> read(std::string_view path, Revision revision = kHead) const;
    std::optional<FileInfo> stat(std::string_view path, Revision revision = kHead) const;
    // Sorted paths that exist at `revision` and start with `prefix`.
    std::vector<std::string> list(Revision revision = kHead, std::string_view prefix = {}) const;

    // Metadata and changed paths of one revision.
    LogEntry revisionInfo(Revision revision) const;
    // Revisions in [min(from, to), max(from, to)] that changed `path` (every
    // non-zero revision when `path` is empty), ordered from `from` towards `to`
    // like `svn log -r FROM:TO`; `limit` > 0 keeps only the first entries.
    std::vector<LogEntry> log(std::string_view path = {}, Revision from = kHead, Revision to = 0,
                              std::size_t limit = 0) const;
    // Ascending revisions that added, modified or deleted `path`.
    std::vector<Revision> history(std::string_view path) const;

    // Unified diff of `path` between two revisions ("" if identical).
    std::string diff(std::string_view path, Revision oldRevision, Revision newRevision,
                     std::size_t context = 3) const;
    // Everything `revision` changed, like `svn diff -c REV`.
    std::string diffRevision(Revision revision, std::size_t context = 3) const;
    // Per-line last-change revision of `path` at `revision`; throws if absent.
    std::vector<BlameLine> blame(std::string_view path, Revision revision = kHead) const;

    RepositoryStats stats() const;

private:
    struct Impl;
    explicit Repository(std::unique_ptr<Impl> impl);
    std::unique_ptr<Impl> impl_;
};

}  // namespace vcs

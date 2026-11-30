#include "lib/vcs/repository.h"

#include "lib/vcs/diff.h"
#include "lib/vcs/encoding.h"
#include "lib/vcs/storage.h"

#include <algorithm>
#include <chrono>
#include <unordered_map>

namespace vcs {

namespace {

constexpr std::string_view kFileMagic = "VCSLOG1\n";
constexpr std::string_view kRecordMagic = "VREV";
constexpr std::size_t kRecordHeader = 4 + 8 + 8;  // magic, payload length, header checksum
constexpr std::size_t kRecordTrailer = 8;     // payload checksum
constexpr std::int64_t kNoRep = -1;

enum RepTag : std::uint8_t {
    kNewRep = 0,
    kSharedRep = 1,
};

struct Rep {
    std::uint64_t deltaOffset = 0;
    std::uint64_t deltaSize = 0;
    std::int64_t base = kNoRep;  // kNoRep: the delta applies to the empty string
    std::uint64_t length = 0;
    std::uint64_t checksum = 0;
    std::size_t chain = 1;       // deltas applied to reconstruct this rep
};

struct NodeVersion {
    Revision revision;
    std::int64_t rep;  // kNoRep: deleted in this revision
};

struct PathHistory {
    std::vector<NodeVersion> versions;  // ascending revision
    std::vector<std::int64_t> contents;  // reps of the non-delete versions, in order
};

struct RevisionMeta {
    std::string author;
    std::string message;
    std::int64_t timestampMicros = 0;
    std::vector<PathChange> changes;
};

std::int64_t nowMicros() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::system_clock::now().time_since_epoch())
        .count();
}

void validatePath(const std::string& path) {
    if (path.empty()) {
        throw Error("vcs: empty path");
    }
    if (path.find('\0') != std::string::npos) {
        throw Error("vcs: path contains NUL");
    }
}

}  // namespace

char changeKindLetter(ChangeKind kind) {
    switch (kind) {
        case ChangeKind::Add:
            return 'A';
        case ChangeKind::Modify:
            return 'M';
        case ChangeKind::Delete:
            return 'D';
    }
    return '?';
}

Transaction& Transaction::put(std::string path, std::string content) {
    validatePath(path);
    edits_[std::move(path)] = std::move(content);
    return *this;
}

Transaction& Transaction::remove(std::string path) {
    validatePath(path);
    edits_[std::move(path)] = std::nullopt;
    return *this;
}

struct Repository::Impl {
    RepositoryOptions options;
    std::unique_ptr<Storage> storage;
    std::vector<RevisionMeta> revisions;  // index == revision; [0] is the empty tree
    std::map<std::string, PathHistory, std::less<>> paths;
    std::vector<Rep> reps;
    std::unordered_multimap<std::uint64_t, std::int64_t> repsByChecksum;
    std::size_t sharedReuses = 0;

    Impl(const RepositoryOptions& opts, std::unique_ptr<Storage> store) : options(opts), storage(std::move(store)) {
        revisions.emplace_back();
        load();
    }

    Revision head() const { return revisions.size() - 1; }

    Revision resolve(Revision revision) const {
        if (revision == kHead) {
            return head();
        }
        if (revision > head()) {
            throw Error("vcs: no such revision " + std::to_string(revision));
        }
        return revision;
    }

    // ---- loading -------------------------------------------------------

    void load() {
        if (storage->size() == 0) {
            storage->append(kFileMagic);
            return;
        }
        if (storage->size() < kFileMagic.size() || storage->read(0, kFileMagic.size()) != kFileMagic) {
            throw Error("vcs: not a repository log");
        }
        std::uint64_t offset = kFileMagic.size();
        const std::uint64_t size = storage->size();
        while (offset < size) {
            if (size - offset < kRecordHeader) {
                storage->truncate(offset);  // torn header
                break;
            }
            const std::string headerBytes = storage->read(offset, kRecordHeader);
            Reader header(headerBytes);
            const std::string_view magic = header.bytes(4);
            const std::uint64_t payloadSize = header.fixed64();
            const std::uint64_t headerChecksum = header.fixed64();
            // A complete header must be intact; only a short tail counts as torn.
            if (magic != kRecordMagic || headerChecksum != fnv1a64(std::string_view(headerBytes).substr(0, 12))) {
                throw Error("vcs: bad record header at offset " + std::to_string(offset));
            }
            const std::uint64_t payloadOffset = offset + kRecordHeader;
            if (payloadSize > size - payloadOffset || kRecordTrailer > size - payloadOffset - payloadSize) {
                storage->truncate(offset);  // torn payload
                break;
            }
            const std::string payload = storage->read(payloadOffset, payloadSize);
            const std::string trailerBytes = storage->read(payloadOffset + payloadSize, kRecordTrailer);
            Reader trailer(trailerBytes);
            const std::uint64_t recordEnd = payloadOffset + payloadSize + kRecordTrailer;
            if (trailer.fixed64() != fnv1a64(payload)) {
                if (recordEnd == size) {
                    storage->truncate(offset);  // torn last record
                    break;
                }
                throw Error("vcs: checksum mismatch in record at offset " + std::to_string(offset));
            }
            applyPayload(payload, payloadOffset);
            offset = recordEnd;
        }
    }

    // Adds one serialized revision to the in-memory indexes. `payloadOffset`
    // is where the payload lives in storage, so deltas can be located.
    void applyPayload(std::string_view payload, std::uint64_t payloadOffset) {
        Reader in(payload);
        const Revision revision = in.varint();
        if (revision != revisions.size()) {
            throw Error("vcs: expected revision " + std::to_string(revisions.size()) + ", found " +
                        std::to_string(revision));
        }
        RevisionMeta meta;
        meta.timestampMicros = unzigzag(in.varint());
        meta.author = in.string();
        meta.message = in.string();
        const std::uint64_t changeCount = in.varint();
        for (std::uint64_t c = 0; c < changeCount; ++c) {
            const auto kind = static_cast<ChangeKind>(in.byte());
            std::string path = in.string();
            PathHistory& history = paths[path];
            const bool existed = !history.versions.empty() && history.versions.back().rep != kNoRep;
            std::int64_t repIndex = kNoRep;
            if (kind == ChangeKind::Delete) {
                if (!existed) {
                    throw Error("vcs: delete of missing path " + path);
                }
            } else if (kind == ChangeKind::Add || kind == ChangeKind::Modify) {
                if (existed != (kind == ChangeKind::Modify)) {
                    throw Error("vcs: inconsistent change kind for " + path);
                }
                const std::uint8_t tag = in.byte();
                if (tag == kSharedRep) {
                    repIndex = static_cast<std::int64_t>(in.varint());
                    if (repIndex >= static_cast<std::int64_t>(reps.size())) {
                        throw Error("vcs: shared rep out of range");
                    }
                    ++sharedReuses;
                } else if (tag == kNewRep) {
                    Rep rep;
                    rep.base = static_cast<std::int64_t>(in.varint()) - 1;
                    if (rep.base >= static_cast<std::int64_t>(reps.size())) {
                        throw Error("vcs: delta base out of range");
                    }
                    rep.chain = rep.base == kNoRep ? 1 : reps[rep.base].chain + 1;
                    rep.length = in.varint();
                    rep.checksum = in.fixed64();
                    rep.deltaSize = in.varint();
                    rep.deltaOffset = payloadOffset + in.pos();
                    in.bytes(rep.deltaSize);
                    repIndex = static_cast<std::int64_t>(reps.size());
                    reps.push_back(rep);
                    repsByChecksum.emplace(rep.checksum, repIndex);
                } else {
                    throw Error("vcs: unknown representation tag");
                }
                history.contents.push_back(repIndex);
            } else {
                throw Error("vcs: unknown change kind");
            }
            history.versions.push_back(NodeVersion{revision, repIndex});
            meta.changes.push_back(PathChange{std::move(path), kind});
        }
        if (!in.done()) {
            throw Error("vcs: trailing bytes in revision record");
        }
        revisions.push_back(std::move(meta));
    }

    // ---- reading -------------------------------------------------------

    std::string readRep(std::int64_t index) const {
        std::vector<std::int64_t> chain;
        for (std::int64_t r = index; r != kNoRep; r = reps[r].base) {
            chain.push_back(r);
        }
        std::string text;
        for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
            const Rep& rep = reps[*it];
            text = applyDelta(text, storage->read(rep.deltaOffset, rep.deltaSize));
            if (text.size() != rep.length || fnv1a64(text) != rep.checksum) {
                throw Error("vcs: representation checksum mismatch");
            }
        }
        return text;
    }

    const PathHistory* findPath(std::string_view path) const {
        const auto it = paths.find(path);
        return it == paths.end() ? nullptr : &it->second;
    }

    // The version of `history` in effect at `revision`, or nullptr.
    static const NodeVersion* versionAt(const PathHistory& history, Revision revision) {
        const auto it = std::upper_bound(history.versions.begin(), history.versions.end(), revision,
                                         [](Revision r, const NodeVersion& v) { return r < v.revision; });
        return it == history.versions.begin() ? nullptr : &*std::prev(it);
    }

    const NodeVersion* liveVersion(std::string_view path, Revision revision) const {
        const Revision rev = resolve(revision);
        const PathHistory* history = findPath(path);
        if (history == nullptr) {
            return nullptr;
        }
        const NodeVersion* version = versionAt(*history, rev);
        return version != nullptr && version->rep != kNoRep ? version : nullptr;
    }

    std::optional<std::string> read(std::string_view path, Revision revision) const {
        const NodeVersion* version = liveVersion(path, revision);
        if (version == nullptr) {
            return std::nullopt;
        }
        return readRep(version->rep);
    }

    LogEntry entry(Revision revision) const {
        const RevisionMeta& meta = revisions[revision];
        LogEntry e;
        e.revision = revision;
        e.author = meta.author;
        e.message = meta.message;
        e.timestampMicros = meta.timestampMicros;
        e.changes = meta.changes;
        return e;
    }

    // ---- writing -------------------------------------------------------

    // Picks the skip-delta base for the next content version of `history`.
    std::int64_t chooseBase(const PathHistory* history) const {
        if (history == nullptr || history->contents.empty()) {
            return kNoRep;
        }
        const std::size_t count = history->contents.size();  // predecessor count
        std::size_t base = count & (count - 1);
        const std::size_t walk = count - base;
        if (walk < options.maxLinearDeltification) {
            base = count - 1;
        }
        if (walk > options.maxDeltificationWalk) {
            return kNoRep;
        }
        const std::int64_t rep = history->contents[base];
        return reps[rep].chain >= options.maxChainLength ? kNoRep : rep;
    }

    Revision commit(const Transaction& txn, std::string_view author, std::string_view message,
                    std::int64_t timestamp) {
        const Revision revision = revisions.size();
        std::string payload;
        putVarint(payload, revision);
        putVarint(payload, zigzag(timestamp));
        putString(payload, author);
        putString(payload, message);

        // Reps created by this transaction, for sharing between its own files.
        struct PendingRep {
            std::uint64_t checksum;
            const std::string* content;
            std::int64_t index;
        };
        std::vector<PendingRep> pending;
        std::string body;
        std::uint64_t changeCount = 0;

        for (const auto& [path, edit] : txn.edits_) {
            const PathHistory* history = findPath(path);
            const bool existed =
                history != nullptr && !history->versions.empty() && history->versions.back().rep != kNoRep;
            if (!edit) {
                if (!existed) {
                    throw Error("vcs: cannot remove missing path " + path);
                }
                body.push_back(static_cast<char>(ChangeKind::Delete));
                putString(body, path);
                ++changeCount;
                continue;
            }
            const std::string& content = *edit;
            const std::uint64_t checksum = fnv1a64(content);
            std::optional<std::string> previous;
            if (existed) {
                const Rep& current = reps[history->versions.back().rep];
                if (current.length == content.size() && current.checksum == checksum) {
                    previous = readRep(history->versions.back().rep);
                    if (*previous == content) {
                        continue;  // unchanged
                    }
                }
            }
            body.push_back(static_cast<char>(existed ? ChangeKind::Modify : ChangeKind::Add));
            putString(body, path);
            ++changeCount;

            if (options.repSharing) {
                std::int64_t shared = kNoRep;
                const auto range = repsByChecksum.equal_range(checksum);
                for (auto it = range.first; it != range.second && shared == kNoRep; ++it) {
                    if (reps[it->second].length == content.size() && readRep(it->second) == content) {
                        shared = it->second;
                    }
                }
                for (const PendingRep& p : pending) {
                    if (shared == kNoRep && p.checksum == checksum && *p.content == content) {
                        shared = p.index;
                    }
                }
                if (shared != kNoRep) {
                    body.push_back(static_cast<char>(kSharedRep));
                    putVarint(body, static_cast<std::uint64_t>(shared));
                    continue;
                }
            }

            std::int64_t base = chooseBase(history);
            std::string delta;
            if (base != kNoRep) {
                delta = encodeDelta(readRep(base), content, options.delta);
            }
            if (base == kNoRep || delta.size() > content.size() + 16) {
                std::string selfContained = encodeDelta({}, content, options.delta);
                if (base == kNoRep || selfContained.size() <= delta.size()) {
                    base = kNoRep;
                    delta = std::move(selfContained);
                }
            }
            body.push_back(static_cast<char>(kNewRep));
            putVarint(body, static_cast<std::uint64_t>(base + 1));
            putVarint(body, content.size());
            putFixed64(body, checksum);
            putString(body, delta);
            pending.push_back(PendingRep{checksum, &content,
                                         static_cast<std::int64_t>(reps.size() + pending.size())});
        }
        putVarint(payload, changeCount);
        payload += body;

        std::string record;
        record.reserve(kRecordHeader + payload.size() + kRecordTrailer);
        record.append(kRecordMagic.data(), kRecordMagic.size());
        putFixed64(record, payload.size());
        putFixed64(record, fnv1a64(record));
        record += payload;
        putFixed64(record, fnv1a64(payload));

        const std::uint64_t offset = storage->append(record);
        try {
            applyPayload(payload, offset + kRecordHeader);
        } catch (...) {
            storage->truncate(offset);
            throw;
        }
        return revision;
    }
};

Repository::Repository(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
Repository::Repository(Repository&&) noexcept = default;
Repository& Repository::operator=(Repository&&) noexcept = default;
Repository::~Repository() = default;

Repository Repository::inMemory(const RepositoryOptions& options) {
    return Repository(std::make_unique<Impl>(options, makeMemoryStorage()));
}

Repository Repository::open(const std::string& path, const RepositoryOptions& options) {
    return Repository(std::make_unique<Impl>(options, makeFileStorage(path, options.sync)));
}

Revision Repository::head() const { return impl_->head(); }

Revision Repository::commit(const Transaction& txn, std::string_view author, std::string_view message,
                            std::optional<std::int64_t> timestampMicros) {
    return impl_->commit(txn, author, message, timestampMicros ? *timestampMicros : nowMicros());
}

Revision Repository::commitFile(std::string path, std::string content, std::string_view author,
                                std::string_view message) {
    Transaction txn;
    txn.put(std::move(path), std::move(content));
    return commit(txn, author, message);
}

bool Repository::exists(std::string_view path, Revision revision) const {
    return impl_->liveVersion(path, revision) != nullptr;
}

std::optional<std::string> Repository::read(std::string_view path, Revision revision) const {
    return impl_->read(path, revision);
}

std::optional<FileInfo> Repository::stat(std::string_view path, Revision revision) const {
    const NodeVersion* version = impl_->liveVersion(path, revision);
    if (version == nullptr) {
        return std::nullopt;
    }
    const Rep& rep = impl_->reps[version->rep];
    return FileInfo{rep.length, rep.checksum, version->revision};
}

std::vector<std::string> Repository::list(Revision revision, std::string_view prefix) const {
    const Revision rev = impl_->resolve(revision);
    std::vector<std::string> result;
    for (auto it = impl_->paths.lower_bound(prefix); it != impl_->paths.end(); ++it) {
        if (it->first.compare(0, prefix.size(), prefix) != 0) {
            break;
        }
        const NodeVersion* version = Impl::versionAt(it->second, rev);
        if (version != nullptr && version->rep != kNoRep) {
            result.push_back(it->first);
        }
    }
    return result;
}

LogEntry Repository::revisionInfo(Revision revision) const { return impl_->entry(impl_->resolve(revision)); }

std::vector<LogEntry> Repository::log(std::string_view path, Revision from, Revision to, std::size_t limit) const {
    from = impl_->resolve(from);
    to = impl_->resolve(to);
    const Revision lo = std::max<Revision>(1, std::min(from, to));
    const Revision hi = std::max(from, to);
    std::vector<Revision> revisions;
    if (path.empty()) {
        for (Revision r = lo; r <= hi && hi >= 1; ++r) {
            revisions.push_back(r);
        }
    } else {
        for (const Revision r : history(path)) {
            if (r >= lo && r <= hi) {
                revisions.push_back(r);
            }
        }
    }
    if (from > to) {
        std::reverse(revisions.begin(), revisions.end());
    }
    if (limit > 0 && revisions.size() > limit) {
        revisions.resize(limit);
    }
    std::vector<LogEntry> result;
    result.reserve(revisions.size());
    for (const Revision r : revisions) {
        result.push_back(impl_->entry(r));
    }
    return result;
}

std::vector<Revision> Repository::history(std::string_view path) const {
    std::vector<Revision> result;
    if (const PathHistory* history = impl_->findPath(path)) {
        for (const NodeVersion& version : history->versions) {
            result.push_back(version.revision);
        }
    }
    return result;
}

namespace {

std::string diffLabel(std::string_view path, Revision revision, bool present) {
    std::string label(path);
    label += present ? "\t(revision " + std::to_string(revision) + ")" : "\t(nonexistent)";
    return label;
}

}  // namespace

std::string Repository::diff(std::string_view path, Revision oldRevision, Revision newRevision,
                             std::size_t context) const {
    oldRevision = impl_->resolve(oldRevision);
    newRevision = impl_->resolve(newRevision);
    const std::optional<std::string> oldText = read(path, oldRevision);
    const std::optional<std::string> newText = read(path, newRevision);
    return unifiedDiff(oldText.value_or(""), newText.value_or(""),
                       diffLabel(path, oldRevision, oldText.has_value()),
                       diffLabel(path, newRevision, newText.has_value()), context);
}

std::string Repository::diffRevision(Revision revision, std::size_t context) const {
    revision = impl_->resolve(revision);
    std::string out;
    if (revision == 0) {
        return out;
    }
    for (const PathChange& change : impl_->revisions[revision].changes) {
        const std::string body = diff(change.path, revision - 1, revision, context);
        out += "Index: " + change.path + "\n";
        out += std::string(67, '=') + "\n";
        out += body;
    }
    return out;
}

std::vector<BlameLine> Repository::blame(std::string_view path, Revision revision) const {
    revision = impl_->resolve(revision);
    const PathHistory* history = impl_->findPath(path);
    if (history == nullptr || impl_->liveVersion(path, revision) == nullptr) {
        throw Error("vcs: cannot blame missing path " + std::string(path));
    }
    // Versions from the latest (re-)addition up to `revision`.
    std::size_t end = 0;
    while (end < history->versions.size() && history->versions[end].revision <= revision) {
        ++end;
    }
    std::size_t begin = end - 1;
    while (begin > 0 && history->versions[begin - 1].rep != kNoRep) {
        --begin;
    }

    std::string text;
    std::vector<Revision> origin;
    for (std::size_t i = begin; i < end; ++i) {
        const NodeVersion& version = history->versions[i];
        std::string next = impl_->readRep(version.rep);
        std::vector<Revision> nextOrigin;
        for (const DiffOp& op : diffLines(text, next)) {
            for (std::size_t k = 0; k < op.count; ++k) {
                if (op.kind == DiffOp::Equal) {
                    nextOrigin.push_back(origin[op.oldStart + k]);
                } else if (op.kind == DiffOp::Insert) {
                    nextOrigin.push_back(version.revision);
                }
            }
        }
        text = std::move(next);
        origin = std::move(nextOrigin);
    }

    std::vector<BlameLine> result;
    const std::vector<std::string_view> lines = splitLines(text);
    result.reserve(lines.size());
    for (std::size_t i = 0; i < lines.size(); ++i) {
        result.push_back(BlameLine{origin[i], impl_->revisions[origin[i]].author, std::string(lines[i])});
    }
    return result;
}

RepositoryStats Repository::stats() const {
    RepositoryStats s;
    s.revisions = impl_->head();
    s.paths = impl_->paths.size();
    s.representations = impl_->reps.size();
    s.sharedReuses = impl_->sharedReuses;
    for (const Rep& rep : impl_->reps) {
        s.selfContained += rep.base == kNoRep;
        s.maxChainLength = std::max(s.maxChainLength, rep.chain);
        s.fulltextBytes += rep.length;
        s.deltaBytes += rep.deltaSize;
    }
    s.storageBytes = impl_->storage->size();
    return s;
}

}  // namespace vcs

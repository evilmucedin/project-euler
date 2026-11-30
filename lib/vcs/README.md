# lib/vcs

A small Subversion-style versioned store for files with string contents:
atomic multi-file commits, global revision numbers, reading any file at any
revision, `log`, `diff` and `blame`. C++17, no dependencies beyond POSIX.
Everything lives in `namespace vcs`.

```cpp
#include "lib/vcs/repository.h"

vcs::Repository repo = vcs::Repository::open("notes.vcs");   // or ::inMemory()

vcs::Transaction txn;
txn.put("todo.txt", "buy milk\n").put("ideas/a.md", "# A\n");
vcs::Revision r1 = repo.commit(txn, "alice", "initial import");
repo.commitFile("todo.txt", "buy milk\ncall bob\n", "bob", "more todo");

repo.read("todo.txt", r1);          // std::optional<std::string>: "buy milk\n"
repo.list();                        // {"ideas/a.md", "todo.txt"}
repo.log("todo.txt");               // newest first, like `svn log todo.txt`
repo.diff("todo.txt", 1, 2);        // unified diff, like `svn diff -r 1:2`
repo.diffRevision(2);               // like `svn diff -c 2`
repo.blame("todo.txt");             // like `svn blame`
```

Buck2 target: `//lib/vcs:vcs`. Tests: `buck2 test //lib/vcs/tests/...`.

## Components

| Header | What it gives you |
| --- | --- |
| `repository.h` | `Repository`, `Transaction`, `LogEntry`, `FileInfo`, `BlameLine`, `RepositoryStats`, `RepositoryOptions` |
| `delta.h` | `encodeDelta` / `applyDelta`: svndiff-style binary deltas |
| `diff.h` | `diffLines`, `diffSequences` (Myers), `unifiedDiff`, `splitLines` |
| `storage.h` | append-only `Storage`: in-memory buffer or a file with positional reads |
| `encoding.h` | `vcs::Error`, varints, `Reader`, FNV-1a 64 checksum |

## Semantics

- Revision 0 is the empty tree; each `commit` creates the next revision, even
  if the transaction turns out empty.
- A transaction maps paths to a new content or to deletion; the last edit of a
  path wins. Removing a path that does not exist throws `vcs::Error` and
  commits nothing. Putting a file's current content again is not a change.
- Each change is recorded as `A`dd, `M`odify or `D`elete. A deleted path can
  be re-added; `blame` then starts from the re-addition.
- `log(path, from, to, limit)` walks from `from` to `to` (both inclusive, in
  either direction, `kHead` = youngest), like `svn log -r FROM:TO`.

## Storage

The layout follows SVN's FSFS backend:

- Every file version is a **representation**: a binary delta against an
  earlier representation, or against the empty string.
- **Skip-deltas.** Version *n* of a file is stored as a delta against version
  *n* with its lowest set bit cleared. Reading any version applies only
  O(log n) deltas, while the deltas stay small because the base is a recent
  version of the same file. As in FSFS since 1.8, short walks (`< 16`) use the
  previous version (linear deltas, smaller), and a walk longer than 1023
  versions starts over from a self-contained representation. Both thresholds
  live in `RepositoryOptions`.
- **Rep-sharing.** Identical contents (in any path or revision, and within
  one transaction) are stored once. Lookup is by checksum and length, then
  confirmed by comparing the bytes.
- **Checksums.** Every representation has a length and an FNV-1a 64 checksum,
  checked each time it is reconstructed.

Improvements on top of that:

- The delta encoder (`delta.h`) starts by emitting the common prefix and
  suffix as plain copies. It indexes the whole source, with no 100 KB svndiff
  window, and it also copies from the part of the target already written.
  Target copies may overlap, so repeated runs compress inside one version.
  Source offsets are stored relative to the previous copy, so nearby copies
  cost one or two bytes.
- If a delta would be bigger than a self-contained encoding of the text, the
  self-contained encoding is stored and the chain restarts there.
  `maxChainLength` caps every chain.

On disk a repository is one append-only log file: an 8-byte magic, then one
record per revision. A record is a header (magic, payload length and the
header's checksum), the payload (metadata, changed paths and new
representations) and a checksum of the payload. Opening the file scans the
records to rebuild the in-memory indexes. File contents stay on disk and are
read with `pread` when needed. A record torn by a crash at the tail is
detected and dropped (the file is truncated). Any other damage throws
`vcs::Error`. With `RepositoryOptions::sync` (on by default), every commit is
`fsync`ed before `commit` returns.

Example: 2,000 commits, each inserting one line into a ~70 KB text file. That
is 144 MB of fulltexts, stored as 263 KB of deltas (393 KB including
metadata). The longest delta chain is 22, and a commit or a read of any
revision takes about 0.8 ms (`-O2`, Apple M-series).

## Diff

`diffLines` interns lines to integers and runs Myers' O(ND) algorithm with
the linear-space "middle snake" bisection, after trimming the common prefix
and suffix. The edit script is minimal (the tests check it against an LCS
dynamic program). `unifiedDiff` prints GNU / `svn diff` style hunks, including
`\ No newline at end of file`.

## Limits

- One writer at a time. Const methods are safe to call concurrently. Nothing
  locks the file against a second process.
- No directories as first-class nodes, no copies with history (`svn copy`),
  no properties. A copy is cheap anyway thanks to rep-sharing, but its log
  starts at the copy.
- Each file version must be smaller than 4 GiB. `blame` re-diffs every
  version since the file was last added.

# Architecture

A distributed file system in C99 over raw POSIX sockets and pthreads. It has
three tiers — a **Client**, a single **Name Server (NM)**, and one or more
**Storage Servers (SS)** — and stores plain-text files that are addressed down
to the sentence and word level, with per-sentence write locking.

---

## 1. The three tiers

```
        binary ClientRequest/Response            pipe-delimited text
 Client ───────────────────────────► Name Server ──────────────────► Storage Server
   │         (control plane)              │        (SS commands)          │
   │                                      │                               │ owns the
   │       pipe-delimited text            │                               │ actual files
   └──────────────────────────────────────────────────────────────────────┘
              (direct data plane for READ / WRITE / STREAM)
```

- **Client** — interactive CLI. Asks for a username, connects to the NM, and
  turns typed commands into requests. For bulk data operations (READ, WRITE,
  STREAM) the NM hands back a storage-server address and the client talks to
  that SS directly; for everything else the NM answers itself.
- **Name Server** — the single coordinator. Holds the authoritative maps of
  *filename → storage server*, *filename → access-control list*, connected
  users, and pending access requests. It never stores file bytes. It is the
  only component that must never go down (per the spec, NM failure = system
  down).
- **Storage Server** — owns the bytes on disk under a `data/<ss_id>/`
  directory, one plain file plus a `.meta` sidecar per file. Handles the
  physical create/read/write/delete, sentence locking, undo history, and the
  checkpoint/folder bonus features. Multiple SSes can register dynamically.

Each connection on both servers is served by its own detached pthread, so
**all shared server state is concurrent** — the reason locking (§4) matters.

---

## 2. Two wire protocols, and why they differ

The system deliberately uses two different serializations, each suited to its
side of the NM:

| Link | Format | Why |
|---|---|---|
| Client ↔ NM | **Fixed-layout binary structs** (`ClientRequest` / a length-prefixed `Message` header) | The client and NM are the same codebase; a fixed struct is the cheapest possible encode/decode and carries typed fields (command enum, flags, filename, extra data) with no parsing. |
| NM/Client ↔ SS | **Pipe-delimited ASCII** `COMMAND\|user\|filename\|extra` | The SS is a separable service that could be reimplemented in another language; a human-readable line protocol is trivial to debug with `nc`/logs and to reparse. |

This split is intentional and kept as-is. A single uniform RPC framework was
explicitly out of scope — it would add a serialization layer neither side
needs.

**Structured errors.** `protocol.h` defines `ErrorCode` (file-not-found,
access-denied, sentence-locked, …) and HTTP-style `ResponseCode`
(200/401/404/409/500). The NM now emits every failure through
`send_error_response()`, which formats `ERROR <resp>.<err>: <message>` — so the
same error taxonomy is used everywhere instead of ad-hoc strings.

---

## 3. The file / sentence / word data model

A file is text. The system parses it on demand into:

- **Sentences** — a run of text ending in `.`, `!`, or `?` (every such mark is
  a delimiter, even mid-token like `e.g.`).
- **Words** — space-separated tokens within a sentence.

`WRITE <file> <sentence>` opens an interactive loop; each line is
`<word_index> <words…>` and the literal `ETIRW` ends it. The client batches the
edits and sends them as one `BATCH_WRITE`, so the whole edit set for a sentence
is applied under a single lock acquisition. Writes go to a temp file and are
`rename()`d into place (atomic replacement). A single level of **undo** per
file is kept by the SS (file-specific, not user-specific, per spec): the
pre-edit content is snapshotted before each write and consumed by the next
`UNDO`.

---

## 4. Before / After — the two headline fixes

### 4a. O(N) → O(1) file lookup

**Before.** The "hash map" backing the NM's *filename → location* lookup and
the SS's lock/undo tables was a lie: `hashmap_put`/`hashmap_get` did a linear
`strcmp` scan over a flat key array. Lookup was **O(N)** in the number of
files, despite the spec explicitly requiring sub-O(N) search.

**After.** A real separate-chaining hash table:

- **Hash:** djb2 (`hash = hash*33 + c`) — a well-distributed, cheap string
  hash.
- **Collisions:** separate chaining (per-bucket linked lists).
- **Load factor:** resize (double the bucket count and rehash) when
  `size > 0.75 × buckets`, keeping expected chain length ≈ O(1).

The NM keeps files in a dynamic array (for iteration, e.g. `VIEW`) **plus** a
hash map from filename to array index for O(1) point lookups; deletion swaps
the last element into the freed slot and re-points one index.

**Benchmark** (`make bench`, 100 000 lookups per structure):

| files (N) | linear scan | hash map | speedup |
|-----------|-------------|----------|---------|
| 100       | 22 ms       | 5 ms     | ~4×     |
| 1 000     | 176 ms      | 10 ms    | ~18×    |
| 10 000    | 2 112 ms    | 9 ms     | **~225×** |

The linear scan grows linearly with N; the hash map stays flat. Raw output is
in `logs/bench_evidence.txt`.

**LRU cache.** In front of the lookup sits a genuinely bounded LRU cache
(fixed capacity 64, doubly-linked list for O(1) recency + hash map for O(1)
key lookup, tail eviction). It satisfies the spec's caching requirement, which
previously had a declared-but-unbacked `search_cache` field. Hit/miss/eviction
counters are logged periodically.

### 4b. The race conditions

**Before.** The only lock in the entire codebase guarded the logger. Both
servers spawn a detached thread per connection, so `NameServerState`'s file /
ACL / user / storage-server arrays and `StorageServerState`'s lock/undo tables
were mutated concurrently with **zero synchronization**. Two concrete
consequences:

1. **Use-after-free.** Those arrays grow with `realloc`. A `FileACL*` a
   handler thread was using could be freed out from under it by another
   thread's concurrent insert.
2. **TOCTOU on sentence locks.** `storageserver_lock_sentence` checked "is it
   locked?" and later did "acquire it" with nothing between them — two writers
   could both observe *unlocked* and both acquire the same sentence, breaking
   the core locking guarantee.

**After.**

- `NameServerState` gets a **recursive** `pthread_mutex_t` (recursive so
  public entry points can call one another) guarding every read and every
  mutation of the shared arrays. Pointers into the arrays are only used while
  the lock is held.
- `StorageServerState` gets a mutex making the sentence-lock **check-and-set
  atomic**, and guarding the undo/lock hash-table operations.
- Shutdown was made async-signal-safe: the signal handler just sets a flag and
  closes the listening socket; the main thread does the cleanup — no more
  freeing shared state while worker threads run.

**Evidence — ThreadSanitizer.** Built with `make tsan` and driven by
`tests/concurrency_test.sh` (10 clients simultaneously hammering
CREATE → ADDACCESS ×2 → WRITE → DELETE against the same NM + SS):

- *Before* the fixes: TSan reported data races and a heap-use-after-free on the
  shared NM state.
- *After* the fixes: **zero ThreadSanitizer warnings**, all operations complete
  correctly. Captured run in `logs/tsan_concurrency_evidence.log`.

The same class of bug is also swept by the ASan/UBSan CI job, which catches the
old fixed-size-10 ACL heap overflow.

---

## 5. Security notes

- **Path traversal.** Every filename / folder / checkpoint tag is validated by
  `is_valid_name_component()` at the point it enters the system (client parse,
  NM handlers, SS entry point): single path component only, no `..`, no `/` or
  `\`, no protocol delimiters (`|`, `:`), no reserved suffixes. A `CREATE
  ../escape.txt` is rejected and nothing escapes `data/`.
- **EXEC.** Per the spec, `EXEC` runs a file's content as shell commands **on
  the Name Server** and pipes the output back. This is inherently dangerous by
  design; it is hardened with a subprocess `timeout` and single-quote escaping
  of the content, and is documented as deliberately unsafe. It must never be
  exposed outside a trusted environment.

---

## 6. Build & test

```sh
make all            # client, nameserver, storageserver  (-Wall -Wextra -Werror)
make run-tests      # build + run the in-process test binaries
make bench          # O(N) vs O(1) lookup benchmark
make asan           # rebuild everything under AddressSanitizer + UBSan
make tsan           # rebuild everything under ThreadSanitizer

tests/e2e_test.sh          # 17-check end-to-end pass against live servers
tests/concurrency_test.sh  # concurrent stress (run against a `make tsan` build)
```

CI (`.github/workflows/ci.yml`) runs three jobs on every push/PR: the
`-Werror` build + in-process tests, an ASan/UBSan smoke test, and a
ThreadSanitizer smoke + concurrency stress.

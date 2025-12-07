# Distributed File System

A distributed file system in C99 over raw POSIX sockets and pthreads. It has
three tiers: a **Client**, a single **Name Server (NM)**, and one or more
**Storage Servers (SS)**. The system stores plain-text files that can be
addressed down to the sentence and word level, with per-sentence write locking.

## Quick Start

```sh
make all
./nameserver
./storageserver data/ss1 8080 9001
./client
```

Useful build and verification targets:

```sh
make all            # client, nameserver, storageserver (-Wall -Wextra -Werror)
make run-tests      # build and run the in-process test binaries
make bench          # O(N) vs O(1) lookup benchmark
make asan           # rebuild under AddressSanitizer + UBSan
make tsan           # rebuild under ThreadSanitizer

tests/e2e_test.sh              # end-to-end pass against live servers
tests/concurrency_test.sh      # concurrent stress against a tsan build
tests/fault_tolerance_test.sh  # replication, failover and recovery (2 SS)
```

## Architecture

```text
        binary ClientRequest/Response            pipe-delimited text
 Client ---------------------------> Name Server ------------------> Storage Server
   |         (control plane)              |        (SS commands)          |
   |                                      |                               | owns the
   |       pipe-delimited text            |                               | actual files
   +----------------------------------------------------------------------+
              (direct data plane for READ / WRITE / STREAM)
```

- **Client**: interactive CLI. It asks for a username, connects to the NM, and
  turns typed commands into requests. For bulk data operations (`READ`,
  `WRITE`, `STREAM`), the NM returns a storage-server address and the client
  talks to that SS directly. Other operations are answered by the NM.
- **Name Server**: single coordinator. It holds the authoritative maps for
  filename to storage server, filename to access-control list, connected users,
  and pending access requests. It never stores file bytes. Per the project
  model, NM failure means the system is down.
- **Storage Server**: owns bytes on disk under `data/<ss_id>/`, with one plain
  file and a `.meta` sidecar per stored file. It handles physical
  create/read/write/delete, sentence locking, undo history, and checkpoint or
  folder features. Multiple SS instances can register dynamically.

Each connection on both servers is served by its own detached pthread, so shared
server state is concurrent and must be protected by locks.

## Wire Protocols

The system deliberately uses two serializations:

| Link | Format | Why |
|---|---|---|
| Client <-> NM | Fixed-layout binary structs (`ClientRequest` / length-prefixed `Message`) | The client and NM are the same codebase, so a fixed struct is cheap and keeps typed fields without parsing. |
| NM/Client <-> SS | Pipe-delimited ASCII (`COMMAND|user|filename|extra`) | The SS is separable and could be reimplemented in another language; the text protocol is easy to debug and reparse. |

`protocol.h` defines `ErrorCode` and HTTP-style `ResponseCode` values. The NM
emits failures through `send_error_response()`, formatting them as
`ERROR <resp>.<err>: <message>` so failures share one taxonomy.

## Data Model

A file is text. The system parses it on demand into:

- **Sentences**: runs of text ending in `.`, `!`, or `?`. Every such mark is a
  delimiter, even mid-token like `e.g.`.
- **Words**: space-separated tokens inside a sentence.

`WRITE <file> <sentence>` opens an interactive loop. Each line is
`<word_index> <words...>`, and the literal `ETIRW` ends the edit. The client
batches those edits into one `BATCH_WRITE`, so the sentence is updated under one
lock acquisition. Writes go through a temp file and `rename()` for atomic
replacement. The SS keeps one level of file-specific undo history, consumed by
the next `UNDO`.

## File Lookup

The NM uses a real separate-chaining hash table for filename lookups rather
than linear scans:

- **Hash**: djb2 (`hash = hash*33 + c`).
- **Collisions**: separate chaining with per-bucket linked lists.
- **Load factor**: resize when `size > 0.75 * buckets`.

The NM stores files in a dynamic array for iteration (`VIEW`) plus a hash map
from filename to array index for expected O(1) point lookups. Deletion swaps the
last array element into the freed slot and updates the moved index.

`make bench` compares 100,000 lookups per structure:

| files (N) | linear scan | hash map | speedup |
|-----------|-------------|----------|---------|
| 100       | 22 ms       | 5 ms     | ~4x     |
| 1,000     | 176 ms      | 10 ms    | ~18x    |
| 10,000    | 2,112 ms    | 9 ms     | ~225x   |

A bounded LRU cache sits in front of lookup: fixed capacity 64, doubly-linked
list for O(1) recency, hash map for O(1) key lookup, and tail eviction. Cache
hit, miss, and eviction counters are logged periodically.

## Concurrency

Both servers spawn detached threads per connection, so shared state is guarded:

- `NameServerState` has a recursive `pthread_mutex_t` guarding file, ACL, user,
  and storage-server arrays. Pointers into those arrays are used only while the
  lock is held.
- `StorageServerState` has a mutex guarding sentence-lock check-and-set and the
  undo/lock hash-table operations.
- Shutdown is signal-safe: the signal handler sets a flag and closes the
  listening socket; the main thread performs cleanup.

ThreadSanitizer coverage is available through `make tsan` and
`tests/concurrency_test.sh`, which drives concurrent `CREATE`, `ADDACCESS`,
`WRITE`, and `DELETE` traffic against a live NM and SS.

## Fault Tolerance

Every storage server is paired 1:1 with a peer that holds a duplicate of its
data, so a single SS failure never takes files offline.

- **Pairing**: when an SS registers, the NM pairs it with another active
  server (preferring one that has no partner yet) and pushes each side its
  partner's address with `SET_REPLICA`. Existing content is mirrored both
  ways at that point, so pairing is safe mid-run.
- **Replication**: because `READ`/`WRITE`/`STREAM` are direct client-to-SS
  operations, the NM never sees those writes - so duplication happens
  **SS-to-SS**. After a mutation succeeds locally the SS forwards the same
  command to its peer on a detached thread. Nothing waits for the peer, which
  matches the spec's "asynchronously, the NM does not wait for
  acknowledgment". Forwarded commands carry a `REPL_` prefix that the
  receiver strips and does not forward again, so a mutually paired A<->B
  cannot loop.
- **Failure detection**: storage servers heartbeat every 10s; the NM's health
  monitor marks a server inactive after 30s of silence.
- **Failover**: `FileLocation` records the replica's address alongside the
  primary's. Lookups resolve through `resolve_live_location()`, which prefers
  the primary and transparently falls back to the replica when the primary is
  inactive - including on LRU cache hits, so a cached entry cannot pin a
  client to a dead server.
- **Recovery**: a returning SS is recognised by id and its existing entry is
  revived (rather than duplicated), preserving its pairing. The NM then diffs
  it against its peer with `LISTFILES` and pushes back every file it missed
  via `RESTORE`.

`tests/fault_tolerance_test.sh` exercises all four: it pairs two servers,
kills one, asserts reads are still served from the replica, then restarts the
dead server and asserts a file written during the outage is restored to it.

## Security Notes

- **Path traversal**: every filename, folder, and checkpoint tag is validated by
  `is_valid_name_component()` at the point it enters the system. Names must be a
  single path component and cannot contain `..`, `/`, `\`, protocol delimiters,
  or reserved suffixes.
- **EXEC**: per the spec, `EXEC` runs a file's content as shell commands on the
  Name Server and pipes output back to the client. This is inherently dangerous
  by design, so it is only appropriate for a trusted environment. The
  implementation hardens it with subprocess timeout handling and escaping.

## Tests and CI

The Makefile provides warning-clean builds, in-process tests, sanitizer builds,
and the hash-map benchmark. CI runs three jobs on push and pull request:

- `-Werror` build plus in-process tests.
- Fault tolerance: replication, failover and recovery against two live SSes.
- ASan/UBSan smoke test.
- ThreadSanitizer smoke plus concurrency stress.

# Distributed File System - Design Documentation

## System Architecture

### Three-Tier Architecture
```
┌──────────────┐  ┌──────────────┐  ┌──────────────┐
│   Client 1   │  │   Client 2   │  │   Client N   │
└──────┬───────┘  └──────┬───────┘  └──────┬───────┘
       │                 │                 │
       └─────────────────┼─────────────────┘
                         │ TCP (9000)
                         ↓
              ┌──────────────────────┐
              │   Name Server (NM)   │
              │  - File Mapping      │
              │  - Access Control    │
              │  - Load Balancing    │
              │  - LRU Cache         │
              └──────────────────────┘
                  ↗              ↖
         TCP(9100)          TCP(9101)
           /                    \
          /                      \
   ┌─────────────┐        ┌──────────────┐
   │ Storage SS1 │        │ Storage SS2  │
   │ - Read/Writ │        │ - Read/Write │
   │ - Locking   │        │ - Locking    │
   │ - Undo      │        │ - Undo       │
   │ - Replicas  │        │ - Replicas   │
   └─────────────┘        └──────────────┘
```

## Message Flow

### Read Operation
1. Client sends READ request to NM with filename
2. NM looks up file location in its mapping
3. NM sends Storage Server IP and port to Client
4. Client connects directly to Storage Server
5. Storage Server sends file content
6. Client displays content

### Write Operation (with Sentence Locking)
1. Client sends WRITE request to NM with filename and sentence number
2. NM verifies access, forwards to Storage Server
3. Storage Server locks sentence for editing
4. Client sends word updates to Storage Server
5. Storage Server updates words in sentence (temporary file)
6. Client sends ETIRW to unlock
7. Storage Server atomically moves temp file to actual file
8. NM notifies other clients of update

### Access Control
1. Owner of file can use ADDACCESS and REMACCESS
2. Access list stored at Storage Server
3. NM checks access before routing requests
4. Owner always has read/write access

## Key Algorithms

### Efficient File Search
- **Data Structure**: HashMap with O(1) average lookup
- **Cache**: LRU cache for recent searches
- **Complexity**: O(1) for typical operations

### Sentence Parsing
```
Text: "Hello world. This is a test!"
Sentences:
  0: "Hello world."
  1: "This is a test!"
```

**Algorithm**:
- Scan text character by character
- On `.`, `!`, or `?`: mark sentence boundary
- Extract substring between boundaries
- Parse words within each sentence

### Undo Mechanism
- Store entire file content before write
- On UNDO: restore previous content
- File-specific, not user-specific
- Only one level of undo supported

### Sentence Locking
```
WRITE file.txt 0
  → Lock sentence 0
  1 new_word
  2 another_word
  5 word_five
  ETIRW
  → Apply all changes atomically
  → Unlock sentence 0
```

## Data Structures

### File Metadata
```c
struct FileMetadata {
    char filename[512];
    char owner[256];
    time_t created_time;
    time_t last_modified;
    time_t last_accessed;
    uint64_t file_size;
    uint32_t word_count;
    uint32_t char_count;
};
```

### Access Control List
```c
struct ACLEntry {
    char username[256];
    uint8_t read_access;
    uint8_t write_access;
};
```

### File Location Mapping
```c
struct FileLocation {
    char filename[512];
    char ss_id[64];       /* Storage server ID */
    char ss_ip[16];
    uint16_t ss_port;
};
```

## Concurrency Handling

### Multiple Readers
- Files can be read by multiple clients simultaneously
- No locks needed for read operations

### Multiple Writers
- Different sentences can be edited simultaneously by different users
- Same sentence cannot be edited by multiple users (sentence lock)
- Lock timeout to prevent deadlocks (TODO)

### Atomic Updates
- Use temporary file for writes
- Rename atomic operation after all changes complete
- Prevents partial writes

## Error Handling

### Error Codes
```c
ERR_OK                    = 0
ERR_FILE_NOT_FOUND        = 1
ERR_ACCESS_DENIED         = 2
ERR_FILE_EXISTS           = 3
ERR_SENTENCE_LOCKED       = 4
ERR_INVALID_INDEX         = 5
ERR_STORAGE_SERVER_DOWN   = 6
ERR_INVALID_USERNAME      = 7
ERR_PERMISSION_DENIED     = 8
ERR_INTERNAL_ERROR        = 9
ERR_NETWORK_ERROR         = 10
ERR_INVALID_COMMAND       = 11
```

### Error Scenarios
- File not found
- Insufficient permissions
- Sentence locked by another user
- Invalid word/sentence indices
- Storage server offline
- Network failure

## Logging Strategy

### What to Log
- Every client request (username, operation, filename, IP, port)
- Every response (status code, error message)
- Server status changes (SS joined, disconnected)
- Write operations (who modified what file when)

### Log Format
```
[2025-11-05 14:32:15] REQUEST [NAMESERVER] User: alice, Op: READ, File: doc.txt, IP: 192.168.1.10:54321
[2025-11-05 14:32:15] RESPONSE [NAMESERVER] User: alice, Op: READ, Code: 200, Msg: Success
```

## Optimization Strategies

### Caching
- LRU cache for file lookups (most recently used files)
- Cache invalidation on file deletion
- Cache hits reduce network round-trips

### Batching
- Multiple word updates in single WRITE operation
- Reduce network overhead

### Direct Connection for Large Operations
- STREAM, READ, WRITE establish direct client-server connection
- Bypass Name Server for data transfer
- Name Server only involved in routing/metadata

## Fault Tolerance (Bonus Features)

### Replication
- Every file replicated to at least one other Storage Server
- Write operations asynchronous to replicas
- Name Server maintains replica mapping

### Failure Detection
- Heartbeat mechanism between NM and SS
- Timeout triggers failure detection
- Switch to replica on failure

### Recovery
- When failed SS comes back online, re-sync from replica
- Merge conflicts resolved by last-write-wins

## Security Considerations

### Current Implementation (No Encryption)
- Assume trusted network
- Username-based access control (not cryptographic)
- No authentication beyond username

### Future Improvements
- Password/token-based authentication
- TLS encryption for network communication
- User audit trails
- ACL refinement

## Performance Targets

### Expected Performance
- File lookup: < 1ms (HashMap)
- Cache hit: < 10ms
- Network round-trip: 10-100ms
- Sentence lock/unlock: < 5ms
- File write: depends on size, typically 10-100ms

### Scalability
- Supports many clients (limited by Name Server threads)
- Supports many storage servers (limited by NM memory)
- File size limited by available disk space
- Total files limited by storage capacity

## Testing Strategy

### Unit Tests
- String parsing functions
- Sentence segmentation
- HashMap operations
- ACL checking

### Integration Tests
- Client-NM communication
- NM-SS communication
- Client-SS direct communication
- Multi-user concurrent operations

### Stress Tests
- Many simultaneous connections
- Large file operations
- Rapid read/write cycles
- File deletion under load

## Future Enhancements

1. **Hierarchical Folder Structure** (Bonus)
   - Support for directories
   - Path-based file access
   - Recursive operations

2. **Checkpoints** (Bonus)
   - Save file snapshots at named points
   - Revert to arbitrary checkpoint
   - Multiple levels of undo

3. **Access Requests** (Bonus)
   - Users request access to files
   - Owners approve/deny requests
   - Request history and notifications

4. **Advanced Replication** (Bonus)
   - Multiple replicas per file
   - Replica selection strategy
   - Consistency guarantees

5. **Transactions**
   - Multi-file atomic operations
   - ACID guarantees (partial)

6. **Search/Indexing**
   - Full-text search
   - Metadata search
   - Inverted indices

7. **Compression**
   - Compress files at storage
   - Transparent compression/decompression

8. **Versioning**
   - Keep multiple versions of files
   - Branch/merge support

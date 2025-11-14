# DISTRIBUTED FILE SYSTEM - PHASE-WISE IMPLEMENTATION CHECKLIST

## PHASE 1: Foundation - Network Layer ✓
- [✓] network.c - TCP socket functions
- [ ] Test network functions
- [ ] Update Makefile to compile network.c

## PHASE 2: Storage Server - Basic File Operations
### 2.1 File Metadata System
- [ ] Create metadata structure (.meta files)
- [ ] storageserver_create_file() - with owner, timestamps, ACL
- [ ] storageserver_get_file_metadata() - read .meta file
- [ ] storageserver_get_file_size() - stat file

### 2.2 File I/O
- [ ] storageserver_read_file() - read content
- [ ] storageserver_write_file() - write content
- [ ] storageserver_delete_file() - remove file + metadata

### 2.3 Registration
- [ ] Scan data directory for existing files
- [ ] Build file list for registration
- [ ] storageserver_connect_nameserver() - TCP connect
- [ ] storageserver_register_with_nameserver() - send file list

## PHASE 3: Name Server - Registration & Discovery
### 3.1 Server Setup
- [ ] nameserver_start_server() - TCP listen
- [ ] Multi-threaded client handler
- [ ] Multi-threaded SS handler

### 3.2 Storage Server Management
- [ ] nameserver_register_storage_server() - parse file list
- [ ] Update file_locations array
- [ ] Choose SS for new files (load balancing)

### 3.3 Efficient Search
- [ ] Implement Trie OR HashMap for O(log N) file lookup
- [ ] nameserver_file_lookup() - efficient search
- [ ] LRU cache for recent searches

### 3.4 Client Management
- [ ] nameserver_register_client() - track username
- [ ] nameserver_deregister_client() - cleanup on disconnect

## PHASE 4: Client - Basic Commands
### 4.1 Connection
- [ ] client_init() - connect to Name Server
- [ ] Send registration with username

### 4.2 Basic Commands
- [ ] handle_create() - request file creation
- [ ] handle_read() - get SS info, connect to SS, read
- [ ] handle_info() - request metadata from NM
- [ ] handle_view() - parse flags, display formatted output
- [ ] handle_list_users() - get user list

## PHASE 5: Storage Server - Advanced Features
### 5.1 Sentence Locking
- [ ] Implement lock hashtable (filename+sentence -> lock)
- [ ] storageserver_lock_sentence() - check & acquire lock
- [ ] storageserver_unlock_sentence() - release lock
- [ ] Timeout mechanism for stale locks

### 5.2 Word-Level Updates
- [ ] Parse sentences (split by .!?)
- [ ] storageserver_update_sentence() - insert/replace words
- [ ] Handle sentence delimiters in content
- [ ] Atomic update (temp file + rename)

### 5.3 Undo System
- [ ] Create undo stack per file
- [ ] storageserver_save_undo_point() - backup before write
- [ ] storageserver_undo_last_change() - restore from backup
- [ ] Limit to 1 undo per file

### 5.4 Direct Client Server
- [ ] storageserver_start_client_server() - TCP listen
- [ ] Handle READ requests
- [ ] Handle STREAM requests
- [ ] Handle WRITE requests

## PHASE 6: Name Server - Command Routing ✅ COMPLETE
### 6.1 File Operations
- [x] process_create_command() - forward to SS, update locations
- [x] process_delete_command() - forward to SS, remove from locations
- [x] process_read_command() - return SS address to client
- [x] process_info_command() - fetch metadata, return to client

### 6.2 Access Control
- [x] Store ACL per file (in file_locations or separate structure)
- [x] nameserver_check_access() - verify read/write permissions
- [x] process_add_access_command() - update ACL
- [x] process_rem_access_command() - update ACL
- [x] Enforce permissions on all operations

### 6.3 Command Processing
- [x] process_view_command() - filter by permissions, format output
- [x] process_list_users_command() - return connected users
- [x] process_exec_command() - fetch from SS, execute, pipe output
- [x] process_write_command() - direct client to SS for writing
- [x] process_undo_command() - direct client to SS for undo
- [x] process_stream_command() - direct client to SS for streaming

## PHASE 7: Client - Advanced Commands ✅ COMPLETE
### 7.1 Write Command
- [x] handle_write() - lock sentence at SS
- [x] Read word updates until ETIRW
- [x] Send all updates in batch
- [x] Handle concurrent write conflicts

### 7.2 Delete & Undo
- [x] handle_delete() - send to NM
- [x] handle_undo() - send to NM -> SS

### 7.3 Access Control
- [x] handle_add_access() - send to NM
- [x] handle_rem_access() - send to NM

### 7.4 Streaming
- [x] handle_stream() - get SS address from NM
- [x] Connect directly to SS
- [x] Receive words with 0.1s delay
- [x] Handle SS disconnect gracefully

### 7.5 Exec
- [x] handle_exec() - send to NM
- [x] Receive command output
- [x] Display to user

## PHASE 8: Testing & Debugging
- [ ] Single client, single SS - basic operations
- [ ] Multiple clients - concurrent reads
- [ ] Multiple clients - concurrent writes (different sentences)
- [ ] Multiple clients - concurrent writes (same sentence - locking)
- [ ] File creation/deletion
- [ ] Access control enforcement
- [ ] Undo functionality
- [ ] Streaming with SS failure simulation
- [ ] Error handling (file not found, access denied, etc.)
- [ ] Multiple Storage Servers
- [ ] SS disconnect/reconnect

## PHASE 9: Bonus Features (50 marks)
### 9.1 Folder Hierarchy (10 marks)
- [ ] Modify file structure to support paths
- [ ] CREATEFOLDER command
- [ ] MOVE command
- [ ] VIEWFOLDER command
- [ ] Update all operations to handle paths

### 9.2 Checkpoints (15 marks)
- [ ] Checkpoint storage structure
- [ ] CHECKPOINT command
- [ ] VIEWCHECKPOINT command
- [ ] REVERT command
- [ ] LISTCHECKPOINTS command

### 9.3 Request Access (5 marks)
- [ ] Access request queue
- [ ] Request submission
- [ ] Owner approval interface
- [ ] Request notification

### 9.4 Fault Tolerance (15 marks)
- [ ] Replication strategy (2x for each file)
- [ ] Async replication on writes
- [ ] Failure detection (heartbeat)
- [ ] Failover to replica
- [ ] SS recovery synchronization

### 9.5 Unique Factor (5 marks)
- [ ] <Your innovative feature here>

## ESTIMATED EFFORT
- Phase 1: 2-3 hours
- Phase 2: 6-8 hours
- Phase 3: 8-10 hours
- Phase 4: 5-6 hours
- Phase 5: 8-10 hours
- Phase 6: 8-10 hours
- Phase 7: 6-8 hours
- Phase 8: 10-15 hours
- Phase 9: 20-30 hours (bonus)
**Total Core: 50-70 hours**
**With Bonus: 70-100 hours**
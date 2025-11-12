# Distributed File System - Project Structure Documentation

## Directory Structure

```
course-project-notmychildprocess/
├── include/                    # Header files (API definitions)
│   ├── protocol.h             # Protocol messages and data structures
│   ├── logging.h              # Logging interface
│   ├── network.h              # Network utilities
│   ├── utils.h                # General utilities
│   ├── client.h               # Client API
│   ├── nameserver.h           # Name Server API
│   └── storageserver.h        # Storage Server API
│
├── src/                        # Source code
│   ├── client/                # Client implementation
│   │   ├── main.c             # Client CLI entry point
│   │   └── client.c           # Client logic
│   │
│   ├── nameserver/            # Name Server implementation
│   │   ├── nameserver_main.c  # Name Server entry point
│   │   └── nameserver.c       # Name Server logic
│   │
│   ├── storageserver/         # Storage Server implementation
│   │   ├── storageserver_main.c  # Storage Server entry point
│   │   └── storageserver.c       # Storage Server logic
│   │
│   └── common/                # Shared utilities
│       ├── logging.c          # Logging implementation
│       ├── network.c          # Network utilities (TODO)
│       └── utils.c            # General utilities
│
├── data/                      # Runtime data storage
│   ├── ss_default/           # Default storage server data
│   └── [other_ss]/           # Other storage server data directories
│
├── logs/                      # Log files
│   ├── client.log
│   ├── nameserver.log
│   └── storageserver_*.log
│
├── build/                     # Build artifacts (created by make)
│   ├── *.o                   # Object files
│   └── ...
│
├── Makefile                   # Build configuration
├── CONFIG.md                  # Configuration guide
├── DESIGN.md                  # System design documentation
├── README.md                  # Project overview
└── NOTES.md                   # Implementation notes

```

## Component Overview

### Client (`src/client/`)
- **main.c**: Interactive CLI for users
  - Command parsing and execution
  - User interface
  
- **client.c**: Client library
  - Connection to Name Server
  - Command handling (VIEW, READ, CREATE, WRITE, UNDO, INFO, DELETE, STREAM, LIST, ADDACCESS, REMACCESS, EXEC)
  - Request/response management

### Name Server (`src/nameserver/`)
- **nameserver_main.c**: Entry point and main loop
  - Listening for client and storage server connections
  - Connection management
  
- **nameserver.c**: Core Name Server logic
  - Storage Server registration and management
  - File location mapping
  - File listing and search
  - Access control enforcement
  - Command routing
  - Caching (LRU)
  - Failure detection

### Storage Server (`src/storageserver/`)
- **storageserver_main.c**: Entry point and main loop
  - Connection to Name Server
  - Listening for client connections
  
- **storageserver.c**: Core Storage Server logic
  - File creation, deletion, reading, writing
  - Sentence-level locking
  - Word-level updates
  - Undo functionality
  - Metadata management
  - File replication (bonus)

### Common Utilities (`src/common/`)
- **logging.c**: Centralized logging
  - Log file management
  - Multiple log levels
  - Thread-safe logging
  - Request/response/status logging
  
- **utils.c**: General utilities
  - String operations (split, trim, etc.)
  - File operations
  - Sentence and word parsing
  - HashMap implementation
  - Time utilities
  
- **network.c** (TODO): Network utilities
  - Socket creation and management
  - Send/receive wrappers
  - Connection handling

## Build System

### Building All Components
```bash
make all
```

### Building Individual Components
```bash
make client
make nameserver
make storageserver
```

### Cleaning Build Artifacts
```bash
make clean
```

## Key Implementation Areas

### 1. Protocol Definition (protocol.h)
- Message types and opcodes
- Error codes
- Message structures
- Constants

### 2. Data Structures
- File metadata
- Access Control Lists
- Storage Server entries
- File locations
- Sentence and word parsing

### 3. Network Communication
- TCP socket-based messaging
- Request/response handling
- Multi-threaded server handling
- Error handling

### 4. Sentence-Level Locking
- Lock acquisition on WRITE
- Lock release on ETIRW
- Conflict detection
- Timeout handling

### 5. Undo Mechanism
- Save undo points before writes
- Revert to previous state
- File-specific, not user-specific

### 6. Access Control
- Owner always has read/write
- ADDACCESS for granting permissions
- REMACCESS for revoking permissions
- Permission checking on all operations

### 7. Efficient Search
- HashMap-based file lookup
- LRU cache for recent searches
- O(1) average lookup time

### 8. Logging and Monitoring
- Request logging with timestamp, IP, port, username
- Response logging with status codes
- Server status and health monitoring

## TODO Items

- [ ] Implement network communication layer (TCP sockets)
- [ ] Implement multi-threaded connection handling
- [ ] Implement file locking mechanism
- [ ] Implement undo history
- [ ] Implement LRU cache for searches
- [ ] Implement access control lists
- [ ] Implement sentence and word parsing
- [ ] Implement file streaming
- [ ] Implement EXEC command
- [ ] Implement replication (bonus)
- [ ] Implement failure detection (bonus)
- [ ] Write comprehensive error handling
- [ ] Add detailed comments to implementation
- [ ] Test all functionality

## Configuration

See `CONFIG.md` for configuration options.

## Design Documentation

See `DESIGN.md` for detailed design decisions and architecture.

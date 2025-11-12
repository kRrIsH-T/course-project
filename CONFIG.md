# Distributed File System - Configuration Guide

## Overview
This document describes how to configure and run the Distributed File System components.

## Default Configuration

### Name Server
- **IP**: 0.0.0.0 (listen on all interfaces)
- **Port**: 9000
- **Log File**: logs/nameserver.log

### Storage Server (Default)
- **Server ID**: SS_DEFAULT
- **IP**: localhost
- **Name Server Port**: 9000
- **Client Port**: 9100
- **Data Directory**: data/ss_default
- **Log File**: logs/storageserver_SS_DEFAULT.log

### Client
- **Name Server IP**: localhost
- **Name Server Port**: 9000
- **Log File**: logs/client.log

## Running the System

### Step 1: Build
```bash
make all
```

### Step 2: Start Name Server
```bash
./nameserver
```
Or with custom configuration:
```bash
./nameserver -ip 0.0.0.0 -port 9000
```

### Step 3: Start Storage Server (in another terminal)
```bash
./storageserver
```
Or with custom configuration:
```bash
./storageserver -id SS1 -ip localhost -nm_port 9000 -client_port 9100 -data_dir data/ss1 -nm_ip localhost
```

### Step 4: Start Client (in another terminal)
```bash
./client
```
This will prompt for a username and then provide an interactive CLI.

## Running Multiple Storage Servers

Each storage server should have a unique ID and client port:

Terminal 2:
```bash
./storageserver -id SS1 -client_port 9100 -data_dir data/ss1
```

Terminal 3:
```bash
./storageserver -id SS2 -client_port 9101 -data_dir data/ss2
```

Terminal 4+:
```bash
./client
```

## Environment Variables

Currently, configuration is done via command-line arguments. Environment variables can be added as needed.

## Log Levels

Default log level is INFO. Available levels (in order of verbosity):
- DEBUG (most verbose)
- INFO
- WARNING
- ERROR (least verbose)

Log level can be modified in the source code before compilation.

## Performance Tuning

### Cache Settings
The LRU cache size can be adjusted in nameserver.h (TODO).

### Connection Limits
Maximum connections can be adjusted in protocol.h:
- `MAX_STORAGE_SERVERS`: Maximum number of storage servers
- `MAX_USERS`: Maximum concurrent users
- `MAX_FILES`: Maximum number of files

### Timeout Settings
Network timeouts can be configured via network utilities (TODO).

## Data Persistence

All files are stored in the `data/` directory:
- Client workspaces: `data/clients/`
- Storage Server 1 data: `data/ss1/`
- Storage Server 2 data: `data/ss2/`
- etc.

Metadata (file ownership, access control) is stored alongside files.

## Monitoring and Debugging

### Log Files
- Name Server: `logs/nameserver.log`
- Storage Servers: `logs/storageserver_<ID>.log`
- Clients: `logs/client.log`

### Network Debugging
Use wireshark to inspect TCP packets:
```bash
tcpdump -i lo tcp port 9000
```

### Testing with netcat
Start a test storage server:
```bash
nc -l -p 9100
```

## Common Issues

### Port Already in Use
If you get "Address already in use" error:
- Windows: `netstat -ano | findstr :9000` then `taskkill /PID <PID> /F`
- Linux/Mac: `lsof -i :9000` then `kill -9 <PID>`

### Permission Denied
Ensure proper permissions on data directories:
```bash
chmod -R 755 data/
chmod -R 755 logs/
```

### Connection Refused
- Make sure Name Server is running before Storage Servers and Clients
- Check that IP addresses and ports match in client and server commands
- Check firewall settings if running on different machines

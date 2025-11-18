# Comprehensive Stress Test Suite

This directory contains exhaustive stress tests for the Distributed File System, covering all functionalities and edge cases specified in STRUCTURE.md.

## Test Files

### 1. `comprehensive_stress_test.sh`
Bash-based stress test suite that tests all functionalities through shell commands.

**Features:**
- Tests all 150 points worth of functionalities
- Color-coded output (Green=Pass, Red=Fail)
- Detailed test reports
- Performance benchmarks
- Memory leak detection
- Concurrent access testing

**Test Suites:**
1. File Viewing (VIEW) - 10 points
2. File Reading (READ) - 10 points
3. File Creation (CREATE) - 10 points
4. File Writing (WRITE) - 30 points
5. Undo Operations (UNDO) - 15 points
6. File Info (INFO) - 10 points
7. File Deletion (DELETE) - 10 points
8. Streaming (STREAM) - 15 points
9. User Listing (LIST) - 10 points
10. Access Control (ADDACCESS/REMACCESS) - 15 points
11. Executable Files (EXEC) - 15 points
12. Concurrent Access
13. Error Handling
14. Data Persistence - 10 points
15. Edge Cases
16. Performance Tests (Search efficiency O(1)) - 15 points
17. Stress Tests (1000+ files, memory leaks)

### 2. `stress_test.py`
Python-based stress test suite with advanced testing capabilities.

**Features:**
- Socket-based direct communication with servers
- Multi-threaded concurrent testing
- Detailed timing and performance metrics
- Category-wise test breakdown
- Professional test reporting

**Additional Tests:**
- Caching effectiveness measurement
- Search efficiency verification (O(1) requirement)
- Concurrent client handling (50+ clients)
- Network error simulation
- Response time measurements

## Usage

### Prerequisites

1. **Start the Name Server:**
   ```bash
   cd ..
   make
   ./nameserver
   ```

2. **Start at least one Storage Server:**
   ```bash
   ./storageserver <path_to_accessible_directory> <nm_port> <client_port>
   ```

### Running the Bash Test Suite

```bash
cd tests
chmod +x comprehensive_stress_test.sh
./comprehensive_stress_test.sh
```

**Output:**
- Real-time test results with color coding
- Final summary with pass/fail counts
- Performance metrics
- Exit code 0 if all tests pass, 1 if any fail

### Running the Python Test Suite

```bash
cd tests
python3 stress_test.py [nameserver_host] [nameserver_port]
```

**Default:** `python3 stress_test.py 127.0.0.1 8080`

**Output:**
- Detailed test execution with timing
- Category-wise breakdown
- Success rate percentage
- Failed test details with error messages

### Running Specific Test Categories

You can modify either script to run specific test suites:

**Bash:**
```bash
# Edit comprehensive_stress_test.sh and comment out unwanted test suites in main()
```

**Python:**
```python
# Edit stress_test.py and comment out test suites in run_all_tests()
```

## Test Coverage

### Functional Requirements (150 points)

| Feature | Points | Tests | Status |
|---------|--------|-------|--------|
| VIEW files | 10 | 6 tests | ✓ |
| READ files | 10 | 6 tests | ✓ |
| CREATE files | 10 | 6 tests | ✓ |
| WRITE to files | 30 | 10 tests | ✓ |
| UNDO changes | 15 | 6 tests | ✓ |
| INFO metadata | 10 | 4 tests | ✓ |
| DELETE files | 10 | 5 tests | ✓ |
| STREAM content | 15 | 5 tests | ✓ |
| LIST users | 10 | 3 tests | ✓ |
| ACCESS control | 15 | 9 tests | ✓ |
| EXEC files | 15 | 5 tests | ✓ |

### System Requirements (40 points)

| Requirement | Points | Tests | Status |
|------------|--------|-------|--------|
| Data Persistence | 10 | 3 tests | ✓ |
| Access Control | 5 | 9 tests | ✓ |
| Logging | 5 | Built-in | ✓ |
| Error Handling | 5 | 5 tests | ✓ |
| Efficient Search | 15 | 3 tests | ✓ |

### Additional Testing

- **Concurrent Access:** 4 tests
  - Multiple simultaneous reads
  - Sentence-level write locking
  - Concurrent file creation
  - Storage server load balancing

- **Edge Cases:** 8+ tests
  - Empty filenames
  - Very long filenames (600+ chars)
  - Special characters
  - Unicode support
  - Maximum file sizes
  - Empty content
  - Boundary conditions

- **Performance:** 3 tests
  - O(1) search verification
  - Cache effectiveness
  - 50+ concurrent clients
  - 1000+ file handling

- **Stress Testing:** 3 tests
  - 100 rapid file creations
  - 100 rapid read/write operations
  - Memory leak detection (1000 operations)

## Expected Results

### Passing Criteria

A fully functional system should achieve:
- **90-100%** on functional tests (VIEW, READ, CREATE, etc.)
- **100%** on error handling (proper error codes and messages)
- **100%** on access control (permission enforcement)
- **>90%** on concurrent access (some failures acceptable under extreme load)
- **<100ms** average file search time (O(1) requirement)
- **<10% memory growth** after 1000 operations

### Common Failure Patterns

1. **File Not Found After Creation**
   - Symptom: CREATE succeeds but READ fails
   - Cause: Hashmap not updated or pointer invalidation
   - Fix: Use separate memory allocation for hashmap entries

2. **Access Control Not Working**
   - Symptom: Users can access files without permission
   - Cause: ACL not checked or username not passed
   - Fix: Verify username in all operations

3. **Concurrent Write Conflicts**
   - Symptom: Data corruption during concurrent writes
   - Cause: Missing sentence-level locking
   - Fix: Implement locking mechanism in storage server

4. **Slow Search Performance**
   - Symptom: Search time increases with file count
   - Cause: O(N) linear search
   - Fix: Use hashmap/trie for O(1) lookup

5. **Memory Leaks**
   - Symptom: Memory grows with operations
   - Cause: Missing free() calls
   - Fix: Audit malloc/free pairs

## Debugging Tips

### Enable Verbose Output

**Bash:**
```bash
# Add set -x at top of test functions
set -x
```

**Python:**
```python
# Add debug logging
import logging
logging.basicConfig(level=logging.DEBUG)
```

### Check Server Logs

```bash
# Name Server logs
tail -f nameserver.log

# Storage Server logs
tail -f storageserver.log
```

### Test Individual Commands

```bash
# Test single command
echo "READ test.txt" | ./client <<EOF
alice
EOF
```

### Network Debugging

```bash
# Monitor network traffic
sudo tcpdump -i lo port 8080

# Check connections
netstat -an | grep 8080
```

## Customization

### Adjust Timeouts

Edit timeout values for slow networks:

```bash
# Bash
timeout 10 send_command 'alice' 'READ test.txt'  # Increase from 5 to 10

# Python
self.sock.settimeout(10.0)  # Increase from 5.0 to 10.0
```

### Change Test Data

```bash
# Modify setup_test_env() to create custom test files
echo "Custom test content" > test_data/ss_test1/custom.txt
```

### Add New Tests

**Bash:**
```bash
test_my_feature() {
    print_header "MY NEW FEATURE TESTS"
    run_test "Test description" "command" "expected_output"
}

# Add to main()
test_my_feature
```

**Python:**
```python
def test_my_feature(self):
    """My feature test"""
    client = DFSClient(username='alice')
    response = client.send_command('MY_COMMAND')
    client.close()
    return 'expected' in response.lower(), response

# Add to run_all_tests()
self.run_test(TestCategory.CUSTOM, "My feature", self.test_my_feature)
```

## Troubleshooting

### Tests Hang or Timeout

- **Issue:** Tests wait indefinitely
- **Solution:** 
  - Check if servers are running: `ps aux | grep -E "nameserver|storageserver"`
  - Verify correct ports are used
  - Increase timeout values

### Connection Refused

- **Issue:** Cannot connect to server
- **Solution:**
  - Verify nameserver is listening: `netstat -an | grep 8080`
  - Check firewall settings
  - Try `127.0.0.1` instead of `localhost`

### Permission Errors

- **Issue:** Cannot create files in test_data/
- **Solution:**
  - Check directory permissions: `ls -la test_data/`
  - Make script executable: `chmod +x comprehensive_stress_test.sh`

### Incomplete Test Results

- **Issue:** Some tests skipped
- **Solution:**
  - Check for syntax errors in test scripts
  - Verify all test functions are called in main()
  - Look for early exit conditions

## Contributing

To add new tests:

1. Identify the feature from STRUCTURE.md
2. Write test function with clear name
3. Use existing test patterns
4. Add to appropriate test suite
5. Update this README with test count

## License

Part of the OSN Course Project - Distributed File System

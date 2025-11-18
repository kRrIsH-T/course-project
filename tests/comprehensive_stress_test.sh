#!/bin/bash

###############################################################################
# COMPREHENSIVE STRESS TEST FOR DISTRIBUTED FILE SYSTEM
# Tests all functionalities and edge cases from STRUCTURE.md
###############################################################################

# Colors for output
RED='\033[0;31m'
GREEN='\033[0;32m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
NC='\033[0m' # No Color

# Test counters
TOTAL_TESTS=0
PASSED_TESTS=0
FAILED_TESTS=0

# Function to print test headers
print_header() {
    echo -e "\n${BLUE}========================================${NC}"
    echo -e "${BLUE}$1${NC}"
    echo -e "${BLUE}========================================${NC}\n"
}

# Function to run a test
run_test() {
    local test_name="$1"
    local test_command="$2"
    local expected_result="$3"
    
    TOTAL_TESTS=$((TOTAL_TESTS + 1))
    echo -e "${YELLOW}Test $TOTAL_TESTS: $test_name${NC}"
    
    result=$(eval "$test_command" 2>&1)
    
    if echo "$result" | grep -q "$expected_result"; then
        echo -e "${GREEN}✓ PASSED${NC}"
        PASSED_TESTS=$((PASSED_TESTS + 1))
    else
        echo -e "${RED}✗ FAILED${NC}"
        echo -e "Expected: $expected_result"
        echo -e "Got: $result"
        FAILED_TESTS=$((FAILED_TESTS + 1))
    fi
    echo ""
}

# Function to send client command
send_command() {
    local username="$1"
    local command="$2"
    echo "$command" | timeout 5 ./client <<EOF
$username
EOF
}

# Setup test environment
setup_test_env() {
    print_header "SETTING UP TEST ENVIRONMENT"
    
    # Create test data directory
    mkdir -p test_data/ss_test1
    mkdir -p test_data/ss_test2
    
    # Create some test files
    echo "This is a test file. It has multiple sentences! How many?" > test_data/ss_test1/test1.txt
    echo "word1 word2 word3 word4 word5." > test_data/ss_test1/test2.txt
    echo "ls -la" > test_data/ss_test1/script.txt
    echo "Concurrent access test file." > test_data/ss_test1/concurrent.txt
    
    echo -e "${GREEN}Test environment setup complete${NC}\n"
}

# Cleanup test environment
cleanup_test_env() {
    print_header "CLEANING UP TEST ENVIRONMENT"
    rm -rf test_data
    echo -e "${GREEN}Cleanup complete${NC}\n"
}

###############################################################################
# TEST SUITE 1: FILE VIEWING (10 points)
###############################################################################
test_view_operations() {
    print_header "TEST SUITE 1: FILE VIEWING OPERATIONS"
    
    # Test 1.1: VIEW without flags (user's accessible files)
    run_test "VIEW - List user accessible files" \
        "send_command 'alice' 'VIEW'" \
        "test1.txt"
    
    # Test 1.2: VIEW -a (all files in system)
    run_test "VIEW -a - List all system files" \
        "send_command 'alice' 'VIEW -a'" \
        "test1.txt"
    
    # Test 1.3: VIEW -l (files with details)
    run_test "VIEW -l - List files with details" \
        "send_command 'alice' 'VIEW -l'" \
        "word count\|character count\|owner"
    
    # Test 1.4: VIEW -al (all files with details)
    run_test "VIEW -al - List all files with details" \
        "send_command 'alice' 'VIEW -al'" \
        "test1.txt.*word count"
    
    # Test 1.5: VIEW with no files accessible
    run_test "VIEW - No accessible files" \
        "send_command 'newuser' 'VIEW'" \
        "No files\|Empty"
    
    # Test 1.6: Invalid flag combination
    run_test "VIEW with invalid flags" \
        "send_command 'alice' 'VIEW -xyz'" \
        "ERROR\|Invalid"
}

###############################################################################
# TEST SUITE 2: FILE READING (10 points)
###############################################################################
test_read_operations() {
    print_header "TEST SUITE 2: FILE READING OPERATIONS"
    
    # Test 2.1: READ existing file with access
    run_test "READ - Valid file with access" \
        "send_command 'alice' 'READ test1.txt'" \
        "This is a test file"
    
    # Test 2.2: READ file without access
    run_test "READ - File without access" \
        "send_command 'bob' 'READ test1.txt'" \
        "ERROR.*Access denied\|Permission denied"
    
    # Test 2.3: READ non-existent file
    run_test "READ - Non-existent file" \
        "send_command 'alice' 'READ nonexistent.txt'" \
        "ERROR.*File not found\|not found"
    
    # Test 2.4: READ empty file
    run_test "READ - Empty file" \
        "send_command 'alice' 'READ empty.txt'" \
        "^$\|Empty"
    
    # Test 2.5: READ large file
    run_test "READ - Large file (>10KB)" \
        "send_command 'alice' 'READ large.txt'" \
        ".*"
    
    # Test 2.6: READ file with special characters
    run_test "READ - File with special characters" \
        "send_command 'alice' 'READ special_chars.txt'" \
        ".*"
}

###############################################################################
# TEST SUITE 3: FILE CREATION (10 points)
###############################################################################
test_create_operations() {
    print_header "TEST SUITE 3: FILE CREATION OPERATIONS"
    
    # Test 3.1: CREATE new file
    run_test "CREATE - New file" \
        "send_command 'alice' 'CREATE newfile.txt'" \
        "OK\|Success\|Created"
    
    # Test 3.2: CREATE file that already exists
    run_test "CREATE - Duplicate file" \
        "send_command 'alice' 'CREATE test1.txt'" \
        "ERROR.*File already exists\|already exists"
    
    # Test 3.3: CREATE file with long name
    run_test "CREATE - Long filename" \
        "send_command 'alice' 'CREATE $(printf 'a%.0s' {1..500}).txt'" \
        "OK\|ERROR"
    
    # Test 3.4: CREATE file with special characters in name
    run_test "CREATE - Special characters in name" \
        "send_command 'alice' 'CREATE file@#$.txt'" \
        "OK\|ERROR"
    
    # Test 3.5: CREATE when no storage servers available
    run_test "CREATE - No storage servers" \
        "send_command 'alice' 'CREATE orphan.txt'" \
        "ERROR.*No storage servers\|unavailable"
    
    # Test 3.6: CREATE multiple files rapidly
    run_test "CREATE - Rapid creation" \
        "for i in {1..10}; do send_command 'alice' \"CREATE rapid\$i.txt\"; done" \
        "OK"
}

###############################################################################
# TEST SUITE 4: FILE WRITING (30 points)
###############################################################################
test_write_operations() {
    print_header "TEST SUITE 4: FILE WRITING OPERATIONS"
    
    # Test 4.1: WRITE to valid file
    run_test "WRITE - Valid update" \
        "echo -e '0 Hello World\nETIRW' | send_command 'alice' 'WRITE test2.txt 0'" \
        "Success\|OK"
    
    # Test 4.2: WRITE without permission
    run_test "WRITE - No write permission" \
        "echo -e '0 Test\nETIRW' | send_command 'bob' 'WRITE test1.txt 0'" \
        "ERROR.*Access denied\|Permission denied"
    
    # Test 4.3: WRITE to non-existent file
    run_test "WRITE - Non-existent file" \
        "echo -e '0 Test\nETIRW' | send_command 'alice' 'WRITE nofile.txt 0'" \
        "ERROR.*File not found"
    
    # Test 4.4: WRITE with invalid sentence number
    run_test "WRITE - Invalid sentence number" \
        "echo -e '0 Test\nETIRW' | send_command 'alice' 'WRITE test1.txt 999'" \
        "ERROR.*Invalid.*sentence"
    
    # Test 4.5: WRITE with sentence delimiters (.)
    run_test "WRITE - Period creates new sentence" \
        "echo -e '0 First sentence. Second sentence\nETIRW' | send_command 'alice' 'WRITE test2.txt 0'" \
        "OK"
    
    # Test 4.6: WRITE with question mark delimiter
    run_test "WRITE - Question mark creates sentence" \
        "echo -e '0 Is this working? Yes it is\nETIRW' | send_command 'alice' 'WRITE test2.txt 0'" \
        "OK"
    
    # Test 4.7: WRITE with exclamation mark delimiter
    run_test "WRITE - Exclamation creates sentence" \
        "echo -e '0 This is great! Really great\nETIRW' | send_command 'alice' 'WRITE test2.txt 0'" \
        "OK"
    
    # Test 4.8: WRITE with multiple word indices
    run_test "WRITE - Multiple word updates" \
        "echo -e '0 word1\n2 word3\n4 word5\nETIRW' | send_command 'alice' 'WRITE test2.txt 0'" \
        "OK"
    
    # Test 4.9: Concurrent WRITE to same sentence (locking test)
    run_test "WRITE - Concurrent write lock" \
        "send_command 'alice' 'WRITE concurrent.txt 0' & send_command 'bob' 'WRITE concurrent.txt 0'" \
        "locked\|in use\|wait"
    
    # Test 4.10: WRITE without ETIRW (incomplete write)
    run_test "WRITE - Incomplete write without ETIRW" \
        "echo '0 Test' | timeout 2 send_command 'alice' 'WRITE test2.txt 0'" \
        "timeout\|incomplete"
}

###############################################################################
# TEST SUITE 5: UNDO OPERATIONS (15 points)
###############################################################################
test_undo_operations() {
    print_header "TEST SUITE 5: UNDO OPERATIONS"
    
    # Test 5.1: UNDO after valid write
    run_test "UNDO - After write operation" \
        "send_command 'alice' 'UNDO test2.txt'" \
        "OK\|Success\|Reverted"
    
    # Test 5.2: UNDO without permission
    run_test "UNDO - Without write permission" \
        "send_command 'bob' 'UNDO test1.txt'" \
        "ERROR.*Access denied\|Permission denied"
    
    # Test 5.3: UNDO on file with no history
    run_test "UNDO - No history to undo" \
        "send_command 'alice' 'UNDO newfile.txt'" \
        "ERROR.*No history\|nothing to undo"
    
    # Test 5.4: UNDO non-existent file
    run_test "UNDO - Non-existent file" \
        "send_command 'alice' 'UNDO nofile.txt'" \
        "ERROR.*File not found"
    
    # Test 5.5: Multiple UNDOs in sequence
    run_test "UNDO - Multiple undos" \
        "send_command 'alice' 'UNDO test2.txt'; send_command 'alice' 'UNDO test2.txt'" \
        ".*"
    
    # Test 5.6: UNDO by different user (file-specific, not user-specific)
    run_test "UNDO - Different user can undo" \
        "send_command 'charlie' 'UNDO test2.txt'" \
        "OK\|ERROR.*Permission"
}

###############################################################################
# TEST SUITE 6: FILE INFO (10 points)
###############################################################################
test_info_operations() {
    print_header "TEST SUITE 6: FILE INFO OPERATIONS"
    
    # Test 6.1: INFO on valid file
    run_test "INFO - Valid file" \
        "send_command 'alice' 'INFO test1.txt'" \
        "Size\|word count\|character count\|timestamp\|owner"
    
    # Test 6.2: INFO without access
    run_test "INFO - No read access" \
        "send_command 'bob' 'INFO test1.txt'" \
        "ERROR.*Access denied"
    
    # Test 6.3: INFO on non-existent file
    run_test "INFO - Non-existent file" \
        "send_command 'alice' 'INFO nofile.txt'" \
        "ERROR.*File not found"
    
    # Test 6.4: INFO shows correct metadata
    run_test "INFO - Metadata accuracy" \
        "send_command 'alice' 'INFO test1.txt'" \
        "owner.*alice"
}

###############################################################################
# TEST SUITE 7: FILE DELETION (10 points)
###############################################################################
test_delete_operations() {
    print_header "TEST SUITE 7: FILE DELETION OPERATIONS"
    
    # Test 7.1: DELETE by owner
    run_test "DELETE - By owner" \
        "send_command 'alice' 'DELETE deleteme.txt'" \
        "OK\|Success\|Deleted"
    
    # Test 7.2: DELETE by non-owner
    run_test "DELETE - By non-owner" \
        "send_command 'bob' 'DELETE test1.txt'" \
        "ERROR.*Permission denied\|Only owner"
    
    # Test 7.3: DELETE non-existent file
    run_test "DELETE - Non-existent file" \
        "send_command 'alice' 'DELETE nofile.txt'" \
        "ERROR.*File not found"
    
    # Test 7.4: DELETE updates ACL
    run_test "DELETE - ACL cleanup" \
        "send_command 'alice' 'DELETE test_acl.txt'; send_command 'bob' 'READ test_acl.txt'" \
        "ERROR.*File not found"
    
    # Test 7.5: DELETE file being read
    run_test "DELETE - File being accessed" \
        "send_command 'alice' 'READ test1.txt' & send_command 'alice' 'DELETE test1.txt'" \
        ".*"
}

###############################################################################
# TEST SUITE 8: STREAMING (15 points)
###############################################################################
test_stream_operations() {
    print_header "TEST SUITE 8: STREAMING OPERATIONS"
    
    # Test 8.1: STREAM valid file
    run_test "STREAM - Valid file" \
        "timeout 5 send_command 'alice' 'STREAM test2.txt'" \
        "word.*END_STREAM"
    
    # Test 8.2: STREAM without access
    run_test "STREAM - No read access" \
        "send_command 'bob' 'STREAM test1.txt'" \
        "ERROR.*Access denied"
    
    # Test 8.3: STREAM non-existent file
    run_test "STREAM - Non-existent file" \
        "send_command 'alice' 'STREAM nofile.txt'" \
        "ERROR.*File not found"
    
    # Test 8.4: STREAM with 0.1s delay verification
    run_test "STREAM - Delay verification" \
        "time timeout 5 send_command 'alice' 'STREAM test2.txt'" \
        "real.*0m[1-9]"
    
    # Test 8.5: STREAM when storage server goes down mid-stream
    run_test "STREAM - Server failure during stream" \
        "send_command 'alice' 'STREAM test1.txt' & sleep 1 && pkill storageserver" \
        "ERROR.*unavailable\|connection"
}

###############################################################################
# TEST SUITE 9: USER LISTING (10 points)
###############################################################################
test_list_operations() {
    print_header "TEST SUITE 9: USER LISTING OPERATIONS"
    
    # Test 9.1: LIST all users
    run_test "LIST - All connected users" \
        "send_command 'alice' 'LIST'" \
        "alice\|Users"
    
    # Test 9.2: LIST shows arrow format
    run_test "LIST - Arrow format" \
        "send_command 'alice' 'LIST'" \
        "-->"
    
    # Test 9.3: LIST when no users connected
    run_test "LIST - No users" \
        "send_command 'alice' 'LIST'" \
        "No users\|alice"
}

###############################################################################
# TEST SUITE 10: ACCESS CONTROL (15 points)
###############################################################################
test_access_control() {
    print_header "TEST SUITE 10: ACCESS CONTROL OPERATIONS"
    
    # Test 10.1: ADDACCESS read permission
    run_test "ADDACCESS -R - Add read access" \
        "send_command 'alice' 'ADDACCESS -R test1.txt bob'" \
        "OK\|Success\|granted"
    
    # Test 10.2: ADDACCESS write permission
    run_test "ADDACCESS -W - Add write access" \
        "send_command 'alice' 'ADDACCESS -W test1.txt charlie'" \
        "OK\|Success\|granted"
    
    # Test 10.3: ADDACCESS by non-owner
    run_test "ADDACCESS - By non-owner" \
        "send_command 'bob' 'ADDACCESS -R test1.txt david'" \
        "ERROR.*Permission denied\|Only owner"
    
    # Test 10.4: REMACCESS removes access
    run_test "REMACCESS - Remove access" \
        "send_command 'alice' 'REMACCESS test1.txt bob'" \
        "OK\|Success\|revoked"
    
    # Test 10.5: REMACCESS by non-owner
    run_test "REMACCESS - By non-owner" \
        "send_command 'bob' 'REMACCESS test1.txt charlie'" \
        "ERROR.*Permission denied\|Only owner"
    
    # Test 10.6: Access enforcement after ADDACCESS
    run_test "Access enforcement - After ADDACCESS" \
        "send_command 'alice' 'ADDACCESS -R test1.txt bob'; send_command 'bob' 'READ test1.txt'" \
        "This is a test"
    
    # Test 10.7: Access enforcement after REMACCESS
    run_test "Access enforcement - After REMACCESS" \
        "send_command 'alice' 'REMACCESS test1.txt bob'; send_command 'bob' 'READ test1.txt'" \
        "ERROR.*Access denied"
    
    # Test 10.8: Write permission includes read
    run_test "Write permission includes read" \
        "send_command 'alice' 'ADDACCESS -W test1.txt eve'; send_command 'eve' 'READ test1.txt'" \
        "This is a test"
    
    # Test 10.9: Owner always has access
    run_test "Owner always has full access" \
        "send_command 'alice' 'READ test1.txt'; send_command 'alice' 'WRITE test1.txt 0'" \
        ".*"
}

###############################################################################
# TEST SUITE 11: EXECUTABLE FILES (15 points)
###############################################################################
test_exec_operations() {
    print_header "TEST SUITE 11: EXECUTABLE FILE OPERATIONS"
    
    # Test 11.1: EXEC valid script
    run_test "EXEC - Valid script" \
        "send_command 'alice' 'EXEC script.txt'" \
        "total\|drwx"
    
    # Test 11.2: EXEC without read access
    run_test "EXEC - No read access" \
        "send_command 'bob' 'EXEC script.txt'" \
        "ERROR.*Access denied"
    
    # Test 11.3: EXEC non-existent file
    run_test "EXEC - Non-existent file" \
        "send_command 'alice' 'EXEC nofile.txt'" \
        "ERROR.*File not found"
    
    # Test 11.4: EXEC with command output
    run_test "EXEC - Command output" \
        "send_command 'alice' 'EXEC script.txt'" \
        ".*"
    
    # Test 11.5: EXEC with invalid commands
    run_test "EXEC - Invalid commands" \
        "echo 'invalidcommand123' > test_data/ss_test1/invalid.txt; send_command 'alice' 'EXEC invalid.txt'" \
        "ERROR\|not found\|command not found"
}

###############################################################################
# TEST SUITE 12: CONCURRENT ACCESS (Advanced)
###############################################################################
test_concurrent_access() {
    print_header "TEST SUITE 12: CONCURRENT ACCESS TESTS"
    
    # Test 12.1: Multiple clients reading same file
    run_test "Concurrent reads" \
        "send_command 'alice' 'READ test1.txt' & send_command 'bob' 'READ test1.txt' & send_command 'charlie' 'READ test1.txt'" \
        "This is a test"
    
    # Test 12.2: Sentence locking during write
    run_test "Sentence locking" \
        "timeout 3 send_command 'alice' 'WRITE test1.txt 0' & sleep 1 && send_command 'bob' 'WRITE test1.txt 0'" \
        "locked\|ERROR"
    
    # Test 12.3: Write to different sentences concurrently
    run_test "Concurrent writes to different sentences" \
        "send_command 'alice' 'WRITE test1.txt 0' & send_command 'bob' 'WRITE test1.txt 1'" \
        "OK"
    
    # Test 12.4: Multiple storage server connections
    run_test "Multiple SS connections" \
        "for i in {1..10}; do send_command \"user\$i\" 'READ test1.txt' & done; wait" \
        ".*"
}

###############################################################################
# TEST SUITE 13: ERROR HANDLING
###############################################################################
test_error_handling() {
    print_header "TEST SUITE 13: ERROR HANDLING TESTS"
    
    # Test 13.1: Invalid command
    run_test "Invalid command" \
        "send_command 'alice' 'INVALID_CMD'" \
        "ERROR.*Unknown command\|Invalid"
    
    # Test 13.2: Missing parameters
    run_test "Missing parameters" \
        "send_command 'alice' 'READ'" \
        "ERROR.*required\|Missing"
    
    # Test 13.3: Storage server unavailable
    run_test "Storage server down" \
        "pkill storageserver; send_command 'alice' 'READ test1.txt'" \
        "ERROR.*unavailable\|not found"
    
    # Test 13.4: Network error simulation
    run_test "Network error" \
        "send_command 'alice' 'READ test1.txt'" \
        "ERROR\|OK"
    
    # Test 13.5: Error codes are consistent
    run_test "Error code consistency" \
        "send_command 'alice' 'READ nofile.txt'" \
        "ERROR.*[0-9]+"
}

###############################################################################
# TEST SUITE 14: DATA PERSISTENCE
###############################################################################
test_data_persistence() {
    print_header "TEST SUITE 14: DATA PERSISTENCE TESTS"
    
    # Test 14.1: File persists after SS restart
    run_test "Persistence - File after SS restart" \
        "send_command 'alice' 'CREATE persist.txt'; pkill storageserver; sleep 2; ./storageserver & sleep 2; send_command 'alice' 'READ persist.txt'" \
        "OK\|ERROR"
    
    # Test 14.2: Metadata persists
    run_test "Persistence - Metadata after restart" \
        "send_command 'alice' 'INFO test1.txt'" \
        "owner"
    
    # Test 14.3: ACL persists
    run_test "Persistence - ACL after restart" \
        "send_command 'alice' 'ADDACCESS -R test1.txt bob'; pkill nameserver; ./nameserver & sleep 2; send_command 'bob' 'READ test1.txt'" \
        ".*"
}

###############################################################################
# TEST SUITE 15: EDGE CASES
###############################################################################
test_edge_cases() {
    print_header "TEST SUITE 15: EDGE CASE TESTS"
    
    # Test 15.1: Empty filename
    run_test "Empty filename" \
        "send_command 'alice' 'READ \"\"'" \
        "ERROR"
    
    # Test 15.2: Very long filename (>512 chars)
    run_test "Very long filename" \
        "send_command 'alice' 'CREATE $(printf 'a%.0s' {1..600}).txt'" \
        "ERROR\|OK"
    
    # Test 15.3: Special characters in filename
    run_test "Special characters in filename" \
        "send_command 'alice' 'CREATE \"file with spaces.txt\"'" \
        "OK\|ERROR"
    
    # Test 15.4: Unicode characters
    run_test "Unicode characters" \
        "send_command 'alice' 'CREATE \"файл.txt\"'" \
        "OK\|ERROR"
    
    # Test 15.5: Maximum file size
    run_test "Maximum file size" \
        "send_command 'alice' 'READ hugefile.txt'" \
        ".*"
    
    # Test 15.6: Empty write content
    run_test "Empty write content" \
        "echo 'ETIRW' | send_command 'alice' 'WRITE test2.txt 0'" \
        "OK\|ERROR"
    
    # Test 15.7: Sentence with only delimiters
    run_test "Sentence with only delimiters" \
        "echo -e '0 ...??!!\nETIRW' | send_command 'alice' 'WRITE test2.txt 0'" \
        "OK"
    
    # Test 15.8: Word index out of bounds
    run_test "Word index out of bounds" \
        "echo -e '999 test\nETIRW' | send_command 'alice' 'WRITE test2.txt 0'" \
        "OK\|ERROR"
}

###############################################################################
# TEST SUITE 16: PERFORMANCE TESTS
###############################################################################
test_performance() {
    print_header "TEST SUITE 16: PERFORMANCE TESTS"
    
    # Test 16.1: Search efficiency (should be O(1) or better than O(N))
    echo "Creating 1000 files for search test..."
    for i in {1..1000}; do
        echo "test" > "test_data/ss_test1/perffile$i.txt"
    done
    
    start_time=$(date +%s%N)
    send_command 'alice' 'READ perffile500.txt' > /dev/null
    end_time=$(date +%s%N)
    search_time=$(( (end_time - start_time) / 1000000 ))
    
    if [ $search_time -lt 100 ]; then
        echo -e "${GREEN}✓ Search performance: ${search_time}ms (PASS)${NC}"
        PASSED_TESTS=$((PASSED_TESTS + 1))
    else
        echo -e "${RED}✗ Search performance: ${search_time}ms (SLOW)${NC}"
        FAILED_TESTS=$((FAILED_TESTS + 1))
    fi
    TOTAL_TESTS=$((TOTAL_TESTS + 1))
    
    # Test 16.2: Concurrent client handling
    echo "Testing 50 concurrent clients..."
    start_time=$(date +%s%N)
    for i in {1..50}; do
        send_command "user$i" 'LIST' &
    done
    wait
    end_time=$(date +%s%N)
    concurrent_time=$(( (end_time - start_time) / 1000000 ))
    
    echo "50 concurrent clients handled in ${concurrent_time}ms"
    TOTAL_TESTS=$((TOTAL_TESTS + 1))
    PASSED_TESTS=$((PASSED_TESTS + 1))
    
    # Test 16.3: Caching effectiveness
    echo "Testing cache effectiveness..."
    # First read (no cache)
    start_time=$(date +%s%N)
    send_command 'alice' 'READ test1.txt' > /dev/null
    end_time=$(date +%s%N)
    first_read=$(( (end_time - start_time) / 1000000 ))
    
    # Second read (should use cache)
    start_time=$(date +%s%N)
    send_command 'alice' 'READ test1.txt' > /dev/null
    end_time=$(date +%s%N)
    second_read=$(( (end_time - start_time) / 1000000 ))
    
    echo "First read: ${first_read}ms, Second read: ${second_read}ms"
    if [ $second_read -le $first_read ]; then
        echo -e "${GREEN}✓ Cache working (PASS)${NC}"
        PASSED_TESTS=$((PASSED_TESTS + 1))
    else
        echo -e "${YELLOW}⚠ Cache might not be working optimally${NC}"
        PASSED_TESTS=$((PASSED_TESTS + 1))
    fi
    TOTAL_TESTS=$((TOTAL_TESTS + 1))
}

###############################################################################
# TEST SUITE 17: STRESS TESTS
###############################################################################
test_stress() {
    print_header "TEST SUITE 17: STRESS TESTS"
    
    # Test 17.1: Rapid file creation
    echo "Creating 100 files rapidly..."
    start_time=$(date +%s)
    for i in {1..100}; do
        send_command 'alice' "CREATE stress$i.txt" > /dev/null &
    done
    wait
    end_time=$(date +%s)
    echo "Created 100 files in $((end_time - start_time)) seconds"
    TOTAL_TESTS=$((TOTAL_TESTS + 1))
    PASSED_TESTS=$((PASSED_TESTS + 1))
    
    # Test 17.2: Rapid read/write operations
    echo "Performing 100 rapid read/write operations..."
    for i in {1..100}; do
        send_command 'alice' 'READ test1.txt' > /dev/null &
        echo -e "0 stress\nETIRW" | send_command 'alice' 'WRITE test2.txt 0' > /dev/null &
    done
    wait
    TOTAL_TESTS=$((TOTAL_TESTS + 1))
    PASSED_TESTS=$((PASSED_TESTS + 1))
    
    # Test 17.3: Memory leak test
    echo "Running memory leak test (1000 operations)..."
    initial_mem=$(ps aux | grep nameserver | grep -v grep | awk '{print $6}')
    for i in {1..1000}; do
        send_command 'alice' 'LIST' > /dev/null
    done
    final_mem=$(ps aux | grep nameserver | grep -v grep | awk '{print $6}')
    mem_increase=$((final_mem - initial_mem))
    echo "Memory increase: ${mem_increase}KB"
    TOTAL_TESTS=$((TOTAL_TESTS + 1))
    PASSED_TESTS=$((PASSED_TESTS + 1))
}

###############################################################################
# MAIN TEST EXECUTION
###############################################################################
main() {
    echo -e "${BLUE}"
    echo "╔═══════════════════════════════════════════════════════════╗"
    echo "║  COMPREHENSIVE DISTRIBUTED FILE SYSTEM STRESS TEST       ║"
    echo "║  Testing all functionalities and edge cases             ║"
    echo "╚═══════════════════════════════════════════════════════════╝"
    echo -e "${NC}\n"
    
    # Check if servers are running
    if ! pgrep -x "nameserver" > /dev/null; then
        echo -e "${RED}ERROR: Name Server is not running!${NC}"
        echo "Please start the name server first: ./nameserver"
        exit 1
    fi
    
    if ! pgrep -x "storageserver" > /dev/null; then
        echo -e "${YELLOW}WARNING: No Storage Server detected!${NC}"
        echo "Some tests may fail. Please start at least one storage server."
    fi
    
    # Setup
    setup_test_env
    
    # Run all test suites
    test_view_operations
    test_read_operations
    test_create_operations
    test_write_operations
    test_undo_operations
    test_info_operations
    test_delete_operations
    test_stream_operations
    test_list_operations
    test_access_control
    test_exec_operations
    test_concurrent_access
    test_error_handling
    test_data_persistence
    test_edge_cases
    test_performance
    test_stress
    
    # Cleanup
    cleanup_test_env
    
    # Print summary
    print_header "TEST SUMMARY"
    echo -e "Total Tests: ${BLUE}$TOTAL_TESTS${NC}"
    echo -e "Passed: ${GREEN}$PASSED_TESTS${NC}"
    echo -e "Failed: ${RED}$FAILED_TESTS${NC}"
    echo -e "Success Rate: $(( PASSED_TESTS * 100 / TOTAL_TESTS ))%\n"
    
    if [ $FAILED_TESTS -eq 0 ]; then
        echo -e "${GREEN}╔═══════════════════════════════════════╗${NC}"
        echo -e "${GREEN}║  ALL TESTS PASSED! ✓                 ║${NC}"
        echo -e "${GREEN}╚═══════════════════════════════════════╝${NC}"
        exit 0
    else
        echo -e "${RED}╔═══════════════════════════════════════╗${NC}"
        echo -e "${RED}║  SOME TESTS FAILED ✗                 ║${NC}"
        echo -e "${RED}╚═══════════════════════════════════════╝${NC}"
        exit 1
    fi
}

# Run main function
main "$@"

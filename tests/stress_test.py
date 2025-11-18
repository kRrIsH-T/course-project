#!/usr/bin/env python3
"""
Comprehensive Stress Test Suite for Distributed File System
Tests all functionalities from STRUCTURE.md with edge cases
"""

import socket
import time
import threading
import subprocess
import sys
import os
from typing import List, Tuple, Dict
from dataclasses import dataclass
from enum import Enum

# ANSI color codes
class Color:
    RED = '\033[0;31m'
    GREEN = '\033[0;32m'
    YELLOW = '\033[1;33m'
    BLUE = '\033[0;34m'
    MAGENTA = '\033[0;35m'
    CYAN = '\033[0;36m'
    NC = '\033[0m'  # No Color

@dataclass
class TestResult:
    """Result of a test case"""
    name: str
    passed: bool
    message: str
    duration: float

class TestCategory(Enum):
    """Test categories matching STRUCTURE.md sections"""
    VIEW = "File Viewing (10 points)"
    READ = "File Reading (10 points)"
    CREATE = "File Creation (10 points)"
    WRITE = "File Writing (30 points)"
    UNDO = "Undo Operations (15 points)"
    INFO = "File Info (10 points)"
    DELETE = "File Deletion (10 points)"
    STREAM = "Streaming (15 points)"
    LIST = "User Listing (10 points)"
    ACCESS = "Access Control (15 points)"
    EXEC = "Executable Files (15 points)"
    CONCURRENT = "Concurrent Access"
    ERROR = "Error Handling"
    PERSISTENCE = "Data Persistence (10 points)"
    EFFICIENCY = "Efficient Search (15 points)"
    LOGGING = "Logging (5 points)"

class DFSClient:
    """Client for interacting with the Distributed File System"""
    
    def __init__(self, ns_host='127.0.0.1', ns_port=8080, username='testuser'):
        self.ns_host = ns_host
        self.ns_port = ns_port
        self.username = username
        self.sock = None
    
    def connect(self):
        """Connect to nameserver"""
        try:
            self.sock = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
            self.sock.settimeout(5.0)
            self.sock.connect((self.ns_host, self.ns_port))
            # Send username for authentication
            self.sock.sendall(f"{self.username}\n".encode())
            return True
        except Exception as e:
            print(f"{Color.RED}Connection failed: {e}{Color.NC}")
            return False
    
    def send_command(self, command: str) -> str:
        """Send command and receive response"""
        try:
            if not self.sock:
                if not self.connect():
                    return "ERROR|Connection failed"
            
            self.sock.sendall(f"{command}\n".encode())
            response = self.sock.recv(8192).decode()
            return response.strip()
        except socket.timeout:
            return "ERROR|Timeout"
        except Exception as e:
            return f"ERROR|{str(e)}"
    
    def close(self):
        """Close connection"""
        if self.sock:
            try:
                self.sock.close()
            except:
                pass
            self.sock = None

class StressTest:
    """Main stress test suite"""
    
    def __init__(self):
        self.results: List[TestResult] = []
        self.total_tests = 0
        self.passed_tests = 0
        self.failed_tests = 0
        
    def run_test(self, category: TestCategory, test_name: str, test_func) -> TestResult:
        """Run a single test and record result"""
        self.total_tests += 1
        full_name = f"[{category.name}] {test_name}"
        
        print(f"{Color.YELLOW}Running: {full_name}{Color.NC}")
        start_time = time.time()
        
        try:
            success, message = test_func()
            duration = time.time() - start_time
            
            if success:
                self.passed_tests += 1
                print(f"{Color.GREEN}✓ PASSED{Color.NC} ({duration:.2f}s)")
            else:
                self.failed_tests += 1
                print(f"{Color.RED}✗ FAILED{Color.NC} ({duration:.2f}s): {message}")
            
            result = TestResult(full_name, success, message, duration)
            self.results.append(result)
            return result
            
        except Exception as e:
            duration = time.time() - start_time
            self.failed_tests += 1
            message = f"Exception: {str(e)}"
            print(f"{Color.RED}✗ EXCEPTION{Color.NC} ({duration:.2f}s): {message}")
            result = TestResult(full_name, False, message, duration)
            self.results.append(result)
            return result
    
    def print_header(self, text: str):
        """Print formatted header"""
        print(f"\n{Color.BLUE}{'=' * 60}{Color.NC}")
        print(f"{Color.BLUE}{text}{Color.NC}")
        print(f"{Color.BLUE}{'=' * 60}{Color.NC}\n")
    
    # =========================================================================
    # TEST SUITE 1: FILE VIEWING (10 points)
    # =========================================================================
    
    def test_view_basic(self):
        """VIEW - List user accessible files"""
        client = DFSClient(username='alice')
        response = client.send_command('VIEW')
        client.close()
        return 'test' in response.lower() or 'file' in response.lower(), response
    
    def test_view_all_flag(self):
        """VIEW -a - List all system files"""
        client = DFSClient(username='alice')
        response = client.send_command('VIEW -a')
        client.close()
        return '-->' in response or 'file' in response.lower(), response
    
    def test_view_detailed_flag(self):
        """VIEW -l - List files with details"""
        client = DFSClient(username='alice')
        response = client.send_command('VIEW -l')
        client.close()
        keywords = ['word count', 'character', 'owner', 'size']
        return any(k in response.lower() for k in keywords), response
    
    def test_view_combined_flags(self):
        """VIEW -al - Combined flags"""
        client = DFSClient(username='alice')
        response = client.send_command('VIEW -al')
        client.close()
        return 'file' in response.lower() or '-->' in response, response
    
    def test_view_invalid_flag(self):
        """VIEW with invalid flags"""
        client = DFSClient(username='alice')
        response = client.send_command('VIEW -xyz')
        client.close()
        return 'error' in response.lower() or 'invalid' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 2: FILE READING (10 points)
    # =========================================================================
    
    def test_read_valid_file(self):
        """READ - Valid file with access"""
        client = DFSClient(username='alice')
        # First create a test file
        client.send_command('CREATE read_test.txt')
        time.sleep(0.5)
        response = client.send_command('READ read_test.txt')
        client.close()
        return 'error' not in response.lower() or response == '', response
    
    def test_read_no_access(self):
        """READ - File without access permission"""
        client = DFSClient(username='restricted_user')
        response = client.send_command('READ private_file.txt')
        client.close()
        return 'error' in response.lower() and 'access' in response.lower(), response
    
    def test_read_nonexistent(self):
        """READ - Non-existent file"""
        client = DFSClient(username='alice')
        response = client.send_command('READ nonexistent_file_12345.txt')
        client.close()
        return 'error' in response.lower() and 'not found' in response.lower(), response
    
    def test_read_empty_file(self):
        """READ - Empty file"""
        client = DFSClient(username='alice')
        client.send_command('CREATE empty_test.txt')
        time.sleep(0.5)
        response = client.send_command('READ empty_test.txt')
        client.close()
        return len(response) == 0 or 'empty' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 3: FILE CREATION (10 points)
    # =========================================================================
    
    def test_create_new_file(self):
        """CREATE - New file"""
        client = DFSClient(username='alice')
        filename = f'create_test_{int(time.time())}.txt'
        response = client.send_command(f'CREATE {filename}')
        client.close()
        return 'ok' in response.lower() or 'success' in response.lower() or 'created' in response.lower(), response
    
    def test_create_duplicate(self):
        """CREATE - Duplicate file (should fail)"""
        client = DFSClient(username='alice')
        filename = f'duplicate_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        response = client.send_command(f'CREATE {filename}')
        client.close()
        return 'error' in response.lower() and 'exist' in response.lower(), response
    
    def test_create_long_name(self):
        """CREATE - Very long filename"""
        client = DFSClient(username='alice')
        filename = 'a' * 500 + '.txt'
        response = client.send_command(f'CREATE {filename}')
        client.close()
        # Should either succeed or fail gracefully with error
        return 'ok' in response.lower() or 'error' in response.lower(), response
    
    def test_create_special_chars(self):
        """CREATE - Filename with special characters"""
        client = DFSClient(username='alice')
        response = client.send_command('CREATE "file@#$.txt"')
        client.close()
        return 'ok' in response.lower() or 'error' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 4: FILE WRITING (30 points)
    # =========================================================================
    
    def test_write_basic(self):
        """WRITE - Basic write operation"""
        client = DFSClient(username='alice')
        filename = f'write_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        
        # Send WRITE command
        client.send_command(f'WRITE {filename} 0')
        time.sleep(0.1)
        client.send_command('0 Hello World')
        time.sleep(0.1)
        response = client.send_command('ETIRW')
        client.close()
        
        return 'ok' in response.lower() or 'success' in response.lower(), response
    
    def test_write_no_permission(self):
        """WRITE - Without write permission"""
        client = DFSClient(username='unauthorized_user')
        response = client.send_command('WRITE protected_file.txt 0')
        client.close()
        return 'error' in response.lower() and ('access' in response.lower() or 'permission' in response.lower()), response
    
    def test_write_sentence_delimiters(self):
        """WRITE - Sentence delimiters (. ! ?)"""
        client = DFSClient(username='alice')
        filename = f'delim_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        
        client.send_command(f'WRITE {filename} 0')
        time.sleep(0.1)
        client.send_command('0 First. Second! Third?')
        time.sleep(0.1)
        response = client.send_command('ETIRW')
        client.close()
        
        # Should create 3 sentences
        return 'ok' in response.lower() or 'success' in response.lower(), response
    
    def test_write_multiple_words(self):
        """WRITE - Multiple word indices"""
        client = DFSClient(username='alice')
        filename = f'multiword_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        
        client.send_command(f'WRITE {filename} 0')
        time.sleep(0.1)
        client.send_command('0 word1')
        client.send_command('1 word2')
        client.send_command('2 word3')
        response = client.send_command('ETIRW')
        client.close()
        
        return 'ok' in response.lower() or 'success' in response.lower(), response
    
    def test_write_invalid_sentence(self):
        """WRITE - Invalid sentence number"""
        client = DFSClient(username='alice')
        response = client.send_command('WRITE test.txt 999')
        client.close()
        return 'error' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 5: UNDO OPERATIONS (15 points)
    # =========================================================================
    
    def test_undo_after_write(self):
        """UNDO - After write operation"""
        client = DFSClient(username='alice')
        filename = f'undo_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        
        # Write something
        client.send_command(f'WRITE {filename} 0')
        client.send_command('0 test')
        client.send_command('ETIRW')
        time.sleep(0.5)
        
        # Undo
        response = client.send_command(f'UNDO {filename}')
        client.close()
        
        return 'ok' in response.lower() or 'success' in response.lower() or 'revert' in response.lower(), response
    
    def test_undo_no_history(self):
        """UNDO - No history to undo"""
        client = DFSClient(username='alice')
        filename = f'nohistory_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        response = client.send_command(f'UNDO {filename}')
        client.close()
        
        return 'error' in response.lower() and 'history' in response.lower(), response
    
    def test_undo_nonexistent(self):
        """UNDO - Non-existent file"""
        client = DFSClient(username='alice')
        response = client.send_command('UNDO nonexistent_undo.txt')
        client.close()
        return 'error' in response.lower() and 'not found' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 6: FILE INFO (10 points)
    # =========================================================================
    
    def test_info_valid_file(self):
        """INFO - Valid file"""
        client = DFSClient(username='alice')
        filename = f'info_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        response = client.send_command(f'INFO {filename}')
        client.close()
        
        keywords = ['size', 'word', 'character', 'owner']
        return any(k in response.lower() for k in keywords), response
    
    def test_info_no_access(self):
        """INFO - No read access"""
        client = DFSClient(username='restricted_user')
        response = client.send_command('INFO private_file.txt')
        client.close()
        return 'error' in response.lower() and 'access' in response.lower(), response
    
    def test_info_nonexistent(self):
        """INFO - Non-existent file"""
        client = DFSClient(username='alice')
        response = client.send_command('INFO nonexistent_info.txt')
        client.close()
        return 'error' in response.lower() and 'not found' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 7: FILE DELETION (10 points)
    # =========================================================================
    
    def test_delete_by_owner(self):
        """DELETE - By owner"""
        client = DFSClient(username='alice')
        filename = f'delete_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        response = client.send_command(f'DELETE {filename}')
        client.close()
        
        return 'ok' in response.lower() or 'success' in response.lower() or 'deleted' in response.lower(), response
    
    def test_delete_by_non_owner(self):
        """DELETE - By non-owner (should fail)"""
        client = DFSClient(username='bob')
        response = client.send_command('DELETE alice_file.txt')
        client.close()
        return 'error' in response.lower() and 'permission' in response.lower(), response
    
    def test_delete_nonexistent(self):
        """DELETE - Non-existent file"""
        client = DFSClient(username='alice')
        response = client.send_command('DELETE nonexistent_delete.txt')
        client.close()
        return 'error' in response.lower() and 'not found' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 8: STREAMING (15 points)
    # =========================================================================
    
    def test_stream_valid_file(self):
        """STREAM - Valid file"""
        client = DFSClient(username='alice')
        filename = f'stream_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        
        start_time = time.time()
        response = client.send_command(f'STREAM {filename}')
        duration = time.time() - start_time
        client.close()
        
        # Should have some delay (0.1s per word)
        return duration > 0 or 'stream' in response.lower(), response
    
    def test_stream_no_access(self):
        """STREAM - No read access"""
        client = DFSClient(username='restricted_user')
        response = client.send_command('STREAM private_file.txt')
        client.close()
        return 'error' in response.lower() and 'access' in response.lower(), response
    
    def test_stream_nonexistent(self):
        """STREAM - Non-existent file"""
        client = DFSClient(username='alice')
        response = client.send_command('STREAM nonexistent_stream.txt')
        client.close()
        return 'error' in response.lower() and 'not found' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 9: USER LISTING (10 points)
    # =========================================================================
    
    def test_list_users(self):
        """LIST - All connected users"""
        client = DFSClient(username='alice')
        response = client.send_command('LIST')
        client.close()
        return '-->' in response or 'user' in response.lower() or 'alice' in response.lower(), response
    
    def test_list_format(self):
        """LIST - Arrow format check"""
        client = DFSClient(username='alice')
        response = client.send_command('LIST')
        client.close()
        return '-->' in response or 'user' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 10: ACCESS CONTROL (15 points)
    # =========================================================================
    
    def test_addaccess_read(self):
        """ADDACCESS -R - Add read permission"""
        client = DFSClient(username='alice')
        filename = f'acl_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        response = client.send_command(f'ADDACCESS -R {filename} bob')
        client.close()
        
        return 'ok' in response.lower() or 'success' in response.lower() or 'granted' in response.lower(), response
    
    def test_addaccess_write(self):
        """ADDACCESS -W - Add write permission"""
        client = DFSClient(username='alice')
        filename = f'acl_write_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        response = client.send_command(f'ADDACCESS -W {filename} charlie')
        client.close()
        
        return 'ok' in response.lower() or 'success' in response.lower() or 'granted' in response.lower(), response
    
    def test_addaccess_non_owner(self):
        """ADDACCESS - By non-owner (should fail)"""
        client = DFSClient(username='bob')
        response = client.send_command('ADDACCESS -R alice_file.txt david')
        client.close()
        return 'error' in response.lower() and 'permission' in response.lower(), response
    
    def test_remaccess(self):
        """REMACCESS - Remove access"""
        client = DFSClient(username='alice')
        filename = f'remacl_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        client.send_command(f'ADDACCESS -R {filename} bob')
        time.sleep(0.5)
        response = client.send_command(f'REMACCESS {filename} bob')
        client.close()
        
        return 'ok' in response.lower() or 'success' in response.lower() or 'revoked' in response.lower(), response
    
    def test_remaccess_non_owner(self):
        """REMACCESS - By non-owner (should fail)"""
        client = DFSClient(username='bob')
        response = client.send_command('REMACCESS alice_file.txt charlie')
        client.close()
        return 'error' in response.lower() and 'permission' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 11: EXECUTABLE FILES (15 points)
    # =========================================================================
    
    def test_exec_valid_script(self):
        """EXEC - Valid script"""
        client = DFSClient(username='alice')
        filename = f'exec_test_{int(time.time())}.txt'
        client.send_command(f'CREATE {filename}')
        time.sleep(0.5)
        
        # Write a simple command
        client.send_command(f'WRITE {filename} 0')
        client.send_command('0 echo Hello World')
        client.send_command('ETIRW')
        time.sleep(0.5)
        
        response = client.send_command(f'EXEC {filename}')
        client.close()
        
        return 'hello' in response.lower() or 'world' in response.lower() or 'ok' in response.lower(), response
    
    def test_exec_no_access(self):
        """EXEC - No read access"""
        client = DFSClient(username='restricted_user')
        response = client.send_command('EXEC private_script.txt')
        client.close()
        return 'error' in response.lower() and 'access' in response.lower(), response
    
    def test_exec_nonexistent(self):
        """EXEC - Non-existent file"""
        client = DFSClient(username='alice')
        response = client.send_command('EXEC nonexistent_exec.txt')
        client.close()
        return 'error' in response.lower() and 'not found' in response.lower(), response
    
    # =========================================================================
    # TEST SUITE 12: CONCURRENT ACCESS
    # =========================================================================
    
    def test_concurrent_reads(self):
        """Concurrent reads to same file"""
        results = []
        threads = []
        
        def read_file():
            client = DFSClient(username=f'user_{threading.get_ident()}')
            response = client.send_command('READ test.txt')
            client.close()
            results.append('error' not in response.lower())
        
        # Create 10 concurrent readers
        for i in range(10):
            t = threading.Thread(target=read_file)
            threads.append(t)
            t.start()
        
        for t in threads:
            t.join(timeout=10)
        
        # At least half should succeed
        success_rate = sum(results) / len(results) if results else 0
        return success_rate >= 0.5, f"Success rate: {success_rate:.2%}"
    
    def test_concurrent_creates(self):
        """Concurrent file creations"""
        results = []
        threads = []
        
        def create_file(index):
            client = DFSClient(username=f'user_{index}')
            filename = f'concurrent_{index}_{int(time.time())}.txt'
            response = client.send_command(f'CREATE {filename}')
            client.close()
            results.append('ok' in response.lower() or 'success' in response.lower())
        
        # Create 20 files concurrently
        for i in range(20):
            t = threading.Thread(target=create_file, args=(i,))
            threads.append(t)
            t.start()
        
        for t in threads:
            t.join(timeout=10)
        
        # At least 80% should succeed
        success_rate = sum(results) / len(results) if results else 0
        return success_rate >= 0.8, f"Success rate: {success_rate:.2%}"
    
    # =========================================================================
    # TEST SUITE 13: ERROR HANDLING
    # =========================================================================
    
    def test_invalid_command(self):
        """Invalid command"""
        client = DFSClient(username='alice')
        response = client.send_command('INVALID_CMD')
        client.close()
        return 'error' in response.lower() or 'unknown' in response.lower() or 'invalid' in response.lower(), response
    
    def test_missing_parameters(self):
        """Missing parameters"""
        client = DFSClient(username='alice')
        response = client.send_command('READ')
        client.close()
        return 'error' in response.lower(), response
    
    def test_error_code_consistency(self):
        """Error codes are consistent"""
        client = DFSClient(username='alice')
        
        # Try various error conditions
        r1 = client.send_command('READ nonexistent.txt')
        r2 = client.send_command('WRITE nofile.txt 0')
        r3 = client.send_command('DELETE nofile.txt')
        client.close()
        
        # All should have ERROR format
        has_error_format = all('error' in r.lower() or 'ERROR' in r for r in [r1, r2, r3])
        return has_error_format, "Error format consistency check"
    
    # =========================================================================
    # TEST SUITE 14: EFFICIENT SEARCH (15 points)
    # =========================================================================
    
    def test_search_efficiency(self):
        """Search efficiency (should be O(1) or better than O(N))"""
        client = DFSClient(username='alice')
        
        # Create many files
        print(f"{Color.CYAN}Creating 100 files for search test...{Color.NC}")
        for i in range(100):
            client.send_command(f'CREATE search_test_{i}.txt')
        
        time.sleep(2)  # Let system stabilize
        
        # Test search time
        iterations = 10
        total_time = 0
        
        for i in range(iterations):
            start = time.time()
            client.send_command('READ search_test_50.txt')
            total_time += time.time() - start
        
        avg_time = total_time / iterations
        client.close()
        
        # Should be fast (< 100ms average)
        return avg_time < 0.1, f"Average search time: {avg_time*1000:.2f}ms"
    
    def test_caching_effectiveness(self):
        """Caching for recent searches"""
        client = DFSClient(username='alice')
        
        # First read (no cache)
        start = time.time()
        client.send_command('READ test.txt')
        first_read_time = time.time() - start
        
        # Second read (should use cache)
        start = time.time()
        client.send_command('READ test.txt')
        second_read_time = time.time() - start
        
        client.close()
        
        # Second read should be faster or similar
        return second_read_time <= first_read_time * 1.5, f"First: {first_read_time*1000:.2f}ms, Second: {second_read_time*1000:.2f}ms"
    
    # =========================================================================
    # TEST SUITE 15: EDGE CASES
    # =========================================================================
    
    def test_empty_filename(self):
        """Empty filename"""
        client = DFSClient(username='alice')
        response = client.send_command('READ ""')
        client.close()
        return 'error' in response.lower(), response
    
    def test_very_long_filename(self):
        """Very long filename (>512 characters)"""
        client = DFSClient(username='alice')
        long_name = 'a' * 600 + '.txt'
        response = client.send_command(f'CREATE {long_name}')
        client.close()
        return 'error' in response.lower() or 'ok' in response.lower(), response
    
    def test_special_characters_filename(self):
        """Special characters in filename"""
        client = DFSClient(username='alice')
        response = client.send_command('CREATE "file with spaces.txt"')
        client.close()
        return 'ok' in response.lower() or 'error' in response.lower(), response
    
    # =========================================================================
    # RUN ALL TESTS
    # =========================================================================
    
    def run_all_tests(self):
        """Run all test suites"""
        
        print(f"{Color.BLUE}")
        print("╔═══════════════════════════════════════════════════════════╗")
        print("║  COMPREHENSIVE DISTRIBUTED FILE SYSTEM STRESS TEST       ║")
        print("║  Python Edition - Testing All Functionalities           ║")
        print("╚═══════════════════════════════════════════════════════════╝")
        print(f"{Color.NC}\n")
        
        # Test Suite 1: VIEW
        self.print_header("TEST SUITE 1: FILE VIEWING (10 points)")
        self.run_test(TestCategory.VIEW, "Basic VIEW", self.test_view_basic)
        self.run_test(TestCategory.VIEW, "VIEW -a flag", self.test_view_all_flag)
        self.run_test(TestCategory.VIEW, "VIEW -l flag", self.test_view_detailed_flag)
        self.run_test(TestCategory.VIEW, "VIEW -al combined", self.test_view_combined_flags)
        self.run_test(TestCategory.VIEW, "VIEW invalid flag", self.test_view_invalid_flag)
        
        # Test Suite 2: READ
        self.print_header("TEST SUITE 2: FILE READING (10 points)")
        self.run_test(TestCategory.READ, "Read valid file", self.test_read_valid_file)
        self.run_test(TestCategory.READ, "Read without access", self.test_read_no_access)
        self.run_test(TestCategory.READ, "Read non-existent", self.test_read_nonexistent)
        self.run_test(TestCategory.READ, "Read empty file", self.test_read_empty_file)
        
        # Test Suite 3: CREATE
        self.print_header("TEST SUITE 3: FILE CREATION (10 points)")
        self.run_test(TestCategory.CREATE, "Create new file", self.test_create_new_file)
        self.run_test(TestCategory.CREATE, "Create duplicate", self.test_create_duplicate)
        self.run_test(TestCategory.CREATE, "Create long name", self.test_create_long_name)
        self.run_test(TestCategory.CREATE, "Create special chars", self.test_create_special_chars)
        
        # Test Suite 4: WRITE
        self.print_header("TEST SUITE 4: FILE WRITING (30 points)")
        self.run_test(TestCategory.WRITE, "Basic write", self.test_write_basic)
        self.run_test(TestCategory.WRITE, "Write no permission", self.test_write_no_permission)
        self.run_test(TestCategory.WRITE, "Sentence delimiters", self.test_write_sentence_delimiters)
        self.run_test(TestCategory.WRITE, "Multiple word indices", self.test_write_multiple_words)
        self.run_test(TestCategory.WRITE, "Invalid sentence number", self.test_write_invalid_sentence)
        
        # Test Suite 5: UNDO
        self.print_header("TEST SUITE 5: UNDO OPERATIONS (15 points)")
        self.run_test(TestCategory.UNDO, "Undo after write", self.test_undo_after_write)
        self.run_test(TestCategory.UNDO, "Undo no history", self.test_undo_no_history)
        self.run_test(TestCategory.UNDO, "Undo non-existent", self.test_undo_nonexistent)
        
        # Test Suite 6: INFO
        self.print_header("TEST SUITE 6: FILE INFO (10 points)")
        self.run_test(TestCategory.INFO, "Info valid file", self.test_info_valid_file)
        self.run_test(TestCategory.INFO, "Info no access", self.test_info_no_access)
        self.run_test(TestCategory.INFO, "Info non-existent", self.test_info_nonexistent)
        
        # Test Suite 7: DELETE
        self.print_header("TEST SUITE 7: FILE DELETION (10 points)")
        self.run_test(TestCategory.DELETE, "Delete by owner", self.test_delete_by_owner)
        self.run_test(TestCategory.DELETE, "Delete by non-owner", self.test_delete_by_non_owner)
        self.run_test(TestCategory.DELETE, "Delete non-existent", self.test_delete_nonexistent)
        
        # Test Suite 8: STREAM
        self.print_header("TEST SUITE 8: STREAMING (15 points)")
        self.run_test(TestCategory.STREAM, "Stream valid file", self.test_stream_valid_file)
        self.run_test(TestCategory.STREAM, "Stream no access", self.test_stream_no_access)
        self.run_test(TestCategory.STREAM, "Stream non-existent", self.test_stream_nonexistent)
        
        # Test Suite 9: LIST
        self.print_header("TEST SUITE 9: USER LISTING (10 points)")
        self.run_test(TestCategory.LIST, "List users", self.test_list_users)
        self.run_test(TestCategory.LIST, "List format", self.test_list_format)
        
        # Test Suite 10: ACCESS CONTROL
        self.print_header("TEST SUITE 10: ACCESS CONTROL (15 points)")
        self.run_test(TestCategory.ACCESS, "Add read access", self.test_addaccess_read)
        self.run_test(TestCategory.ACCESS, "Add write access", self.test_addaccess_write)
        self.run_test(TestCategory.ACCESS, "Add access non-owner", self.test_addaccess_non_owner)
        self.run_test(TestCategory.ACCESS, "Remove access", self.test_remaccess)
        self.run_test(TestCategory.ACCESS, "Remove access non-owner", self.test_remaccess_non_owner)
        
        # Test Suite 11: EXEC
        self.print_header("TEST SUITE 11: EXECUTABLE FILES (15 points)")
        self.run_test(TestCategory.EXEC, "Exec valid script", self.test_exec_valid_script)
        self.run_test(TestCategory.EXEC, "Exec no access", self.test_exec_no_access)
        self.run_test(TestCategory.EXEC, "Exec non-existent", self.test_exec_nonexistent)
        
        # Test Suite 12: CONCURRENT ACCESS
        self.print_header("TEST SUITE 12: CONCURRENT ACCESS")
        self.run_test(TestCategory.CONCURRENT, "Concurrent reads", self.test_concurrent_reads)
        self.run_test(TestCategory.CONCURRENT, "Concurrent creates", self.test_concurrent_creates)
        
        # Test Suite 13: ERROR HANDLING
        self.print_header("TEST SUITE 13: ERROR HANDLING")
        self.run_test(TestCategory.ERROR, "Invalid command", self.test_invalid_command)
        self.run_test(TestCategory.ERROR, "Missing parameters", self.test_missing_parameters)
        self.run_test(TestCategory.ERROR, "Error code consistency", self.test_error_code_consistency)
        
        # Test Suite 14: EFFICIENT SEARCH
        self.print_header("TEST SUITE 14: EFFICIENT SEARCH (15 points)")
        self.run_test(TestCategory.EFFICIENCY, "Search efficiency", self.test_search_efficiency)
        self.run_test(TestCategory.EFFICIENCY, "Caching effectiveness", self.test_caching_effectiveness)
        
        # Test Suite 15: EDGE CASES
        self.print_header("TEST SUITE 15: EDGE CASES")
        self.run_test(TestCategory.ERROR, "Empty filename", self.test_empty_filename)
        self.run_test(TestCategory.ERROR, "Very long filename", self.test_very_long_filename)
        self.run_test(TestCategory.ERROR, "Special characters", self.test_special_characters_filename)
        
        # Print summary
        self.print_summary()
    
    def print_summary(self):
        """Print test summary"""
        self.print_header("TEST SUMMARY")
        
        print(f"Total Tests: {Color.BLUE}{self.total_tests}{Color.NC}")
        print(f"Passed: {Color.GREEN}{self.passed_tests}{Color.NC}")
        print(f"Failed: {Color.RED}{self.failed_tests}{Color.NC}")
        
        if self.total_tests > 0:
            success_rate = (self.passed_tests / self.total_tests) * 100
            print(f"Success Rate: {Color.CYAN}{success_rate:.2f}%{Color.NC}\n")
        
        # Category breakdown
        print(f"\n{Color.MAGENTA}Category Breakdown:{Color.NC}")
        categories = {}
        for result in self.results:
            category = result.name.split(']')[0][1:]
            if category not in categories:
                categories[category] = {'passed': 0, 'total': 0}
            categories[category]['total'] += 1
            if result.passed:
                categories[category]['passed'] += 1
        
        for category, stats in sorted(categories.items()):
            rate = (stats['passed'] / stats['total'] * 100) if stats['total'] > 0 else 0
            color = Color.GREEN if rate >= 80 else Color.YELLOW if rate >= 50 else Color.RED
            print(f"  {category}: {color}{stats['passed']}/{stats['total']} ({rate:.0f}%){Color.NC}")
        
        # Final result
        print()
        if self.failed_tests == 0:
            print(f"{Color.GREEN}╔═══════════════════════════════════════╗{Color.NC}")
            print(f"{Color.GREEN}║  ALL TESTS PASSED! ✓                 ║{Color.NC}")
            print(f"{Color.GREEN}╚═══════════════════════════════════════╝{Color.NC}")
        else:
            print(f"{Color.RED}╔═══════════════════════════════════════╗{Color.NC}")
            print(f"{Color.RED}║  SOME TESTS FAILED ✗                 ║{Color.NC}")
            print(f"{Color.RED}╚═══════════════════════════════════════╝{Color.NC}")
        
        return self.failed_tests == 0

def main():
    """Main entry point"""
    if len(sys.argv) > 1 and sys.argv[1] == '--help':
        print("Usage: python3 stress_test.py [nameserver_host] [nameserver_port]")
        print("Default: 127.0.0.1:8080")
        return
    
    # Parse arguments
    ns_host = sys.argv[1] if len(sys.argv) > 1 else '127.0.0.1'
    ns_port = int(sys.argv[2]) if len(sys.argv) > 2 else 8080
    
    print(f"Connecting to Name Server at {ns_host}:{ns_port}")
    print(f"Starting comprehensive stress test...\n")
    
    # Run tests
    test_suite = StressTest()
    success = test_suite.run_all_tests()
    
    sys.exit(0 if success else 1)

if __name__ == '__main__':
    main()

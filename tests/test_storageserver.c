/*
 * test_storageserver.c - Test for Storage Server basic operations
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "storageserver.h"
#include "logging.h"

#define TEST_DATA_DIR "data/test_ss"
#define TEST_SS_ID "TEST_SS"
#define TEST_IP "127.0.0.1"

void test_file_operations() {
    printf("\n=== Testing File Operations ===\n\n");
    
    /* Initialize storage server */
    StorageServerState *ss = storageserver_init(TEST_SS_ID, TEST_IP, 9000, 9100, TEST_DATA_DIR);
    if (!ss) {
        printf("❌ Storage server initialization failed\n");
        return;
    }
    printf("✓ Storage server initialized\n");
    
    /* Test 1: Create file */
    if (storageserver_create_file(ss, "test1.txt", "alice") == 0) {
        printf("✓ File created: test1.txt\n");
    } else {
        printf("❌ File creation failed\n");
    }
    
    /* Test 2: Write to file */
    const char *content = "Hello World! This is a test.";
    if (storageserver_write_file(ss, "test1.txt", content) == 0) {
        printf("✓ File written: test1.txt\n");
    } else {
        printf("❌ File write failed\n");
    }
    
    /* Test 3: Read from file */
    char read_buffer[1024] = {0};
    if (storageserver_read_file(ss, "test1.txt", read_buffer, sizeof(read_buffer)) == 0) {
        printf("✓ File read: test1.txt\n");
        printf("  Content: %s\n", read_buffer);
        
        if (strcmp(read_buffer, content) == 0) {
            printf("✓ Content matches\n");
        } else {
            printf("❌ Content mismatch\n");
        }
    } else {
        printf("❌ File read failed\n");
    }
    
    /* Test 4: Get metadata */
    FileMetadata metadata;
    if (storageserver_get_file_metadata(ss, "test1.txt", &metadata) == 0) {
        printf("✓ Metadata retrieved\n");
        printf("  Owner: %s\n", metadata.owner);
        printf("  Size: %lu bytes\n", metadata.file_size);
        printf("  Words: %u\n", metadata.word_count);
        printf("  Chars: %u\n", metadata.char_count);
    } else {
        printf("❌ Metadata retrieval failed\n");
    }
    
    /* Test 5: Update file and test undo */
    const char *new_content = "Updated content for testing undo!";
    if (storageserver_write_file(ss, "test1.txt", new_content) == 0) {
        printf("✓ File updated\n");
    }
    
    /* Read updated content */
    memset(read_buffer, 0, sizeof(read_buffer));
    storageserver_read_file(ss, "test1.txt", read_buffer, sizeof(read_buffer));
    printf("  New content: %s\n", read_buffer);
    
    /* Test undo */
    if (storageserver_undo_last_change(ss, "test1.txt") == 0) {
        printf("✓ Undo successful\n");
        
        /* Verify undo restored previous content */
        memset(read_buffer, 0, sizeof(read_buffer));
        storageserver_read_file(ss, "test1.txt", read_buffer, sizeof(read_buffer));
        printf("  Restored content: %s\n", read_buffer);
        
        if (strcmp(read_buffer, content) == 0) {
            printf("✓ Undo restored correct content\n");
        } else {
            printf("❌ Undo content mismatch\n");
        }
    } else {
        printf("❌ Undo failed\n");
    }
    
    /* Test 6: Delete file */
    if (storageserver_delete_file(ss, "test1.txt") == 0) {
        printf("✓ File deleted: test1.txt\n");
    } else {
        printf("❌ File deletion failed\n");
    }
    
    /* Cleanup */
    storageserver_cleanup(ss);
    printf("\n✓ Storage server cleaned up\n");
}

void test_directory_scan() {
    printf("\n=== Testing Directory Scanning ===\n\n");
    
    /* Create test directory and some files */
    system("mkdir -p data/test_scan");
    system("touch data/test_scan/file1.txt");
    system("touch data/test_scan/file2.txt");
    system("touch data/test_scan/file3.txt");
    
    StorageServerState *ss = storageserver_init("SCAN_TEST", TEST_IP, 9000, 9100, "data/test_scan");
    if (!ss) {
        printf("❌ Storage server initialization failed\n");
        return;
    }
    
    printf("✓ Directory scanning test setup complete\n");
    printf("✓ Check logs for scanned files\n");
    
    storageserver_cleanup(ss);
    
    /* Cleanup test files */
    system("rm -rf data/test_scan");
}

int main() {
    init_logger("logs/test_storageserver.log", LOG_INFO);
    
    printf("\n========================================\n");
    printf("  Storage Server Phase 2 Tests\n");
    printf("========================================\n");
    
    test_file_operations();
    test_directory_scan();
    
    printf("\n========================================\n");
    printf("  All Phase 2 Tests Complete ✓\n");
    printf("========================================\n\n");
    
    return 0;
}

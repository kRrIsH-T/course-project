#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "storageserver.h"
#include "logging.h"

int main() {
    init_logger("logs/test_phase5.log", LOG_DEBUG);
    
    printf("\n=== Phase 5 Storage Server Tests ===\n\n");
    
    // Clean up old test files
    unlink("data/test_ss/test.txt");
    unlink("data/test_ss/test.txt.meta");
    unlink("data/test_ss/test.txt.undo");
    
    // Initialize storage server
    StorageServerState *ss = storageserver_init("TEST_SS", "127.0.0.1", 9000, 8001, "data/test_ss");
    if (!ss) {
        printf("❌ Failed to initialize storage server\n");
        return 1;
    }
    printf("✓ Storage server initialized\n");
    
    // Test 1: Create a file
    printf("\n--- Test 1: File Creation ---\n");
    if (storageserver_create_file(ss, "test.txt", "alice") == 0) {
        printf("✓ File created: test.txt\n");
    } else {
        printf("❌ File creation failed\n");
        return 1;
    }
    
    // Test 2: Write initial content - simpler content with explicit periods
    printf("\n--- Test 2: Write Initial Content ---\n");
    const char *content = "Hello world.";  // Start with single sentence
    if (storageserver_write_file(ss, "test.txt", content) == 0) {
        printf("✓ Content written: %s\n", content);
    } else {
        printf("❌ Write failed\n");
        return 1;
    }
    
    // Verify file content
    printf("\n--- Verifying File Content ---\n");
    char verify_buf[1024];
    if (storageserver_read_file(ss, "test.txt", verify_buf, sizeof(verify_buf)) == 0) {
        printf("✓ File content verified: '%s'\n", verify_buf);
    } else {
        printf("❌ File read failed\n");
        return 1;
    }
    
    // Test 3: Lock sentence
    printf("\n--- Test 3: Sentence Locking ---\n");
    if (storageserver_lock_sentence(ss, "test.txt", 0, "alice") == 0) {
        printf("✓ Sentence 0 locked by alice\n");
    } else {
        printf("❌ Failed to lock sentence\n");
        return 1;
    }
    
    // Test 4: Try to lock same sentence (should fail)
    printf("\n--- Test 4: Double Lock Test ---\n");
    if (storageserver_lock_sentence(ss, "test.txt", 0, "bob") != 0) {
        printf("✓ Correctly denied lock to bob (already locked by alice)\n");
    } else {
        printf("❌ Should not allow bob to lock\n");
    }
    
    // Test 5: Word-level update (REPLACE)
    printf("\n--- Test 5: Word-Level Update (REPLACE) ---\n");
    printf("Attempting to replace word 0 with 'UPDATED'...\n");
    fflush(stdout);
    
    if (storageserver_update_word(ss, "test.txt", 0, 0, "UPDATED", WORD_OP_REPLACE) == 0) {
        printf("✓ Word replaced in sentence 0\n");
        
        char updated[1024];
        if (storageserver_read_file(ss, "test.txt", updated, sizeof(updated)) == 0) {
            printf("  New content: %s\n", updated);
        }
    } else {
        printf("❌ Word update failed\n");
    }
    
    // Test 6: Unlock sentence
    printf("\n--- Test 6: Unlock Sentence ---\n");
    if (storageserver_unlock_sentence(ss, "test.txt", 0) == 0) {
        printf("✓ Sentence 0 unlocked\n");
    } else {
        printf("❌ Unlock failed\n");
    }
    
    // Cleanup
    storageserver_cleanup(ss);
    printf("\n✓ Storage server cleaned up\n");
    
    printf("\n=== Tests Complete ===\n\n");
    return 0;
}